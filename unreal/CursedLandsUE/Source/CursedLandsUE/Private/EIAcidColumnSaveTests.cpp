#if WITH_DEV_AUTOMATION_TESTS
// AUD-ec4145e: an Acid Column's 60-tick column was saved only through its 15-tick damage row. A save before the impact
// replayed it as a fresh emitter (from its first frame, cut short), and a save after the impact had no row left, so the
// rest of the column was gone. The column is now kept apart from the damage, as the original makes its emitter apart
// from the spell's simulation (and Godot replays it at its age): the save writes its age and a load starts the emitter
// there, on either side of the impact, while the damage still lands once.
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "EIParticles.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
struct FAcidWorld
{
	UWorld* World = nullptr;
	UEISpellSubsystem* Spells = nullptr;
	AEIParticles* Fx = nullptr;
	~FAcidWorld()
	{
		if (!World) return;
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}
	bool Setup()
	{
		if (!GEngine) return false;
		UGameInstance* Game = nullptr;
		for (const auto& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
		if (!Game) return false;
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		Spells = UEISpellSubsystem::Get(World);
		Fx = World->SpawnActor<AEIParticles>();
		return Spells && Fx;
	}
	AEIUnit* Spawn(const FVector& At, bool bParty) const
	{
		const FTransform Transform(At);
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->bPlayerUnit = bParty;
		Unit->Side = bParty ? 0 : 1;
		Unit->FinishSpawning(Transform);
		Unit->Body.empty = true;
		Unit->HP = Unit->Stats.MaxHP = 1000.0f;
		Unit->Stats.Armour.Init(0.0f, 7);
		Unit->Stats.Intel = 25.0f;
		return Unit;
	}
	void Tick(int32 Ticks) const
	{
		for (int32 I = 0; I < Ticks; ++I)
		{
			Spells->Tick(ei::play::LogicTick);
			Fx->Tick(AEIParticles::TickSeconds);
		}
	}
};
}  // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAcidColumnSaveTest, "CursedLands.Campaign.Spells.AcidColumnSaveKeepsColumn",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIAcidColumnSaveTest::RunTest(const FString& Parameters)
{
	constexpr int32 Landing = ei::spells::AcidColumnTicks;
	const FVector Centre(0.0, 0.0, 200.0);
	// The one column a world shows: its age and emission left.
	const auto Column = [](const FAcidWorld& W, int32& Age, int32& Left)
	{
		return W.Spells->ShownSpellFx.Num() == 1 && W.Fx->EffectAge(W.Spells->ShownSpellFx[0].FxId, Age, Left);
	};
	// Save at a tick: before the impact (Landing - 1) and after it, in the splash.
	for (const int32 SaveAt : {Landing - 1, Landing + 15})
	{
		const FString Say = FString::Printf(TEXT("saved at tick %d: "), SaveAt);
		FAcidWorld Original, Restored;
		if (!TestTrue(Say + TEXT("two worlds"), Original.Setup() && Restored.Setup())) return false;
		AEIUnit* Caster = Original.Spawn(Centre + FVector(-2500.0, 0.0, 0.0), true);
		AEIUnit* Victim = Original.Spawn(Centre, false);
		AEIUnit* Stays = Restored.Spawn(Centre, false);
		if (!TestTrue(Say + TEXT("units"), Caster && Victim && Stays)) return false;
		Original.Spells->Apply(Caster, TEXT("acid_column"), nullptr, Centre);
		int32 Age = -1, Left = -1;
		TestTrue(Say + TEXT("the cast shows its column for 60 ticks"), Column(Original, Age, Left) && Age == 0 && Left == 60);
		Original.Tick(SaveAt);
		const bool bLanded = SaveAt >= Landing;
		TestEqual(Say + TEXT("the impact"), Original.Spells->AreasLanded, bLanded ? 1 : 0);
		const float HpSaved = Victim->HP;
		TestTrue(Say + TEXT("the live column's age"), Column(Original, Age, Left) && Age == SaveAt && Left == 60 - SaveAt);

		TArray<FEISavedSpell> Rows;
		Original.Spells->SaveRunning(Rows, [](const AEIUnit*) { return INDEX_NONE; });
		const FEISavedSpell* Shown = Rows.FindByPredicate([](const FEISavedSpell& S) { return S.Kind == 6; });
		// Before: after the impact nothing was saved, and before it only the damage row.
		if (!TestNotNull(Say + TEXT("the column is saved"), Shown)) continue;
		TestEqual(Say + TEXT("with its age"), Shown->Ticks, SaveAt);
		TestEqual(Say + TEXT("the damage row only while it waits"),
			Rows.ContainsByPredicate([](const FEISavedSpell& S) { return S.Kind == 1; }), !bLanded);

		Restored.Spells->RestoreRunning(Rows, [](int32) -> AEIUnit* { return nullptr; }, [](const FGuid&) -> AEIUnit* { return nullptr; });
		// Before: a fresh emitter (age 0) from the damage row, or none at all.
		TestTrue(Say + TEXT("one column, at its saved age"), Column(Restored, Age, Left) && Age == SaveAt && Left == 60 - SaveAt);
		TestEqual(Say + TEXT("no second emitter from the damage row"), Restored.Fx->NumEffects(), 1);
		// The damage lands once: still to come before the impact, never again after it.
		const float HpBefore = Stays->HP;
		Restored.Tick(Landing + 2);
		TestEqual(Say + TEXT("the load's impact"), Restored.Spells->AreasLanded, bLanded ? 0 : 1);
		TestTrue(Say + TEXT("the unit under it is struck only by a pending impact"), bLanded ? Stays->HP == HpBefore : Stays->HP < HpBefore);
		TestTrue(Say + TEXT("the original world's victim was struck once by then"), bLanded ? HpSaved < 1000.0f : HpSaved == 1000.0f);
	}
	return !HasAnyErrors();
}

