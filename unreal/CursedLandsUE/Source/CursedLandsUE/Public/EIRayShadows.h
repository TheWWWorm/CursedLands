#pragma once

#include "CoreMinimal.h"
#include "EIFormats_gfx.h"
#include "GameFramework/Actor.h"
#include "EIRayShadows.generated.h"

class UPointLightComponent;

// The remake's ray traced lighting tier (rt_shadows, rt_gi and the Ray traced
// water reflections; scene_raytrace.gd, water_reflection.gd) on the engine's
// own ray tracing. The sun's soft shadow takes the solar disc
// (ei::gfx::RaySunHalfAngle) but stays on its virtual shadow map, since the
// engine's traced sun shadow does not reach translucent receivers and left
// the water lit under cliffs; up to 7 point lights (ei::gfx::ShadowBudget, the
// rules of local_lighting.gd) trace theirs, at least 4 cm across, including the
// hero and spell lights that otherwise cast none, while every other light keeps
// its shadow map. Unreal has no shadow opacity to fade: while a light changes
// state, a twin in its old state stands at the same place and the two share its
// energy, I (1 - s) + I s V, which is Godot's opacity blend I (1 - s + s V).
// Lumen lights its reflection hits and the water's front layer gets Lumen's
// mirror reflections (EIApplyRayTracedLighting). Play mode under Lumen and the
// sampled modes; -EINoRT turns the tier off.
UCLASS()
class CURSEDLANDSUE_API AEIRayShadows : public AActor
{
	GENERATED_BODY()

public:
	AEIRayShadows();
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	static AEIRayShadows* Find(const UObject* WorldContext);

	// Read-only opt-in snapshot: actual table membership, not inferred flags.
	bool SelectionForDiagnostics(const UPointLightComponent* Light, bool& PreviousShadows, float& PreviousRadius) const;
	int32 Traced() const { return Chosen.Num(); }
	// The sampled direct pass traces every light it gathers, including lights without a cast flag.
	static void SetBaseShadows(UPointLightComponent& Light, bool bCast);
	// local_lighting.gd _sync_lava: a lava light that left its bank (reassigned to another, or no longer chosen) gives
	// up its shadow at once (_forget_shadow), and while retired (fading out at its old bank, or an inactive slot) it is
	// no shadow candidate (the d.active gate). AUD-ba7f906: retiring lava lights took the fire slots.
	static void Forget(const UObject* WorldContext, UPointLightComponent* Light);
	static void SetRetired(UPointLightComponent* Light, bool bRetired);
	static bool IsRetired(const UPointLightComponent* Light);
	bool TracesShadows() const { return bTracedShadows; }
	int32 Candidates = 0, Changes = 0, Selections = 0;
	bool bSun = false;

private:
	struct FSaved
	{
		// The light's budget id, released when the component is gone (AUD-02c19d4: its id kept a slot until it faded).
		int64 Id = -1;
		bool bShadows = false;
		float SourceRadius = 0;
		TObjectPtr<UPointLightComponent> Twin = nullptr;
		// Other code writes a light's intensity every frame. Base is the last value it wrote, Written the last share of it from here.
		float Base = 0, Written = -1;
		// CL-164/165: a script light (CreatePointLight) sits in its flames, often inside a brazier bowl. While it
		// holds a shadow it stands Lift cm higher, at LiftedAt; bSampled is its own sampled-lighting flag.
		bool bScript = false, bSampled = false;
		float Lift = 0;
		FVector LiftedAt = FVector::ZeroVector;
	};
	void LiftScriptLight(UPointLightComponent* L, FSaved& Saved);
public:
	// Play log (CL-164/165): chosen script lights, and how many of them stand lifted above their flames.
	int32 ScriptShadows(int32& Lifted) const;
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEIRayShadowsDestroyedLightTest;
	friend class FEIRayShadowsRetiredLavaTest;
	friend class FEIRayShadowsScriptTwinTest;
#endif
	void Scan(UWorld* World);
	void ApplyShares();
	void Release(UPointLightComponent* L, FSaved& Saved);
	void ShowTwin(UPointLightComponent* L, FSaved& Saved, float Energy);
	void DropTwin(FSaved& Saved);
	void Retune(bool bTraced);
	TMap<TWeakObjectPtr<UPointLightComponent>, FSaved> Chosen;
	TMap<int64, TWeakObjectPtr<UPointLightComponent>> ById;
	ei::gfx::ShadowBudget Budget;
	float Wait = 0;
	bool bTuned = false, bTracedShadows = true;
};
