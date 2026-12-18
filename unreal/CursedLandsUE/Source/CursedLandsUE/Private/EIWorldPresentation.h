#pragma once
#include "CoreMinimal.h"
class AActor;
class UWorld;
enum class EEIMobLoad : uint8;
class AEIMapActor;
class AEIParticles;
class AEIRainSnow;
class AEITornadoes;
class AEIQuestLights;
namespace ei { class Mob; }
namespace EIWorldPresentation {
// Both peers construct the same scene. Only authority-owned environmental
// state is simulated; a client feeds those actors its accepted network state.
struct Scene {
    AEIParticles* Particles = nullptr;
    AEIRainSnow* Rain = nullptr;
    AEITornadoes* Tornadoes = nullptr;
    AEIQuestLights* QuestLights = nullptr;
    TArray<TWeakObjectPtr<AActor>> Actors;
};
// Campaign lighting is local to the viewport. Set up the environment before
// map import and activate the renderer once the world has a viewport.
FString SpawnCampaignEnvironment(UWorld& World);
struct PathTracingSettings { int32 Samples = 0, Bounces = 0, Denoise = 0; };
PathTracingSettings ActivateCampaignRenderer(UWorld& World, const FString& Mode);
AEIMapActor* SpawnCampaignMap(UWorld& World, bool BuildNavigation);
bool CampaignMapReady(const AEIMapActor& Map, FString& Error);
Scene Spawn(AActor& Owner, AEIMapActor& Map, const FString& MapName);
// ParticleFx.setup_zone: the fire and heat haze of each burning TORCH in Mob, at its light's position: where its
// object stands now, none for a removed one (AUD-99f648e); the map moves and puts out both with the object.
void SpawnTorchFires(AEIParticles& Particles, AEIMapActor& Map, const ei::Mob& Mob);
// AEIMapActor::AddMob and the added torches' fire, the same on the host and a guest (ONE-torch-fire); the map's
// first added object, INDEX_NONE for a file added before.
int32 AddMob(AEIMapActor& Map, const FString& File, ei::Mob& Out, EEIMobLoad LoadMode = {});
}
