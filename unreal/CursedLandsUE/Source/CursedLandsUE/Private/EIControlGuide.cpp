#include "EIControlGuide.h"
#include "EISideQuestsPanel.h"
#include "EIDirectAim.h"
#include "EIUnitView.h"
#include "EIFormats_enemybars.h"
#include "EIUIFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "EIGuideCursorSmoke.h"
#include "EIGamepadSubsystem.h"
#include "EIHUD.h"
#include "EIFormats_controlguide.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EIMessageBox.h"
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EICoopSessionPlayerController.h"
#include "EICameraPawn.h"
#include "EISaveScreens.h"
#include "EIText.h"
#include "EITravelMap.h"
#include "EIWiki.h"
#include "Dom/JsonObject.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"

namespace EIControlGuide
{
bool CampaignFieldAvailable(const AEIPlayerController& PC)
{
    return PC.DirectLeader() && CampaignFieldOpen(PC);
}

bool CampaignFieldOpen(const AEIPlayerController& PC)
{
    const UWorld* World=PC.GetWorld();
    const AEIPlayGameMode* Mode=World?World->GetAuthGameMode<AEIPlayGameMode>():nullptr;
    if(!Mode || PC.GetViewTarget()!=PC.GetPawn()) return false;
    // CL-555: a defeat closes the field only where its box does (GameOverBlocksField: not in co-op, whose notice
    // leaves the camera, clicks and Esc free). IsGameOver here kept the host's F6 and aim wheel dead after a co-op
    // defeat that a revive did not lift (a scripted one stays until a load), while the guest's seat had no such gate.
    if(Mode->bEscLoading || Mode->GameOverBlocksField() || !Mode->EndingStage.IsEmpty() || Mode->HasPendingTravel()
        || Mode->IsEscMenuOpen() || Mode->IsObjectivesOpen()
        || (Mode->TravelMap && Mode->TravelMap->IsOpen())
        || (Mode->OptionsPanel.IsValid() && Mode->OptionsPanel->IsUp())
        || (Mode->SaveLoad.IsValid() && Mode->SaveLoad->IsUp())
        || (Mode->MenuBox.IsValid() && Mode->MenuBox->IsUp())) return false;
    return true;
}

bool Available(const APlayerController& PC)
{
    if (const auto* Pad = UEIGamepadSubsystem::Get(&PC); Pad && Pad->WheelOpen()) return false;
    return FieldReady(PC);
}

bool FieldReady(const APlayerController& PC)
{
    // The seat's FieldControlReady, one rule on every seat (CL-426).
    const auto* Seat = Cast<AEICampaignViewController>(&PC);
    return Seat && Seat->FieldControlReady();
}
bool LocalUIAvailable(const APlayerController& PC, bool bJournalBlocks)
{
    UWorld* World=PC.GetWorld();
    if (EIWiki::Up(World)) return false;
    const AEIHUD* Hud=Cast<AEIHUD>(PC.GetHUD());
    if(Hud && ((bJournalBlocks && Hud->IsJournalOpen()) || Hud->IsGuideUp() || Hud->IsItemInfoUp())) return false;
    // GameHUD.blocks_camera: the village quests' box and the item's box hold the view too.
    if(const auto* Offers=EISideQuests::Find(World); Offers && Offers->IsUp()) return false;
    if(const auto* Camp=UEICampSubsystem::Get(&PC); Camp && Camp->IsOpen()) return false;
    if(const auto* Talk=UEIBriefingSubsystem::Get(&PC); Talk && Talk->IsActive()) return false;
    if(const auto* Movie=UEIMovieSubsystem::Get(&PC); Movie && Movie->IsPlaying()) return false;
    if(FSlateApplication::IsInitialized())
    {
        if(!FApp::IsUnattended() && !FSlateApplication::Get().IsActive()) return false;
        const TSharedPtr<SWidget> Focus=FSlateApplication::Get().GetKeyboardFocusedWidget();
        if(Focus.IsValid() && Focus->GetTypeAsString().Contains(TEXT("EditableText"))) return false;
    }
    return true;
}
}

