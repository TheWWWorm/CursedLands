#if WITH_DEV_AUTOMATION_TESTS
// LDP-a4155dd: a hidden figure (the Arena's unwatched boards) does not build its pose each frame, and still gives
// the current pose to a reader (SynchronizePose).
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHiddenFigurePoseTest, "CursedLands.Campaign.Figure.HiddenBoardFigureSkipsPose",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIHiddenFigurePoseTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	auto* Data = GI ? GI->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
	if (!TestTrue(TEXT("campaign data"), Data && Data->IsOpen())) return false;
	const auto Stats = Data->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("hero prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	auto* Unit = World->SpawnActor<AEIUnit>();
	if (!TestNotNull(TEXT("a unit"), Unit)) return false;
	Unit->Prototype = TEXT("Human Hero");
	Unit->ApplyStats(Stats);
	FEIUnitSpawn Look;
	Look.Prototype = Unit->Prototype;
	Look.Template = Stats.Figure;
	Look.Complexion = Stats.Complexion;
	if (!TestTrue(TEXT("its figure"), Unit->SetupGear(Look) && Unit->Figure)) return false;
	UEIFigureComponent* F = Unit->Figure;
	F->bProfilePose = true;
	F->SetHiddenPoseDeferred(true);  // as SetupWorldFigure does for every unit

	const uint64 Start = F->PoseApplications;
	for (int32 I = 0; I < 20; ++I) F->TickComponent(0.05f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("a shown figure poses on every tick (the control)"), F->PoseApplications, Start + 20);

	F->SetHiddenInGame(true, true);  // the Arena's way to hide a board's unit
	const uint64 Hidden = F->PoseApplications;
	for (int32 I = 0; I < 20; ++I) F->TickComponent(0.05f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("a hidden figure builds no pose (before: one per tick)"), F->PoseApplications, Hidden);
	F->Parts();  // a reader (bone points, CopyPoseFrom) still gets the current pose
	TestEqual(TEXT("a reader's synchronise poses it once"), F->PoseApplications, Hidden + 1);
	F->Parts();
	TestEqual(TEXT("and only once"), F->PoseApplications, Hidden + 1);

	F->SetHiddenInGame(false, true);  // the board is watched again
	F->TickComponent(0.05f, LEVELTICK_All, nullptr);
	TestEqual(TEXT("a shown figure poses again"), F->PoseApplications, Hidden + 2);
	return !HasAnyErrors();
}
#endif
