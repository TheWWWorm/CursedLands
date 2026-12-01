#pragma once
#include "CoreMinimal.h"
class UWorld;class AActor;class URuntimeVirtualTexture;class ARuntimeVirtualTextureVolume;
namespace EIGroundVolumeSpawn {
// Configure the stationary projection at spawn, never move its registered root.
ARuntimeVirtualTextureVolume* Spawn(UWorld* World,AActor* Owner,const FTransform& Bounds,URuntimeVirtualTexture* Texture);
}
