#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RHIFeatureLevel.h"
#include "EIOrderMarks.generated.h"

class AEIUnit;
class UMaterialInterface;
class AEIMapActor;
class AEIParticles;
class UProceduralMeshComponent;
class UMaterialInstanceDynamic;
struct FSceneViewProjectionData;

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
	// CL-543: the same pass marks the glow outline's figures (ei::camera::outlineStencil from hover_outline): the
	// body under the seat's pointer (Hovered) and, with the third choice, the selected ones; the outline is drawn
	// only while a figure is marked.
	// The usable object under the pointer (HoveredLever) is marked the same way, and with talk_outline the
	// characters this seat's talk light is on (LitTalk) are marked 3.
	void PresentSelection(const TSet<const AActor*>& Selected, bool bDirect, const AActor* Hovered = nullptr, class AEILever* HoveredLever = nullptr);
	int32 WhiteUnits = 0, OutlinedUnits = 0;
	// The usable object under the local view's pointer outside a village: the seat's own lever pick
	// (FieldPointerLever, the one the Use cursor and the click ask), the same call on every seat.
	static class AEILever* ViewerHoverLever(UWorld& World);
	// The body under the local view's pointer, the other seat-specific part: the host's unit pick (UnitUnderCursor,
	// the leader skipped in mouse look), a guest's HUD pick matched to its replica by entity. Null for none.
	static const AActor* ViewerHover(UWorld& World);
	bool OutlineShown() const;
	// GitHub #341: the outline material is drawn only with shaders for this feature level. A cook that failed it
	// leaves the engine's default material in its place, which a post-process volume spreads over the whole view.
	static bool OutlineDrawable(const UMaterialInterface* Material, ERHIFeatureLevel::Type Level);
	FString OutlinePath = TEXT("/Game/EI/M_EIOutline.M_EIOutline");  // a test points it at a stand-in
	// GitHub #341: the ring is drawn only where it can be. Each frame, after the camera's update (this actor ticks in
	// TG_PostUpdateWork), the marked figures' drawn parts are projected through the local view and merged into
	// ei::camera::outlineBoxes (viewport UV). M_EIOutline, a translucent surface drawn last over everything, is put
	// on one quad per area just past the near plane, padded by the ring's width, so no pixel away from a marked
	// figure runs it and no full-view pass is added. Every figure off the view hides the quads; with no view (no local
	// player or viewport) the whole view is the area. A test passes its own view.
	void UpdateOutlineAreas(const FSceneViewProjectionData* View);
	TArray<FVector4f> OutlineAreas() const { return ShownAreas; }
	int32 OutlineQuadVertices() const;
	// AUD-d9eb09d: the triangles' mesh section writes (only when their vertices change) and clears.
	int32 TriangleWrites = 0, TriangleClears = 0;
	// CL-566: the grid's draw passes when the marks last ticked; equal to the grid's own count when they read the
	// units where this frame draws them.
	int32 GridPassesAtTick = -1;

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
	TArray<FVector> ShownTriangles;  // the vertices in the section now
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> OutlineQuads;  // M_EIOutline over the marked figures' areas (CL-543)
	TWeakObjectPtr<class AEILever> OutlinedLever;  // the object marked now, cleared when the pointer leaves it
	void ShowOutline(bool bAny);
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> OutlineMaterial;
	TArray<TWeakObjectPtr<const AActor>> OutlinedActors;  // this frame's marked figures and object
	bool bOutlineWanted = false;
	TArray<FVector4f> ShownAreas;  // the areas last laid out (viewport UV; an unused one is empty)
	bool bOutlineMissing = false;
	bool bTriangleMaterial = false;
	TWeakObjectPtr<AEIMapActor> Map;
	// OrderMarks._paused_marks: a unit's marks made while paused, replaced by its next order.
	TMap<int64, TArray<int32>> PausedMarks;  // by the unit's UniqueID
	float GroundAt(float X, float Y);
};
