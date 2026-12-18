#include "EICoopPlayerController.h"
#include "EICoopSessionPlayerController.h"
#include "EIDaylightSubsystem.h"
#include "EIDirectAim.h"
#include "EIDirectInput.h"
#include "EIFigurePick.h"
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
#include "EILoadingScreen.h"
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
#include "Framework/Application/SlateApplication.h"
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
    if(!InputComponent)return;
    for (const TCHAR* Name : {TEXT("camera_left"), TEXT("camera_right"), TEXT("camera_up"), TEXT("camera_down"),
        TEXT("camera_rotate_left"), TEXT("camera_rotate_right")})
        CoopHUD->CameraKeys.Add(Name, AEIPlayerController::OptionKeysNow(Name));
    CoopHUD->ZoomInKeys = AEIPlayerController::OptionKeysNow(TEXT("camera_zoom_in"));
    CoopHUD->ZoomOutKeys = AEIPlayerController::OptionKeysNow(TEXT("camera_zoom_out"));
    InputComponent->BindKey(EKeys::LeftMouseButton,IE_Pressed,this,&AEICoopPlayerController::HUDLeftClick);
    InputComponent->BindKey(EKeys::LeftMouseButton,IE_Released,this,&AEICoopPlayerController::HUDLeftRelease);
    InputComponent->BindKey(EKeys::RightMouseButton,IE_Pressed,this,&AEICoopPlayerController::HUDRightDown);
    InputComponent->BindKey(EKeys::RightMouseButton,IE_Released,this,&AEICoopPlayerController::HUDRightUp);
    InputComponent->BindKey(EKeys::MiddleMouseButton,IE_Pressed,this,&AEICoopPlayerController::HUDMiddleDown);
    InputComponent->BindKey(EKeys::MiddleMouseButton,IE_Released,this,&AEICoopPlayerController::HUDRightUp);
    InputComponent->BindKey(EKeys::Escape,IE_Pressed,this,&AEICoopPlayerController::HUDEscape);
    if(!BindsFieldKeys())InputComponent->BindKey(EKeys::S,IE_Pressed,this,&AEICoopPlayerController::HUDStop);
    InputComponent->BindAxisKey(EKeys::MouseWheelAxis, this, &AEICoopPlayerController::HUDWheel).bExecuteWhenPaused = true;
    for(int32 I=0;I<8 && !BindsFieldKeys();++I)
    {
        for(const FKey& Key:AEIPlayerController::OptionKeysNow(FString::Printf(TEXT("spell%d"),I+1)))
        {
            FInputKeyBinding Binding(FInputChord(Key),IE_Pressed);
            // game.gd _spell_shortcut, as every seat's key action (FieldSpellShortcut, CL-468: these keys had armed through
            // HUDSpell alone, without the double tap's self-cast).
            Binding.KeyDelegate.GetDelegateForManualSet().BindLambda([this,I]{FieldSpellShortcut(I,FieldModifierHeld());});InputComponent->KeyBindings.Add(MoveTemp(Binding));
        }
    }
}
void AEICoopPlayerController::TickHUD(float DeltaSeconds)
{
    RefreshHUD();const auto Context=HUDContext();
    // The held click ends where its press would be refused, every seat's rule (FieldClickRefused, CL-465).
    CoopHUD->FieldGesture.validate(Context.epoch,!ei::coophud::valid(Context) || FieldClickRefused());
    if(!ei::coophud::valid(Context))return;
    const bool Probe=FParse::Param(FCommandLine::Get(),TEXT("EICoopHudProbe"));
    if(Probe && !HUDSelection().inspected() && !HUDSelection().selected().empty())InspectHUD(int64(HUDSelection().selected()[0]));
    if(!HUDCamera)
    {
        const auto& Selected=HUDSelection().selected();const auto Subject=Selected.empty()?nullptr:HUDSubject(int64(Selected[0]));
        if(!Subject)return;
        HUDCamera=GetWorld()->SpawnActor<AEICameraPawn>();if(!HUDCamera)return;
        HUDCamera->SetReplicates(false);HUDCamera->SetMap(const_cast<AEIMapActor*>(AEIMapActor::Find(this)));
        HUDCamera->Focus(Subject->GetActorLocation());
        if (auto* Campaign = Cast<AEICoopSessionPlayerController>(this); Campaign && !Campaign->GameplayZone().IsEmpty())
            HUDCamera->ApplyZoneStartView(Campaign->GameplayZone(), Subject);
        SetViewTarget(HUDCamera);
    }
    const auto* Loading = UEILoadingScreen::Get(this);
    if (HUDFieldBlocked() || (Loading && Loading->BlocksGameplayInput()))
    {
        CoopHUD->FieldGesture.cancel();
        // A held direct view under these screens: every seat's covered view (FieldCoverDirect, CL-451; they are a
        // part of FieldDirectCovered's FieldPadReady), its body not asked for under the loading cover.
        if (GuestDirect.Entity) FieldCoverDirect();
        HUDCamera->SetPanInput(FVector2D::ZeroVector);
        HUDCamera->SetTurnInput(0);
        HUDCamera->SetTiltInput(0);
        HUDCamera->SetOriginalInput({});
        CoopHUD->Rotating = false;
        CoopHUD->HaveCursor = false;
        return;
    }
    // CameraRig.follow once per request (cam_follow off: a one-time centring, Godot center_on), not every frame
    // (AUD-e309a92). A camera that let go of its subject (a pan, a touch gesture) ends the follow.
    if(AActor* Held=CoopHUD->CameraFollowing.Get();Held && HUDCamera->FollowedActor()!=Held)
    {CoopHUD->Selection.stopFollowing();CoopHUD->AppliedFollow=0;CoopHUD->CameraFollowing=nullptr;}
    const int64 Followed=int64(HUDSelection().followed());
    AActor* FollowSubject=Followed?HUDSubject(Followed):nullptr;
    if(Followed!=CoopHUD->AppliedFollow || CoopHUD->FollowSerial!=CoopHUD->AppliedFollowSerial
        || (CoopHUD->CameraFollowing.IsValid() && CoopHUD->CameraFollowing.Get()!=FollowSubject))  // a re-baseline's new replica
    {
        CoopHUD->AppliedFollow=Followed;CoopHUD->AppliedFollowSerial=CoopHUD->FollowSerial;
        HUDCamera->Follow(FollowSubject);CoopHUD->CameraFollowing=HUDCamera->FollowedActor();
    }
    if (GuestTacticalCameraOn())
    {
        const auto Held = [this](const TCHAR* Name) {
            return EIDirectInput::Read(*this, CoopHUD->CameraKeys, Name, EIDirectInput::EKeyState::Held);
        };
        const FVector2D Pan(Held(TEXT("camera_right")) - Held(TEXT("camera_left")),
            Held(TEXT("camera_up")) - Held(TEXT("camera_down")));
        const float Turn = Held(TEXT("camera_rotate_right")) - Held(TEXT("camera_rotate_left"));
        HUDCamera->ApplyTacticalInput(*this, Pan, Turn, CoopHUD->ZoomInKeys, CoopHUD->ZoomOutKeys,
            CoopHUD->FieldGesture.active, CoopHUD->Cursor, CoopHUD->HaveCursor);
    }
    else
    {
        HUDCamera->SetPanInput(FVector2D::ZeroVector);
        HUDCamera->SetTurnInput(0);
        HUDCamera->SetTiltInput(0);
        HUDCamera->SetOriginalInput({});
        CoopHUD->HaveCursor = false;
    }
    TickGuestDirect(DeltaSeconds);
    // A spell selection, a moving target, or releasing camera drag can
    // change the cursor even when the pointer itself has not moved.
    if(bShowMouseCursor && FSlateApplication::IsInitialized())
        FSlateApplication::Get().QueryCursor();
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
    // DeltaSeconds is consumed by the camera's own presentation tick, never a
    // replica gameplay tick. No AI, scripts, economy or spell system is enabled.
    (void)DeltaSeconds;
}
void AEICoopPlayerController::ApplyGuestKeyBindings()
{
    // EIKeymap.set_bindings: the setup's key lists and the direct view's cache, rebuilt from the saved keys.
    FieldApplyMouse();  // GameData.apply_mouse_mode: confine_mouse at once, as the host's ApplyKeyBindings (CL-386)
    if(!InputComponent)return;
    InputComponent->ClearActionBindings();InputComponent->KeyBindings.Reset();
    GuestDirect.Keys.Reset();
    SetupInputComponent();  // virtual: the session controller's keys as well
    ++GuestKeyBindingsApplied;
}
int64 AEICoopPlayerController::HUDUnderCursor() const
{
    // The pointer's pick with the seats' one skip (FieldPointerPickSkip, CL-459: this had always skipped the driven entity).
    float X=0,Y=0;if(!HUDPointer(X,Y))return 0;
    return HUDUnitAt(X,Y,int64(FieldPointerPickSkip()));
}
namespace
{
// Each guest controller's pick this frame: the same memo as the host's UnitAtScreen (AUD-ad01898).
TMap<FObjectKey, TEIPickMemo<int64>> GGuestPicks;
}
int64 AEICoopPlayerController::HUDUnitAt(float X,float Y,int64 Skip) const
{
    // game.pick_unit(p, exclude) (game.gd:1759-1807): Skip is the caller's (CL-459).
    FEIFigurePick Pick(*this, FVector2D(X, Y), false);
    TEIPickMemo<int64>& Memo = GGuestPicks.FindOrAdd(FObjectKey(this));
    int64 Result = 0;
    if (Memo.Find(Pick, uint64(Skip), Result)) return Result;
    const auto Context = HUDContext();
    for (const int64 Id : HUDSubjects())
    {
        if (Id == Skip) continue;
        const auto* View = const_cast<AEICoopPlayerController*>(this)->HUDView(Id);
        if (!View || (!View->alive && !HUDAcceptsDead()) || !ei::unitview::canInspect(*View, Context.epoch)) continue;
        const auto* Subject = HUDSubject(Id);
        if (!Subject || Subject->IsHidden()) continue;
        const auto* Figure = Subject->FindComponentByClass<UEIFigureComponent>();
        if (Figure && Pick.Consider(*Figure, Subject->GetActorLocation(), View->alive)) Result = Id;
    }
    Memo.Store(Pick, uint64(Skip), Result);
    return Result;
}
bool AEICoopPlayerController::HUDGround(FVector& Point) const
{
    float X = 0, Y = 0;
    return HUDPointer(X, Y) && EIDirectAim::GroundUnderPointer(*this, FVector2D(X, Y), Point);
}
ei::cursor::Kind AEICoopPlayerController::HUDCursorKind()
{
    // The viewport's cursor for this seat: its pointer, then the seats' one rule (FieldCursorKind, CL-365).
    int32 W=0,H=0;GetViewportSize(W,H);
    float X=0,Y=0;
    if(W<=0 || H<=0 || !GetMousePosition(X,Y))return ei::cursor::Default;
    return FieldCursorKind(X,Y,W,H);
}
bool AEICoopPlayerController::SeatCursorCovered() const
{
    // FieldCursorKind's guest covers: no field yet (its context), a direct view's mouse look (no pointer shown) and
    // the guest's own screens and panels (HUDClicksBlocked).
    return !ei::coophud::valid(HUDContext()) || HUDMouseLooks() || HUDClicksBlocked();
}
bool AEICoopPlayerController::SeatFieldGestureActive() const
{
    return CoopHUD->FieldGesture.active;
}
bool AEICoopPlayerController::SeatCursorFace(float X,float Y,int32 W,int32 H,FEISeatCursorFace& Out)
{
    // A party face under the pointer: its record's life and the armed choice's test on it (no ground point).
    const auto* Hud=Cast<AEIHUD>(GetHUD());
    const int64 Face=Hud?Hud->CoopFaceAt(this,X,Y,float(W),float(H)):0;
    if(!Face)return false;
    const auto* View=HUDView(Face);
    Out.Prototype=View?FString(UTF8_TO_TCHAR(View->appearance.prototype.c_str())):FString();
    Out.bAlive=View && View->alive;
    ei::cursor::FieldProbes Probes;
    HUDPendingCursorFacts(Face,nullptr,Probes);
    Out.Valid=Probes.pendingValid;
    return true;
}
bool AEICoopPlayerController::SeatCursorFacts(ei::cursor::FieldHover& F,ei::cursor::FieldProbes& P)
{
    // The replica under the pointer with the authority's facts about it (HUDCursorFacts: false until they are this
    // hero's), and the armed choice's test on it and on the ground under the pointer.
    const int64 Target=HUDUnderCursor();
    if(!HUDCursorFacts(Target,F,P))return false;
    FVector Ground;const bool bGround=HUDGround(Ground);
    HUDPendingCursorFacts(Target,bGround?&Ground:nullptr,P);
    return true;
}
void AEICoopPlayerController::HUDPendingCursorFacts(int64 Target,const FVector* Ground,ei::cursor::FieldProbes& P)
{
    // The armed choice's kind is FieldCursorHover's (every seat); its test here: the belt item's, else the spell's.
    const FVector At=Ground?*Ground:FVector::ZeroVector;const bool bAt=Ground!=nullptr;
    P.pendingValid=[this,Target,At,bAt]()->bool
    {
        if(const auto Valid=HUDBeltAimValid(Target,bAt?&At:nullptr);Valid.IsSet())return Valid.GetValue();
        return HUDCastRequest(Target,bAt?&At:nullptr).has_value();
    };
}
ei::cursor::Kind AEICoopPlayerController::HUDContextCursor(int64 Target)
{
    // The rule for a unit with no pointer state (no edge, no forced mode), as the probes ask it.
    ei::cursor::FieldHover F;ei::cursor::FieldProbes P;
    FieldCursorHover(0,0,0,0,F,false);
    if(!HUDCursorFacts(Target,F,P))return ei::cursor::Default;
    HUDPendingCursorFacts(Target,nullptr,P);
    return ei::cursor::field(F,P);
}
bool AEICoopPlayerController::HUDMouseLooks() const
{
    // A direct view's mouse look: the button strikes (TickGuestDirect). With the pointer shown (direct_pointer) the
    // click is the field's, as the host's and Godot's (DirectControl.handle_input passes it on).
    return GuestDirect.Entity && !GuestDirect.Pointer;
}
void AEICoopPlayerController::HUDLeftClick()
{
    CoopHUD->FieldGesture.cancel();
    // game.gd _unhandled_input's press, every seat's (FieldClickRefused, CL-465): the direct view's control, the aim
    // wheel's press, the screens.
    if(FieldClickRefused())return;
    RefreshHUD();if(!ei::coophud::valid(HUDContext()))return;
    float X=0,Y=0;if(!HUDPointer(X,Y))return;
    if(auto HUD=Cast<AEIHUD>(GetHUD());HUD && HUD->ClickCoopHud(this,X,Y))return;
    CoopHUD->FieldGesture.begin(X,Y,HUDContext().epoch);
}
void AEICoopPlayerController::HUDLeftRelease()
{
    // The release of the click that closed the aim wheel is no world click and ends that click: every seat's
    // (FieldTakeAimWheelClick, CL-454), as the host's OnClickEnd.
    const bool bAimWheelClick=FieldTakeAimWheelClick();
    RefreshHUD();float X=0,Y=0;
    const bool HasPointer=HUDPointer(X,Y);
    if(auto HUD=Cast<AEIHUD>(GetHUD()))HUD->ReleaseHud(X,Y,HasPointer);  // the strip's release, the host's too (AUD-d8ae6e0)
    const auto Released=CoopHUD->FieldGesture.release(X,Y,EIFieldFrameThreshold(GuestDirect.Entity != 0),HUDContext().epoch,
        bAimWheelClick || !HasPointer || !ei::coophud::valid(HUDContext()) || FieldClickRefused());  // CL-465
    if(!Released.valid)return;
    // Game._click, every seat's (FieldWorldClick, CL-494).
    FieldWorldClick(FVector2D(Released.x,Released.y),FVector2D(Released.toX,Released.toY),Released.frame,
        IsInputKeyDown(EKeys::LeftShift)||IsInputKeyDown(EKeys::RightShift));
}
bool AEICoopPlayerController::SeatClickDouble()
{
    return CoopHUD && CoopHUD->FieldGesture.doubleClick(FPlatformTime::Seconds());
}
void AEICoopPlayerController::SeatFieldUnit(FEIForcedTarget& Out) const
{
    // The unit as the authority shows it (its view), the seat's body for it.
    const int64 Target=HUDUnderCursor();
    const auto* View=Target>0?const_cast<AEICoopPlayerController*>(this)->HUDView(Target):nullptr;
    if(!View)return;
    Out.Unit=uint64(Target);
    Out.Body=HUDSubject(Target);
    Out.bAlive=View->alive;
    Out.Feet=FVector(View->feet[0],View->feet[1],View->feet[2]);
}
void AEICoopPlayerController::SeatCastClick(const FEIForcedTarget& On, const FVector* Ground)
{
    // Game._cast_at: a picked belt item (HUDAimedClick) or the picked spell; the field click ends the choice whatever
    // it found.
    if(HUDAimedClick(int64(On.Unit),false))return;
    if(!HUDCastAt(int64(On.Unit),Ground))CancelHUDTarget();
}
void AEICoopPlayerController::SeatUnits(TArray<uint64>& Out) const
{
    for (const int64 Id : HUDSubjects()) Out.Add(uint64(Id));
}

