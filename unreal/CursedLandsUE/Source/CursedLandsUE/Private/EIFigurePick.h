#pragma once

#include "CoreMinimal.h"

class APlayerController;
class UEIFigureComponent;

// One projection per pointer query. Both controllers rank the rectangles of
// the visible model parts as game.gd::_pick_unit does.
class FEIFigurePick
{
public:
    FEIFigurePick(const APlayerController& Controller, FVector2D Pointer, bool bViewportRelative);
    bool Consider(const UEIFigureComponent& Figure, const FVector& At, bool bAlive);
    bool IsValid() const { return bValid; }
    const FVector2D& PointerAt() const { return Pointer; }
    const FMatrix& View() const { return Matrix; }
    // Figures whose shown parts a pick projected (AUD-ad01898; tests count them).
    static int32 FiguresProjected;

private:
    const APlayerController& PC;
    FVector2D Pointer;
    FMatrix Matrix;
    FIntRect Rect;
    FVector Eye, Forward;
    TArray<TPair<FBox, FTransform>> Boxes;
    bool bRelative, bValid = false;
    int32 BestRank = 4;
    double BestDepth = 0;
};

// AUD-ad01898: the cursor, the lever tip and the HUD each picked at the same pointer in one frame (2.4 picks a frame in
// zone1's village, each 10 us to set up and 11 us a drawn figure, every figure's parts projected again). A seat keeps
// its pick for the rest of the frame while the pointer, the view and the skipped unit stay the same (Godot's
// game.gd caches the hover by pointer and camera). Both seats keep one.
template <typename TResult>
class TEIPickMemo
{
public:
    bool Find(const FEIFigurePick& Pick, uint64 Skip, TResult& Out) const
    {
        if (!Pick.IsValid() || Frame != GFrameCounter || Skip != SkipKey || Pointer != Pick.PointerAt()
            || !View.Equals(Pick.View(), 0.0f)) return false;
        Out = Result;
        return true;
    }
    void Store(const FEIFigurePick& Pick, uint64 Skip, const TResult& Picked)
    {
        if (!Pick.IsValid()) return;
        Frame = GFrameCounter;
        SkipKey = Skip;
        Pointer = Pick.PointerAt();
        View = Pick.View();
        Result = Picked;
    }

private:
    uint64 Frame = MAX_uint64, SkipKey = 0;
    FVector2D Pointer = FVector2D::ZeroVector;
    FMatrix View = FMatrix::Identity;
    TResult Result{};
};
