#include "EIFigurePick.h"
#include "EICampaignViewController.h"
#include "EIFigureComponent.h"
#include "EIDirectAim.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"

FEIFigurePick::FEIFigurePick(const APlayerController& Controller, FVector2D Pixel)
    : PC(Controller), Pointer(Pixel)
{
    const ULocalPlayer* Local = PC.GetLocalPlayer();
    FSceneViewProjectionData Projection;
    if (!Local || !Local->ViewportClient || !Local->ViewportClient->Viewport ||
        !Local->GetProjectionData(Local->ViewportClient->Viewport, Projection)) return;
    Rect = Projection.GetConstrainedViewRect();
    Matrix = Projection.ComputeViewProjectionMatrix();
    FRotator Look;
    PC.GetPlayerViewPoint(Eye, Look);
    Forward = Look.Vector();
    bValid = true;
}

int32 FEIFigurePick::FiguresProjected = 0;

bool FEIFigurePick::Consider(const UEIFigureComponent& Figure, const FVector& At, bool bAlive)
{
    if (!bValid) return false;
    const double Depth = FVector::DotProduct(At - Eye, Forward);
    if (Depth <= 0) return false;
    // No part of this actor could displace an already closer living part hit.
    if (BestRank == 0 && (!bAlive || Depth >= BestDepth)) return false;

    ++FiguresProjected;
    Figure.ShownPartBoxes(Boxes);
    FBox2D Union(ForceInit);
    bool bPart = false;
    for (const auto& Box : Boxes)
    {
        FBox2D Part(ForceInit);
        for (int32 Corner = 0; Corner < 8; ++Corner)
        {
            const FVector Point = Box.Value.TransformPosition(FVector(
                Corner & 1 ? Box.Key.Max.X : Box.Key.Min.X,
                Corner & 2 ? Box.Key.Max.Y : Box.Key.Min.Y,
                Corner & 4 ? Box.Key.Max.Z : Box.Key.Min.Z));
            FVector2D Screen;
            if (!FSceneView::ProjectWorldToScreen(Point, Rect, Matrix, Screen)) continue;
            if (PC.PostProcessWorldToScreen(Point, Screen, false)) Part += Screen;
        }
        if (!Part.bIsValid || Part.GetArea() <= 0) continue;
        if (Part.IsInside(Pointer)) { bPart = true; break; }
        Union += Part;
    }
    if (!bPart && (!Union.bIsValid || !Union.IsInside(Pointer))) return false;
    const int32 Rank = (bPart ? 0 : 2) + (bAlive ? 0 : 1);
    if (Rank > BestRank || (Rank == BestRank && Depth >= BestDepth)) return false;
    BestRank = Rank;
    BestDepth = Depth;
    return true;
}

// The cursor, orders and HUD can all query the same pixel in one frame (AUD-ad01898).
// Keep hits and misses per controller, including the viewport rectangle and the presentation epoch.
struct FEIFieldPickCache
{
    uint64 Frame = MAX_uint64, Epoch = 0, Skip = 0, Key = 0;
    FVector2D Pointer = FVector2D::ZeroVector;
    FMatrix View = FMatrix::Identity;
    FIntRect Rect = FIntRect(0, 0, 0, 0);
    TWeakObjectPtr<AActor> Body;
};

uint64 AEICampaignViewController::FieldUnitAtScreen(const FVector2D& At, uint64 Skip) const
{
    FEIFigurePick Pick(*this, At);
    if (!Pick.IsValid()) return 0;
    if (!FieldPickCache) FieldPickCache = MakeShared<FEIFieldPickCache>();
    FEIFieldPickCache& Memo = *FieldPickCache;
    const uint64 Epoch = SeatGestureWorld();
    if (Memo.Frame == GFrameCounter && Memo.Epoch == Epoch && Memo.Skip == Skip && Memo.Pointer == At
        && Memo.Rect == Pick.ViewRect() && Memo.View.Equals(Pick.View(), 0.0f) && !Memo.Body.IsStale()) return Memo.Key;

    TArray<FEISeatUnitRef> Units;
    SeatUnits(Units);
    const FEISeatUnitRef* Best = nullptr;
    bool bHasCapsule = false;
    for (const FEISeatUnitRef& U : Units)
    {
        if (U.Key == Skip || !U.bShown || !IsValid(U.Body)) continue;
        const auto* Figure = U.Body->FindComponentByClass<UEIFigureComponent>();
        if (!Figure) bHasCapsule = true;
        else if (Pick.Consider(*Figure, U.Body->GetActorLocation(), U.bAlive)) Best = &U;
    }
    // A unit without a model can only win on its own capsule, after all drawn parts (AUD-f5daa0a).
    if (!Best && bHasCapsule)
    {
        FHitResult Hit;
        if (GetHitResultAtScreenPosition(At, TArray<TEnumAsByte<EObjectTypeQuery>>{UEngineTypes::ConvertToObjectType(ECC_Pawn)}, false, Hit))
        {
            AActor* Body = Hit.GetActor();
            if (Body && !Body->FindComponentByClass<UEIFigureComponent>())
                Best = Units.FindByPredicate([&](const FEISeatUnitRef& U) { return U.Key != Skip && U.bShown && U.Body == Body; });
        }
    }
    Memo.Frame = GFrameCounter;
    Memo.Epoch = Epoch;
    Memo.Skip = Skip;
    Memo.Pointer = At;
    Memo.View = Pick.View();
    Memo.Rect = Pick.ViewRect();
    Memo.Key = Best ? Best->Key : 0;
    Memo.Body = Best ? Best->Body : nullptr;
    return Memo.Key;
}

TOptional<FVector2D> AEICampaignViewController::FieldPointerPixel() const
{
    float X, Y;
    if (FieldPointerAt(X, Y)) return FVector2D(X, Y);
    return {};
}

uint64 AEICampaignViewController::FieldPointerUnit() const
{
    const auto Pixel = FieldPointerPixel();
    return Pixel ? FieldUnitAtScreen(*Pixel, FieldPointerPickSkip()) : 0;
}

bool AEICampaignViewController::FieldPointerGround(FVector& Out) const
{
    const auto Pixel = FieldPointerPixel();
    return Pixel && EIDirectAim::GroundUnderPointer(*this, *Pixel, Out);
}

AActor* AEICampaignViewController::FieldPointerBody() const
{
    const uint64 Unit = FieldPointerUnit();
    FEISeatUnit Shown;
    return Unit && SeatUnit(Unit, Shown) && Shown.bShown ? Shown.Body : nullptr;
}

void AEICampaignViewController::FieldPointerTarget(FEIForcedTarget& Out) const
{
    const uint64 Key = FieldPointerUnit();
    FEISeatUnit U;
    if (!Key || !SeatUnit(Key, U) || !U.bShown) return;
    Out.Unit = Key;
    Out.Body = U.Body;
    Out.bAlive = U.bAlive;
    Out.Feet = U.Feet;
}
