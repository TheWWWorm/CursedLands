#pragma once
// shader_warmup.gd and shader_compilation_screen.gd on Unreal's own machinery. Godot
// draws zero-area copies of every material under a cover because GL and RD compile at
// the first draw. Here the cook bundles the recorded pipelines (r.ShaderPipelineCache,
// tools/harness/record_pso.py) and components precache theirs: the cover keeps the
// world from drawing until both queues are empty, then stays over the first drawn
// frames, whose ray-tracing pipeline still links on the render thread.
#include "CoreMinimal.h"
class UWorld;
class FJsonObject;
namespace EIShaderWarmup {
void WorldBegan(UWorld* World);
// A frame the player saw: the longest ones go to the play log with their time.
void NoteFrame(float ElapsedSeconds,float Ms);
bool Active();
// Release the driver's minimum zone hold. Pending shader work still finishes normally.
void ReleaseZoneHold();
void Fields(FJsonObject& Out);
}
