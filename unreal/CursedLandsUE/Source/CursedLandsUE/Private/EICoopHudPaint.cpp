#include "EIHUD.h"
#include "EIControlGuide.h"
#include "EICoopPlayerController.h"
#include "EICoopReplica.h"
#include "EngineUtils.h"
#include "EICoopGuest.h"
#include "EICoopSessionPlayerController.h"
#include "EIPortraits.h"
#include "EIGameData.h"
#include "EIUnitView.h"
#include "EIEquipmentView.h"
#include "EIText.h"
#include "EIFsr.h"
#include "EIOptions.h"
#include "EIFormats_spells.h"
#include "EIFormats_shops.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "Engine/Engine.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"

void AEIHUD::DrawCoopHUD(AEICoopPlayerController* PC)
{
    auto* Guest = EICoopGuest::Guest(PC);
    PC->RefreshHUD();
    HideLog();
    VillageNameShown.Reset();
    FacesDrawn=FaceTiles=PanelTris=SpellTiles=0;PanelName.Reset();SpellCells.Reset();
    if(!ei::coophud::valid(PC->HUDContext()))
    {
        DrawnFaces = {};
        ClearPanelText();
        if(auto Stage=AEIPortraits::Find(GetWorld())){Stage->RetainViews({});Stage->ReleasePanelFigure();}
        if (Guest)
        {
            TickTutorial(float(FApp::GetDeltaTime()), false);
            ClearTutorialPaint();
        }
        return;
    }
    FFieldFrameSeat Frame;
    Frame.Seat = PC;
    Frame.bCampaign = Guest != nullptr;
    if (Guest)
    {
        Frame.Numbers = [this, PC] { DrawReplicaFlyingNumbers(PC); };
        Frame.MapFeed = [this, Guest](const FVector& At, std::vector<ei::hud::MapUnit>& Units, std::vector<ei::Vec2>& Quest, std::vector<ei::Vec2>& Bodies)
        {
            ReadMapUnits(Guest, At, Units, Quest, Bodies);
        };
        Frame.TutorialFaceCue = &CoopTutorialFaceCue;
    }
    DrawFieldFrame(Frame);
    if (Guest) return;
    // The local controller has a single hint line in place of the campaign guide.
    const float Scale = FMath::Max(1.f, Canvas->ClipY / 1080.f);
    auto* Font = GEngine ? GEngine->GetMediumFont() : nullptr;
    if(EIOptions::Get("hide_remake_hints")==0 && EIOptions::Get("direct_hints")!=0)
    {
        const FString Controls=EIText::T(EIOptions::Get("direct_hints")>=2?TEXT("Left click: select/move   Ctrl+click: attack   S: stop   Right drag: camera   1-8: spell"):
            TEXT("Left click: select/move   Ctrl+click: attack"));
        const float Left=185.f*ei::hud::topScale(Canvas->ClipX,Canvas->ClipY),Width=FMath::Max(100.f,Canvas->ClipX-Left-90.f*Scale);
        float Top=8.f*Scale;
        for(const auto& Line:Wrap(Controls,Font,Scale,Width))
        {DrawShadowText(Line,FLinearColor::White,Left,Top,Font,Scale);Top+=float(Measure(Line,Scale).Y)+2.f*Scale;}
    }
}

void AEIHUD::DrawReplicaFlyingNumbers(AEICoopPlayerController* PC)
{
    for (TActorIterator<AEICoopReplica> It(GetWorld()); It; ++It)
    {
        auto* Replica = *It;
        if (Replica->FlyingNumbers.IsEmpty() || PC->PresentationActor(Replica->Entity) != Replica)
        {
            continue;
        }
        // CL-326: drawn while the body shows, as the host's (DrawFlyingNumbersAt skips a hidden one).
        EIUnitView::Presentation Shown;
        if (const auto* View = PC->ReadView(Replica->Entity); View && EIUnitView::ReadPresentation(Replica, Shown))
        {
            DrawFlyingNumbersAt(PC, Replica, Replica->Figure, Shown.OverHead(), View->party, Replica->FlyingNumbers);  // every seat's anchor (CL-521)
        }
    }
}

float AEIHUD::CoopFaceRoom(float W,float H)
{
    // The strip scales down between the weapon bar and the belt, as Godot's PartyFaces._update_fit.
    return ei::coophud::faceRoom(W,H,ei::hud::dialSize(H),ei::hud::WeaponSlotCount);
}