bool AEICampaignViewController::FieldControlReady() const
{
	// direct_control.gd can_switch (direct_control.gd:293-299: game.world, leader(), the window's focus, a film,
	// hud.blocks_camera, wheel.visible) over pad_field.gd takes_input (pad_field.gd:105-113), the guide's usable and a
	// guest's pad gate on every seat. CL-426: the host's copy asked CampaignFieldAvailable and LocalUIAvailable, without
	// the screens and panels its own SeatFieldOpen refuses (CL-419: the loading cover, the leave box, a talk, a film,
	// GameHUD._panel_open) and with the aim wheel let through; a guest's asked no leader. The seat supplies only whether
	// its field is the session's world (SeatFieldSession).
	return SeatFieldSession() && FieldDirectLeader() != 0 && FieldTakesInput() && !bAimWheelOpen;
}

namespace
{
FString GuideFormat(const TCHAR* Pattern,const TArray<FString>& Values)
{
    // Substitute authored placeholders without treating translations as
    // printf formats. Labels may themselves contain '%' or non-ASCII keys.
    const FString Text=EIText::T(Pattern);FString Out;int32 Start=0;
    for(const FString& Value:Values)
    {
        const int32 At=Text.Find(TEXT("%s"),ESearchCase::CaseSensitive,ESearchDir::FromStart,Start);
        if(At==INDEX_NONE)break;
        Out+=Text.Mid(Start,At-Start)+Value;Start=At+2;
    }
    return Out+Text.Mid(Start);
}
FString GuideKey(const TCHAR* Action)
{
    const auto Keys=AEIPlayerController::OptionKeysNow(Action);
    return Keys.IsEmpty()?FString(TEXT("—")):Keys[0].GetDisplayName(false).ToString();
}
}