bool AEICoopPlayerController::SeatUnit(uint64 Unit, FEISeatUnit& Out) const
{
    // CL-995: a record as this seat reads it: its shown body (a record this seat may inspect, drawn), its life and party,
    // the player it names (the authority's ledger owner), its selection here and its loot trait.
    auto* Self = const_cast<AEICoopPlayerController*>(this);
    const auto* View = Unit ? Self->HUDView(int64(Unit)) : nullptr;
    if (!View) return false;
    const auto Context = HUDContext();
    const auto& Chosen = HUDSelection().selected();
    Out.Unit = Unit;
    Out.Body = HUDSubject(int64(Unit));
    Out.Feet = FVector(View->feet[0], View->feet[1], View->feet[2]);
    Out.Name = EIUnitView::LocalizedName(*View, this);
    Out.bShown = Out.Body && !Out.Body->IsHidden() && ei::unitview::canInspect(*View, Context.epoch);
    Out.bAlive = View->alive;
    Out.bParty = View->party;
    Out.Player = int64(View->identity.owner);
    Out.bSelected = std::find(Chosen.begin(), Chosen.end(), Unit) != Chosen.end();
    Out.bLootTrait = (View->targetTraits & ei::unitview::trait(ei::unitview::TargetTrait::Lootable)) != 0;
    Out.BodyOwner = View->bodyOwner;
    return true;
}

