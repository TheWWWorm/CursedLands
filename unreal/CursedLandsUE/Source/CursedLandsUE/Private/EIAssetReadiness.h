#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "EIFormats_asset_readiness.h"
#include "ContentStreaming.h"
#include "Engine/StreamableRenderAsset.h"
#include "ShaderCompiler.h"
#include "PipelineStateCache.h"
#include "ShaderPipelineCache.h"
#include "UObject/UObjectGlobals.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "TextureCompiler.h"
#include "StaticMeshCompiler.h"
#endif

namespace EIAssetReadiness {
struct FObservation {ei::asset_readiness::Snapshot Queues;int32 StreamingGeneration=-1,AssetStreamingGeneration=-1;bool StreamingEnabled=false;};
inline FObservation Observe()
{
 check(IsInGameThread());
 ei::asset_readiness::Snapshot S;
 S.shaders=GShaderCompilingManager?GShaderCompilingManager->GetNumRemainingJobs():-1;
 S.shaderCompiling=GShaderCompilingManager && GShaderCompilingManager->IsCompiling();
#if WITH_EDITOR
 S.textures=FTextureCompilingManager::Get().GetNumRemainingTextures();
 S.assets=FAssetCompilingManager::Get().GetNumRemainingAssets();
 S.staticMeshes=FStaticMeshCompilingManager::Get().GetNumRemainingMeshes();
#endif
 S.asyncLoading=IsAsyncLoading();
 const auto& Streaming=IStreamingManager::Get();
 S.streamingWanted=-1; // The final engine streamer inherits an unimplemented zero counter.
 S.psoPrecompile=PipelineStateCache::GetNumActivePipelinePrecompileTasks();
 S.psoPrecache=int(PipelineStateCache::NumActivePrecacheRequests());
 S.psoCacheRemaining=int(FShaderPipelineCache::NumPrecompilesRemaining());
 FObservation Out;Out.Queues=S; // inherited wanted/ID explicitly unobservable
 Out.StreamingEnabled=Streaming.IsRenderAssetStreamingEnabled(EStreamableRenderAssetType::None);
 return Out;
}
inline TSharedRef<FJsonObject> Capture()
{
 const auto Observation=Observe();const auto& S=Observation.Queues;
 const auto J=MakeShared<FJsonObject>();
 J->SetNumberField(TEXT("schema"),1);J->SetNumberField(TEXT("wall_s"),FPlatformTime::Seconds());J->SetNumberField(TEXT("frame"),double(GFrameCounter));
 J->SetStringField(TEXT("capture_phase"),TEXT("after_timing"));
 J->SetStringField(TEXT("scope"),TEXT("observable_cpu_queues_only"));
 J->SetNumberField(TEXT("shader_jobs"),S.shaders);J->SetBoolField(TEXT("shader_manager_compiling"),S.shaderCompiling);
 J->SetNumberField(TEXT("texture_compilations"),S.textures);J->SetNumberField(TEXT("asset_compilations_total"),S.assets);J->SetNumberField(TEXT("static_mesh_compilations"),S.staticMeshes);
 J->SetBoolField(TEXT("async_loading"),S.asyncLoading);
 J->SetNumberField(TEXT("streaming_wanted_resources"),S.streamingWanted);J->SetNumberField(TEXT("streaming_sample_generation"),Observation.StreamingGeneration);
 J->SetNumberField(TEXT("pso_precompile_tasks"),S.psoPrecompile);J->SetNumberField(TEXT("pso_precache_requests"),S.psoPrecache);J->SetNumberField(TEXT("pso_cache_precompiles_remaining"),S.psoCacheRemaining);
 J->SetBoolField(TEXT("pso_precaching_enabled"),PipelineStateCache::IsPSOPrecachingEnabled());
 J->SetBoolField(TEXT("pso_cache_presence_observed"),false);
 J->SetBoolField(TEXT("observed_counts_known"),S.known());J->SetBoolField(TEXT("observed_queues_idle"),S.observedQueuesIdle());
 J->SetBoolField(TEXT("streaming_sample_can_be_stale"),true);
 J->SetBoolField(TEXT("streaming_wanted_observable"),false);J->SetBoolField(TEXT("streaming_generation_observable"),false);
 J->SetNumberField(TEXT("real_cpu_queue_count"),7);
 J->SetBoolField(TEXT("asset_total_overlaps_texture_and_mesh_counts"),true);
 J->SetBoolField(TEXT("ray_tracing_pso_queue_observed"),false);J->SetBoolField(TEXT("resource_uploads_observed"),false);
 J->SetBoolField(TEXT("gpu_completion_observed"),false);J->SetBoolField(TEXT("blas_queue_observed"),false);
 J->SetBoolField(TEXT("dynamic_mesh_queue_observed"),false);J->SetBoolField(TEXT("import_queue_observed"),false);
 return J;
}
}
