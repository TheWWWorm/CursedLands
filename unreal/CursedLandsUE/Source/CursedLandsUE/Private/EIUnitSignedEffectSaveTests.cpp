#if WITH_DEV_AUTOMATION_TESTS
// AUD-c8400f1: a unit's save dropped every effect whose counter was 0 or below, though the effect is still present
// until the next countdown (the original decrements, then tests the signed result). The save keeps it as it stands.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUnitSignedEffectSaveTest, "CursedLands.Campaign.Save.SignedEffectCounterKept",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIUnitSignedEffectSaveTest::RunTest(const FString& Parameters)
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
	for (const int32 Ticks : {0, -1, TNumericLimits<int32>::Min(), 1})
	{
		From->Buffs.clear();
		ei::spells::Buff B;
		B.ticks = Ticks;
		B.noCast = true;
		From->Buffs["feeblemind"] = B;
		FEISavedUnit Saved;
		From->SaveState(Saved);
		const FEISavedEffect* E = Saved.Effects.FindByPredicate([](const FEISavedEffect& X) { return X.Name == TEXT("feeblemind"); });
		TestTrue(FString::Printf(TEXT("saved at %d (before: dropped at 0 and below)"), Ticks), E && E->Ticks == Ticks);
		Into->RestoreState(Saved);
		const auto It = Into->Buffs.find("feeblemind");
		TestTrue(FString::Printf(TEXT("restored at %d"), Ticks), It != Into->Buffs.end() && It->second.ticks == Ticks);
	}
	return !HasAnyErrors();
}
#endif
