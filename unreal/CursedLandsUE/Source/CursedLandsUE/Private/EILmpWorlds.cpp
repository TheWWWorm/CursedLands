#include "EILmpWorlds.h"
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameModeInternal.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIWorldPresentation.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"

namespace
{
TSet<TWeakObjectPtr<UWorld>>& Held()
{
	static TSet<TWeakObjectPtr<UWorld>> Worlds;
	return Worlds;
}
}

// The mode's zone fields and its units, as StartPlay sets them for a new zone.
struct FEILmpWorldBuild
{
	static bool Zone(AEIPlayGameMode& Mode, const FString& Root, const ei::daylight::Zone& Record, FString& Error)
	{
		Mode.CurrentZone = UTF8_TO_TCHAR(Record.id.c_str());
		Mode.CurrentMap = UTF8_TO_TCHAR(ei::daylight::zoneMap(Record, 0.0f).c_str());
		Mode.CurrentMob = UTF8_TO_TCHAR(Record.mob.c_str());
		Mode.Map = EIWorldPresentation::SpawnCampaignMap(*Mode.GetWorld(), EINavQuery::BuildsRecast(&Mode));
		if (!Mode.Map || !Mode.Map->LoadMap(Root, Mode.CurrentMap, Mode.CurrentMob, false, false, Error))
		{
			if (Error.IsEmpty()) Error = TEXT("map load failed");
			return false;
		}
		Mode.Map->PlaceQuestUnits();
		UEIGridNav* Nav = UEIGridNav::Get(&Mode);
		if (Nav) Nav->BeginBuild();
		for (int32 I = 0; I < Mode.Map->UnitSpawns.Num(); ++I)
			if (AEIUnit* U = Mode.SpawnUnit(Mode.Map->UnitSpawns[I], false)) U->SpawnIndex = I;
		if (Nav) Nav->FinishBuild();
		return true;
	}
	static const FString& MapName(const AEIPlayGameMode& Mode) { return Mode.CurrentMap; }
};

namespace EILmpWorlds
{
bool IsSubWorld(const UWorld* World)
{
	return World && Held().Contains(TWeakObjectPtr<UWorld>(const_cast<UWorld*>(World)));
}

AEIPlayGameMode* ModeOf(UWorld* World)
{
	return World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
}

bool DeploySpot(AEIPlayGameMode& Mode, int32 Entrance, FVector& Out)
{
	if (!Mode.Map) return false;
	const ei::daylight::Zone Record = TravelZoneRecord(&Mode, Mode.CurrentZone);
	const FVector2D Size = Mode.Map->SizeEI();
	if (!Record.found || Size.X <= 0.0) return false;
	const ei::Vec2 C = ei::daylight::deployCentre(Record, FMath::Max(1, Entrance), float(Size.X), float(Size.Y));
	Out = FVector(C.x * 100.0f, -C.y * 100.0f, Mode.Map->HeightAtEI(C.x, C.y) * 100.0f);
	return true;
}

UWorld* Create(UGameInstance& Game, const FString& Zone, FString& Error)
{
	UEIGameDataSubsystem* Data = Game.GetSubsystem<UEIGameDataSubsystem>();
	if (!GEngine || !Data || !Data->IsOpen())
	{
		Error = TEXT("no open game data");
		return nullptr;
	}
	// Physics for the units' movement and traces; no audio, hit proxies, effects or Recast (EIGridNav steers).
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true).CreateFXSystem(false)
		.ShouldSimulatePhysics(false).SetTransactional(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!World)
	{
		Error = TEXT("world creation failed");
		return nullptr;
	}
	// Appended after the player's: first-context lookups keep finding the player's world. No viewport, and no
	// owning game instance, so the engine's travel and local-player paths never reach it.
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);
	World->SetGameInstance(&Game);
	World->SetShouldTick(false);
	Held().Add(World);
	UWorld* Built = World;
	ON_SCOPE_EXIT
	{
		if (!Built) Release(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode?EILmpSubWorld=1"), TRAVEL_Absolute);
	if (!World->SetGameMode(URL))
	{
		Error = TEXT("no campaign authority");
		return Built = nullptr;
	}
	World->InitializeActorsForPlay(URL);
	AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	if (!Mode)
	{
		Error = TEXT("no campaign authority");
		return Built = nullptr;
	}
	// The mode itself never begins play: its tick (autosave, travel, smokes, screens) stays off. Everything
	// spawned from here on begins play as it spawns, and its world subsystems tick with this world.
	World->SetBegunPlay(true);
	const ei::daylight::Zone Record = TravelZoneRecord(Mode, Zone);
	if (!Record.found)
	{
		Error = FString::Printf(TEXT("no zone %s"), *Zone);
		return Built = nullptr;
	}
	if (!FEILmpWorldBuild::Zone(*Mode, Data->CampaignRoot(), Record, Error)) return Built = nullptr;
	TArray<AEIUnit*> Npcs;
	for (AEIUnit* U : Mode->Units)
		if (U && !U->bPlayerUnit) Npcs.Add(U);
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Mode);
	if (!Script || !Script->Start(Mode->Map, Npcs, {}))
	{
		Error = TEXT("zone script did not start");
		return Built = nullptr;
	}
	// One session.state across LmpTravel's contexts: the held zone's script runs on the session's world's
	// campaign variables, so a quest a party plays alone here is the base's quest (CL-402). Its first tick
	// starts the script, after this.
	if (UWorld* Session = Game.GetWorld(); Session && Session != World)
		Script->ShareCampaignVars(UEIScriptSubsystem::Get(Session));
	// The zone's own record: quests share their maps (z3q1 and z3q3 are both zone3obr), and their exits differ.
	if (UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(Mode))
	{
		Day->ZoneId = Zone;
		Day->Start(FEILmpWorldBuild::MapName(*Mode));
	}
	return Built;
}

void Step(UWorld& World, float DeltaSeconds)
{
	if (!IsSubWorld(&World)) return;
	// EIAbsence's steps: each tick function runs once a frame counter; no frame drains the scene in between.
	++GFrameCounter;
	World.Tick(LEVELTICK_All, DeltaSeconds);
	if (GFrameCounter % 32 == 0) FlushRenderingCommands();
}

void Release(UWorld*& World)
{
	if (!World) return;
	Held().Remove(World);
	World->EndPlay(EEndPlayReason::Quit);
	World->DestroyWorld(false);
	if (GEngine) GEngine->DestroyWorldContext(World);
	World->RemoveFromRoot();
	World = nullptr;
}
}
