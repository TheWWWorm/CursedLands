#if WITH_DEV_AUTOMATION_TESTS
// AUD-bd5c8f9: every Arena board owns a ground-marks actor, and each one walked every unit of the shared world each
// frame and dropped the units of other boards after reading them: nine boards, nine passes over the same units. The
// units are now sorted by board once a frame (AEIGroundMarks::ForEachOnBoard) and each board's marks visit only its
// own. This sorts six units over three boards for three marks in one frame, then again in the next frame.
#include "EIGroundMarks.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaMarksBoardSortTest, "CursedLands.Arena.GroundMarks.UnitsSortedOncePerFrame",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaMarksBoardSortTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	AEIMapActor* Boards[3] = {World->SpawnActor<AEIMapActor>(), World->SpawnActor<AEIMapActor>(), World->SpawnActor<AEIMapActor>()};
	TArray<AEIUnit*> Units;
	for (int32 I = 0; I < 6; ++I)
	{
		const FTransform At(FRotator::ZeroRotator, FVector(I * 10000.0, 0.0, 90.0));
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!TestNotNull(TEXT("a unit"), Unit)) return false;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(At);
		Unit->SetActorEnableCollision(false);
		Units.Add(Unit);
	}
	// Units 0-1 on board 0, 2-3 on board 1, 4-5 on board 2 (by their place, as MapAt finds a board).
	const auto BoardOf = [&](const EIUnitView::Presentation& U) -> const AEIMapActor*
	{
		return Boards[FMath::Clamp(int32(U.Actor->GetActorLocation().X / 20000.0), 0, 2)];
	};
	const auto Pass = [&](uint64 Frame, TArray<TArray<AActor*>>& Seen)
	{
		Seen.SetNum(3);
		for (int32 B = 0; B < 3; ++B)
		{
			Seen[B].Reset();
			AEIGroundMarks::ForEachOnBoard(*World, Frame, Boards[B], BoardOf,
				[&](const EIUnitView::Presentation& U) { Seen[B].Add(U.Actor); });
		}
	};
	const int32 Before = AEIGroundMarks::BoardSortReads;
	TArray<TArray<AActor*>> Seen;
	Pass(1000001, Seen);
	for (int32 B = 0; B < 3; ++B)
		TestTrue(FString::Printf(TEXT("board %d's marks visit its own two units"), B),
			Seen[B].Num() == 2 && Seen[B].Contains(Units[B * 2]) && Seen[B].Contains(Units[B * 2 + 1]));
	// Before: 18 reads (each of three boards' marks read all six units).
	TestEqual(TEXT("the units are read once to sort them, for all three boards"), AEIGroundMarks::BoardSortReads - Before, 6);

	// The next frame sorts again: a unit that moved to another board belongs to it now, a removed unit is gone.
	Units[0]->SetActorLocation(FVector(50000.0, 0.0, 90.0));
	Units[3]->Destroy();
	Pass(1000002, Seen);
	TestEqual(TEXT("the next frame sorts once more"), AEIGroundMarks::BoardSortReads - Before, 11);
	TestTrue(TEXT("the moved unit is on its new board"), Seen[2].Contains(Units[0]) && !Seen[0].Contains(Units[0]));
	TestEqual(TEXT("board 1 lost its removed unit"), Seen[1].Num(), 1);
	return !HasAnyErrors();
}
#endif
