#if WITH_DEV_AUTOMATION_TESTS
// AUD-d9eb09d: the selection triangles (select_type 1) recreated their mesh section and assigned its material on
// every tick, also while paused with the units standing still and the selection unchanged. Now the section is
// written only when its vertices change (a move, a turn, a selection change) and the material is set once.
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIOrderMarks.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISelectionTriangleIdleTest, "CursedLands.Campaign.Selection.TriangleKeptWhileStill",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISelectionTriangleIdleTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), Data)) return false;
	const int32 OldType = EIOptions::Get("select_type");
	ON_SCOPE_EXIT { EIOptions::Set("select_type", OldType); };
	EIOptions::Set("select_type", 1);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Data->GetGameInstance());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Marks = World->SpawnActor<AEIOrderMarks>();
	if (!TestNotNull(TEXT("the order marks"), Marks)) return false;
	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
	if (!TestTrue(TEXT("a stock hero"), Unit && Unit->Figure)) return false;
	Unit->SetActorLocation(FVector(1000.0, -2000.0, 0.0));
	const TSet<const AActor*> Selected{Unit};

	Marks->PresentSelection(Selected, false);
	if (!TestEqual(TEXT("the selected hero gets its triangle"), Marks->TriangleUnits, 1)) return false;
	TestEqual(TEXT("one section write"), Marks->TriangleWrites, 1);
	// Twenty paused frames, nothing moves.
	for (int32 I = 0; I < 20; ++I) Marks->PresentSelection(Selected, false);
	AddInfo(FString::Printf(TEXT("after 20 still frames: %d writes"), Marks->TriangleWrites));
	TestEqual(TEXT("a still selection keeps its section (before: written every frame)"), Marks->TriangleWrites, 1);
	TestEqual(TEXT("and keeps its triangle"), Marks->TriangleUnits, 1);
	// The hero steps and turns: the triangle follows.
	Unit->SetActorLocation(FVector(1010.0, -2000.0, 0.0));
	Marks->PresentSelection(Selected, false);
	TestEqual(TEXT("a move writes the section"), Marks->TriangleWrites, 2);
	Unit->SetActorRotation(FRotator(0.0, 90.0, 0.0));
	Marks->PresentSelection(Selected, false);
	TestEqual(TEXT("a turn writes the section"), Marks->TriangleWrites, 3);
	// Deselected: cleared once, then nothing.
	Marks->PresentSelection({}, false);
	Marks->PresentSelection({}, false);
	TestEqual(TEXT("deselecting clears it once"), Marks->TriangleClears, 1);
	// Selected again at the same place: written again (the section was cleared).
	Marks->PresentSelection(Selected, false);
	TestEqual(TEXT("selected again, it is drawn again"), Marks->TriangleWrites, 4);
	return !HasAnyErrors();
}
#endif
