#include "EIArenaSurround.h"
#include "EIFormats_arena_surround.h"
#include "EIMapActor.h"
#include "EIGameData.h"
#include "EIUnrealConvert.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "MeshCardBuild.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

FEIArenaSurround::~FEIArenaSurround(){Retire();}
void FEIArenaSurround::Retire(){if(auto A=Actor.Get())A->Destroy();Actor.Reset();Mesh.Reset();SourceMap.Reset();VertexCount=IndexCount=Extent=0;bAtlasBound=false;}
bool FEIArenaSurround::IsVisualOnly()const
{
    const auto C=Mesh.Get();
    return C&&C->GetCollisionEnabled()==ECollisionEnabled::NoCollision&&!C->CanEverAffectNavigation()&&!C->CastShadow&&C->RuntimeVirtualTextures.IsEmpty();
}
bool FEIArenaSurround::AffectsIndirectLighting()const{auto C=Mesh.Get();return C&&C->bAffectDynamicIndirectLighting;}
void FEIArenaSurround::SetAffectsIndirectLighting(bool Enabled){if(auto C=Mesh.Get())C->SetAffectDynamicIndirectLighting(Enabled);}
int32 FEIArenaSurround::LumenCardCount()const{auto C=Mesh.Get();auto Built=C?C->GetStaticMesh():nullptr;auto Data=Built?Built->GetRenderData():nullptr;auto Cards=Data&&Data->LODResources.Num()>0?Data->LODResources[0].CardRepresentationData:nullptr;return Cards?Cards->MeshCardsBuildData.CardBuildData.Num():0;}
bool FEIArenaSurround::HasLumenCards()const{return LumenCardCount()>0;}
bool FEIArenaSurround::HasSourceGeometry()const
{
    auto C=Mesh.Get();auto Built=C?C->GetStaticMesh():nullptr;auto Data=Built?Built->GetRenderData():nullptr;
    if(!Data||Data->LODResources.Num()!=1||!Built->bAllowCPUAccess)return false;
    const auto& LOD=Data->LODResources[0];const auto Source=ei::arena::snowSurround(Extent==192);
    const int32 NumVertices=LOD.GetNumVertices();
    if(NumVertices!=int32(Source.vertices.size())||LOD.IndexBuffer.GetNumIndices()!=uint32(Source.indices.size()))return false;
    TMap<FVector3f,int32> Expected;for(int32 I=0;I<int32(Source.vertices.size());++I){const auto Position=EIUnreal::Pos(Source.vertices[I]);if(Expected.Contains(Position))return false;Expected.Add(Position,I);}
    TArray<int32> Ordinals;Ordinals.SetNum(NumVertices);
    for(int32 I=0;I<NumVertices;++I){
        auto Found=Expected.Find(LOD.VertexBuffers.PositionVertexBuffer.VertexPosition(I));if(!Found)return false;Ordinals[I]=*Found;
        if(!LOD.VertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(I).Equals(FVector3f::UpVector,.005f)||!LOD.VertexBuffers.StaticMeshVertexBuffer.GetVertexUV(I,0).IsNearlyZero(.00001f))return false;
    }
    // Mesh optimization may reorder vertices and faces. Compare the complete
    // oriented triangle multiset after mapping positions back to source IDs.
    auto Face=[](uint32 A,uint32 B,uint32 D){if(B<A&&B<D){auto T=A;A=B;B=D;D=T;}else if(D<A&&D<B){auto T=A;A=D;D=B;B=T;}return (uint64(A)<<32)|(uint64(B)<<16)|D;};
    TMap<uint64,int32> Faces;for(size_t I=0;I<Source.indices.size();I+=3)++Faces.FindOrAdd(Face(Source.indices[I],Source.indices[I+2],Source.indices[I+1]));
    const auto Indices=LOD.IndexBuffer.GetArrayView();
    for(int32 I=0;I<int32(Indices.Num());I+=3){if(Indices[I]>=uint32(Ordinals.Num())||Indices[I+1]>=uint32(Ordinals.Num())||Indices[I+2]>=uint32(Ordinals.Num()))return false;auto Count=Faces.Find(Face(Ordinals[Indices[I]],Ordinals[Indices[I+1]],Ordinals[Indices[I+2]]));if(!Count||--*Count<0)return false;}
    for(const auto& Pair:Faces)if(Pair.Value)return false;return true;
}
bool FEIArenaSurround::HasRayTracingGeometry()const{auto C=Mesh.Get();auto Built=C?C->GetStaticMesh():nullptr;auto Data=Built?Built->GetRenderData():nullptr;if(Data&&Data->RayTracingProxy)for(const auto& LOD:Data->RayTracingProxy->LODs)if(LOD.RayTracingGeometry)return true;return false;}
bool FEIArenaSurround::Bind(AActor* Owner,AEIMapActor* Map,bool Overview)
{
    if(!Owner||!Owner->GetWorld()||Owner->GetWorld()->bIsTearingDown||!Map||!Map->bArenaCoordinates)return false;
    auto Land=Map->GetTerrainMaterial();if(!Land)return false;
    // The Tex parameter is always the original packed atlas, even when the
    // optional painted terrain-surface path is disabled. Never use a flat
    // fallback: a missing source atlas/material is a visible setup failure.
    auto Atlas=Cast<UTexture2D>(Land->K2_GetTextureParameterValue(TEXT("Tex")));
    auto Base=UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIArenaSurround.M_EIArenaSurround"));
    if(!Atlas||!Base){bAtlasBound=false;return false;}
    const int32 Wanted=Overview?192:64;
    if(!Actor.IsValid()||Extent!=Wanted)
    {
        // Full editor build supplies the Lumen card representation absent
        // from fast runtime meshes. The assets contain only authored source
        // geometry; all archive atlas/material binding remains runtime-local.
        auto Built=LoadObject<UStaticMesh>(nullptr,*FString::Printf(TEXT("/Game/EI/SM_EIArenaSurround%d.SM_EIArenaSurround%d"),Wanted,Wanted));
        auto Data=Built?Built->GetRenderData():nullptr;auto Cards=Data&&Data->LODResources.Num()>0?Data->LODResources[0].CardRepresentationData:nullptr;
        if(!Cards||Cards->MeshCardsBuildData.CardBuildData.IsEmpty()){UE_LOG(LogTemp,Error,TEXT("Missing authored arena surround Lumen cards: run EIImport -EIArenaMeshes"));Retire();return false;}
        Retire();FActorSpawnParameters Params;Params.Owner=Owner;Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto A=Owner->GetWorld()->SpawnActor<AActor>(AActor::StaticClass(),FTransform::Identity,Params);if(!A)return false;
        Actor=A;auto C=NewObject<UStaticMeshComponent>(A,TEXT("ArenaSnowSurround"));C->SetMobility(EComponentMobility::Movable);A->SetRootComponent(C);A->AddInstanceComponent(C);
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);C->SetCanEverAffectNavigation(false);C->SetGenerateOverlapEvents(false);C->SetCastShadow(false);C->SetReceivesDecals(false);C->bAffectDistanceFieldLighting=true;C->bAffectDynamicIndirectLighting=true;
        C->RegisterComponent();Mesh=C;
        C->SetStaticMesh(Built);
        VertexCount=int32(Data->LODResources[0].GetNumVertices());IndexCount=int32(Data->LODResources[0].IndexBuffer.GetNumIndices());Extent=Wanted;
    }
    auto C=Mesh.Get();if(!C)return false;
    if(SourceMap.Get()!=Map||!bAtlasBound)
    {
        auto Material=UMaterialInstanceDynamic::Create(Base,Actor.Get());Material->CopyParameterOverrides(Land);Material->SetTextureParameterValue(TEXT("Tex"),Atlas);C->SetMaterial(0,Material);SourceMap=Map;bAtlasBound=true;
    }
    // Native mirrored coordinates are explicit; no shared Map::Find/global
    // terrain-coordinate contract changes. Overview covers the complete3x3.
    Actor->SetActorLocation(Overview?FVector::ZeroVector:Map->GetActorLocation());
    Actor->SetActorHiddenInGame(false);return IsVisualOnly();
}
