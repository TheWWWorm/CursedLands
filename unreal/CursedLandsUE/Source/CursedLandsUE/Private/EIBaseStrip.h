#pragma once
// ui/base_strip.gd BaseStrip: the multiplayer base's player strip at the
// window's top right, this computer's player first. A cell is 56 x 80 points
// (the first at x 744, the next ones leftwards) with the player's face (scale
// 0.3, centre y 32), its state line at y 75 and the swap state ("Swap!" our
// offer to that player, "Swap?" its offer to us) at y 90. A left press on
// another player's cell plays on_off.wav and offers that player a swap, or
// withdraws ours to that player. Shown in a village while some other player
// keeps a separate bag (PlayerSwap.can_swap_with); hidden while the camp
// screen is up.
#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SLeafWidget.h"

class AActor;

class SEIBaseStrip : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIBaseStrip) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) {}
	static constexpr float Cell = 56.0f, FirstX = 744.0f, FaceY = 32.0f, FaceScale = 0.3f, TextY = 75.0f;

	struct FCellView
	{
		int64 Owner = 0;
		FString State, Swap;
		FSlateBrush Face;
		TWeakObjectPtr<UObject> FaceLive;  // the face's material, watched (GitHub #197)
		bool bFace = false;
	};
	TArray<FCellView> Cells;
	float K = 1.0f;
	TWeakObjectPtr<UObject> Context;
	int32 Presses = 0;

	// The strip position under a strip-local point (pixels), or -1.
	int32 CellAt(const FVector2D& Local) const;
	// press_cell for strip position I.
	void Press(int32 I);

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Cell * K * float(FMath::Max(1, Cells.Num())), 105.0f * K); }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
};

namespace EIBaseStrip
{
// BaseStrip.wanted, before the camp and movie checks: a co-op session in a
// village where another player can swap with this computer's.
bool Wanted(const UObject* Context);
// BaseStrip.swap_text for another player.
FString SwapText(const UObject* Context, int64 Owner);
}
