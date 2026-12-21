#if WITH_DEV_AUTOMATION_TESTS
// PAR-4dc5180: SaveState writes the maximum health with the strength / weakness factor in it. A trip (and a co-op
// snapshot of a player's own hero) dropped the record's effects but kept that maximum, so the arriving hero, with no
// effect left to take it off again, kept Strength's +50% (or Weakness's loss) for good. Dropping the effects now
// takes their factor off the maximum (EISavedEffects::Drop, every site that ends a record's effects).
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EISavedEffects.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDroppedEffectsMaxHpTest, "CursedLands.Campaign.Travel.DroppedEffectsLeaveTheMaximum",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDroppedEffectsMaxHpTest::RunTest(const FString& Parameters)
{
	// The rule alone: a record of maximum 300 under a x1.5 effect drops it and keeps 200; dropping again changes nothing.
	{
		FEISavedUnit Row;
		Row.MaxHP = 300.0f;
		FEISavedEffect Strength;
		Strength.Name = TEXT("strength");
		Strength.HpMul = 1.5f;
		Strength.Ticks = 1000;
		Row.Effects.Add(Strength);
		EISavedEffects::Drop(Row);
		TestTrue(TEXT("the effect's factor leaves the maximum"), FMath::IsNearlyEqual(Row.MaxHP, 200.0f, 0.01f));
		TestEqual(TEXT("and the effects are gone"), Row.Effects.Num(), 0);
		EISavedEffects::Drop(Row);
		TestTrue(TEXT("a second drop keeps the maximum"), FMath::IsNearlyEqual(Row.MaxHP, 200.0f, 0.01f));

		// A scripted attribute changes the base before the stock multiplier.
		Row.MaxHP = 375.f;
		Row.MaxHPBeforeScript = 300.f;
		Row.MaxMana = 15.f;
		Row.MaxManaBeforeScript = 0.f;
		Row.Effects.Add(Strength);
		EISavedEffects::Drop(Row);
		TestTrue(TEXT("both contributions leave together"), FMath::IsNearlyEqual(Row.MaxHP, 200.f, 0.01f));
		TestEqual(TEXT("the saved script limit is consumed"), Row.MaxHPBeforeScript, 0.f);
		TestEqual(TEXT("zero mana before a spell is a real limit"), Row.MaxMana, 0.f);
		TestEqual(TEXT("the mana override is consumed"), Row.MaxManaBeforeScript, -1.f);
		EISavedEffects::Drop(Row);
		TestTrue(TEXT("no effect remains to apply twice"), FMath::IsNearlyEqual(Row.MaxHP, 200.f, 0.01f));
	}

	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* W = Context.World(); W && W->GetGameInstance())
			{
				GI = W->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
	const auto Stats = Data->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	const auto Hero = [&]() -> AEIUnit*
	{
		auto* Unit = World->SpawnActor<AEIUnit>();
		if (!Unit) return nullptr;
		Unit->Prototype = TEXT("Human Hero");
		Unit->bPlayerUnit = true;
		Unit->ApplyStats(Stats);
		FEIUnitSpawn Look;
		Look.Prototype = Unit->Prototype;
		Look.Template = Stats.Figure;
		Look.Complexion = Stats.Complexion;
		return Unit->SetupGear(Look) ? Unit : nullptr;
	};
	// CL-893. The controller has already paid for the spell. A temporary loss of capacity
	// can stop recovery, but cannot spend current mana on a pulse, a resize or a reload.
	{
		auto* Unit = Hero();
		if (!TestNotNull(TEXT("hero with a reduced mana limit"), Unit)) return false;
		Unit->Stats.MaxMana = Unit->Mana = 80.f;
		Unit->ScriptBaseMana = Unit->Stats.MaxMana;
		Unit->ScriptMana = -15.f;
		Unit->SetManaLimit(80.f);
		FEISavedUnit Row;
		Unit->SaveState(Row);
		TestEqual(TEXT("the checkpoint keeps the normal limit"), Row.MaxManaBeforeScript, 80.f);
		TestEqual(TEXT("the checkpoint also keeps the reduced limit"), Row.MaxMana, 65.f);
		Unit->RegenPulse(ei::play::RegenSeconds);
		TestEqual(TEXT("no pulse drains the excess"), Unit->Mana, 80.f);
		auto* Loaded = Hero();
		if (!TestNotNull(TEXT("hero after loading"), Loaded)) return false;
		Loaded->RestoreState(Row);
		TestEqual(TEXT("save keeps the amount above the temporary cap"), Loaded->Mana, 80.f);
		TestEqual(TEXT("save keeps the temporary cap"), Loaded->Stats.MaxMana, 65.f);
		Row.Mana = 9999.f;
		Loaded->RestoreState(Row);
		TestEqual(TEXT("a penalty cannot authorize more than the original capacity"), Loaded->Mana, 80.f);
		EISavedEffects::Drop(Row);
		auto* Plain = Hero();
		if (!TestNotNull(TEXT("a fresh hero with an ordinary save"), Plain)) return false;
		Plain->RestoreState(Row);
		TestEqual(TEXT("ordinary saves still clamp invalid excess"), Plain->Mana, Plain->Stats.MaxMana);

		Unit->TotalExperience = 5000.f;
		Unit->bKeyedPools = true;
		Unit->Stats.Dex = 20.f;
		const float Base = ei::play::experiencePool(Unit->TotalExperience, Unit->Stats.Dex, Unit->Stats.ManaPerk, true);
		Unit->Mana = Base;
		Unit->ResizeKeyedPools();
		TestEqual(TEXT("the reduced keyed maximum"), Unit->Stats.MaxMana, Base - 15.f);
		TestEqual(TEXT("a keyed resize keeps current mana"), Unit->Mana, Base);
		Unit->Mana = Base - 2.f;
		Unit->RefreshExperiencePools();
		TestEqual(TEXT("an experience refresh neither spends nor restores mana"), Unit->Mana, Base - 2.f);
		Unit->Mana = 1.f;
		Unit->Stats.ManaRegen = 5.f;
		Unit->RegenPulse(ei::play::RegenSeconds);
		TestEqual(TEXT("ordinary regeneration stops at the reduced maximum"), Unit->Mana, Base - 15.f);
	}

	for (const float Factor : {1.5f, 0.5f})
	{
		const FString Name = Factor > 1.0f ? TEXT("strength") : TEXT("weakness");
		AEIUnit* Before = Hero();
		if (!TestNotNull(*(Name + TEXT(": a hero")), Before)) return false;
		const float Own = Before->Stats.MaxHP;
		ei::spells::Buff B;
		B.hpMul = Factor;
		B.ticks = 1000;
		ei::spells::restoreBuffCopy(Before->Buffs, TCHAR_TO_UTF8(*Name), B);
		Before->RefreshBuffs();
		if (!TestTrue(*(Name + TEXT(": the effect changes the maximum")), FMath::IsNearlyEqual(Before->Stats.MaxHP, Own * Factor, 0.01f)))
			return false;
		// The trip: the hero's record arrives without its effects.
		FEISavedUnit Row;
		Before->SaveState(Row);
		AEIPlayGameMode::ArrivalPartyRecord(Row);
		TestEqual(*(Name + TEXT(": the effect stays behind")), Row.Effects.Num(), 0);
		TestTrue(*(Name + TEXT(": the record's maximum is the hero's own")), FMath::IsNearlyEqual(Row.MaxHP, Own, 0.01f));
		AEIUnit* After = Hero();
		if (!TestNotNull(*(Name + TEXT(": the arriving hero")), After)) return false;
		After->RestoreState(Row);
		TestTrue(*(Name + TEXT(": the hero arrives with its own maximum (before: the effect's, for good)")),
			FMath::IsNearlyEqual(After->Stats.MaxHP, Own, 0.01f));
		TestTrue(*(Name + TEXT(": health within it")), After->HP <= After->Stats.MaxHP + 0.01f);
	}
	return !HasAnyErrors();
}

