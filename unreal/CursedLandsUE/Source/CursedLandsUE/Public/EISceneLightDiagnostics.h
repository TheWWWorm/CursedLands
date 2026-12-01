#pragma once
class UWorld;
class FJsonObject;
// Opt-in game-thread snapshot only. Does not cache, allocate engine objects,
// change lights/cvars, recapture sky, read GPU data or flush rendering.
namespace EISceneLightDiagnostics {
void Fields(UWorld* World,FJsonObject& Out);
}
