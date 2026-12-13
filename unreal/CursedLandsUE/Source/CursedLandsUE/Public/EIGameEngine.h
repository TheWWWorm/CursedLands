#pragma once

#include "CoreMinimal.h"
#include "Engine/GameEngine.h"
#include "EIFormats_stepcost.h"
#include "EIGameEngine.generated.h"

// AUD-f89ab3a (owner, Q-67): a slow frame holding two or more 55 ms logic ticks is played as whole world steps
// (ei::play::worldSteps, world.gd _advance), so every system finishes each tick before the next starts, as in
// Godot and at one tick a frame. Before, each system caught up on its own inside the frame (the hostility
// ticks all at once, a unit's thinks before its strike planning, the frame-end clock in every think), and a
// slow machine fought differently (first strikes 0.4 s later in melee, 8 s later at range). The authority's
// game world only (a guest draws the host's facts); presentation runs on each step as Godot's does.
UCLASS()
class CURSEDLANDSUE_API UEIGameEngine : public UGameEngine
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaSeconds, bool bIdleMode) override;
	// The world to split, or null (none, paused, a guest, no simulation clock).
	static UWorld* SteppedWorld(UGameInstance* Instance);
	// Plays the frame's steps before the last on World, at most MaxEarly (CL-553: ei::play::FrameGenerationEarlySteps
	// while DLSS frame generation runs); returns the last step's undilated seconds.
	static float RunEarlySteps(UWorld& World, float DeltaSeconds, int32& OutSteps, int32 MaxEarly = MAX_int32);
	int32 FramesSplit = 0, StepsRun = 0;
	// CL-557: the whole frame's real seconds (Tick's DeltaSeconds). In a split frame FApp::GetDeltaTime holds the last
	// step's slice, so the frame rate shown and the 30 s pace line read this; 0 before the first frame.
	static float FrameSeconds;
	// FrameSeconds, or the application's delta outside this engine (the editor).
	static float ShownFrameSeconds();
	// Real time at the end of the current simulation slice, for replicated motion.
	static double MotionTime(const UWorld* World);
	// CL-557: what an early world step costs, and whether the early steps are held back for it (ei::play::StepCostGuard).
	static ei::play::StepCostGuard StepCost;
};