const FEIControlGuideFrame& AEICampaignViewController::FieldControlGuide()
{
    // direct_control.gd on every seat (CL-430): Reticle._draw's context and _update_feedback (direct_control.gd:52-61,
    // 876-908), one frame per engine frame for the seat's tick and HUD. The host's UpdateDirectFeedback and a guest's
    // own frame were two copies that shared only CombatFeedback: the host's hit ticks ran on the platform clock
    // and its feedback ignored the guide's usable; the guest's usable added its own leader checks over Available and its
    // feedback read the world's pause. The seat supplies only its facts: the leader's body (SeatDirectSource), its
    // pointer and input device, its follow marker, the armed spell's test, the leader's hostility and melee target, and
    // the leader held by a script as the authority decides (SeatDirectLeaderHeld).
    if(!FieldGuide)FieldGuide=MakeShared<FEIControlGuideFrame>();
    FEIControlGuideFrame& Frame=*FieldGuide;
    if(FieldGuideFrameAt==GFrameCounter)return Frame;
    FieldGuideFrameAt=GFrameCounter;
    using namespace ei::controlguide;
    // active(), usable() / can_switch() (direct_control.gd:161-170, 293-299: EIControlGuide::Available, whose
    // FieldControlReady asks leader()), pointer, keyboard_guides_visible (direct_control.gd:584-585).
    Frame.Context.direct=FieldDirectView();
    Frame.Context.pointer=SeatDirectPointer();
    const ei::enemybars::InputUse* Use=FieldInputUse();  // the seat's input in use, its feed read in (CL-440)
    Frame.Context.keyboard=!Use || (!Use->pad && !Use->touch);
    Frame.Context.usable=Frame.Context.canSwitch=EIControlGuide::Available(*this);
    Frame.CameraFollowed=SeatGuideFollowMarker();
    Frame.Village=SeatVillage();
    Frame.Aim=FieldHeldAim();  // Game.held_aim: the next direct strike's part, named over the cross
    const UWorld* World=GetWorld();
    const double Now=World?World->GetRealTimeSeconds():0.0;
    EIUnitView::Presentation Source;float Heading=0.f;
    const bool bSource=SeatDirectSource(Source,Heading) && Source.Actor;
    // _hit_until: 180 ms of ticks when the leader's direct blow lands (its contacts grow). A new body starts over and
    // its count never ticks, nor a lower one (a guest's view of a body after a new epoch).
    AActor* Body=bSource?Source.Actor:nullptr;
    const uint32 Contacts=bSource?Source.CombatState().contacts:0;
    if(FieldGuideBody.Get()!=Body)
    {
        FieldGuideBody=Body;FieldGuideContacts=Contacts;FieldGuideHitUntil=0.0;FieldGuideDue=0.0;
    }
    else if(Contacts!=FieldGuideContacts)
    {
        if(Contacts>FieldGuideContacts)FieldGuideHitUntil=Now+.18;
        FieldGuideContacts=Contacts;
    }
    Frame.HitMarked=Now<FieldGuideHitUntil;
    // interaction_hint under the crosshair (keyboard only), each frame as Reticle._draw asks it.
    const Presentation Shown=presentation(Frame.Context);
    if(Shown.interaction)
    {
        const FEIDirectHint Hint = FieldDirectHint();  // the shared hint (EIFieldSeat.cpp)
        Frame.InteractionVerb=Hint.Verb;
        Frame.Interaction=Hint.WithKey(GuideKey(TEXT("direct_interact")));
        Frame.InteractionEnabled=Hint.Enabled;
    }
    else
    {
        Frame.Interaction.Reset();Frame.InteractionVerb.Reset();Frame.InteractionEnabled=true;
    }
    // _update_feedback: each 0.08 s; nothing without a leader, when not usable() or with the pointer.
    if(Now<FieldGuideDue)return Frame;
    FieldGuideDue=Now+.08;
    Frame.Kind=Kind::Neutral;Frame.Status.Reset();Frame.Ready=Frame.Recovering=false;
    if(!bSource || !Source.Alive || !Shown.reticle)return Frame;
    if(SeatChoiceArmed())
    {
        // game.has_spell_target(): "Out of range" when the armed spell could not land where the crosshair is.
        FVector Eye;FRotator Look;GetPlayerViewPoint(Eye,Look);
        const EIDirectAim::SpellTarget Target=EIDirectAim::PickSpellTarget(*Source.Actor,Eye,Look.Vector());
        Frame.Status=SeatPendingAimOk(Target.Body,Target.Ground.GetPtrOrNull()) ? TEXT("Spell selected") : TEXT("Out of range");
        return Frame;
    }
    // allowed: session.command_allowed direct_attack (no village), the clock running, the leader not held
    // (GameSound.blocked).
    if(SeatVillage() || SeatFieldPaused() || SeatDirectLeaderHeld())return Frame;
    EIControlGuide::CombatFeedback(*this,Source,[this](AActor* Target){return SeatDirectHostile(Target);},
        [this,&Source](const FVector& Direction){return SeatDirectMelee(Source,Direction);},Frame);
    return Frame;
}

void AEIHUD::DrawGuideHint(const FString& Text, float Baseline, float K, const FLinearColor& Colour, bool bBacking)
{
    // Reticle._draw_hint: the interface font at 13 x k, narrowed to fit; a dark box behind it, or its outline.
    if(Text.IsEmpty()||!FSlateApplication::IsInitialized())return;
    const TSharedRef<FSlateFontMeasure> FontMeasure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const float AvailableWidth=FMath::Max(1.f,Canvas->ClipX-100.f*K);
    int32 Px=FMath::Max(12,FMath::RoundToInt(13.f*K));
    const auto FontAt=[K,bBacking](int32 Size)
    {
        FSlateFontInfo F=EIUIFont::Info(Size);
        if(!bBacking){F.OutlineSettings.OutlineSize=FMath::Max(1,FMath::RoundToInt(K));F.OutlineSettings.OutlineColor=FLinearColor(0,0,0,.9f);}
        return F;
    };
    FSlateFontInfo Ink=FontAt(Px);
    FVector2D Extent=FontMeasure->Measure(Text,Ink);
    if(Extent.X>AvailableWidth){Px=FMath::Max(10,FMath::FloorToInt(float(Px)*AvailableWidth/float(Extent.X)));Ink=FontAt(Px);Extent=FontMeasure->Measure(Text,Ink);}
    const float Ascent=float(FontMeasure->GetMaxCharacterHeight(Ink)+FontMeasure->GetBaseline(Ink));
    const FVector2D At((Canvas->ClipX-Extent.X)*.5f,Baseline-Ascent);
    if(bBacking)DrawRect(FLinearColor(0,0,0,.55f),At.X-4.f,Baseline-Px-2.f,Extent.X+8.f,Px+5.f);
    AddPanelText(Text,Colour,FVector2f(At),Ink,0.f);
}

