#include "EIArenaHealth.h"
#include "EIParticles.h"
#include "EIOptions.h"
#include "EIText.h"
#include "EIArenaScreen.h"
#include "EIFormats_arena_content.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_arena_ui.h"
#include "Kismet/GameplayStatics.h"
#include "EIArenaUi.h"
#include "EIArenaState.h"
#include "EIArenaText.h"
#include "Dom/JsonValue.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "EIUnit.h"
#include "EIFigureComponent.h"
#include "EIUIFont.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "Rendering/DrawElements.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Fonts/FontMeasure.h"
#include "Styling/CoreStyle.h"

namespace EIArenaStars
{
FLinearColor Tint(int32 Family)
{
    const int Tier=Family>=0&&Family<int(ei::arena::families().size())?ei::arena::families()[Family].tier:1;
    const FColor Color=Tier<=1?FColor(240,234,220):Tier==2?FColor(166,213,176):Tier==3?FColor(143,200,238):Tier==4?FColor(201,175,230):FColor(214,182,111);
    return FLinearColor::FromSRGBColor(Color);
}
int32 Draw(const FGeometry& Geometry,FSlateWindowElementList& Out,int32 Layer,const FVector2D& At,int32 Count,const FLinearColor& Tint,float Scale,float Step)
{
    // Authored game/assets/arena/star_tier.svg, in its12×12 view box.
    // Native vertices preserve the shape at displayed scale without relying
    // on a font's optional U+2605 glyph or enlarging a small raster icon.
    static const FVector2f Shape[]={{6,.5},{7.4694631f,3.9774575f},{11.2308108f,4.3004065f},{8.3776413f,6.7725425f},{9.2328189f,10.4495935f},{6,8.5},{2.7671811f,10.4495935f},{3.6223587f,6.7725425f},{.7691892f,4.3004065f},{4.5305369f,3.9774575f}};
    const auto Brush=FCoreStyle::Get().GetBrush("WhiteBrush");const auto Transform=Geometry.GetAccumulatedRenderTransform();
    for(int32 Star=0;Star<FMath::Clamp(Count,1,3);++Star){
        const FVector2f Origin(At.X+Star*Step,At.Y+6*(1-Scale));TArray<FSlateVertex> Vertices;TArray<SlateIndex> Indices;TArray<FVector2D> Outline;
        const FColor Color=Tint.ToFColor(true);
        Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform,Origin+FVector2f(6)*Scale,FVector2f(.5f),Color));
        for(int32 I=0;I<10;++I){Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform,Origin+Shape[I]*Scale,FVector2f(.5f),Color));Outline.Add(FVector2D(Origin+Shape[I]*Scale));Indices.Append({0,SlateIndex(I+1),SlateIndex((I+1)%10+1)});}
        const FVector2D FirstPoint=Outline[0];
        Outline.Add(FirstPoint);
        FSlateDrawElement::MakeCustomVerts(Out,Layer,FSlateApplication::Get().GetRenderer()->GetResourceHandle(*Brush),Vertices,Indices,nullptr,0,0);
        FSlateDrawElement::MakeLines(Out,Layer+1,Geometry.ToPaintGeometry(),Outline,ESlateDrawEffect::None,FLinearColor(.03f,.02f,.01f),true,1.f);
    }
    return Layer+1;
}
class SStars : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SStars):_Scale(1.f),_Step(14.f){} SLATE_ARGUMENT(int32,Count) SLATE_ARGUMENT(int32,Family) SLATE_ARGUMENT(float,Scale) SLATE_ARGUMENT(float,Step) SLATE_END_ARGS()
    void Construct(const FArguments& Args){Count=FMath::Clamp(Args._Count,1,3);Family=Args._Family;Scale=Args._Scale;Step=Args._Step;SetVisibility(EVisibility::HitTestInvisible);}
    FVector2D ComputeDesiredSize(float)const override{return FVector2D((Count-1)*Step+12*Scale,12);}
    int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool Enabled)const override{return Draw(G,Out,Layer,FVector2D::ZeroVector,Count,Tint(Family).CopyWithNewOpacity(Enabled?1.f:.4f),Scale,Step);}
