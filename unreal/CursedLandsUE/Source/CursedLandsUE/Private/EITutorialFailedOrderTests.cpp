#if WITH_DEV_AUTOMATION_TESTS
// AUD-5db09b1: the tutorial's movement lesson ignores a hero's movement while its order has failed (tutorial_context.gd:
// unit.pos moved and not unit.order_failed), and the per-unit lessons look at heroes only (has_meta("hero")). Neither
// reached the native observer: AuthorityFacts sent no failed-order bit and sampled every unit of the player, so the
// movement of a blocked route that moved the unit before failing passed the lesson for the rest of the profile.
#include "EITutorial.h"
#include "EICoopGuestTypes.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFormats_tutorial.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITutorialFailedOrderTest, "CursedLands.Campaign.Tutorial.FailedOrderIsNoMovement",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEITutorialFailedOrderTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	if (GI) World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
	AEIUnit* Pet = World->SpawnActor<AEIUnit>(FVector(500, 0, 100), FRotator::ZeroRotator, Spawn);
	if (!TestTrue(TEXT("a hero and a pet"), Hero && Pet)) return false;
	Hero->bPlayerUnit = Pet->bPlayerUnit = true;
	Pet->bPet = true;
	if (!Hero->GetController()) Hero->SpawnDefaultController();
	AEIUnitAI* AI = Cast<AEIUnitAI>(Hero->GetController());
	if (!TestNotNull(TEXT("the hero's AI"), AI)) return false;

	// _fail_order: the order ends unsuccessfully; a new order clears it.
	TestFalse(TEXT("no order has failed yet"), AI->OrderFailed());
	AI->FailNoPath(FVector(5000, 0, 100));
	TestTrue(TEXT("a route with no path fails the order"), AI->OrderFailed());

	const auto Facts = [&](TArray<FEICoopTutorialRow>& Rows)
	{
		TArray<int64> Opponents;
		EITutorial::AuthorityFacts(*World, TSet<const AEIUnit*>{Hero, Pet}, nullptr, nullptr, nullptr,
			[](const AEIUnit& U) { return int64(U.GetUniqueID()); }, Rows, Opponents);
	};
	TArray<FEICoopTutorialRow> Rows;
	Facts(Rows);
	if (!TestEqual(TEXT("only the hero is sampled (before: the pet too)"), Rows.Num(), 1)) return false;
	TestEqual(TEXT("the hero's row"), Rows[0].Entity, int64(Hero->GetUniqueID()));
	TestTrue(TEXT("the row carries the failed order (before: never set)"), Rows[0].OrderFailed);

	// The observer: a metre of movement under the failed order is no movement lesson; the same after a new order is.
	ei::tutorial::Context Observer;
	const auto Sample = [&](const TArray<FEICoopTutorialRow>& From, float X)
	{
		ei::tutorial::Sample S;
		EITutorial::FillSample(S, From, {}, Observer.tracked(), 0, [&](int64 Id)
		{
			EITutorial::FBody B = EITutorial::BodyOf(Hero);
			B.FeetCm.X = X;
			return B;
		});
		return Observer.sample(S);
	};
	const auto Moved = [](const ei::tutorial::Observed& O) { return std::find(O.acted.begin(), O.acted.end(), "zt1") != O.acted.end(); };
	Sample(Rows, 0.0f);
	TestFalse(TEXT("a failed order's movement does not pass the movement lesson"), Moved(Sample(Rows, 100.0f)));
	AI->OrderSteal(nullptr, false);  // any new order clears order_failed, refused or not
	TestFalse(TEXT("a new order clears the failure"), AI->OrderFailed());
	Rows.Reset();
	Facts(Rows);
	TestTrue(TEXT("a moving hero with no failed order passes it"), Rows.Num() == 1 && Moved(Sample(Rows, 200.0f)));
	return !HasAnyErrors();
}
#endif