// AUD-4584e85: Invoke Lightning strikes at once, then flashes a second time three ticks later over a blast emitter of
// its own. Neither had a save row: a load between the strikes lost the second flash and the blast. Both now come back
// from the spell's presentation row at its age (particle_system.gd's replay "inv_lit"), and the damage is not repeated.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIInvokeLightningSaveTest, "CursedLands.Campaign.Spells.InvokeLightningSaveKeepsFlash",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIInvokeLightningSaveTest::RunTest(const FString& Parameters)
{
	const FVector Centre(0.0, 0.0, 200.0);

	// Saved one tick after the cast (the second flash two ticks away) and four after (it has flashed).
	for (const int32 SaveAt : {1, 4})
	{
		const FString Say = FString::Printf(TEXT("saved at tick %d: "), SaveAt);
		FAcidWorld Original, Restored;
		if (!TestTrue(Say + TEXT("two worlds"), Original.Setup() && Restored.Setup())) return false;
		AEIUnit* Caster = Original.Spawn(Centre + FVector(-2500.0, 0.0, 0.0), true);
		AEIUnit* Victim = Original.Spawn(Centre, false);
		AEIUnit* Stays = Restored.Spawn(Centre, false);
		if (!TestTrue(Say + TEXT("units"), Caster && Victim && Stays)) return false;
		const ei::Database* Db = UEIGameDataSubsystem::Db(Original.World);
		if (!TestTrue(TEXT("Invoke Lightning in the database"), Db && ei::spells::parse(*Db, "inv_lit").proto)) return false;
		Original.Spells->Apply(Caster, TEXT("inv_lit"), nullptr, Centre);
		TestTrue(Say + TEXT("the strike hurts at once"), Victim->HP < 1000.0f);
		TestEqual(Say + TEXT("the first flash, the second queued"), Original.Spells->BoltsLater.Num(), 1);
		Original.Tick(SaveAt);
		TestEqual(Say + TEXT("the second flash still queued"), Original.Spells->BoltsLater.Num(), SaveAt < 3 ? 1 : 0);

		TArray<FEISavedSpell> Rows;
		Original.Spells->SaveRunning(Rows, [](const AEIUnit*) { return INDEX_NONE; });
		const FEISavedSpell* Shown = Rows.FindByPredicate([](const FEISavedSpell& S) { return S.Kind == 6; });
		// Before: nothing was saved for it.
		if (!TestNotNull(Say + TEXT("the blast is saved"), Shown)) continue;
		TestEqual(Say + TEXT("with its age"), Shown->Ticks, SaveAt);

		const float HpBefore = Stays->HP;
		Restored.Spells->RestoreRunning(Rows, [](int32) -> AEIUnit* { return nullptr; }, [](const FGuid&) -> AEIUnit* { return nullptr; });
		int32 Age = -1, Left = -1;
		TestTrue(Say + TEXT("the blast at its saved age"), Restored.Spells->ShownSpellFx.Num() == 1
			&& Restored.Fx->EffectAge(Restored.Spells->ShownSpellFx[0].FxId, Age, Left) && Age == SaveAt && Left == 60 - SaveAt);
		// The second flash only while still due, on its own tick; no first flash again.
		TestEqual(Say + TEXT("no strike replayed"), Restored.Spells->FxBolts, 0);
		TestEqual(Say + TEXT("the second flash queued only while due"), Restored.Spells->BoltsLater.Num(), SaveAt < 3 ? 1 : 0);
		if (SaveAt < 3)
		{
			Restored.Tick(3 - SaveAt - 1);
			TestEqual(Say + TEXT("not before its tick"), Restored.Spells->FxBolts, 0);
			Restored.Tick(1);
			TestEqual(Say + TEXT("the second flash on its tick"), Restored.Spells->FxBolts, 1);
		}
		Restored.Tick(5);
		TestEqual(Say + TEXT("the damage is not repeated"), Stays->HP, HpBefore);
	}
	return !HasAnyErrors();
}
#endif
