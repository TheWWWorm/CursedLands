#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_timedspells.h"
#include "EIGameData.h"
#include "EIParticles.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-8cfb0ba: a live Teleport spawns one 0x2019 ring at the caster's head and a closing one under the
// destination (the original's 0x67f830 makes both). A reload restored the timer and the light but neither ring, and
// kept no cast origin. The replay now plays both forward by their age, the first where the caster stood at the cast.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITeleportRingReplayTest, "CursedLands.Campaign.Spells.TeleportReloadKeepsRings",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITeleportRingReplayTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const ei::spells::Spell Teleport = ei::spells::parse(*Data->Game().db, "teleport");
	if (!TestTrue(TEXT("stock Teleport"), Teleport.proto != nullptr)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIParticles* Fx = World->SpawnActor<AEIParticles>();
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	if (!TestTrue(TEXT("particles and spells"), Fx && Spells)) return false;

	// Saved two ticks into the windup, the caster's head 1.8 m over its feet 3 m from the point.
	FEISavedSpell S;
	S.Kind = 5;
	S.Spell = TEXT("teleport");
	S.Point = FVector(1000.0, -1000.0, 0.0);
	S.Pos = FVector(700.0, -1000.0, 180.0);
	S.Ticks = ei::spells::teleportDuration(Teleport.duration);
	S.Counter = ei::spells::teleportCounter(Teleport.duration) - 2;

	int32 Before = Fx->Spawned;
	Spells->ReplayTimedFx(S, nullptr);
	TestEqual(TEXT("both rings come back, at the cast origin and under the point"), Fx->Spawned - Before, 2);

	FEISavedSpell Older = S;
	Older.Pos = FVector::ZeroVector;  // a save from before the origin was kept
	Before = Fx->Spawned;
	Spells->ReplayTimedFx(Older, nullptr);
	TestEqual(TEXT("an older save gets the ring under the point"), Fx->Spawned - Before, 1);

	// The origin survives the timed record's own round trip.
	Spells->RestoreTimed(S, nullptr);
	TArray<FEISavedSpell> Out;
	Spells->SaveTimed(Out, [](const AEIUnit*) { return -1; });
	if (!TestEqual(TEXT("one timed row"), Out.Num(), 1)) return false;
	TestTrue(TEXT("the cast origin is saved again"), Out[0].Pos.Equals(S.Pos));
	return !HasAnyErrors();
}
#endif
