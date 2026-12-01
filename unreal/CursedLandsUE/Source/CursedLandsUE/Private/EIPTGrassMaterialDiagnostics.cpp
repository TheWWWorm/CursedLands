#include "EIPTGrassMaterialDiagnostics.h"
#include "EIGrass.h"
#include "Components/MeshComponent.h"
#include "Dom/JsonObject.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "MaterialShared.h"
#include "RHI.h"

namespace
{
TSharedRef<FJsonObject> EIPTGrassObjectIdentity(const UObject* Object)
{
    auto Row=MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("path"),GetPathNameSafe(Object));
    Row->SetStringField(TEXT("class"),Object?Object->GetClass()->GetPathName():FString());
    return Row;
}

TSharedRef<FJsonObject> EIPTGrassMaterialRow(UMaterialInterface* Material)
{
    auto Row=EIPTGrassObjectIdentity(Material);
    UMaterial* Base=Material->GetMaterial();
    Row->SetObjectField(TEXT("base"),EIPTGrassObjectIdentity(Base));
    const FString Name=Base?Base->GetName():FString();
    Row->SetStringField(TEXT("family"),Name==TEXT("M_EIGrass")?TEXT("procedural_grass"):
        Name==TEXT("M_EIFarGrass")?TEXT("far_grass"):Name==TEXT("M_EICover")?TEXT("biome_cover"):TEXT("grass_actor_other"));
    TArray<TSharedPtr<FJsonValue>> Parents;
    TSet<const UMaterialInterface*> Seen;
    for(UMaterialInterface* Current=Material; Current && !Seen.Contains(Current);)
    {
        Seen.Add(Current);Parents.Add(MakeShared<FJsonValueObject>(EIPTGrassObjectIdentity(Current)));
        auto Instance=Cast<UMaterialInstance>(Current);Current=Instance?Instance->Parent.Get():nullptr;
    }
    Row->SetArrayField(TEXT("parent_chain"),Parents);
    Row->SetBoolField(TEXT("two_sided"),Material->IsTwoSided());
    Row->SetNumberField(TEXT("blend_mode"),int32(Material->GetBlendMode()));
    Row->SetNumberField(TEXT("shading_model_bits"),Material->GetShadingModels().GetShadingModelField());
    Row->SetBoolField(TEXT("two_sided_foliage"),Material->GetShadingModels().HasShadingModel(MSM_TwoSidedFoliage));
    Row->SetBoolField(TEXT("used_with_instanced_static_meshes"),Material->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes));
    Row->SetBoolField(TEXT("base_available"),Base!=nullptr);
    if(Base)Row->SetBoolField(TEXT("base_tangent_space_normal"),Base->bTangentSpaceNormal);
    // Availability is explicit: constants wired into a graph are not exposed
    // scalar parameters and must never be represented as observed zeroes.
    auto Scalars=MakeShared<FJsonObject>();
    for(const TCHAR* NameOfParameter:{TEXT("GroundNormal"),TEXT("Roughness"),TEXT("Specular"),TEXT("LeafGain")})
    {
        float Value=0;const bool Available=Material->GetScalarParameterValue(FHashedMaterialParameterInfo(NameOfParameter),Value);
        auto Parameter=MakeShared<FJsonObject>();Parameter->SetBoolField(TEXT("available"),Available);
        if(Available){Parameter->SetBoolField(TEXT("finite"),FMath::IsFinite(Value));if(FMath::IsFinite(Value))Parameter->SetNumberField(TEXT("value"),Value);}
        Scalars->SetObjectField(NameOfParameter,Parameter);
    }
    Row->SetObjectField(TEXT("scalar_parameters"),Scalars);
    // UE5.8's deprecated feature-level overload always returns NULL. Query the
    // real shader-platform resource; this is readiness, not GPU fallback proof.
    const FMaterialResource* Resource=Material->GetMaterialResource(GMaxRHIShaderPlatform);
    Row->SetBoolField(TEXT("game_thread_resource_available"),Resource!=nullptr);
    if(Resource)
    {
        Row->SetBoolField(TEXT("game_thread_shader_map_available"),Resource->GetGameThreadShaderMap()!=nullptr);
        Row->SetBoolField(TEXT("game_thread_shader_map_complete"),Resource->IsGameThreadShaderMapComplete());
        Row->SetNumberField(TEXT("resource_quality_level"),int32(Resource->GetQualityLevel()));
    }
    return Row;
}
}

