#pragma once

#include "CoreMinimal.h"

class APlayerController;
class UEIFigureComponent;

// One projection per pointer query. Both controllers rank the rectangles of
// the visible model parts as game.gd::_pick_unit does.
class FEIFigurePick
{
public:
    FEIFigurePick(const APlayerController& Controller, FVector2D Pointer);
    bool Consider(const UEIFigureComponent& Figure, const FVector& At, bool bAlive);
    bool IsValid() const { return bValid; }
    const FVector2D& PointerAt() const { return Pointer; }
    const FMatrix& View() const { return Matrix; }
    const FIntRect& ViewRect() const { return Rect; }
    // Figures whose shown parts a pick projected (AUD-ad01898; tests count them).
    static int32 FiguresProjected;

private:
    const APlayerController& PC;
    FVector2D Pointer;
    FMatrix Matrix;
    FIntRect Rect;
    FVector Eye, Forward;
    TArray<TPair<FBox, FTransform>> Boxes;
    bool bValid = false;
    int32 BestRank = 4;
    double BestDepth = 0;
};
