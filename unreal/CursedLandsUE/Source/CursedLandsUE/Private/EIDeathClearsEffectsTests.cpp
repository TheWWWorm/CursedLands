#if WITH_DEV_AUTOMATION_TESTS
// PAR-3dbcd8e: the original ends every effect a unit carries when it dies (decompile 0x553ac0's dead branch calls
// MapObject::ClearEffects, 0x50f5b0; rebuild combat_actions.cpp:277), and the scale and maximum follow. The port kept
// them ticking on the corpse until they ran out: an invisible corpse stayed faded, a Strength corpse kept its larger
// maximum, and the rows were saved with it.
#include "EIFormats_spells.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDeathClearsEffectsTest, "CursedLands.Campaign.Spells.DeathClearsEffects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDeathClearsEffectsTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };

	AEIUnit* U = World->SpawnActor<AEIUnit>();
	if (!TestNotNull(TEXT("unit"), U)) return false;
	U->Stats.MaxHP = U->HP = 100.0f;
	auto& Strength = U->Buffs["strength"];
	Strength.ticks = 500;
	Strength.hpMul = 1.5f;
	U->Buffs["invisible"].ticks = 500;
	U->RefreshBuffs();
	if (!TestEqual(TEXT("Strength raises the maximum (the fixture is meaningful)"), U->Stats.MaxHP, 150.0f)) return false;
	if (!TestEqual(TEXT("an invisible unit is faded"), ei::spells::figureStealth(U->Buffs), 0.5f)) return false;

	U->Kill();
	TestFalse(TEXT("dead"), U->IsAlive());
	// Before: both effects stayed on the corpse for their 500 ticks.
	TestTrue(TEXT("every effect ends with the death"), U->Buffs.empty());
	TestEqual(TEXT("the corpse is not faded"), ei::spells::figureStealth(U->Buffs), 0.0f);
	TestEqual(TEXT("the maximum loses Strength's factor"), U->Stats.MaxHP, 100.0f);
	FEISavedUnit Row;
	U->SaveState(Row);
	TestEqual(TEXT("no effect is saved with the corpse"), Row.Effects.Num(), 0);
	return !HasAnyErrors();
}
#endif
