#pragma once

#include "CoreMinimal.h"

class FJsonObject;
namespace ei { struct Vec3; }

// Interactive NvRTX indirect lighting. Mode values match the renderer:
// 0 Lumen, 1 ReSTIR GI, 2 ReSTIR PT, 3 real-time path tracing.
namespace EIRenderLighting
{
bool Supported();
// The package carries NvRTX's RTXDI sampled lighting (whatever the GPU): the credits.
bool BuiltIn();
bool CommandLineOwnsMode();
const TCHAR* SelectionBlock();  // a translatable reason, or nullptr
int32 EffectiveMode();
// The sampled mode this session will run in: the map chooses materials before the saved
// mode is applied. It changes nothing.
bool PlansSampledLighting();
// What a refresh of a running world goes by. Until the process has drawn sampled lighting the saved mode may
// not be applied yet (the menu builds its island first): the plan. After that the applied mode, so a preset
// previewed as Off is Off while the saved one still says otherwise.
bool DrawsSampledLighting();
// The figure part's stand-in for a zero stored normal: see ei::fig::TracedZeroNormal. Flora (nafl templates) stands
// upright under every lighting; -EICrown=side lays it down as the remake's tracer does, for a comparison.
ei::Vec3 FigureZeroNormal(bool bFlora = false);
bool ApplyPlayerMode(int32 Mode);
void ApplySavedMode();
void Fields(FJsonObject& Out);
}
