#include "EICoopPlayerController.h"
#include "EICoopSessionPlayerController.h"
#include "EIDaylightSubsystem.h"
#include "EIDirectAim.h"
#include "EIFormats_controls.h"
#include "EICoopGameMode.h"
#include "EICoopHudState.h"
#include "EIFieldInput.h"
#include "Misc/ScopeExit.h"
#include "EICoopState.h"
#include "EICoopReplica.h"
#include "EICameraPawn.h"
#include "EIAudioSubsystem.h"
#include "EIHUD.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "EIUnitView.h"
#include <algorithm>
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "EIFigureComponent.h"
#include "Components/InputComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "UnrealClient.h"
#include "RHI.h"
#include "Misc/CommandLine.h"

TArray<int64> AEICoopPlayerController::HUDSubjects() const
{
    TArray<int64> Out;if(!ei::coophud::valid(HUDContext()))return Out;
    if(GetNetMode()==NM_Client)Replicas.GetKeys(Out);
    else if(auto Mode=GetWorld()->GetAuthGameMode<AEICoopGameMode>())Out=Mode->HUDSubjects();
    Out.Sort();return Out;
}
void AEICoopPlayerController::SetupInputComponent()
{
    Super::SetupInputComponent();
    // The standalone co-op probe also accepts a stop on S when camera pan does not use it.
    if(InputComponent && IsLegacyCoopLane())
        InputComponent->BindKey(EKeys::S,IE_Pressed,this,&AEICoopPlayerController::HUDStop);
}
bool AEICoopPlayerController::PrepareHUDCamera()
{
    // A guest has a local camera even with no living selection. Acquire it before the new world is shown.
    if (!IsValid(HUDCamera) || HUDCamera->GetWorld() != GetWorld())
    {
        HUDCamera = GetWorld()->SpawnActor<AEICameraPawn>();
        if (!HUDCamera) return false;
        HUDCamera->SetReplicates(false);
    }
    HUDCamera->SetMap(const_cast<AEIMapActor*>(AEIMapActor::Find(this)));
    SetViewTarget(HUDCamera);
    return true;
}

void AEICoopPlayerController::TickHUD(float DeltaSeconds)
{
    RefreshHUD();
    const bool Probe=FParse::Param(FCommandLine::Get(),TEXT("EICoopHudProbe"));
    if (!FieldRunFrame(DeltaSeconds, [this, Probe]
    {
        if (Probe && !HUDSelection().inspected() && !HUDSelection().selected().empty()) InspectHUD(int64(HUDSelection().selected()[0]));
        if (IsValid(HUDCamera)) return true;
        // The legacy co-op lane has no campaign activation packet.
        if (!PrepareHUDCamera()) return false;
        FieldFocusParty();
        return true;
    })) return;
    if(Probe && !GUsingNullRHI && !CoopHUD->Captured && FParse::Param(FCommandLine::Get(),TEXT("EICoopHudCapture")))
    {
        const auto HUD=Cast<AEIHUD>(GetHUD());bool Acted=false;
        if(GetNetMode()==NM_Client)Acted=CoopClient->Phase>=3;
        else if(const auto Mode=GetWorld()->GetAuthGameMode<AEICoopGameMode>())Acted=Mode->CoopAuthority->Stops>=1;
        const bool Painted=Acted && HUD && HUD->FacesDrawn>=2 && HUD->FaceTiles>=2 && HUD->PanelTris>0 && HUD->SpellTiles>0 && !HUD->PanelName.IsEmpty();
        if(!Painted)CoopHUD->CaptureReadyAt=-1;
        else if(CoopHUD->CaptureReadyAt<0)CoopHUD->CaptureReadyAt=GetWorld()->GetRealTimeSeconds()+.5;
        else if(GetWorld()->GetRealTimeSeconds()>=CoopHUD->CaptureReadyAt)
        {
            FString Path;if(FParse::Value(FCommandLine::Get(),TEXT("EICoopResult="),Path) && !Path.IsEmpty())
            {FScreenshotRequest::RequestScreenshot(Path+TEXT(".hud.png"),true,false);CoopHUD->Captured=true;}
        }
    }
}
FEISeatUnitRef AEICoopPlayerController::SeatUnitRef(uint64 Unit) const
{
    const auto* View = const_cast<AEICoopPlayerController*>(this)->HUDView(int64(Unit));
    if (!View) return {};
    return FieldUnitRef(Unit, HUDSubject(int64(Unit)), View->alive, View->party, ei::unitview::canInspect(*View, HUDContext().epoch), View);
}

