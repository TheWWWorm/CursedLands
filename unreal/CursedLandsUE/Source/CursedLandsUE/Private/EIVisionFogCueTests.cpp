#if WITH_DEV_AUTOMATION_TESTS
// AUD-6700645: Field of Vision's target cue (magic\VisionFog\start.wav) was played by the caster's overlay, so an NPC's
// valid cast (no overlay) was silent, and a failed overlay spawn silenced a player's too. The original's case 0x17
// plays it at the target for any caster with a target, and Godot plays it on the spell event on every peer. Now the
// cue is the spell's own sound (spellSoundPlan, CastSound), which also carries it to every co-op seat.
#include "EIGameData.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVisionFogCueTest, "CursedLands.Campaign.Spells.VisionCueForEveryCaster",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIVisionFogCueTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const auto& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("the campaign's data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	if (!TestNotNull(TEXT("the spells"), Spells)) return false;
	const auto Spawn = [World](const FVector& At, bool bParty)
	{
		const FTransform Transform(At);
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return (AEIUnit*)nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->bPlayerUnit = bParty;
		Unit->Side = bParty ? 0 : 1;
		Unit->FinishSpawning(Transform);
		Unit->Body.empty = true;
		Unit->HP = Unit->Stats.MaxHP = 1000.0f;
		return Unit;
	};
	const auto Cues = [Spells]
	{
		int32 N = 0;
		for (const FString& Path : Spells->SoundLog) N += Path.Contains(TEXT("VisionFog")) && Path.EndsWith(TEXT("start.wav")) ? 1 : 0;
		return N;
	};
	AEIUnit* Npc = Spawn(FVector(0.0, 0.0, 200.0), false);
	AEIUnit* Hero = Spawn(FVector(500.0, 0.0, 200.0), true);
	AEIUnit* Target = Spawn(FVector(2000.0, 0.0, 200.0), false);
	if (!TestTrue(TEXT("three units"), Npc && Hero && Target)) return false;

	// A scripted NPC's cast at a target: no overlay, but the cue.
	Spells->Apply(Npc, TEXT("vision_fog"), Target, Target->GetActorLocation());
	AddInfo(FString::Printf(TEXT("after the NPC's cast: %d cues, %d overlays, sounds %s"), Cues(), Spells->VisionFogsStarted,
		*FString::Join(Spells->SoundLog, TEXT(", "))));
	TestEqual(TEXT("an NPC's cast has no overlay"), Spells->VisionFogsStarted, 0);
	TestEqual(TEXT("but the target's cue plays (before: silent)"), Cues(), 1);
	// The hero's cast: the overlay and one cue.
	Spells->Apply(Hero, TEXT("vision_fog"), Target, Target->GetActorLocation());
	TestEqual(TEXT("the hero's cast opens the overlay"), Spells->VisionFogsStarted, 1);
	TestEqual(TEXT("and plays the cue once"), Cues(), 2);
	// Without a target: no cue (case 0x17 needs one).
	Spells->Apply(Npc, TEXT("vision_fog"), nullptr, FVector::ZeroVector);
	TestEqual(TEXT("no target, no cue"), Cues(), 2);
	return !HasAnyErrors();
}
#endif
