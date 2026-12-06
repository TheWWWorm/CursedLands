#if WITH_DEV_AUTOMATION_TESTS
// GH-314: in the co-op campaign a guest cannot leave by itself (it follows the host's zone change), but its exit
// stars were drawn as open, and they asked the guest's own world's script, which does not hold the host's story. The
// stars now come from one seat rule (AEICampaignViewController::FieldExitShown): open, closed by the story (red), or
// open but not for this seat (amber).
#include "EICampaignViewController.h"
#include "EICoopSessionPlayerController.h"
#include "EIParticles.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopExitShownTest, "CursedLands.Coop.Guest.ExitStarsShowWhoCanLeave",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopExitShownTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	// A guest's seat (the world's only player controller, as on a guest's machine), the host's story: exit 0 open, 1 closed.
	auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
	if (!TestNotNull(TEXT("guest seat"), Guest)) return false;
	Guest->GuestState.OpenExits = {0};
	Guest->GuestState.bLmp = false;
	TestEqual(TEXT("a campaign guest's open exit is amber: it cannot lead the party out (before: white)"), Guest->FieldExitShown(0), 2);
	TestEqual(TEXT("an exit the host's story closed is red for the guest too"), Guest->FieldExitShown(1), 1);
	Guest->GuestState.bLmp = true;
	TestEqual(TEXT("in a multiplayer map a guest leaves by itself: white"), Guest->FieldExitShown(0), 0);
	Guest->GuestState.bLmp = false;

	// The stars read the local seat's rule.
	AEIParticles* Fx = World->SpawnActor<AEIParticles>();
	// An isolated world does not list spawned controllers by itself; a guest's game world has its seat first.
	if (!World->GetFirstPlayerController()) World->AddController(Guest);
	TestTrue(TEXT("the guest is the world's first player controller"), World->GetFirstPlayerController() == Guest);
	if (!TestNotNull(TEXT("particles"), Fx)) return false;
	TestEqual(TEXT("the guest's stars: amber"), Fx->ExitShown(0), 2.0f);
	TestEqual(TEXT("the guest's stars: red for a closed exit (before: its own world's script, white)"), Fx->ExitShown(1), 1.0f);

	// The host's seat leads the party out: never amber.
	auto* Host = World->SpawnActor<AEIPlayerController>();
	if (!TestNotNull(TEXT("host seat"), Host)) return false;
	TestNotEqual(TEXT("the host's exit is never amber"), Host->FieldExitShown(0), 2);
	return !HasAnyErrors();
}
#endif
