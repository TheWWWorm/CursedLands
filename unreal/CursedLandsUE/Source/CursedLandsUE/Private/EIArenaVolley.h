#pragma once
#include "CoreMinimal.h"
#include "EIFormats.h"
#include "EIFormats_arena_ui.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"
#include <vector>
class AEIArenaGameMode;
class UTexture2D;

// ArenaResultVolley: when a player's health falls, native fire-bolt particles fly from the fighters
// to the name in the standings, and the loss rises beside it. Presentation only: no combat casts,
// damage events, saved unit references or delayed health loss. The particles run on a flat plane of
// 64 px per metre on the screen, the same emitters as a combat missile, in real time.
class SEIArenaVolley : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaVolley) {} SLATE_ARGUMENT(AEIArenaGameMode*, Mode) SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	// Pixels of the viewport. Target follows the name while the standings move.
	void Present(const TArray<FVector2D>& Starts, TFunction<bool(FVector2D&)> Target, int32 Damage, bool bFriendly, float HudK, const FVector2D& View);
	void Clear();
	// View: the viewport's pixels now. The flat plane keeps 64 px per metre from the top left at any size
	// (arena_result_volley.gd _fit on resized), so a resize leaves the particles where they are and the
	// followed row is read and painted in the same pixels (AUD-301e49a: they were painted against the size
	// saved at Present).
	void Advance(float Real, const FVector2D& View);
	// Where a point of the plane is painted in a widget of local size Local.
	FVector2D PaintedAt(const FVector2D& Metres, const FVector2D& Local) const;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const override;
	int32 Launches = 0, StarsSpawned = 0;
	int32 LiveParticles() const;
	int32 Flights() const { return int32(Missiles.size()); }
	int32 Popups() const { return Numbers.Num(); }
	// A bolt in flight: where it is on the plane (metres), for tests.
	bool FlightAt(int32 Index, FVector2D& Metres) const;

private:
	// Each result's own row (arena_result_volley.gd: the target travels with its event). AUD-bbd78d6: one shared
	// Follow sent every pending and flying bolt to the last result's row when two boards finished together.
	using FTarget = TSharedPtr<TFunction<bool(FVector2D&)>>;
	struct FEvent { float Left = 0; FVector2D Start = FVector2D::ZeroVector; float Size = 0; FTarget Target; };
	struct FMissile { ei::fx::Emitter E; ei::arena::ui::VolleyPoint At; float Size = 0; int32 Ticks = 0; FTarget Target; };
	struct FPopup { int32 Number = 0; bool bFriendly = false; float Age = 0; FVector2D At = FVector2D::ZeroVector; };
	struct FArt { TStrongObjectPtr<UTexture2D> Texture; FSlateBrush Brush; };
	const FArt* ArtFor(const ei::fx::Emitter& E) const;
	void Tick55();
	TWeakObjectPtr<AEIArenaGameMode> Mode;
	TArray<FEvent> Events;
	std::vector<FMissile> Missiles;
	std::vector<ei::fx::Emitter> Fading;
	TArray<FPopup> Numbers;
	FVector2D ViewPixels = FVector2D::ZeroVector;
	float Accumulator = 0, Tail = 0;
	uint32 Seed = 0x2a51;
	mutable TMap<FString, TUniquePtr<FArt>> Art;
};
