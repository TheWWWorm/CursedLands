#pragma once
#include "CoreMinimal.h"
class AActor;
class UWorld;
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
Scene Spawn(AActor& Owner, AEIMapActor& Map, const FString& MapName);
// ParticleFx.setup_zone: the fire and heat haze of each burning TORCH in Mob, at its light's position.
void SpawnTorchFires(AEIParticles& Particles, const AEIMapActor& Map, const ei::Mob& Mob);
// AEIMapActor::AddMob and the added torches' fire, the same on the host and a guest (ONE-torch-fire); the map's
// first added object, INDEX_NONE for a file added before.
int32 AddMob(AEIMapActor& Map, const FString& File, ei::Mob& Out);
}
