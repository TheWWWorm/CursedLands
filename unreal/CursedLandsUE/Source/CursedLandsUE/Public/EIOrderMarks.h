#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIOrderMarks.generated.h"

class AEIUnit;
class AEIMapActor;
class AEIParticles;
class UProceduralMeshComponent;

// _send_motion_notice's content: the dots' mode, a ring or a cross, the dots and the target (EI metres, z up).
struct FEIOrderNotice
{
	int32 DotsMode = 0;
	bool bCross = false;
	TArray<FVector> Ticks;
	FVector Target = FVector::ZeroVector;
};

// OrderMarks (game/order_marks.gd): option select_type's green triangle under
// the selected units (SelectionType 1; 0 draws them white, AEIUnit::Tick) and
// option show_path's marks of an order (DrawPath): the ghost's path dots 0x2039
// and the target's green ring 0x203a or red cross 0x203b (AEIParticles).
UCLASS()
class CURSEDLANDSUE_API AEIOrderMarks : public AActor
{
	GENERATED_BODY()

public:
	AEIOrderMarks();

	// The play world's marks, if any.
	static AEIOrderMarks* Find(const UObject* WorldContext);
	// OrderMarks._show for one of the player's units ordered to `At` (Unreal
	// centimetres; preview_order_path): Mode an ei::marks::Mode, ReachCm < 0 for
	// a move, else the action's reach (attack, follow, use, cast). The route is
	// the navmesh's from the unit; nothing with show_path off.
	// Spell: a cast's code (its require_trace decides the ray), bSpellOnUnit: it takes the unit at At (AUD-c78e0fa).
	void ShowOrder(AEIUnit* Unit, const FVector& At, int32 Mode, float ReachCm, const FString& Spell = FString(), bool bSpellOnUnit = false);
	// The marks ShowOrder would make, without the show_path test (a guest's order: its own option decides).
	bool BuildOrder(AEIUnit* Unit, const FVector& At, int32 Mode, float ReachCm, FEIOrderNotice& Out, const FString& Spell = FString(),
		bool bSpellOnUnit = false);
	int32 RayBlockedNotices = 0;  // notices whose reach a blocked action ray refused (AUD-c78e0fa)
	// The dots and the ring or cross of a notice; the effect ids (path first when there are dots).
	static TArray<int32> PresentOrder(AEIParticles& Fx, const FEIOrderNotice& N, bool* bPath = nullptr, bool* bTarget = nullptr);
	// OrderMarks._show: the unit's previous marks of this pause go first, and while paused the new ones are kept
	// for the next order (CL-352: the host's marks and a guest's order paths, each seat keying its own units).
	// Returns the marks made; Replaced counts the old marks removed.
	static TArray<int32> ShowReplacing(AEIParticles& Fx, TMap<int64, TArray<int32>>& Paused, int64 Key, bool bPaused,
		const FEIOrderNotice& N, int32* Replaced = nullptr, bool* bPath = nullptr, bool* bTarget = nullptr);

	virtual void Tick(float DeltaSeconds) override;

	// The local view's selection, the one seat-specific part (CL-212): the host's AEIUnit flags, a co-op
	// guest's HUD selection matched to its replicas by entity. With whether the view is in direct control.
	static void ViewerSelection(UWorld& World, TSet<const AActor*>& Out, bool& bDirect);
	// One rule for every seat: a selected living unit's figure is drawn white under either select_type
	// (CWorldClient::Select 0x566030 -> SetLit 0x51c9e0, GH-273) when selection_glow allows it, re-applied every
	// frame (parts can be rebuilt); select_type 1 adds the green triangle (0x56afe0) under the shown ones.
	void PresentSelection(const TSet<const AActor*>& Selected, bool bDirect);
	int32 WhiteUnits = 0;

	// Smoke: orders shown, path dot effects and their dots, rings and crosses,
	// the units the triangle was last drawn under, the last order ("mode cross dots").
	int32 Orders = 0, PathMarks = 0, PathDots = 0, Rings = 0, Crosses = 0, TriangleUnits = 0, PausedReplaced = 0;
	FString LastOrder;

	// GH-269: the surface a unit stands on, metres EI: the terrain, or a walkable deck (a bridge) within 1.5 m of
	// its feet (FeetZ); a unit under a bridge keeps the ground below it. The selection triangle sits on it.
	float StandGroundAt(float X, float Y, float FeetZ);

private:
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProceduralMeshComponent> Triangles;
	TWeakObjectPtr<AEIMapActor> Map;
	// OrderMarks._paused_marks: a unit's marks made while paused, replaced by its next order.
	TMap<int64, TArray<int32>> PausedMarks;  // by the unit's UniqueID
	float GroundAt(float X, float Y);
};
