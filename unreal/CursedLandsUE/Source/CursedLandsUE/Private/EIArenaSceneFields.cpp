#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIDaylightSubsystem.h"
#include "EISkyDome.h"
#include "EIRenderLighting.h"
#include "Dom/JsonObject.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "HAL/IConsoleManager.h"

void AEIArenaGameMode::SceneFields(FJsonObject& Out)const
{
    EIRenderLighting::Fields(Out);
    // Report the actual renderer projection origin, including Unreal's
    // orthographic near-plane correction, rather than the nominal actor pose.
    bool Projected=false;float ViewHeight=-1;
    if(auto PC=GetWorld()->GetFirstPlayerController())if(auto Player=PC->GetLocalPlayer())if(Player->ViewportClient&&Player->ViewportClient->Viewport){
        FSceneViewProjectionData Projection;
        Projected=Player->GetProjectionData(Player->ViewportClient->Viewport,Projection);
        if(Projected)ViewHeight=float(Projection.ViewOrigin.Z);
        FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Player->ViewportClient->Viewport,GetWorld()->Scene,Player->ViewportClient->EngineShowFlags).SetRealtimeUpdate(true));
        FVector Location;FRotator Rotation;
        if(const FSceneView* View=Player->CalcSceneView(&Family,Location,Rotation,Player->ViewportClient->Viewport)){
            const auto& Post=View->FinalPostProcessSettings;
            Out.SetBoolField(TEXT("arena_final_postprocess"),true);
            Out.SetNumberField(TEXT("arena_final_lumen_ao"),Post.LumenAmbientOcclusionIntensity);
            Out.SetNumberField(TEXT("arena_final_tone"),Post.ToneCurveAmount);
            Out.SetNumberField(TEXT("arena_final_gi_method"),int32(Post.DynamicGlobalIlluminationMethod));
            Out.SetNumberField(TEXT("arena_final_reflection_method"),int32(Post.ReflectionMethod));
            Out.SetBoolField(TEXT("arena_final_path_tracing"),Family.EngineShowFlags.PathTracing);
        }
    }
    Out.SetBoolField(TEXT("arena_projection_valid"),Projected);
    Out.SetNumberField(TEXT("arena_projection_height_cm"),ViewHeight);
    if(ArenaCamera)if(const auto Camera=ArenaCamera->GetCameraComponent()){
        Out.SetBoolField(TEXT("arena_camera_ao_override"),Camera->PostProcessSettings.bOverride_LumenAmbientOcclusionIntensity);
        Out.SetNumberField(TEXT("arena_camera_ao"),Camera->PostProcessSettings.LumenAmbientOcclusionIntensity);
        bool bFilmic=false;
        for(const FWeightedBlendable& Blend:Camera->PostProcessSettings.WeightedBlendables.Array)bFilmic|=Blend.Object&&Blend.Object->GetName()==TEXT("M_EIArenaFilmic");
        Out.SetBoolField(TEXT("arena_filmic_blendable"),bFilmic);
    }
    if(const auto CVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO"))){
        Out.SetNumberField(TEXT("arena_global_short_ao"),CVar->GetInt());
        Out.SetNumberField(TEXT("arena_global_short_ao_flags"),uint32(CVar->GetFlags()));
    }
    const auto Day=UEIDaylightSubsystem::Get(this);
    Out.SetBoolField(TEXT("arena_scene_source"),Day&&Day->HasSceneOverride()&&Day->IsRunning());
    Out.SetBoolField(TEXT("arena_scene_flat_sky"),Day&&Day->SkyDome.IsValid()&&Day->SkyDome->HasFlatBackground());
    Out.SetBoolField(TEXT("arena_scene_clouds"),Day&&(Day->bClouds||Day->Clouds.IsValid()));
    Out.SetNumberField(TEXT("arena_scene_fog_start"),Day?Day->FogStartM:-1);
    // CL-576: the figures' raster light (MPC_EIArena Fill) and the lighting mode it was decided under.
    Out.SetBoolField(TEXT("arena_figures_raster_lit"),Day&&Day->FiguresRasterLit);
    Out.SetNumberField(TEXT("arena_lighting_mode"),EIRenderLighting::EffectiveMode());
    Out.SetNumberField(TEXT("arena_scene_fog_end"),Day?Day->FogEndM:-1);
    auto Colour=[&Out](const TCHAR* Name,float R,float G,float B){TArray<TSharedPtr<FJsonValue>> Values;for(float V:{R,G,B})Values.Add(MakeShared<FJsonValueNumber>(V));Out.SetArrayField(Name,Values);};
    if(Day){Colour(TEXT("arena_scene_sun"),Day->SunColor.r,Day->SunColor.g,Day->SunColor.b);Colour(TEXT("arena_scene_shade"),Day->AmbientColor.r,Day->AmbientColor.g,Day->AmbientColor.b);Colour(TEXT("arena_scene_fog"),Day->FogColor[0],Day->FogColor[1],Day->FogColor[2]);}
    const auto S=Arena?Arena->Surround.Get():nullptr;
    Out.SetBoolField(TEXT("arena_surround_atlas"),S&&S->bAtlasBound);
    Out.SetBoolField(TEXT("arena_surround_gi"),S&&S->AffectsIndirectLighting());
    Out.SetBoolField(TEXT("arena_surround_lumen_cards"),S&&S->HasLumenCards());
    Out.SetNumberField(TEXT("arena_surround_lumen_card_count"),S?S->LumenCardCount():0);
    Out.SetBoolField(TEXT("arena_surround_source_geometry"),S&&S->HasSourceGeometry());
    Out.SetBoolField(TEXT("arena_surround_ray_geometry"),S&&S->HasRayTracingGeometry());
    Out.SetBoolField(TEXT("arena_surround_visual_only"),S&&S->IsVisualOnly());
    Out.SetNumberField(TEXT("arena_surround_extent"),S?S->Extent:0);
    Out.SetNumberField(TEXT("arena_surround_vertices"),S?S->VertexCount:0);
    Out.SetNumberField(TEXT("arena_surround_indices"),S?S->IndexCount:0);
}
