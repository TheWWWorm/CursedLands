#if WITH_DEV_AUTOMATION_TESTS
// GitHub #327 (item 1): a spell's lasting effect saved while it played came back after a load from its first frame:
// the restore made a fresh emitter with only its remaining life, so the wall or the fog stood empty (shown nothing in
// a paused load) and played its opening again. The original keeps the effect's playback position over a load. The
// restore now starts the emitter at its saved age (the ticks it already ran, replayed on the zone's ground), so the
// effect stands as it was saved and goes on from there.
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
struct FAgeWorld
{
	UWorld* World = nullptr;
	UEISpellSubsystem* Spells = nullptr;
	AEIParticles* Fx = nullptr;
	~FAgeWorld()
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
	AEIUnit* Spawn(const FVector& At) const
	{
		const FTransform Transform(At);
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->bPlayerUnit = true;
		Unit->Side = 0;
		Unit->FinishSpawning(Transform);
		Unit->Body.empty = true;
		Unit->HP = Unit->Stats.MaxHP = 1000.0f;
		Unit->Stats.Intel = 25.0f;
		Unit->Mana = Unit->Stats.MaxMana = 1000.0f;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILastingSpellAgeTest, "CursedLands.Campaign.Spells.LoadKeepsTheEffectsAge",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEILastingSpellAgeTest::RunTest(const FString& Parameters)
{
	const FVector Centre(0.0, 0.0, 200.0);
	constexpr int32 SaveAt = 12;
	// The lasting ground spells (SaveRunning's kind 0) and a timed one (SaveTimed).
	struct FCase { const TCHAR* Spell; bool bTimed; };
	for (const FCase& C : {FCase{TEXT("firewall"), false}, FCase{TEXT("acid_fog"), false}, FCase{TEXT("fireworks"), true}})
	{
		const FString Say = FString::Printf(TEXT("%s saved after %d ticks: "), C.Spell, SaveAt);
		FAgeWorld Original, Restored;
		if (!TestTrue(Say + TEXT("two worlds"), Original.Setup() && Restored.Setup())) return false;
		const ei::Database* Db = UEIGameDataSubsystem::Db(Original.World);
		if (!TestTrue(Say + TEXT("the spell in the database"), Db && ei::spells::parse(*Db, TCHAR_TO_UTF8(C.Spell)).proto)) return false;
		AEIUnit* Caster = Original.Spawn(Centre + FVector(-800.0, 0.0, 0.0));
		AEIUnit* Again = Restored.Spawn(Centre + FVector(-800.0, 0.0, 0.0));
		if (!TestTrue(Say + TEXT("casters"), Caster && Again)) return false;
		const int32 Before = Original.Fx->NumEffects();
		Original.Spells->Apply(Caster, C.Spell, nullptr, Centre);
		const int32 Id = Original.Fx->LastEffectId();
		if (!TestTrue(Say + TEXT("the cast shows its effect"), Original.Fx->NumEffects() > Before && Id != 0)) continue;
		Original.Tick(SaveAt);
		int32 Age = -1, Left = -1;
		if (!TestTrue(Say + TEXT("the live effect's age"), Original.Fx->EffectAge(Id, Age, Left) && Age == SaveAt)) continue;
		const int32 LiveParticles = Original.Fx->EffectParticles(Id);

		TArray<FEISavedSpell> Rows;
		if (C.bTimed) Original.Spells->SaveTimed(Rows, [](const AEIUnit*) { return 0; });
		else Original.Spells->SaveRunning(Rows, [](const AEIUnit*) { return INDEX_NONE; });
		if (!TestTrue(Say + TEXT("the spell is saved"), Rows.Num() > 0)) continue;
		const int32 RestoredBefore = Restored.Fx->NumEffects();
		if (C.bTimed) for (const FEISavedSpell& S : Rows) Restored.Spells->RestoreTimed(S, Again);
		else Restored.Spells->RestoreRunning(Rows, [](int32) -> AEIUnit* { return nullptr; }, [](const FGuid&) -> AEIUnit* { return nullptr; });
		const int32 Back = Restored.Fx->LastEffectId();
		if (!TestTrue(Say + TEXT("the load shows the effect"), Restored.Fx->NumEffects() > RestoredBefore && Back != 0)) continue;
		int32 BackAge = -1, BackLeft = -1;
		Restored.Fx->EffectAge(Back, BackAge, BackLeft);
		const int32 BackParticles = Restored.Fx->EffectParticles(Back);
		AddInfo(FString::Printf(TEXT("%s: saved at age %d with %d particles; loaded at age %d with %d particles, %d ticks left (live %d)"),
			C.Spell, Age, LiveParticles, BackAge, BackParticles, BackLeft, Left));
		// Before: age 0 and an empty emitter, which then played its opening again.
		TestEqual(Say + TEXT("the loaded effect stands at its saved age"), BackAge, SaveAt);
		TestTrue(Say + TEXT("and shows its particles at once"), BackParticles > 0 && BackParticles * 2 >= LiveParticles);
	}
	return !HasAnyErrors();
}
// CL-649: game.exe 0x67f830 spawns the Acid Column's column 0x200c (:548) and the Fireworks' 0x2009 (:836) through
// 0x67f220 with k118 1.0. The port passed 0, which AEIParticles::Add copied over the type's own value. The cast, its
// save's replay at its age and an older save's replay (no column row) all spawn them at 1.0 now.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIColumnFireworksStrengthTest, "CursedLands.Campaign.Spells.ColumnAndFireworksStrengthOne",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIColumnFireworksStrengthTest::RunTest(const FString& Parameters)
{
	const FVector Centre(0.0, 0.0, 200.0);
	constexpr int32 SaveAt = 5;
	// The emitter the spawn last made, by its recipe (what Add left in it).
	const auto Made = [this](const FAgeWorld& W, int32 Type, const FString& Say)
	{
		const FEIFxRecipe& R = W.Fx->LastRecipe;
		if (!TestEqual(Say + TEXT(": the last effect's type"), R.Type, Type)) return;
		TestEqual(Say + TEXT(": k118 (before: 0)"), R.K118, 1.0f);
	};
	for (const TCHAR* Spell : {TEXT("acid_column"), TEXT("fireworks")})
	{
		const bool bColumn = FCString::Strcmp(Spell, TEXT("acid_column")) == 0;
		const int32 Type = bColumn ? 0x200c : 0x2009;
		FAgeWorld Original, Restored, Older;
		if (!TestTrue(FString(Spell) + TEXT(": worlds"), Original.Setup() && Restored.Setup() && Older.Setup())) return false;
		AEIUnit* Caster = Original.Spawn(Centre + FVector(-800.0, 0.0, 0.0));
		AEIUnit* Again = Restored.Spawn(Centre + FVector(-800.0, 0.0, 0.0));
		if (!TestTrue(FString(Spell) + TEXT(": casters"), Caster && Again)) return false;
		const int32 Before = Original.Fx->NumEffects();
		Original.Spells->Apply(Caster, Spell, nullptr, Centre);
		if (!TestTrue(FString(Spell) + TEXT(": the cast shows its effect"), Original.Fx->NumEffects() > Before)) continue;
		Made(Original, Type, FString(Spell) + TEXT(" cast"));
		Original.Tick(SaveAt);
		TArray<FEISavedSpell> Rows;
		if (bColumn) Original.Spells->SaveRunning(Rows, [](const AEIUnit*) { return INDEX_NONE; });
		else Original.Spells->SaveTimed(Rows, [](const AEIUnit*) { return 0; });
		if (!TestTrue(FString(Spell) + TEXT(": saved"), Rows.Num() > 0)) continue;
		const auto NoUnit = [](int32) -> AEIUnit* { return nullptr; };
		const auto NoGuid = [](const FGuid&) -> AEIUnit* { return nullptr; };
		if (bColumn) Restored.Spells->RestoreRunning(Rows, NoUnit, NoGuid);
		else for (const FEISavedSpell& S : Rows) Restored.Spells->RestoreTimed(S, Again);
		Made(Restored, Type, FString(Spell) + TEXT(" load"));
		if (bColumn)
		{
			// An older save keeps only the damage row (AUD-ec4145e): its replay makes the column from that row.
			Rows.RemoveAll([](const FEISavedSpell& S) { return S.Kind == 6; });
			if (!TestTrue(TEXT("acid_column: the damage row alone"), Rows.Num() > 0)) continue;
			Older.Spells->RestoreRunning(Rows, NoUnit, NoGuid);
			Made(Older, Type, TEXT("acid_column older-save load"));
		}
	}
	return !HasAnyErrors();
}
#endif
