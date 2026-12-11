#if WITH_DEV_AUTOMATION_TESTS
// GH-314: in the co-op campaign a guest cannot leave by itself (it follows the host's zone change), but its exit
// stars were drawn as open, and they asked the guest's own world's script, which does not hold the host's story. The
// stars now come from one seat rule (AEICampaignViewController::FieldExitShown): open, closed by the story (red), or
// open but not for this seat (amber).
#include "EICampaignViewController.h"
#include "EICoopSessionPlayerController.h"
#include "EIParticles.h"
#include "EIPlayerController.h"
#include "EIText.h"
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
	Guest->GuestState.LeadExits = {0};
	TestEqual(TEXT("in a multiplayer map a guest leaves by itself: white"), Guest->FieldExitShown(0), 0);
	Guest->GuestState.bLmp = false;
	// GitHub #314 stage 2: the host publishes the exits the guest's own hero leads out of (GuestLeadsExit). Its way to
	// the base is white, and in the base its way back is white even where the base's story locks the exit (before:
	// every campaign exit amber, a locked one red).
	TestEqual(TEXT("the guest's own way to the base: white"), Guest->FieldExitShown(0), 0);
	Guest->GuestState.LeadExits = {1};
	TestEqual(TEXT("its way back from the base, locked by the base's story: white"), Guest->FieldExitShown(1), 0);
	TestEqual(TEXT("an open exit it does not lead: amber"), Guest->FieldExitShown(0), 2);
	Guest->GuestState.LeadExits.Reset();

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
// PAR-7727972: a guest's refused quick save or load always said the host had not allowed it, also in LMP (which keeps
// no saves), and a guest never knew the party was split (a player away at the base), so it sent the request and only
// the host refused it. The host now publishes the split, and the refusal names its reason by one rule.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopGuestQuickReasonTest, "CursedLands.Coop.Guest.QuickRefusalNamesItsReason",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopGuestQuickReasonTest::RunTest(const FString& Parameters)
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
	auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
	if (!TestNotNull(TEXT("guest seat"), Guest)) return false;
	const auto Line = [&](bool bSave) { const TCHAR* L = Guest->GuestQuickRefusal(bSave); return L ? FString(L) : FString(); };
	Guest->GuestState.Permissions = 4 | 8;
	Guest->GuestState.bLmp = false;
	Guest->GuestState.bSplit = false;
	TestTrue(TEXT("allowed: the request goes to the host"), Line(true).IsEmpty() && Line(false).IsEmpty() && Guest->SeatQuickAllowed(true));
	Guest->GuestState.bSplit = true;
	TestFalse(TEXT("a split party refuses on the guest (before: sent, refused by the host)"), Guest->SeatQuickAllowed(true));
	TestEqual(TEXT("the save names the split"), Line(true), FString(TEXT("The game cannot be saved while a player is away at the base.")));
	TestEqual(TEXT("the load too"), Line(false), FString(TEXT("The game cannot be loaded while a player is away at the base.")));
	Guest->GuestState.bLmp = true;
	TestEqual(TEXT("LMP keeps no saves (before: the host's permission)"), Line(true), FString(TEXT("The original multiplayer campaign keeps no saves.")));
	TestEqual(TEXT("and has none to load"), Line(false), FString(TEXT("The original multiplayer campaign has no saves to load.")));
	Guest->GuestState.bLmp = false;
	Guest->GuestState.bSplit = false;
	Guest->GuestState.Permissions = 0;
	TestEqual(TEXT("the host's permission"), Line(true), FString(TEXT("The host has not allowed you to trigger quicksave.")));
	// Every line is translated (EICoopLocalizedText.inl), in Russian and German.
	const FString Was = EIText::Language();
	ON_SCOPE_EXIT { EIText::SetLanguage(Was); };
	for (const TCHAR* Lang : {TEXT("ru"), TEXT("de")})
	{
		EIText::SetLanguage(Lang);
		for (const TCHAR* English : {TEXT("The original multiplayer campaign keeps no saves."), TEXT("The original multiplayer campaign has no saves to load."),
			TEXT("The game cannot be loaded while a player is away at the base."), TEXT("The game cannot be saved while a player is away at the base.")})
			TestNotEqual(FString::Printf(TEXT("%s: %s"), Lang, English), EIText::T(English), FString(English));
	}
	return !HasAnyErrors();
}

#endif
