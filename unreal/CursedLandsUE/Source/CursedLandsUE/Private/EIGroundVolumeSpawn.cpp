#include "EIGroundVolumeSpawn.h"
#include "Engine/World.h"
#include "VT/RuntimeVirtualTextureVolume.h"
#include "Components/RuntimeVirtualTextureComponent.h"
namespace EIGroundVolumeSpawn {
ARuntimeVirtualTextureVolume* Spawn(UWorld* World,AActor* Owner,const FTransform& Bounds,URuntimeVirtualTexture* Texture) {
    if(!World || !Owner || Owner->GetWorld()!=World || !Texture)return nullptr;
    FActorSpawnParameters Parameters;Parameters.Owner=Owner;
    // Preserve the caller's exact unit-box projection independently of the
    // class root's default scale; no post-registration transform is needed.
    Parameters.TransformScaleMethod=ESpawnActorScaleMethod::OverrideRootScale;
    auto Volume=World->SpawnActor<ARuntimeVirtualTextureVolume>(ARuntimeVirtualTextureVolume::StaticClass(),Bounds,Parameters);
    if(Volume)Volume->VirtualTextureComponent->SetVirtualTexture(Texture);
    return Volume;
}
}