void AEIHUD::DrawDirectReticle(const FEIControlGuideFrame& Frame)
{
    // DirectControl.Reticle._draw: the cross in the preview's colour, tighter when a strike is ready; a dot in
    // reach, a slash when obstructed, a diamond over a friend; diagonal ticks for 180 ms when a blow lands; the
    // status line under it.
    using namespace ei::controlguide;
    const FVector2D At(Canvas->ClipX*.5f,Canvas->ClipY*.5f);
    const float K=FMath::Clamp(Canvas->ClipY/900.f,.7f,1.6f);
    const Style S=style(Frame.Kind,Frame.Ready);
    const FLinearColor Colour(FColor(uint8((S.rgb>>16)&255),uint8((S.rgb>>8)&255),uint8(S.rgb&255)));
    for(const FVector2D& D:{FVector2D(1,0),FVector2D(-1,0),FVector2D(0,-1),FVector2D(0,1)})
    {
        const FVector2D A=At+D*S.gap*K,B=At+D*(S.gap+4.f)*K;
        DrawLine(A.X,A.Y,B.X,B.Y,FLinearColor(0,0,0,.8f),3.f*K);
        DrawLine(A.X,A.Y,B.X,B.Y,Colour,1.5f*K);
    }
    if(Frame.Kind==Kind::Reach)Canvas->K2_DrawPolygon(nullptr,At,FVector2D(2.f*K,2.f*K),12,Colour);
    else if(Frame.Kind==Kind::Blocked)DrawLine(At.X-3.f*K,At.Y+3.f*K,At.X+3.f*K,At.Y-3.f*K,Colour,2.f*K);
    else if(Frame.Kind==Kind::Friendly)
    {
        const FVector2D P[5]={At+FVector2D(0,-3)*K,At+FVector2D(3,0)*K,At+FVector2D(0,3)*K,At+FVector2D(-3,0)*K,At+FVector2D(0,-3)*K};
        for(int32 I=0;I<4;++I)DrawLine(P[I].X,P[I].Y,P[I+1].X,P[I+1].Y,Colour,1.5f*K);
    }
    bReticleHitTicks=Frame.HitMarked;
    if(bReticleHitTicks)
        for(const FVector2D& D:{FVector2D(1,1),FVector2D(-1,1),FVector2D(1,-1),FVector2D(-1,-1)})
        {
            const FVector2D A=At+D*7.f*K,B=At+D*10.f*K;
            DrawLine(A.X,A.Y,B.X,B.Y,FLinearColor::White,2.f*K);
        }
    ReticleKind=int32(Frame.Kind);bReticleReady=Frame.Ready;
    const int32 GuideMode=EIOptions::Get("hide_remake_hints")!=0?0:EIOptions::Get("direct_hints");
    const Status St=status(GuideMode,Frame.Kind,TCHAR_TO_UTF8(*Frame.Status),Frame.Recovering);
    ReticleStatus=St.key.empty()?FString():EIText::T(UTF8_TO_TCHAR(St.key.c_str()));
    if(St.addRecovering)ReticleStatus+=(ReticleStatus.IsEmpty()?FString():FString(TEXT(" · ")))+EIText::T(TEXT("Recovering"));
    DrawGuideHint(ReticleStatus,At.Y+23.f*K,K,Colour,true);
    // The chosen aimed strike over the cross (the pointer's part picture is hidden in mouse look).
    static const TCHAR* const AimPartWords[6]={TEXT("Head"),TEXT("Body"),TEXT("L arm"),TEXT("R arm"),TEXT("L leg"),TEXT("R leg")};
    ReticleAim=Frame.Aim>=0&&Frame.Aim<6?EIText::T(AimPartWords[Frame.Aim]):FString();
    if(!ReticleAim.IsEmpty())DrawGuideHint(ReticleAim,At.Y-14.f*K,K,FLinearColor(1.f,.85f,.4f),true);
}

