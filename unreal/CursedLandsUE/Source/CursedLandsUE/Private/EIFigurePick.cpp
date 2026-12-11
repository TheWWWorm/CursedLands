#include "EIFigurePick.h"
#include "EIFigureComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"

FEIFigurePick::FEIFigurePick(const APlayerController& Controller, FVector2D Pixel, bool bViewportRelative)
    : PC(Controller), Pointer(Pixel), bRelative(bViewportRelative)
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
            if (bRelative) Screen -= FVector2D(Rect.Min);
            if (PC.PostProcessWorldToScreen(Point, Screen, bRelative)) Part += Screen;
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
