#pragma once
#include "CoreMinimal.h"
class APostProcessVolume;
class UWorld;
struct FPostProcessSettings;

namespace EIDisplayTransform {
inline constexpr float CalibrationBiasEV = 10.0f;
inline constexpr float MenuPathTracingExposureEV = 0.65f;
// Inputs are actual renderer state, not a saved request on unsupported hardware.
bool SampledGradeMode(int32 EffectiveMode);
bool TracedOutput(int32 EffectiveMode, bool ProgressiveView, bool ProgressiveRequested);
// Absolute calibrated exposure; repeating this operation never accumulates EV.
void Apply(FPostProcessSettings& Settings, bool Traced, bool KeepEngineCurve);
// Explicit pure-state boundary also exercised by the isolated native fixture.
void ApplyToOwnedVolumes(UWorld* World, bool Traced, bool KeepEngineCurve, bool SampledGrade = false);
void Initialize(APostProcessVolume* Post);
// A world whose view brings its own display curve (Arena's Filmic camera, AUD-2375367): its owned volumes keep the
// conventional display there, without the AgX curve, the sampled grade or the PT exposure under that curve
// (before: a saved sampled mode chained AgX and Filmic on one frame). Refreshes the world's volumes.
void OwnCurve(UWorld* World);
void Refresh(UWorld* World);
}
