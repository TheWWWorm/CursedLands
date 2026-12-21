#pragma once

#include "CoreMinimal.h"
#include "Engine/LocalPlayer.h"
#include "EILocalPlayer.generated.h"

// The game's local player (Config/DefaultEngine.ini LocalPlayerClassName). Its views stop at the original's far plane:
// 100 m of view depth, 260 m with gfx_far_view (ei::gfx::FarClip / FarView, Godot's camera.far = Gfx.far_clip()).
// Without it nothing was culled behind the fog and the whole map was drawn (GitHub #184). The engine culls against
// that plane (FSceneView::SetupViewFrustum); a primitive that reaches past it is still drawn whole, into the fog.
// -EINoFarCull leaves the engine's unbounded view, the behaviour before, for the check's control run.
UCLASS()
class CURSEDLANDSUE_API UEILocalPlayer : public ULocalPlayer
{
	GENERATED_BODY()

public:
	virtual FString GetGameLoginOptions() const override;
	virtual bool CalcSceneViewInitOptions(struct FSceneViewInitOptions& ViewInitOptions, FViewport* Viewport,
		class FViewElementDrawer* ViewDrawer = nullptr, int32 StereoViewIndex = INDEX_NONE) override;

	// The far plane the views use, in centimetres; 0 when unbounded.
	static float FarPlaneCm();
	// view_far_plane_cm and whether points 50, 150 and 300 m straight ahead are in the view's culling frustum.
	static void ViewFields(const class FSceneView& View, class FJsonObject& Out);
	// The same for the first player's current view, when it has one.
	static void ViewFields(UWorld* World, class FJsonObject& Out);
};
