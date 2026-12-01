#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-d6b178d: hit and experience numbers were always added and the option was read only when drawing, so
// switching "Show hit result" back on inside the 3 s window showed a hit taken while it was off. flying_hp.gd drops
// the number on admission; EIHitFeedback::AddNumber is that admission for the host's units, the guest's replicas
// (EIHitFeedback::Present) and experience (AEIUnit::AddFlyingNumber).
#include "EIFlyingNumber.h"
#include "EIHitFeedback.h"
#include "EIOptions.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHitNumbersOptionOffTest, "CursedLands.Campaign.Hud.HitNumbersDroppedWhileOff",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIHitNumbersOptionOffTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const int32 Old = EIOptions::Get("show_flying_hp");
	ON_SCOPE_EXIT { EIOptions::Set("show_flying_hp", Old); };
	AEIUnit* Unit = World->SpawnActor<AEIUnit>();
	if (!TestNotNull(TEXT("unit"), Unit)) return false;

	EIOptions::Set("show_flying_hp", 0);
	Unit->AddFlyingNumber(12, 0);  // a hit while the option is off
	TArray<FEIFlyingNumber> Replica;
	TestFalse(TEXT("the shared admission drops a guest's number while off"), EIHitFeedback::AddNumber(World, Replica, 9, 0));
	EIOptions::Set("show_flying_hp", 1);  // on again at once, inside the 3 s window
	TestEqual(TEXT("the hit taken while off is not shown (before: it was)"), Unit->FlyingNumbers.Num(), 0);
	TestEqual(TEXT("nor the guest's"), Replica.Num(), 0);
	Unit->AddFlyingNumber(7, 0);  // the control: a hit with the option on
	TestTrue(TEXT("a hit with the option on is shown"), Unit->FlyingNumbers.Num() == 1 && Unit->FlyingNumbers[0].Number == 7);
	TestTrue(TEXT("and a guest's"), EIHitFeedback::AddNumber(World, Replica, 9, 0) && Replica.Num() == 1);
	return !HasAnyErrors();
}
#endif