private:int32 Count=1,Family=-1;float Scale=1.f,Step=14.f;
};
TSharedRef<SWidget> Widget(int32 Count,int32 Family,float Scale,float Step){return SNew(SStars).Count(Count).Family(Family).Scale(Scale).Step(Step);}
}

void SEIArenaHealth::Construct(const FArguments& Args)
{
    Mode=Args._Mode;SetVisibility(EVisibility::HitTestInvisible);
}
void SEIArenaHealth::Fields(FJsonObject& J)const
{
    J.SetNumberField(TEXT("arena_paint_frame"),double(PaintFrame));
    TArray<TSharedPtr<FJsonValue>> Headers,Dots;
    for(const auto& H:OverviewHeaders)if(H.bPainted){
        auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("player"),H.Player);Row->SetStringField(TEXT("title"),H.Title);Row->SetStringField(TEXT("status"),H.Status);
        Row->SetNumberField(TEXT("x"),(H.Rect.Left)*OverviewPixelScale.X);Row->SetNumberField(TEXT("y"),(H.Rect.Top)*OverviewPixelScale.Y);Row->SetNumberField(TEXT("w"),(H.Rect.Right-H.Rect.Left)*OverviewPixelScale.X);Row->SetNumberField(TEXT("h"),(H.Rect.Bottom-H.Rect.Top)*OverviewPixelScale.Y);
        Row->SetNumberField(TEXT("title_x"),(H.TitleAt.X)*OverviewPixelScale.X);Row->SetNumberField(TEXT("title_y"),(H.TitleAt.Y)*OverviewPixelScale.Y);Row->SetNumberField(TEXT("title_w"),(H.TitleExtent.X)*OverviewPixelScale.X);Row->SetNumberField(TEXT("title_h"),(H.TitleExtent.Y)*OverviewPixelScale.Y);
        Row->SetNumberField(TEXT("status_x"),(H.StatusAt.X)*OverviewPixelScale.X);Row->SetNumberField(TEXT("status_y"),(H.StatusAt.Y)*OverviewPixelScale.Y);Row->SetNumberField(TEXT("status_w"),(H.StatusExtent.X)*OverviewPixelScale.X);Row->SetNumberField(TEXT("status_h"),(H.StatusExtent.Y)*OverviewPixelScale.Y);
        Headers.Add(MakeShared<FJsonValueObject>(Row));
    }
    for(const auto& D:OverviewDots){auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("player"),D.Player);Row->SetNumberField(TEXT("x"),D.At.X*OverviewPixelScale.X);Row->SetNumberField(TEXT("y"),D.At.Y*OverviewPixelScale.Y);Row->SetBoolField(TEXT("friend"),D.bFriend);Dots.Add(MakeShared<FJsonValueObject>(Row));}
    J.SetArrayField(TEXT("arena_overview_headers"),Headers);J.SetArrayField(TEXT("arena_overview_dots"),Dots);J.SetNumberField(TEXT("arena_overview_header_measures"),HeaderMeasures);J.SetNumberField(TEXT("arena_overview_text_pixels"),14*OverviewPixelScale.Y);
    J.SetNumberField(TEXT("arena_health_markers"),Markers);
    J.SetNumberField(TEXT("arena_health_numbers"),Numbers);
    J.SetNumberField(TEXT("arena_rank_markers"),Stars);
    J.SetNumberField(TEXT("arena_head_fallbacks"),HeadFallbacks);
    J.SetNumberField(TEXT("arena_flying_numbers"),FlyingDrawn);
    if(auto M=Mode.Get())if(auto S=M->State()){
        J.SetBoolField(TEXT("arena_ghost"),S->bGhostShown);J.SetBoolField(TEXT("arena_ghost_valid"),S->bGhostValid);J.SetNumberField(TEXT("arena_ghost_built"),S->GhostBuilt);
        J.SetNumberField(TEXT("arena_ghost_x"),S->GhostAt.X);J.SetNumberField(TEXT("arena_ghost_y"),S->GhostAt.Y);
        J.SetNumberField(TEXT("arena_guide_built"),S->DeployGuideBuilt);J.SetNumberField(TEXT("arena_guide_board"),S->DeployGuideBoard);
        if(auto FX=AEIParticles::Find(M))J.SetNumberField(TEXT("arena_guide_particles"),FX->DeployGuideParticles(S->DeployGuideId));
    }
    J.SetNumberField(TEXT("arena_vector_star_vertices"),StarVertices);
    J.SetNumberField(TEXT("arena_star_sample_x"),StarSample.X);J.SetNumberField(TEXT("arena_star_sample_y"),StarSample.Y);
    J.SetNumberField(TEXT("arena_star_r"),StarColor.R);J.SetNumberField(TEXT("arena_star_g"),StarColor.G);J.SetNumberField(TEXT("arena_star_b"),StarColor.B);
}
int32 SEIArenaHealth::OnPaint(const FPaintArgs&,const FGeometry& Geometry,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool)const
{
    PaintFrame=GFrameCounter;Markers=Numbers=Stars=HeadFallbacks=StarVertices=FlyingDrawn=0;
    StarSample=FVector2D(-1,-1);OverviewDots.Reset();for(auto& Header:OverviewHeaders)Header.bPainted=false;
    auto M=Mode.Get();auto S=M?M->State():nullptr;auto PC=M?M->GetWorld()->GetFirstPlayerController():nullptr;
    if(!S||!PC||S->bLanding)return Layer;
    FVector2D Viewport=FVector2D::ZeroVector;if(auto V=M->GetWorld()->GetGameViewport())V->GetViewportSize(Viewport);
    const FVector2D Local=Geometry.GetLocalSize();if(Viewport.X<=0||Viewport.Y<=0||Local.X<=0||Local.Y<=0)return Layer;
    const FVector2D Ratio(Local.X/Viewport.X,Local.Y/Viewport.Y);
    if(S->bOverview)return DrawOverview(Geometry,Out,Layer,Ratio);
    const auto Brush=FCoreStyle::Get().GetBrush("WhiteBrush");
    FSlateFontInfo Font=EIArenaUi::Sans(14,1,EIArenaUi::Hex(0x10151b));
    auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    auto Text=[&](const FString& Value,const FVector2D& Centre,float Baseline,const FLinearColor& Ink){
        const FVector2D Extent=Measure->Measure(Value,Font);
        FSlateDrawElement::MakeText(Out,Layer+2,Geometry.ToPaintGeometry(Extent,FSlateLayoutTransform(Centre+FVector2D(-Extent.X*.5f,Baseline-Extent.Y))),Value,Font,ESlateDrawEffect::None,Ink);
    };
    struct FBadge{FVector2D Anchor;std::string Kind;};TArray<FBadge> Badges;TArray<FBox2D> MarkerRects;
    for(const auto& Pair:S->Boards)
    {
        if(!Pair.second||(!S->bOverview&&Pair.first!=S->Watched))continue;
        for(const auto& A:Pair.second->Actors)
        {
            auto U=A->Unit.Get();if(!U||!U->Figure)continue;
            const auto Parts=ei::arena::ui::overlayParts(!U->IsHidden(),U->IsAlive(),U->HP);if(!Parts.numbers)continue;
            FBox Head(ForceInit);bool HasHead=false;float Height=180;
            const bool HasBounds=U->Figure->RenderedHeadBounds(Head,HasHead,Height);
            FVector Top=U->FeetLocation();Top.Z=HasBounds?Head.Max.Z:Top.Z+Height;
            FVector2D Position;if(!PC->ProjectWorldLocationToScreen(Top,Position,true))continue;
            FVector Eye;FRotator Look;PC->GetPlayerViewPoint(Eye,Look);if(FVector::DotProduct(Top-Eye,Look.Vector())<=0)continue;
            Position*=Ratio;Position.Y-=float(ei::arena::ui::MarkerRaise);
            const float Width=S->bOverview?36:float(ei::arena::ui::MarkerBarWidth),HeightPixels=S->bOverview?4:float(ei::arena::ui::MarkerBarHeight);
            const FVector2D At(Position.X-Width*.5f,Position.Y-HeightPixels*.5f);
            if(At.X<0||At.Y<0||At.X+Width>Local.X||At.Y+HeightPixels>Local.Y)continue;
            if(Parts.marker){
            const float Fraction=FMath::Clamp(U->HP/FMath::Max(1.f,U->Stats.MaxHP),0.f,1.f);
            const FLinearColor Color=A->View.team==0?EIArenaUi::Hex(0x69c9ed):EIArenaUi::Hex(0xf18d7e);
            FSlateDrawElement::MakeBox(Out,Layer,Geometry.ToPaintGeometry(FVector2D(Width,HeightPixels),FSlateLayoutTransform(At)),Brush,ESlateDrawEffect::None,EIArenaUi::Hex(0x10151b));
            FSlateDrawElement::MakeBox(Out,Layer+1,Geometry.ToPaintGeometry(FVector2D((Width-(S->bOverview?2:4))*Fraction,HeightPixels-(S->bOverview?2:4)),FSlateLayoutTransform(At+FVector2D(S->bOverview?1:2))),Brush,ESlateDrawEffect::None,Color);
            ++Markers;if(!HasBounds)++HeadFallbacks;
            // ArenaField._draw_overlay: corners around the hovered or selected body.
            const bool Selected=S->Selected>0&&Pair.first==S->SelectedPlayer&&A->View.team==0&&A->Placement.Core.uid==S->Selected;
            if(Selected||(S->Screen&&S->Screen->HoverUnit()==U)){
                // CL-194: the drawn parts' projected vertices, as picking reads them (unit.gd screen_rects).
                FBox2D Pixels(ForceInit);
                if(AEIArenaGameMode::FigureScreenRect(PC,U->Figure,Pixels)){
                    const FBox2D Area(Pixels.Min*Ratio,Pixels.Max*Ratio);
                    if(Area.bIsValid){
                        const FVector2f Low(float(Area.Min.X)-5,float(Area.Min.Y)-5),High(float(Area.Max.X)+5,float(Area.Max.Y)+5);
                        const float Arm=FMath::Min(12.f,FMath::Min(High.X-Low.X,High.Y-Low.Y)*.35f);
                        const FLinearColor Ink=Selected?EIArenaUi::Gold():Color;
                        for(int32 C=0;C<4;++C){
                            const FVector2f Tip(C&1?High.X:Low.X,C&2?High.Y:Low.Y),In(C&1?-1.f:1.f,C&2?-1.f:1.f);
                            const TArray<FVector2f> Line{Tip+FVector2f(In.X*Arm,0),Tip,Tip+FVector2f(0,In.Y*Arm)};
                            FSlateDrawElement::MakeLines(Out,Layer+3,Geometry.ToPaintGeometry(),Line,ESlateDrawEffect::None,Ink,true,1.5f);
                        }
                    }
                }
            }
            }
            // ArenaHitNumbers: FlyingHP's drift and fade over the posed head.
            const double RealNow=M->GetWorld()->GetRealTimeSeconds();
            U->FlyingNumbers.RemoveAll([RealNow](const FEIFlyingNumber& F){return RealNow-F.Start>3.5;});
            if(!S->bOverview&&EIOptions::Get("show_flying_hp")!=0&&!U->FlyingNumbers.IsEmpty()){
                // FlyingHP._anchor: the head part's drawn box, else the marker over the figure.
                FBox HeadBox(ForceInit);bool HeadPart=false;float Authored=180;FVector2D Anchor;
                const bool Headed=U->Figure&&U->Figure->RenderedHeadBounds(HeadBox,HeadPart,Authored)&&HeadPart&&PC->ProjectWorldLocationToScreen(HeadBox.GetCenter(),Anchor,true);
                if(!Headed)Anchor=Position/Ratio;
                for(const auto& Hit:U->FlyingNumbers){
                    const bool Exp=(Hit.Flags&8)!=0;
                    EIArenaUi::DrawFlyingNumber(M,Geometry,Out,Layer+4,Anchor,Viewport,Hit.Number,Hit.Flags,float(RealNow-Hit.Start)*1000.f-(Exp?500.f:0.f),A->View.team==0);
                    ++FlyingDrawn;
                }
            }
            if(!Parts.marker)continue;  // a corpse: its numbers only
            if(Pair.first==0&&A->View.team==0&&M->Run()&&M->Run()->stage!="fight"){
                const std::string Kind=M->Run()->itemFor(A->Placement.Core.uid);
                if(S->PickedItem>0||!Kind.empty())Badges.Add({Position,Kind});
            }
            MarkerRects.Add(FBox2D(Position-FVector2D(30,40),Position+FVector2D(30,6)));
            if(S->bOverview)continue;
            Text(FString::FromInt(FMath::Max(0,FMath::CeilToInt(U->HP))),Position,-float(ei::arena::ui::MarkerNumberBaseline),FLinearColor(.94f,.95f,.94f));++Numbers;
            if(const int Count=ei::arena::ui::markerStars(A->Placement.Core.rank)){const FVector2D AtStar=Position+FVector2D(-(Count*ei::arena::ui::MarkerStarStep-2)*.5f,-ei::arena::ui::MarkerStarTop);EIArenaStars::Draw(Geometry,Out,Layer+3,AtStar,Count,EIArenaStars::Tint(A->Placement.Core.family));++Stars;StarVertices+=Count*11;if(StarSample.X<0){StarSample=FVector2D((AtStar.X+6)/Ratio.X,(AtStar.Y+6)/Ratio.Y);StarColor=EIArenaStars::Tint(A->Placement.Core.family).ToFColor(true);}}
        }
    }
    // _item_badge_position: the first free place around the marker; in hand, under it,
    // spiralling out in dense formations, with a line back to its creature.
    for(const auto& Badge:Badges){
        const float Size=S->PickedItem>0?34:28;
        TArray<FVector2D> Offsets;FVector2D Origin=Badge.Anchor;
        if(S->PickedItem>0){
            Origin-=FVector2D(Size*.5f,0);
            for(const FVector2D Near:{FVector2D(0,10),FVector2D(0,26),FVector2D(-20,10),FVector2D(20,10),FVector2D(-20,26),FVector2D(20,26)})Offsets.Add(Near);
            for(int32 Radius=48;Radius<=240;Radius+=24)for(const FVector2D Way:{FVector2D(0,1),FVector2D(-1,1),FVector2D(1,1),FVector2D(-1,0),FVector2D(1,0),FVector2D(-1,-1),FVector2D(1,-1),FVector2D(0,-1)})Offsets.Add(Way*Radius);
        }else for(const FVector2D Near:{FVector2D(52,8),FVector2D(-84,8),FVector2D(8,12),FVector2D(-40,12),FVector2D(52,44),FVector2D(-84,44),FVector2D(-16,50),FVector2D(52,-38),FVector2D(-84,-38)})Offsets.Add(Near);
        bool Placed=false;FVector2D Corner=Origin;
        for(const FVector2D& Offset:Offsets){
            const FBox2D Box(Origin+Offset-FVector2D(2),Origin+Offset+FVector2D(Size+2));
            if(Box.Min.X<0||Box.Min.Y<0||Box.Max.X>Local.X||Box.Max.Y>Local.Y)continue;
            bool Clear=true;for(const auto& Other:MarkerRects)if(Box.Intersect(Other)){Clear=false;break;}
            if(Clear){Corner=Origin+Offset;Placed=true;break;}
        }
        if(!Placed)continue;
        MarkerRects.Add(FBox2D(Corner,Corner+FVector2D(Size)));
        const FVector2D Centre=Corner+FVector2D(Size*.5f);
        if(S->PickedItem>0&&FVector2D::Distance(Corner,Badge.Anchor)>65){const TArray<FVector2f> Line{FVector2f(Badge.Anchor+FVector2D(0,8)),FVector2f(Centre)};FSlateDrawElement::MakeLines(Out,Layer+3,Geometry.ToPaintGeometry(),Line,ESlateDrawEffect::None,EIArenaUi::Hex(0xa0b5b7),true,1.f);}
        const auto* Rule=Badge.Kind.empty()?nullptr:ei::arena::itemRule(Badge.Kind);
        EIArenaUi::DrawCircle(Geometry,Out,Layer+3,Centre,Size*.5f-2,EIArenaUi::Hex(0x111b20));
        if(Rule&&Rule->tier>1)EIArenaUi::DrawRing(Geometry,Out,Layer+4,Centre,Size*.5f-2,EIArenaUi::Hex(ei::arena::ui::costAccent(Rule->tier)),2);
        else if(!Rule)EIArenaUi::DrawRing(Geometry,Out,Layer+4,Centre,Size*.5f-2,EIArenaUi::Hex(0x687b80),1.5f);
        if(Rule){const float Scale=Geometry.GetAccumulatedLayoutTransform().GetScale();if(const auto* Art=EIArenaUi::ItemBrush(UTF8_TO_TCHAR(Badge.Kind.c_str()),FMath::RoundToInt((Size-8)*Scale)))FSlateDrawElement::MakeBox(Out,Layer+4,Geometry.ToPaintGeometry(FVector2D(Size-8),FSlateLayoutTransform(Corner+FVector2D(4))),Art);}
        else{const TArray<FVector2f> H{FVector2f(Centre+FVector2D(-7,0)),FVector2f(Centre+FVector2D(7,0))},V{FVector2f(Centre+FVector2D(0,-7)),FVector2f(Centre+FVector2D(0,7))};FSlateDrawElement::MakeLines(Out,Layer+4,Geometry.ToPaintGeometry(),H,ESlateDrawEffect::None,EIArenaUi::Hex(0xa0b5b7),true,2.f);FSlateDrawElement::MakeLines(Out,Layer+4,Geometry.ToPaintGeometry(),V,ESlateDrawEffect::None,EIArenaUi::Hex(0xa0b5b7),true,2.f);}
    }
    // ArenaPveField._update_deployment_guide: the fire line while the watched board prepares.
    // ArenaField._draw_overlay: the placing ring, where a click would deploy the ghost.
    if(S->bGhostShown){
        const FVector2D Place=S->bGhostValid?S->GhostAt:S->GhostHover;
        const auto World=ei::arena::boardWorld(0,{Place.X,Place.Y});
        TArray<FVector2f> Ring;
        for(int32 I=0;I<=32;++I){const double Angle=UE_DOUBLE_TWO_PI*I/32;FVector2D At;if(PC->ProjectWorldLocationToScreen(FVector(World.x*100+FMath::Cos(Angle)*ei::arena::ui::GhostRingRadius*100,-World.y*100+FMath::Sin(Angle)*ei::arena::ui::GhostRingRadius*100,1),At,true))Ring.Add(FVector2f(At*Ratio));}
        FSlateDrawElement::MakeLines(Out,Layer+3,Geometry.ToPaintGeometry(),Ring,ESlateDrawEffect::None,S->bGhostValid?EIArenaUi::Hex(0x69c9ed):EIArenaUi::Hex(0xffcf75),true,3.f);
    }
    return Layer+5;
}