void AEIHUD::DrawControlGuide(const FEIControlGuideFrame& Frame)
{
    EIGuideCursorSmoke::Start(GetWorld());
    ControlGuidePaintFrame = GFrameCounter;
    using namespace ei::controlguide;
    ControlGuideLines=0;ControlGuideText.Reset();ControlGuideBounds.Reset();
    Context C=Frame.Context;
    C.mode=EIOptions::Get("hide_remake_hints")!=0?0:EIOptions::Get("direct_hints");
    const Presentation P=presentation(C);ControlGuideLayout=int32(P.layout);
    TArray<FString> Lines;
    const FString Wiki=GuideKey(TEXT("wiki_context"));
    const FString WikiHint=Wiki+TEXT(": ")+EIText::T(TEXT("Open wiki"));
    // DirectControl's hint rows, every key from the direct page of the key map (key_label), as rebound.
    const auto Key=[&Frame](const TCHAR* Action){return Frame.Key?Frame.Key(Action):GuideKey(Action);};
    switch(P.layout)
    {
    case Layout::Tactical:
        Lines.Add(GuideFormat(TEXT("%s: camera mode   %s: wiki"),{Key(TEXT("direct_tactical")),Wiki}));break;
    case Layout::Pointer:
        Lines.Add(Key(TEXT("direct_pointer"))+TEXT(": ")+EIText::T(TEXT("Return to mouse look")));break;
    case Layout::Compact:
        Lines.Add(GuideFormat(TEXT("%s: camera mode   %s: show cursor"),{Key(TEXT("direct_tactical")),Key(TEXT("direct_pointer"))})
            +TEXT("   ")+Key(TEXT("direct_quests"))+TEXT(": ")+EIText::T(TEXT("Quests"))+TEXT("   ")+WikiHint);break;
    case Layout::Full:
        Lines.Add(GuideFormat(TEXT("%s: move   Mouse: look   %s: attack/cast   %s: interact   %s: pointer"),
            {Key(TEXT("direct_forward"))+TEXT("/")+Key(TEXT("direct_left"))+TEXT("/")+Key(TEXT("direct_back"))+TEXT("/")+Key(TEXT("direct_right")),
             EIText::T(TEXT("Left click")),Key(TEXT("direct_interact")),Key(TEXT("direct_pointer"))}));
        // keyboard_extra_hint: crouch / lie down, the aimed strike, the camera, the quests and the wiki.
        Lines.Add(GuideFormat(TEXT("%s: crouch (hold: lie down)   %s: aimed strike   %s: camera"),
            {Key(TEXT("direct_posture")),Key(TEXT("direct_aim")),Key(TEXT("direct_tactical"))})
            +TEXT("   ")+Key(TEXT("direct_quests"))+TEXT(": ")+EIText::T(TEXT("Quests"))+TEXT("   ")+WikiHint);break;
    default: break;
    }
    const float K=Canvas->ClipY/720.f;
    const float ControlsBand=FMath::Max(DialSize,122.f*Canvas->ClipY/600.f);
    const float Baseline=Frame.CameraFollowed&&!Frame.Village?FMath::Min(Canvas->ClipY-132.f*K,Canvas->ClipY-ControlsBand-8.f*K):Canvas->ClipY-132.f*K;
    if(!FSlateApplication::IsInitialized())return;
    const TSharedRef<FSlateFontMeasure> FontMeasure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const float AvailableWidth=FMath::Max(1.f,Canvas->ClipX-100.f*K);
    for(int32 I=0;I<Lines.Num();++I)
    {
        // Reticle._draw_hint: the interface font at 13 x k, narrowed to fit, over its dark outline.
        int32 Px=FMath::Max(12,FMath::RoundToInt(13.f*K));
        const auto FontAt=[K](int32 Size)
        {
            FSlateFontInfo F=EIUIFont::Info(Size);
            F.OutlineSettings.OutlineSize=FMath::Max(1,FMath::RoundToInt(K));
            F.OutlineSettings.OutlineColor=FLinearColor(0,0,0,.9f);
            return F;
        };
        FSlateFontInfo Ink=FontAt(Px);
        FVector2D Extent=FontMeasure->Measure(Lines[I],Ink);
        if(Extent.X>AvailableWidth)
        {
            Px=FMath::Max(10,FMath::FloorToInt(float(Px)*AvailableWidth/float(Extent.X)));
            Ink=FontAt(Px);
            Extent=FontMeasure->Measure(Lines[I],Ink);
        }
        const float Ascent=float(FontMeasure->GetMaxCharacterHeight(Ink)+FontMeasure->GetBaseline(Ink));
        const FVector2D At((Canvas->ClipX-Extent.X)*.5f,Baseline-(Lines.Num()-1-I)*19.f*K-Ascent);
        AddPanelText(Lines[I],EIUIFont::TextColor,FVector2f(At),Ink,0.f);
        ControlGuideText.Add(Lines[I]);ControlGuideBounds.Add(FBox2D(At,At+Extent));++ControlGuideLines;
    }
    // interaction_hint under the crosshair (keyboard only): "E: Loot — Wolf".
    InteractionHintText=P.interaction?Frame.Interaction:FString();
    if(!InteractionHintText.IsEmpty())
        DrawGuideHint(InteractionHintText,Canvas->ClipY*.5f+42.f*K,K,Frame.InteractionEnabled?EIUIFont::TextColor:EIUIFont::GreyColor,true);
}

