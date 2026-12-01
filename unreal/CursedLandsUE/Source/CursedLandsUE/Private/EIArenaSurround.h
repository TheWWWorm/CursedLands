#pragma once
#include "CoreMinimal.h"

class AEIMapActor;
class AActor;
class UStaticMeshComponent;
// World-owned visual continuation only. No collision/nav/marks/RVT writes.
// One holder belongs to one arena world's State, never a global lease/cache.
class FEIArenaSurround
{
public:
    ~FEIArenaSurround();
    bool Bind(AActor* Owner, AEIMapActor* Map, bool Overview);
    void Retire();
    bool IsVisualOnly() const;
    bool AffectsIndirectLighting() const;
    void SetAffectsIndirectLighting(bool Enabled);
    bool HasLumenCards() const;
    int32 LumenCardCount() const;
    bool HasSourceGeometry() const;
    bool HasRayTracingGeometry() const;
    int32 VertexCount=0,IndexCount=0,Extent=0;
    bool bAtlasBound=false;
private:
    TWeakObjectPtr<AActor> Actor;
    TWeakObjectPtr<UStaticMeshComponent> Mesh;
    TWeakObjectPtr<AEIMapActor> SourceMap;
};