void AEICoopPlayerController::SeatVisitUnits(FEISeatUnitVisitor Visit) const
{
    for (const int64 Id : HUDSubjects()) Visit(SeatUnitRef(uint64(Id)));
}

void AEICoopPlayerController::SeatUnitDetails(const FEISeatUnitRef& Ref, FEISeatUnit& Out) const
{
    // CL-995: this is the authority's row, plus this player's selection.
    const auto* View = Ref.View;
    const auto& Chosen = HUDSelection().selected();
    Out.Feet = FVector(View->feet[0], View->feet[1], View->feet[2]);
    Out.Name = EIUnitView::LocalizedName(*View, this);
    Out.Prototype = UTF8_TO_TCHAR(View->appearance.prototype.c_str());
    Out.Skin = View->appearance.skin;
    Out.EnabledActions = View->enabledActions;
    Out.TargetTraits = View->targetTraits;
    Out.Player = int64(View->identity.owner);
    Out.bSelected = std::find(Chosen.begin(), Chosen.end(), Ref.Key) != Chosen.end();
    Out.BodyOwner = View->bodyOwner;
}

void AEICoopPlayerController::HUDStop()
{
    // S steers back in a direct view and pans the camera with the WASD keys: not a stop then.
    if(FieldViewBlocked() || GuestDirect.Entity)return;
    for(const TCHAR* Action:{TEXT("camera_up"),TEXT("camera_down"),TEXT("camera_left"),TEXT("camera_right")})
        if(AEIPlayerController::OptionKeysNow(Action).Contains(EKeys::S))return;
    // The seats' stop (CL-503: this key had its own loop, which stopped dead units too).
    RefreshHUD();CancelHUDTarget();
    SeatStopSelection();
}
void AEICoopPlayerController::HUDSpell(int32 Slot,bool bNow)
{
    // spell_slots.gd use (spell_slots.gd:251-290) on every seat: the shared FieldUseSpell (CL-461). This was the local
    // co-op seat's own copy: the first selected record's spell, its own field gate, and an offensive cast at once with
    // no enemy from the authority picked the spell where spell_slots.gd:268-272 refuses it (nomagic.wav).
    FieldUseSpell(Slot, bNow);
}
uint64 AEICoopPlayerController::SeatQuickEnemy(uint64 Caster)
{
    const auto* View = HUDView(int64(Caster));
    const int64 Enemy = View ? HUDQuickCastTarget(*View) : 0;
    return Enemy > 0 ? uint64(Enemy) : 0;
}
FString AEICoopPlayerController::SeatPendingSpell() const
{
    return FString(UTF8_TO_TCHAR(HUDSelection().pendingSpell().c_str()));
}
void AEICoopPlayerController::SeatSelectedKeys(std::vector<uint64>& Out) const
{
    const auto& Chosen = HUDSelection().selected();
    Out.insert(Out.end(), Chosen.begin(), Chosen.end());
}

void AEICoopPlayerController::SeatRoster(FEISeatRoster& Out) const
{
    // HUDParty lists only living faces. Include every published subject so a fallen member stays in the roster.
    for (const int64 Id : HUDSubjects()) Out.Units.push_back(uint64(Id));
}

const ei::unitview::Record* AEICoopPlayerController::SeatMemberView(uint64 Unit, ei::unitview::Record& Local, EEISeatView Fields) const
{
    return const_cast<AEICoopPlayerController*>(this)->HUDView(int64(Unit));
}
