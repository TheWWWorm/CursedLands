#pragma once

class UWorld;
class FJsonObject;

namespace EIPTGrassMaterialDiagnostics
{
// Opt-in, game-thread capture only. Declared bindings/readiness are not GPU
// shading observations. Does not load assets, compile materials or mutate CVars.
void Append(UWorld* World, FJsonObject& Out);
}