int32 SEIArenaHealth::DrawOverview(const FGeometry& Geometry,FSlateWindowElementList& Out,int32 Layer,const FVector2D& Ratio)const
{
    auto M=Mode.Get();auto S=M?M->State():nullptr;auto PC=M?M->GetWorld()->GetFirstPlayerController():nullptr;
    if(!S||!PC||!M->Run()||!S->Mode)return Layer;
    OverviewPixelScale=FVector2D(1/Ratio.X,1/Ratio.Y);
    const auto League=static_cast<ei::arena::Tournament*>(M->Run());
    auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    FSlateFontInfo Font=EIArenaUi::Sans(14);Font.OutlineSettings.OutlineSize=1;// Godot BoardHeader uses a white1px outline. This deliberate native
    // adaptation gives gold glyphs a dark snow-contrast edge at displayed DPI.
    Font.OutlineSettings.OutlineColor=FLinearColor(FColor(0x17,0x26,0x2d));
    const FLinearColor Gold(FColor(0xd6,0xb6,0x6f)),Dim(FColor(0x45,0x45,0x45));
    const FLinearColor Blue(FColor(0x69,0xc9,0xed)),Red(FColor(0xf1,0x8d,0x7e)),Ring(FColor(0x17,0x26,0x2d));
    static const FSlateRoundedBoxBrush Circle(FLinearColor::White);
    float MouseX=0,MouseY=0;const bool HasMouse=PC->GetMousePosition(MouseX,MouseY);const FVector2D Mouse=FVector2D(MouseX,MouseY)*Ratio;
    for(const auto& Pair:S->Boards)if(Pair.second){
        const int32 Player=Pair.first;const auto Origin=ei::arena::boardOrigin(Player);
        FVector2D Start,End;if(!PC->ProjectWorldLocationToScreen(FVector(Origin.x*100,-Origin.y*100,0),Start,true)||!PC->ProjectWorldLocationToScreen(FVector((Origin.x+64)*100,-(Origin.y+64)*100,0),End,true))continue;
        Start*=Ratio;End*=Ratio;const FSlateRect Rect(FMath::Min(Start.X,End.X)+4,FMath::Min(Start.Y,End.Y)+4,FMath::Max(Start.X,End.X)-4,FMath::Max(Start.Y,End.Y)-4);
        if(Rect.Right<=Rect.Left||Rect.Bottom<=Rect.Top)continue;
        const bool Alive=League->health(Player)>0;const bool Hovered=Alive&&HasMouse&&Mouse.X>=Rect.Left&&Mouse.X<Rect.Right&&Mouse.Y>=Rect.Top&&Mouse.Y<Rect.Bottom;
        TArray<FVector2D> Border{{Rect.Left,Rect.Top},{Rect.Right,Rect.Top},{Rect.Right,Rect.Bottom},{Rect.Left,Rect.Bottom},{Rect.Left,Rect.Top}};
        FSlateDrawElement::MakeLines(Out,Layer,Geometry.ToPaintGeometry(),Border,ESlateDrawEffect::None,Hovered?Blue:FLinearColor(.8f,.87f,.91f,.35f),true,1);
        auto Header=OverviewHeaders.FindByPredicate([Player](const auto& H){return H.Player==Player;});
        if(!Header){FOverviewHeader Added;Added.Player=Player;OverviewHeaders.Add(MoveTemp(Added));Header=&OverviewHeaders.Last();}
        const FString Online=M->OnlineName(Player);const FString Title=!Online.IsEmpty()?Online:Player==0?M->LocalPlayerName():EIArenaText::Commander(League->company(Player).commander);
        const FString Status=Alive?FString::FromInt(League->health(Player)):EIArenaText::T(TEXT("Eliminated"));
        const double TitleWidth=FMath::Max(0.0,Rect.Right-Rect.Left-4.0);
        FSlateFontInfo TitleFont=Font;
        if(Header->Title!=Title||!FMath::IsNearlyEqual(Header->TitleWidth,TitleWidth,0.1)){
            Header->Title=Title;
            Header->DrawnTitle=Title;
            Header->TitleWidth=TitleWidth;
            Header->TitleExtent=Measure->Measure(Title,TitleFont);
            // Measure at the actual font size so the text and its outline fit within the board.
            while(Header->TitleExtent.X>TitleWidth&&TitleFont.Size>10.f){
                TitleFont.Size-=1.f;
                Header->TitleExtent=Measure->Measure(Title,TitleFont);
            }
            if(Header->TitleExtent.X>TitleWidth){
                const FString Ellipsis=TEXT("\u2026");
                const FVector2D EllipsisExtent=Measure->Measure(Ellipsis,TitleFont);
                const int32 PrefixWidth=FMath::FloorToInt(TitleWidth-EllipsisExtent.X);
                const int32 Last=Measure->FindLastWholeCharacterIndexBeforeOffset(Title,TitleFont,FMath::Max(0,PrefixWidth));
                Header->DrawnTitle=PrefixWidth>=0?Title.Left(Last+1).TrimEnd()+Ellipsis:FString();
                Header->TitleExtent=Measure->Measure(Header->DrawnTitle,TitleFont);
            }
            Header->TitleFontSize=TitleFont.Size;
            ++HeaderMeasures;
        }
        TitleFont.Size=Header->TitleFontSize;
        if(Header->Status!=Status){Header->Status=Status;Header->StatusExtent=Measure->Measure(Status,Font);++HeaderMeasures;}
        Header->Rect=Rect;Header->bPainted=true;
        Header->TitleAt=FVector2D((Rect.Left+Rect.Right-Header->TitleExtent.X)*.5f,Rect.Bottom-24-Header->TitleExtent.Y);
        Header->StatusAt=FVector2D((Rect.Left+Rect.Right-Header->StatusExtent.X)*.5f,Rect.Bottom-7-Header->StatusExtent.Y);
        const auto Ink=Alive?Gold:Dim;
        FSlateDrawElement::MakeText(Out,Layer+2,Geometry.ToPaintGeometry(Header->TitleExtent,FSlateLayoutTransform(Header->TitleAt)),Header->DrawnTitle,TitleFont,ESlateDrawEffect::None,Ink);
        FSlateDrawElement::MakeText(Out,Layer+2,Geometry.ToPaintGeometry(Header->StatusExtent,FSlateLayoutTransform(Header->StatusAt)),Header->Status,Font,ESlateDrawEffect::None,Ink);
        for(const auto& A:Pair.second->Actors)if(auto U=A->Unit.Get();U&&U->IsAlive()&&!U->bScriptHidden&&!U->IsHidden()&&U->HP>0){
            FVector2D Point;if(!PC->ProjectWorldLocationToScreen(U->FeetLocation(),Point,true))continue;Point*=Ratio;
            // Source SVG two concentric circles (r3.4/r2.2). Rounded Slate
            // quads retain antialiasing at displayed DPI without tessellating
            // every moving unit or scaling a low-resolution texture.
            FSlateDrawElement::MakeBox(Out,Layer+3,Geometry.ToPaintGeometry(FVector2D(6.8),FSlateLayoutTransform(Point-FVector2D(3.4))),&Circle,ESlateDrawEffect::None,Ring);
            FSlateDrawElement::MakeBox(Out,Layer+4,Geometry.ToPaintGeometry(FVector2D(4.4),FSlateLayoutTransform(Point-FVector2D(2.2))),&Circle,ESlateDrawEffect::None,A->View.team==0?Blue:Red);
            OverviewDots.Add({Player,Point,A->View.team==0});
        }
    }
    return Layer+4;
}