void AEIHUD::ControlGuideFields(FJsonObject& J)const
{
    // Camp hides the HUD at the engine level, so DrawHUD does not run.
    // Report emitted Canvas rows only while that paint is current.
    const bool Painted = bShowHUD && ControlGuidePaintFrame > 0 && GFrameCounter-ControlGuidePaintFrame <= 2;
    J.SetNumberField(TEXT("control_guide_paint_frame"),double(ControlGuidePaintFrame));
    J.SetNumberField(TEXT("control_guide_observe_frame"),double(GFrameCounter));
    J.SetBoolField(TEXT("control_guide_paint_current"),Painted);
    J.SetBoolField(TEXT("control_reticle_drawn"),Painted && bControlReticleDrawn);
    J.SetNumberField(TEXT("control_guide_layout"),Painted ? ControlGuideLayout : 0);
    J.SetNumberField(TEXT("control_guide_lines"),Painted ? ControlGuideLines : 0);
    TArray<TSharedPtr<FJsonValue>> Text,Bounds;
    for(const FString& Line:ControlGuideText)if(Painted)Text.Add(MakeShared<FJsonValueString>(Line));
    for(const FBox2D& Rect:ControlGuideBounds)if(Painted)
    {
        TArray<TSharedPtr<FJsonValue>> Values;
        for(double V:{Rect.Min.X,Rect.Min.Y,Rect.Max.X,Rect.Max.Y})Values.Add(MakeShared<FJsonValueNumber>(V));
        Bounds.Add(MakeShared<FJsonValueArray>(Values));
    }
    J.SetArrayField(TEXT("control_guide_text"),Text);J.SetArrayField(TEXT("control_guide_bounds"),Bounds);
}
