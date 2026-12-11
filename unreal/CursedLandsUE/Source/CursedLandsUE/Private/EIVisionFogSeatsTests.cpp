#if WITH_DEV_AUTOMATION_TESTS
// PAR-1f034e1 (completes AUD-bba1c6f): Field of Vision had one overlay for the whole session, so a second player's
// cast ended the first player's. Godot opens a VisionFog on the caster's player's screen only (spells.gd "to",
// game.gd), so each player has their own. The spell keeps one state per player (0 the host, else the guest owner
// it is drawn for), through the same start, tick and end; a player's new cast replaces only their own.
#include "EIGameData.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVisionFogSeatsTest, "CursedLands.Coop.Spells.VisionFogPerPlayer",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIVisionFogSeatsTest::RunTest(const FString& Parameters)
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
	AEIUnit* Hero = Spawn(FVector(0.0, 0.0, 200.0), true);
	AEIUnit* GuestHero = Spawn(FVector(500.0, 0.0, 200.0), true);
	AEIUnit* First = Spawn(FVector(2000.0, 0.0, 200.0), false);
	AEIUnit* Second = Spawn(FVector(2500.0, 0.0, 200.0), false);
	if (!TestTrue(TEXT("four units"), Hero && GuestHero && First && Second)) return false;

	// The host's player looks through one target, the guest's player (owner 2) through another.
	Spells->StartVisionFogFor(0, Hero, First, 10.0f);
	Spells->StartVisionFogFor(2, GuestHero, Second, 10.0f);
	TestEqual(TEXT("two players, two overlays (before: the second ended the first)"), Spells->VisionFogsOpen(), 2);
	TestEqual(TEXT("none ended"), Spells->VisionFogsEnded, 0);
	TestTrue(TEXT("the host's"), Spells->VisionFogOpenFor(0));
	TestTrue(TEXT("the guest's"), Spells->VisionFogOpenFor(2));
	// The host casts again: only the host's overlay is replaced.
	Spells->StartVisionFogFor(0, Hero, Second, 10.0f);
	TestEqual(TEXT("a player's new cast replaces only their own"), Spells->VisionFogsEnded, 1);
	TestTrue(TEXT("the guest's stays"), Spells->VisionFogOpenFor(2));
	TestEqual(TEXT("still two"), Spells->VisionFogsOpen(), 2);
	// A target that is gone ends the overlays on it.
	Second->Destroy();
	Spells->VisionFogTick(0.0f);
	TestFalse(TEXT("the guest's ends with its target"), Spells->VisionFogOpenFor(2));
	TestFalse(TEXT("and the host's, on the same target"), Spells->VisionFogOpenFor(0));
	// The ordinary cast still opens the caster's player's overlay (no session: the host's).
	Spells->Apply(Hero, TEXT("vision_fog"), First, First->GetActorLocation());
	TestTrue(TEXT("Apply opens the host's through the same start"), Spells->VisionFogOpenFor(0));
	return !HasAnyErrors();
}
#endif