void EIPTGrassMaterialDiagnostics::Append(UWorld* World,FJsonObject& Out)
{
    check(IsInGameThread());
    auto Report=MakeShared<FJsonObject>();
    Report->SetStringField(TEXT("scope"),TEXT("bound CPU material declarations and game-thread readiness; not GPU shading"));
    Report->SetBoolField(TEXT("read_only"),true);
    Report->SetBoolField(TEXT("actual_gpu_material_evaluation_observed"),false);
    Report->SetBoolField(TEXT("render_thread_fallback_observed"),false);
    Report->SetBoolField(TEXT("world_available"),World!=nullptr);
    Report->SetNumberField(TEXT("shader_platform"),int32(GMaxRHIShaderPlatform));
    auto CVars=MakeShared<FJsonObject>();
    for(const TCHAR* Name:{TEXT("r.SampledLighting.Indirect.BackfaceLighting"),TEXT("r.SampledLighting.Debug.PathTracing.BackfaceLighting"),TEXT("r.Substrate"),TEXT("r.MaterialQualityLevel")})
    {
        const IConsoleVariable* Variable=IConsoleManager::Get().FindConsoleVariable(Name);
        auto Value=MakeShared<FJsonObject>();Value->SetBoolField(TEXT("available"),Variable!=nullptr);
        if(Variable)Value->SetStringField(TEXT("value"),Variable->GetString());
        CVars->SetObjectField(Name,Value);
    }
    Report->SetObjectField(TEXT("cvars"),CVars);
    TArray<TSharedPtr<FJsonValue>> Materials,Bindings;
    TMap<UMaterialInterface*,int32> Indices;
    int32 ActorCount=0,ComponentCount=0;
    if(World)for(TActorIterator<AEIGrass> It(World);It;++It)
    {
        ++ActorCount;TInlineComponentArray<UMeshComponent*> Components;It->GetComponents(Components);
        for(UMeshComponent* Component:Components)
        {
            ++ComponentCount;
            for(int32 Slot=0;Slot<Component->GetNumMaterials();++Slot)
            {
                UMaterialInterface* Material=Component->GetMaterial(Slot);
                auto Binding=MakeShared<FJsonObject>();
                Binding->SetStringField(TEXT("actor"),It->GetPathName());
                Binding->SetStringField(TEXT("component"),Component->GetPathName());
                Binding->SetNumberField(TEXT("slot"),Slot);
                Binding->SetBoolField(TEXT("material_available"),Material!=nullptr);
                if(Material)
                {
                    int32* Existing=Indices.Find(Material);
                    if(!Existing){const int32 Index=Materials.Num();Indices.Add(Material,Index);Materials.Add(MakeShared<FJsonValueObject>(EIPTGrassMaterialRow(Material)));Existing=Indices.Find(Material);}
                    Binding->SetNumberField(TEXT("material_index"),*Existing);
                }
                Bindings.Add(MakeShared<FJsonValueObject>(Binding));
            }
        }
    }
    Report->SetNumberField(TEXT("actor_count"),ActorCount);Report->SetNumberField(TEXT("component_count"),ComponentCount);
    Report->SetNumberField(TEXT("material_count"),Materials.Num());
    Report->SetArrayField(TEXT("materials"),Materials);Report->SetArrayField(TEXT("bindings"),Bindings);
    Out.SetObjectField(TEXT("grass_material_diagnostics"),Report);
}
