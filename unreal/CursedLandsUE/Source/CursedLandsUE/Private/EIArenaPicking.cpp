#include "EIArenaState.h"
#include "EIFormats_arena_ui.h"
#include "EIUnit.h"
#include "EIFigureComponent.h"
#include "Engine/World.h"
#include "EIArenaUi.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"

bool AEIArenaGameMode::FigureScreenRect(const APlayerController* PC,const UEIFigureComponent* Figure,FBox2D& Out,const FVector2D* Pointer,bool* bInsidePart)
{
    Out=FBox2D(ForceInit);if(bInsidePart)*bInsidePart=false;
    if(!PC||!Figure)return false;
    // One pass over the parts (load audit LDP), the same points PartVertices gives each name.
    Figure->EachPartVertices([&](const std::vector<ei::Vec3>& Points)
    {
        FBox2D Part(ForceInit);for(auto V:Points){FVector2D P;if(PC->ProjectWorldLocationToScreen(FVector(V.x*100,-V.y*100,V.z*100),P,true))Part+=P;}
        if(!Part.bIsValid)return;
        if(Pointer&&bInsidePart&&Part.IsInside(*Pointer))*bInsidePart=true;
        Out+=Part;
    });
    return Out.bIsValid;
}

AEIUnit* AEIArenaGameMode::PickArenaUnit(float X,float Y) const
{
    if(!Arena||Arena->bLanding||Arena->bOverview)return nullptr;
    auto PC=GetWorld()->GetFirstPlayerController();auto I=Arena->Boards.find(Arena->Watched);
    if(!PC||I==Arena->Boards.end()||!I->second)return nullptr;
    int32 Width=0,Height=0;PC->GetViewportSize(Width,Height);const float Scale=float(ei::arena::ui::hudScale(Width,Height));
    const FVector2D Pointer(X,Y);FVector Eye;FRotator Look;PC->GetPlayerViewPoint(Eye,Look);
    struct FCandidate{AEIUnit* Unit;float Depth;};TArray<FCandidate> Candidates;
    AEIUnit* Header=nullptr;double HeaderDistance=DBL_MAX;
    const FSlateFontInfo NumberFont=EIArenaUi::Sans(14,1,EIArenaUi::Hex(0x10151b));
    const TSharedPtr<FSlateFontMeasure> Measure=FSlateApplication::IsInitialized()?TSharedPtr<FSlateFontMeasure>(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()):TSharedPtr<FSlateFontMeasure>();
    for(auto& A:I->second->Actors)if(auto U=A->Unit.Get();U&&U->IsAlive()&&!U->IsHidden()&&!U->bScriptHidden&&U->Figure)
    {
        const float Depth=FVector::DotProduct(U->GetActorLocation()-Eye,Look.Vector());if(Depth<=0)continue;
        FBox Head(ForceInit);bool HasHead=false;float Fallback=180;U->Figure->RenderedHeadBounds(Head,HasHead,Fallback);
        FVector Top=U->FeetLocation();Top.Z=Head.IsValid?Head.Max.Z:Top.Z+Fallback;FVector2D P;
        if(PC->ProjectWorldLocationToScreen(Top,P,true)&&U->HP>0)
        {
            // The marker as SEIArenaHealth draws it, in HUD pixels round its anchor (CL-215).
            const FVector2D D=(Pointer-P)/Scale+FVector2D(0,ei::arena::ui::MarkerRaise);
            const FString Number=FString::FromInt(FMath::Max(0,FMath::CeilToInt(U->HP)));
            const FVector2D Extent=Measure.IsValid()?Measure->Measure(Number,NumberFont):FVector2D(8.5*Number.Len(),17);
            const int32 Rank=A->Placement.Core.rank;
            if(ei::arena::ui::markerHit(D.X,D.Y,Extent.X,Extent.Y,ei::arena::ui::markerStars(Rank)))
            {const double Distance=FVector2D::Distance(Pointer,P-FVector2D(0,25*Scale));if(Distance<HeaderDistance){HeaderDistance=Distance;Header=U;}}
        }
        Candidates.Add({U,Depth});
    }
    if(Header)return Header;
    Candidates.Sort([](const auto& A,const auto& B){return A.Depth<B.Depth;});
    AEIUnit* Nearby=nullptr;double NearDistance=10*Scale;
    for(auto Candidate:Candidates)
    {
        auto Figure=Candidate.Unit->Figure;FBox Bounds(ForceInit);if(!Figure->PartBounds(FString(),Bounds))continue;
        FBox2D Broad(ForceInit);for(int K=0;K<8;++K){FVector2D P;if(PC->ProjectWorldLocationToScreen(FVector(K&1?Bounds.Max.X:Bounds.Min.X,K&2?Bounds.Max.Y:Bounds.Min.Y,K&4?Bounds.Max.Z:Bounds.Min.Z),P,true))Broad+=P;}
        if(!Broad.bIsValid||!Broad.ExpandBy(10*Scale).IsInside(Pointer))continue;
        FBox2D Union(ForceInit);bool bOnPart=false;
        FigureScreenRect(PC,Figure,Union,&Pointer,&bOnPart);
        if(bOnPart)return Candidate.Unit;
        if(Union.bIsValid){const double D=FVector2D::Distance(Pointer,FVector2D(FMath::Clamp(X,float(Union.Min.X),float(Union.Max.X)),FMath::Clamp(Y,float(Union.Min.Y),float(Union.Max.Y))));if(D<NearDistance){NearDistance=D;Nearby=Candidate.Unit;}}
    }
    return Nearby;
}