// PAR-ea95b6a: a party member arrives in a zone with full mana (game.exe deploys the stored party through
// CUnitServer::SetStats 0x552f40, which sets HP and mana to their maxima); before, it arrived with what it left with.
// A member redeployed from its record (ReturningPartyRecord, single player and co-op Q-44) still keeps its mana.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArrivalFillsManaTest, "CursedLands.Campaign.Travel.ArrivalFillsMana",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArrivalFillsManaTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* W = Context.World(); W && W->GetGameInstance())
			{
				GI = W->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
	const auto Stats = Data->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	const auto Hero = [&]() -> AEIUnit*
	{
		auto* Unit = World->SpawnActor<AEIUnit>();
		if (!Unit) return nullptr;
		Unit->Prototype = TEXT("Human Hero");
		Unit->bPlayerUnit = true;
		Unit->ApplyStats(Stats);
		FEIUnitSpawn Look;
		Look.Prototype = Unit->Prototype;
		Look.Template = Stats.Figure;
		Look.Complexion = Stats.Complexion;
		return Unit->SetupGear(Look) ? Unit : nullptr;
	};
	AEIUnit* Before = Hero();
	if (!TestNotNull(TEXT("a hero"), Before)) return false;
	if (!TestTrue(TEXT("the hero has mana"), Before->Stats.MaxMana > 1.0f)) return false;
	const float Quarter = Before->Stats.MaxMana * 0.25f;
	Before->Mana = Quarter;
	FEISavedUnit Left;
	Before->SaveState(Left);
	// A zone arrival: full mana.
	FEISavedUnit Arriving = Left;
	AEIPlayGameMode::ArrivalPartyRecord(Arriving);
	AEIUnit* After = Hero();
	if (!TestNotNull(TEXT("the arriving hero"), After)) return false;
	After->RestoreState(Arriving);
	TestTrue(FString::Printf(TEXT("arrives with full mana (%.1f of %.1f; before: the %.1f it left with)"), After->Mana, After->Stats.MaxMana, Quarter),
		FMath::IsNearlyEqual(After->Mana, After->Stats.MaxMana, 0.01f));
	// A redeploy from the record, single player and co-op: the mana it had.
	for (const bool bCoop : {false, true})
	{
		FEISavedUnit Back = Left;
		if (!TestTrue(TEXT("the record redeploys"), AEIPlayGameMode::ReturningPartyRecord(Back, bCoop))) return false;
		TestTrue(FString::Printf(TEXT("a redeployed member keeps its mana (%s: %.1f)"), bCoop ? TEXT("co-op") : TEXT("single player"), Back.Mana),
			FMath::IsNearlyEqual(Back.Mana, Quarter, 0.01f));
	}
	return !HasAnyErrors();
}
#endif
