#if WITH_DEV_AUTOMATION_TESTS
// AUD-8018328: a unit's save took the actor's location, which the grid draws up to a tick behind its position, so two
// saves within one logic tick could store different places. The save takes the logic position (unit.gd pos).
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUnitLogicPositionSaveTest, "CursedLands.Campaign.Save.LogicPositionNotDrawnFrame",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIUnitLogicPositionSaveTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen()) { Game = Context.World()->GetGameInstance(); Data = Open; break; }
	if (!TestTrue(TEXT("game instance with an open campaign"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	if (!TestNotNull(TEXT("authority"), Mode)) return false;
	Mode->Map = World->SpawnActor<AEIMapActor>();
	FEIUnitSpawn Spawn;
	Spawn.Prototype = TEXT("Human Hero");
	Spawn.Template = Data->UnitStats(Spawn.Prototype).Figure;
	Spawn.Texture = TEXT("default0");
	Spawn.Location = FVector(1000.0, -1000.0, 0.0);
	AEIUnit* From = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
	Spawn.Location = FVector(1400.0, -1000.0, 0.0);
	AEIUnit* Into = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
	if (!TestTrue(TEXT("two units"), From && Into)) return false;
	const FVector Drawn = From->GetActorLocation();
	const FVector Logic = Drawn + FVector(37.0, -12.0, 0.0);  // the grid's step ahead of the drawn frame
	From->SetLogicSpot(Logic);
	From->NoteLogicDrawn(Drawn);
	if (!TestTrue(TEXT("the unit's logic position leads its drawn frame"), From->LogicLocation().Equals(Logic, 0.01))) return false;
	FEISavedUnit Saved;
	From->SaveState(Saved);
	TestTrue(TEXT("the save keeps the logic position (before: the drawn frame)"), Saved.Location.Equals(Logic, 0.01));
	// Anything that moved the actor since the last draw wins, as LogicLocation reads it (a SetCP).
	const FVector Moved = Drawn + FVector(0.0, 300.0, 0.0);
	From->SetActorLocation(Moved);
	FEISavedUnit Again;
	From->SaveState(Again);
	TestTrue(TEXT("a moved actor saves where it was moved"), Again.Location.Equals(Moved, 0.01));
	return !HasAnyErrors();
}
#endif