uint64 AEICoopPlayerController::SeatFirstSelected() const
{
    const auto& Chosen = HUDSelection().selected();
    return Chosen.empty() ? 0 : uint64(Chosen[0]);
}

uint64 AEICoopPlayerController::SeatUnitAtScreen(const FVector2D& At, uint64 Skip) const
{
    // The replica the authority shows at the point (HUDUnitAt: a row this seat may inspect; Skip never picked).
    return uint64(HUDUnitAt(float(At.X), float(At.Y), int64(Skip)));
}

bool AEICoopPlayerController::SeatGroundMove(const FVector& To, bool bRun)
{
    SubmitGroundOrder(To, bRun, ei::coop::Action::Move, HUDExitAim(To));
    return true;
}
void AEICoopPlayerController::SeatVillageMove(uint64 Leader, const FVector& Goal, bool bRun)
{
    const auto* View = HUDView(int64(Leader));
    ei::coophud::Selection Walker;
    Walker.prepare(HUDContext());
    if (!View || !Walker.select(*View)) return;
    const auto Move = Walker.request(*View, ei::coop::Action::Move, nullptr, Goal.X/100., -Goal.Y/100., bRun, HUDExitAim(Goal));
    if (Move && DispatchHUDRequest(*Move)) ++CoopHUD->Submitted[uint8(ei::coop::Action::Move)];
}
bool AEICoopPlayerController::SeatSelectClicked(uint64 Unit, AActor* Body, bool bAdd)
{
    if (!SelectHUD(int64(Unit), bAdd)) return false;
    const auto& Now = CoopHUD->Selection.selected();
    return std::find(Now.begin(), Now.end(), Unit) != Now.end();
}
void AEICoopPlayerController::HUDStop()
{
    // S steers back in a direct view and pans the camera with the WASD keys: not a stop then.
    if(HUDFieldBlocked() || GuestDirect.Entity)return;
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
// FieldUseSpell's primitives for every co-op controller (CL-461: the session guest's, moved here for the local co-op
// seat too; the session adds its picked belt item and its village fact).
bool AEICoopPlayerController::SeatSpellSlot(uint64 Caster, int32 Slot, FString& Spell, bool& bUsable, std::vector<ei::unitview::SpellNeed>& Needs)
{
    // The caster's record (FieldDirectLeader's key, CL-450). No field gate: spell_slots.gd use asks none, and a spell key
    // meets hud.blocks_input before it (game.gd:813; SeatKeysBlocked). CL-462: a guest's had refused behind its own
    // screens and panels (the journal, the camp, the objectives) where the host picked.
    RefreshHUD();
    const auto* View = HUDView(int64(Caster));
    if (!View || Slot < 0 || Slot >= FMath::Min(8, int32(View->spells.size()))) return false;
    const auto& Known = View->spells[size_t(Slot)];
    Spell = UTF8_TO_TCHAR(Known.code.c_str());
    bUsable = Known.usable;
    Needs = Known.needs;
    return true;
}
bool AEICoopPlayerController::SeatCastAllowed() const
{
    return ei::controls::commandAllowed(HUDVillage(), ei::controls::Command::Cast);
}
bool AEICoopPlayerController::SeatMayOrderCaster(uint64 Caster) const
{
    auto* Self = const_cast<AEICoopPlayerController*>(this);
    const auto* View = Self->HUDView(int64(Caster));
    const auto Context = Self->HUDContext();
    return View && ei::unitview::canRequest(*View, Context.player, Context.epoch, ei::unitview::Action::Cast);
}
bool AEICoopPlayerController::SeatSpellHasEnemy(uint64 Caster) const
{
    // spell_slots.gd use's session.belt_enemy (spell_slots.gd:269): the authority's quick-cast enemy for the caster; the
    // host resolves the nearest visible enemy again when it applies the order.
    auto* Self = const_cast<AEICoopPlayerController*>(this);
    const auto* View = Self->HUDView(int64(Caster));
    return View && Self->HUDQuickCastTarget(*View) > 0;
}
bool AEICoopPlayerController::SeatCastNow(uint64 Caster, const FString& Spell, bool bOffensive)
{
    const auto* View = HUDView(int64(Caster));
    if (!View) return false;
    // The host resolves the nearest visible enemy again when it applies the order.
    const int64 Target = bOffensive ? HUDQuickCastTarget(*View) : int64(Caster);
    if (Target <= 0 || !HUDView(Target) || !ArmHUDSpell(Spell)) return false;
    // The host's SeatCastNow: a cast its request refuses (out of reach, no target) drops the spell it armed and
    // counts as no cast. Before (PAR-fe79266) the guest kept the spell picked and reported it cast.
    if (HUDCastAt(Target, nullptr)) return true;
    CancelHUDTarget();
    return false;
}
FString AEICoopPlayerController::SeatArmedSpell() const
{
    return FString(UTF8_TO_TCHAR(HUDSelection().pendingSpell().c_str()));
}
void AEICoopPlayerController::SeatPickSpell(uint64 Caster, const FString& Spell)
{
    HUDSpellPicked();
    ArmHUDSpell(Spell);
}
void AEICoopPlayerController::HUDRightDown()
{
    // Game._unhandled_input's cancel, every seat's (FieldCancelPress, CL-334): the armed aim, else the picked choice;
    // that press is spent. Else it turns the tactical camera (a direct view's pointer turns none).
    if(FieldCancelPress(false))return;
    if(!HUDClicksBlocked() && !GuestDirect.Entity)CoopHUD->Rotating=true;
}
void AEICoopPlayerController::HUDMiddleDown()
{
    // camera_rig.gd: the middle button only turns the view; only the right press takes back a choice (Game._unhandled_input).
    if(GuestDirect.Entity || HUDClicksBlocked() || FieldAimWheelUp())return;
    CoopHUD->Rotating=true;
}
void AEICoopPlayerController::HUDRightUp(){CoopHUD->Rotating=false;}
void AEICoopPlayerController::SeatOwnSelectedLiving(TArray<uint64>& Out) const
{
    auto* Self = const_cast<AEICoopPlayerController*>(this);
    const auto Me = Self->HUDContext().player;
    for (const uint64 Id : Self->HUDSelection().selected())
        if (const auto* View = Self->HUDView(int64(Id)); View && View->identity.owner == Me && View->alive && View->visible) Out.Add(Id);
}

int32 AEICoopPlayerController::SeatOwnLiving() const
{
    auto* Self = const_cast<AEICoopPlayerController*>(this);
    const auto Me = Self->HUDContext().player;
    int32 Living = 0;
    for (const int64 Id : Self->HUDParty())
        if (const auto* View = Self->HUDView(Id); View && View->identity.owner == Me && View->alive) ++Living;
    return Living;
}

void AEICoopPlayerController::HUDWheel(float Notches)
{
    if (Notches == 0.f) return;
    ApplyCameraWheel(HUDCamera, Notches, GuestDirect.Mode, FieldCameraBlocked());  // every seat's gate (CL-496)
}

void AEICoopPlayerController::FlushPressedKeys()
{
    if(CoopHUD)CoopHUD->FieldGesture.cancel();
    CancelGuestDirectInput();
    Super::FlushPressedKeys();
}
bool AEICoopPlayerController::HUDSelectionBox(FVector2D& A,FVector2D& B) const
{
    return EIFieldSelectionBox(CoopHUD->FieldGesture, GuestDirect.Entity != 0, A, B,
        [this](float& X, float& Y) { return !HUDFieldBlocked() && HUDPointer(X, Y); });
}
uint64 AEICoopPlayerController::HUDBoxSelect(const FVector2D& A,const FVector2D& B,bool Add)
{
    RefreshHUD();
    // AUD-51d6be1: Game.my_units' order, as the host's: the units this seat's face strip shows, in its order
    // (ei::coophud::faces), then the other subjects.
    std::vector<ei::coophud::Subject> Strip;int32 Order=0;
    for(const int64 Id:HUDParty())Strip.push_back({HUDView(Id),HUDShownFace(Id),Order++});
    TArray<int64> Ordered;
    for(const auto& Face:ei::coophud::faces(Strip,HUDContext()))Ordered.AddUnique(int64(Face.entity));
    for(const int64 Entity:HUDSubjects())Ordered.AddUnique(Entity);
    const auto Inside = EIFieldBodiesInBox<uint64_t>(*this, A, B, [&](auto Visit)
    {
        for (int64 Entity : Ordered)
            if (const auto* View = HUDView(Entity); View && ei::unitview::canSelectOwned(*View, HUDContext().player, HUDContext().epoch))
                Visit(uint64_t(Entity), HUDSubject(Entity));
    });
    CoopHUD->Selection.selectFrame(Inside,Add,[this](uint64_t Entity){return HUDView(int64(Entity));});
    return Inside.empty() ? 0 : uint64(Inside.front());
}

int32 AEICoopPlayerController::HUDExitAim(const FVector& Goal) const
{
    // Game._tag_exit_click: a ground order on an open exit carries it, as the host's OrderMove(To, ..., true),
    // for an ordinary and an Alt-forced click alike.
    const auto* Session=Cast<AEICoopSessionPlayerController>(this);
    const auto* Day=UEIDaylightSubsystem::Get(this);
    if(!Session || !Day)return -1;
    const int32 Exit=ei::controls::exitAt(Day->Zone,float(Goal.X/100.),float(-Goal.Y/100.));
    // GitHub #314 stage 2: and the guest's own way back from the base, whatever the base's lock.
    const auto& R=Session->GuestRecord();
    return Exit>=0 && (R.OpenExits.Contains(Exit) || R.LeadExits.Contains(Exit))?Exit:-1;
}
