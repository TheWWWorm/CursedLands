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
    const auto* Guest = EICoopGuest::Guest(PC);
    PC->RefreshHUD();
    HideLog();
    VillageNameShown.Reset();
    FacesDrawn=FaceTiles=PanelTris=SpellTiles=0;PanelName.Reset();SpellCells.Reset();CoopFaceEntities.Reset();
    if(!ei::coophud::valid(PC->HUDContext()))
    {
        ClearPanelText();
        if(auto Stage=AEIPortraits::Find(GetWorld())){Stage->RetainViews({});Stage->ReleasePanelFigure();}
        if (Guest)
        {
            TickTutorial(float(FApp::GetDeltaTime()), false);
            ClearTutorialPaint();
        }
        return;
    }
    if (Guest)
    {
        FFieldFrameSeat Frame;
        Frame.Seat = PC;
        Frame.bBox = PC->HUDSelectionBox(Frame.BoxA, Frame.BoxB);
        Frame.bPointer = PC->HUDPointer(Frame.MX, Frame.MY) && !CursorOverHud(Frame.MX, Frame.MY, Canvas->ClipX, Canvas->ClipY);
        Frame.Numbers = [this, PC] { DrawReplicaFlyingNumbers(PC); };
        Frame.Panel = [this, PC] { DrawCoopPanel(PC); };
        Frame.Faces = [this, PC] { DrawCoopFaces(PC); };
        Frame.Dials = [this, PC] { DrawCoopGuestField(PC); };
        Frame.Gear = [this, PC] { DrawCoopGear(PC, FMath::Max(1.f, Canvas->ClipY / 1080.f)); };
        Frame.LeverTip = [Guest, &Frame](TArray<FString>& Lines) { return Guest->GuestLeverTip(Frame.MX, Frame.MY, Lines); };
        Frame.TutorialFaceCue = &CoopTutorialFaceCue;
        LoadAtlas();
        DrawFieldFrame(Frame);  // GameHUD's one list (CL-524)
        return;
    }
    // The local co-op lane (no session guest): its panel, faces, belt and the controls' hint line only.
    BeginPanelText();
    FVector2D FrameA,FrameB;if(PC->HUDSelectionBox(FrameA,FrameB))DrawSelectionFrame(FrameA,FrameB);
    LoadAtlas();TipLines.Reset();bTipBelow=false;
    const float Scale=FMath::Max(1.f,Canvas->ClipY/1080.f);auto Font=GEngine?GEngine->GetMediumFont():nullptr;
    if (FieldWidgetsVisible())
    {
        DrawCoopPanel(PC);
        DrawCoopFaces(PC);
        DrawSpells(PC, Scale);
        DrawCoopGear(PC, Scale);
    }
    else
    {
        StripShown = 0;
        if (auto* Stage = AEIPortraits::Find(GetWorld()))
        {
            Stage->RetainViews({});
            Stage->ReleasePanelFigure();
        }
    }
    DrawReviveOverlay(PC);
    DrawPadMarker(PC);
    DrawPadWorldLabels(PC);
    bControlReticleDrawn=false;
    float X = 0, Y = 0;
    DrawFieldTip(Font, Scale, X, Y, [](TArray<FString>&) { return false; });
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
void AEIHUD::DrawCoopFaces(AEICoopPlayerController* PC)
{
    CoopTutorialFaceCue = FBox2D(ForceInit);
    const auto Context=PC->HUDContext();std::vector<ei::coophud::Subject> Subjects;int32 Order=0;
    for(const auto Id:PC->HUDParty())Subjects.push_back({PC->HUDView(Id),PC->HUDShownFace(Id),Order++});
    ei::hud::Layout Layout;Layout.width=Canvas->ClipX;Layout.height=Canvas->ClipY;
    const auto Stage=AEIPortraits::Get(GetWorld());TSet<const AActor*> Shown;std::vector<ei::hud::Tri> Parts;
    const auto& Selection=PC->HUDSelection();
    for(const auto& Face:ei::coophud::faces(MoveTemp(Subjects),Context,CoopFaceRoom(Canvas->ClipX,Canvas->ClipY)))
    {
        const auto View=PC->HUDView(int64(Face.entity));auto Actor=PC->HUDSubject(int64(Face.entity));if(!View || !Actor)continue;
        const ei::hud::Rect Cell{Face.cell.x,Face.cell.y,Face.cell.w,Face.cell.h};
        CoopTutorialFaceCue += FVector2D(Layout.x(Cell.x), Layout.y(Cell.y));
        CoopTutorialFaceCue += FVector2D(Layout.x(Cell.x) + Cell.w * Layout.k(), Layout.y(Cell.y) + Cell.h * Layout.k());
        const bool Selected=std::find(Selection.selected().begin(),Selection.selected().end(),Face.entity)!=Selection.selected().end();
        DrawPartyFaceCell(*PC, Stage, Actor, *View, Layout, Cell, Face.own, Selected, Selection.followed()==Face.entity, Parts);
        Shown.Add(Actor);
        CoopFaceEntities.Add(int64(Face.entity));
    }
    DrawTris(Parts);if(Stage)Stage->RetainViews(Shown);
}
int64 AEIHUD::CoopFaceAt(AEICoopPlayerController* PC,float X,float Y,float W,float H) const
{
    if (!FieldWidgetsVisible()) return 0;
    std::vector<ei::coophud::Subject> Subjects;int32 Order=0;
    for(const auto Id:PC->HUDParty())Subjects.push_back({PC->HUDView(Id),PC->HUDShownFace(Id),Order++});
    for(const auto& Face:ei::coophud::faces(MoveTemp(Subjects),PC->HUDContext(),CoopFaceRoom(W,H)))
        if(ei::coophud::contains(ei::coophud::pixels(Face.cell,W,H),X,Y))return int64(Face.entity);
    return 0;
}
bool AEIHUD::ClickCoopHud(AEICoopPlayerController* PC,float X,float Y)
{
    int32 W=0,H=0;PC->GetViewportSize(W,H);if(W<=0 || H<=0)return false;PC->RefreshHUD();
    const auto* Guest = EICoopGuest::Guest(PC);
    // The control guide is a guest seat's own screen over the field (the host's input reaches it first).
    if (Guest && IsGuideUp()) return true;
    // This seat's primitives for the shared routing (ClickFieldHud, CL-532): its log and detail tabs as the session
    // shows them, its faces from the read model (an own face is this player's to select), its drawn equipment view's
    // gear and a guest's dials. The local co-op lane has no tutorial card of its own.
    FFieldClickSeat Click;
    Click.Seat = PC;
    Click.bTutorial = Guest != nullptr;
    Click.bLog = CanShowGuestLog(PC);
    Click.bPanelDetails = PC->HUDPanelDetailsSupported();
    Click.FaceAt = [this, PC, W, H](float FX, float FY, uint64& Unit, AActor*& Body, bool& bOwn)
    {
        const int64 Face = CoopFaceAt(PC, FX, FY, float(W), float(H));
        if (!Face) return false;
        const auto* View = PC->HUDView(Face);
        const auto Context = PC->HUDContext();
        Unit = uint64(Face);
        Body = PC->HUDSubject(Face);
        bOwn = View && ei::unitview::canSelectOwned(*View, Context.player, Context.epoch);
        return true;
    };
    Click.Gear = [this, PC, W, H](float GX, float GY)
    {
        return EIEquipmentView::Read(Cast<AEICoopSessionPlayerController>(PC)).Ready && ClickGearAt(PC, nullptr, GX, GY, float(W), float(H));
    };
    Click.Dial = [this, PC, W, H](float DX, float DY) { return ClickCoopGuestField(PC, DX, DY, float(W), float(H)); };
    return ClickFieldHud(Click, X, Y, float(W), float(H));
}
