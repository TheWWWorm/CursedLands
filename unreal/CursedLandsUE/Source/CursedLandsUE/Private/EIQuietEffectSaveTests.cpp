#if WITH_DEV_AUTOMATION_TESTS
// AUD-cdcb969: an equipment's automatic cast marks its effect's expiry warning off, but a save rebuilt the effect's
// sound row with the restore's flag, so after loading it warned as a manual cast. The unit's quiet effects are saved
// and their replay stays quiet; a manual effect still warns.
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIQuietEffectSaveTest, "CursedLands.Campaign.Save.AutomaticEffectStaysQuiet",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIQuietEffectSaveTest::RunTest(const FString& Parameters)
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
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	if (!TestTrue(TEXT("authority and spells"), Mode && Spells)) return false;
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
	for (const bool bAutomatic : {true, false})
	{
		From->Buffs.clear();
		From->BuffShown.Reset();
		From->BuffQuiet.Reset();
		ei::spells::Buff B;
		B.ticks = 100;
		From->Buffs["prot_fire"] = B;
		From->BuffShown.Add(TEXT("prot_fire"), {TEXT("prot_fire"), 1.0f});
		if (bAutomatic) From->BuffQuiet.Add(TEXT("prot_fire"));
		FEISavedUnit Saved;
		From->SaveState(Saved);
		Spells->EffectSounds.Reset();
		Into->RestoreState(Saved);
		const auto* Row = Spells->EffectSounds.FindByPredicate([Into](const auto& E) { return E.Unit.Get() == Into && E.Code == TEXT("prot_fire"); });
		if (!TestNotNull(TEXT("the loaded effect's sound row"), Row)) continue;
		if (bAutomatic)
			TestFalse(TEXT("an automatic cast's effect stays without its warning (before: it warned after loading)"), Row->bWarn);
		else
			TestTrue(TEXT("a manual cast's effect still warns"), Row->bWarn);
	}
	return !HasAnyErrors();
}
#endif
