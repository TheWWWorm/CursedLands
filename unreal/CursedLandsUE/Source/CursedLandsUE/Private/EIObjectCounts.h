#pragma once

#include "CoreMinimal.h"

class FJsonObject;

// The menu driver's "report objects:<label>": what a screen holds at this moment, for growth over time
// (issue 159: the multiplayer character screen's memory). Fields <label>_objects (every UObject), _textures,
// _targets (render targets), _materials (dynamic instances), _captures, _figures, _meshes (mesh components),
// _mb (the process's physical memory).
namespace EIObjectCounts
{
void Record(FJsonObject& Report, const FString& Label);
}
