#if WITH_DEV_AUTOMATION_TESTS
// GitHub #320 item 4: a save while a unit cast left its cast-start effect (0x2027..0x202e, the school's glow on the
// caster) out of the record, so a load showed the cast going on with no effect. The original resumes the effect at
// its saved frame. The save now writes the emitter with its age and life left (kind 7) and a load starts it on the
// caster at that age.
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

namespace
{
struct FCastFxWorld
{
	UWorld* World = nullptr;
	UEISpellSubsystem* Spells = nullptr;
	AEIParticles* Fx = nullptr;
	~FCastFxWorld()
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
	AEIUnit* Spawn() const
	{
		const FTransform Transform(FVector(0.0, 0.0, 200.0));
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->bPlayerUnit = true;
		Unit->FinishSpawning(Transform);
		// The hero's figure: the cast-start effect sits on the body's cast point.
		const FEIUnitStats Stats = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
		if (!Stats.bFound || Stats.Figure.IsEmpty() || !Unit->Figure) return nullptr;
		Unit->Prototype = TEXT("Human Hero");
		Unit->ApplyStats(Stats);
		FEIUnitSpawn Body;
		Body.Prototype = Unit->Prototype;
		Body.Template = Stats.Figure;
		Body.Complexion = Stats.Complexion;
		if (!Unit->SetupGear(Body)) return nullptr;
		Unit->HP = Stats.MaxHP;
		return Unit;
	}
	void Tick(int32 Ticks) const
	{
		for (int32 I = 0; I < Ticks; ++I) Fx->Tick(AEIParticles::TickSeconds);
	}
};
}  // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICastFxSaveTest, "CursedLands.Campaign.Save.CastEffectSurvivesLoad",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICastFxSaveTest::RunTest(const FString& Parameters)
{
	FCastFxWorld Original, Restored;
	if (!TestTrue(TEXT("two worlds"), Original.Setup() && Restored.Setup())) return false;
	// The one cast-start emitter a world shows: its age, life left and carrier.
	const auto Shown = [](const FCastFxWorld& W, int32& Age, int32& Left, AActor*& Carrier)
	{
		if (W.Spells->ShownCastFx.Num() != 1 || !W.Fx->EffectAge(W.Spells->ShownCastFx[0].FxId, Age, Left)) return false;
		Carrier = W.Spells->ShownCastFx[0].Caster.Get();
		return true;
	};
	AEIUnit* Caster = Original.Spawn();
	AEIUnit* Loaded = Restored.Spawn();
	if (!TestTrue(TEXT("the caster in both"), Caster && Loaded)) return false;

	// A fireball's cast: its start effect for 18 ticks (1 s), saved 6 ticks in.
	constexpr int32 Life = 18, SaveAt = 6;
	Original.Spells->CastStartFx(Caster, TEXT("fireball"), float(Life) * ei::play::LogicTick);
	int32 Age = -1, Left = -1;
	AActor* Carrier = nullptr;
	if (!TestTrue(TEXT("the cast shows its start effect"), Shown(Original, Age, Left, Carrier) && Age == 0 && Carrier == Caster))
		return false;
	Original.Tick(SaveAt);
	TestTrue(FString::Printf(TEXT("at its age when saved (%d, %d left)"), Age, Left),
		Shown(Original, Age, Left, Carrier) && Age == SaveAt && Left == Life - SaveAt);

	TArray<FEISavedSpell> Rows;
	Original.Spells->SaveRunning(Rows, [Caster](const AEIUnit* U) { return U == Caster ? 0 : INDEX_NONE; });
	const FEISavedSpell* Row = Rows.FindByPredicate([](const FEISavedSpell& S) { return S.Kind == 7; });
	// Before: nothing in the record for it.
	if (!TestNotNull(TEXT("the start effect is saved"), Row)) return false;
	TestEqual(TEXT("with its age"), Row->Ticks, SaveAt);
	TestEqual(TEXT("its life left"), Row->Left, Life - SaveAt);
	TestEqual(TEXT("and its caster"), Row->Caster, 0);

	Restored.Spells->RestoreRunning(Rows, [Loaded](int32 Ref) { return Ref == 0 ? Loaded : nullptr; },
		[](const FGuid&) -> AEIUnit* { return nullptr; });
	// Before: the load showed none.
	TestTrue(FString::Printf(TEXT("the load shows it on the caster at its saved age (%d, %d left)"), Age, Left),
		Shown(Restored, Age, Left, Carrier) && Age == SaveAt && Left == Life - SaveAt && Carrier == Loaded);
	TestEqual(TEXT("one emitter"), Restored.Fx->NumEffects(), 1);
	TestEqual(TEXT("replayed once"), Restored.Spells->CastFxReplayed, 1);
	// It ends when the cast's would have.
	Restored.Tick(Life - SaveAt + 1);
	TestFalse(TEXT("and ends with the time it had left"), Shown(Restored, Age, Left, Carrier) && Left > 0);
	return !HasAnyErrors();
}
#endif
