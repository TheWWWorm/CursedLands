#if WITH_DEV_AUTOMATION_TESTS
// AUD-2919832: the first messenger visit spawned the bird actor, registered its figure and built the bird model inside
// the completed quest's callback, a hitch in a running zone. Godot prepares a hidden bird in the zone's shader warmup
// (QuestBird.prepare); the port's warmup now does too (EIShaderWarmup::WorldBegan, every seat's field world), and the
// first visit takes that bird instead of building one.
#include "EIGameData.h"
#include "EIQuestBird.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIQuestBirdPrepareTest, "CursedLands.Campaign.QuestBird.PreparedBeforeTheFirstVisit",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIQuestBirdPrepareTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	UGameInstance* Game = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db)
		{
			Game = Context.World()->GetGameInstance();
			break;
		}
	if (!TestNotNull(TEXT("the open game's data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	World->InitializeActorsForPlay(FURL());
	auto Birds = [World]
	{
		int32 N = 0;
		for (TActorIterator<AEIQuestBird> It(World); It; ++It) ++N;
		return N;
	};
	AEIQuestBird* Bird = AEIQuestBird::Prepare(World);
	if (!TestNotNull(TEXT("the warmup prepares a bird"), Bird)) return false;
	TestTrue(TEXT("with its figure built"), Bird->bFigure);
	TestTrue(TEXT("marked prepared"), Bird->bPrepared);
	TestTrue(TEXT("hidden"), Bird->IsHidden());
	TestFalse(TEXT("and still"), Bird->IsActorTickEnabled());
	TestEqual(TEXT("no visit yet"), Bird->Visits, 0);
	TestTrue(TEXT("a second prepare keeps it"), AEIQuestBird::Prepare(World) == Bird);
	TestEqual(TEXT("one bird"), Birds(), 1);
	// The first visit takes the prepared bird (before: it spawned and built one in the quest's callback).
	AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(1000.0, -1000.0, 100.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("a hero"), Hero)) return false;
	Hero->HP = 10.0f;
	AEIQuestBird* Visited = AEIQuestBird::Visit(World, Hero);
	if (!TestNotNull(TEXT("the hero takes the bird"), Visited)) return false;
	TestTrue(TEXT("the visit uses the prepared bird"), Visited == Bird);
	TestEqual(TEXT("still one bird"), Birds(), 1);
	TestEqual(TEXT("one visit"), Bird->Visits, 1);
	TestFalse(TEXT("shown"), Bird->IsHidden());
	TestTrue(TEXT("and flying"), Bird->IsFlying());
	return !HasAnyErrors();
}
#endif
