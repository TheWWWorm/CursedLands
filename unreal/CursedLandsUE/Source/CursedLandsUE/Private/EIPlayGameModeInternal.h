#pragma once
// AEIPlayGameMode's parts (EIPlayGameMode*.cpp) share these: the log category and the helpers more than one
// part uses.
#include "EICoopZoneAhead.h"
#include "EIWorldPresentation.h"
#include "EICoopGuest.h"
#include "EICoopSessionCharacter.h"
#include "EICoopSessionIdentity.h"
#include "EILmp.h"
#include "EIDeathNotice.h"
#include "EIShaderWarmup.h"
#include "EIGraphicsSettings.h"
#include "EIRulesProfiles.h"
#include "EIMods.h"
#include "EIScriptIdentity.h"
#include "EIFormats_walk_timestamps.h"
#include "HAL/PlatformTime.h"
#include "CoreGlobals.h"
#include "Containers/Ticker.h"
#include "Misc/DateTime.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonValue.h"
#include "EIBaseVillageStory.h"
#include "EICampaignDriver.h"
#include "EICheckpointRunner.h"
#include "EIGameplayCheck.h"
#include "EIPTVisualSmoke.h"
#include "Framework/Application/SlateApplication.h"

#include "EIAudioSubsystem.h"
#include "EIMusicSubsystem.h"
#include "EIHostilitySubsystem.h"
#include "EIScriptSubsystem.h"
#include "EIFormats_training.h"
class AEIUnit;
class UEISaveGame;
// AUD-4f0cc02: a zone NPC that is a companion this arrival deploys (ei::training::mercLeftWithParty); the arrival
// retires it from the script start, the id lookup and the restore alike (EIPlayGameModeSaves.cpp).
bool EIMercLeftWithParty(const AEIUnit& U, const UEISaveGame& Save, const FString& Zone);
class AEIMapActor;
// A stored or saved zone's layout on its freshly loaded map, before its units spawn: the saved diplomacy and the
// save's AddMob files in their order, the quest units placed between them where the save had them (CL-324). Without
// a save only the quest units. Returns how many added files loaded. StartPlay and a held base (GitHub #314) share it.
int32 EIRestoreStoredLayout(AEIMapActor& Map, const UEISaveGame* Save);
// The zone's own records an arrival retires from the script start (AUD-4f0cc02): a companion that left with the party,
// a record no longer present, a hire, a living pet. StartPlay and a held base (GitHub #314) share it.
TArray<AEIUnit*> EIRetiringOnArrival(const TArray<AEIUnit*>& Npcs, const UEISaveGame& Save, const FString& Zone);
class AEIPlayerController;
// AUD-ce15ed6: the host seat's units after its party records, as Godot's my_units appends the controlled non-roster
// ones: restored AddUnitUnderControl units, mercenaries and living pets (not a guest's). BindPlayerController and the
// in-place RedeployParty both rebuild the roster through it (a rebuilt roster lost the pets from numbered selection).
void EIAddControlledMembers(const TArray<TObjectPtr<AEIUnit>>& Units, AEIPlayerController& PC);
class UEICampaignSubsystem;
// AUD-8fe6f65 (Session.saved_play_clock / restore_play_clock): the field speed and the tactical pause go into a save and
// come back from it when the clock is the players' (single player, or co-op with the shared clock on: ClockOn); a
// co-op game without it saves and loads normal speed, running. Before, only a standalone world wrote or read them.
void EIWriteSavedClock(const AEIPlayGameMode& Mode, const UEICampaignSubsystem& Campaign, UEISaveGame& Save);
void EIRestoreSavedClock(AEIPlayGameMode& Mode, UEICampaignSubsystem& Campaign, const UEISaveGame& Save);
// PAR-acd7acc: the first player's armed zone exit into a save, and back on its load (applied by EIApplySavedExit
// once the first player controller exists).
void EIWriteSavedExit(const AEIPlayGameMode& Mode, UEISaveGame& Save);
void EIRestoreSavedExit(AEIPlayGameMode& Mode, const UEISaveGame& Save);
void EIApplySavedExit(AEIPlayGameMode& Mode);
#include "EIFormats_mobimport.h"
#include "EIScript.h"
#include "EIBriefings.h"
#include "EIMessageBox.h"
#include "EIUnrealConvert.h"
#include "Engine/DamageEvents.h"

#include "AIController.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "Dom/JsonObject.h"
#include "EICameraPawn.h"
#include "NavigationInvokerComponent.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIFormats_campaignprofile.h"
#include "EIGameMode.h"
#include "Engine/GameViewportClient.h"
#include "EIDaylightSubsystem.h"
#include "Camera/CameraComponent.h"
#include "EIHUD.h"
#include "EISkyDome.h"
#include "EILever.h"
#include "EILoadingScreen.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIUnitFog.h"
#include "EIGrass.h"
#include "EIWaterfalls.h"
#include "EIWaterMist.h"
#include "EIAmbientLife.h"
#include "EIGroundMarks.h"
#include "EILocalPlayer.h"
#include "EIParticles.h"
#include "EISpells.h"
#include "EIPortraits.h"
#include "EIRainSnow.h"
#include "EITornadoes.h"
#include "EICoopSessionSubsystem.h"
#include "EILightning.h"
#include "ShaderCompiler.h"
#include "RenderTimer.h"
#include "RHI.h"
#include "Misc/App.h"
#include "EICameraShake.h"
#include "EIWindSubsystem.h"
#include "EIPlayerController.h"
#include "EIPlayGameState.h"
#include "EIQuestBird.h"
#include "EIQuestLights.h"
#include "EIOrderMarks.h"
#include "EIBenchmark.h"
#include "EIHeroLights.h"
#include "EIRayShadows.h"
#include "EIMissile.h"
#include "EISeveredLimb.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIUnitMovement.h"
#include "EIText.h"
#include "EICampaignSubsystem.h"
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "EISaveGame.h"
#include "EITraps.h"
#include "Perception/AISightTargetInterface.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Sight.h"
#include "NavMesh/RecastNavMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "EISaveScreens.h"
#include "EITravelMap.h"

DECLARE_LOG_CATEGORY_EXTERN(LogEIPlay, Log, All);

// Load profile (load_unit_*_ms): the game thread's time in SpawnUnitIn's parts.
struct FEIUnitSpawnTimes
{
	double ActorMs = 0.0, StatsMs = 0.0, GearMs = 0.0, RestMs = 0.0;
};
extern FEIUnitSpawnTimes GUnitSpawnTimes;

// Load audit LDP: zone travel, loads and returns are full level opens; the engine's teardown of the old world and its
// garbage collection ran before StartPlay with no span. PreLoadMap marks the departure; the GC delegates add the
// collections between it and StartPlay.
struct FEITravelClock
{
	double Departed = 0.0;
	double GcStarted = 0.0;
	double GcMs = 0.0;
	double ToStartMs = -1.0;  // the last arrival's span, -1 before any departure was seen
	double ArrivalGcMs = 0.0;
};
FEITravelClock& TravelClock();

// EIPlayGameModeProbes.cpp
void RequestPlaySmokeScreenshot(const FString& Name, bool bShowUI, bool bAddSuffix);
// EIPlayGameMode.cpp
ei::daylight::Zone TravelZoneRecord(const UObject* Context, const FString& Id);
void ArrivalMapAndMob(const ei::daylight::Zone& Target, const UEISaveGame& Trip, FString& Map, FString& Mob);
