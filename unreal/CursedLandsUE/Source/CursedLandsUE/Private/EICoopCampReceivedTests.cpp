#if WITH_DEV_AUTOMATION_TESTS
// CL-504: a settled trade, build or take-apart marks what the bag received (camp_view.gd _expect_received: the
// filter's jump, the row in view) on every seat. Before, the host's deal functions called Screen->Received only for
// the host's own screen, and the shared settlement (GuestSettled, the guest's and since CL-505 the host's) never did,
// so a guest's bag never followed its purchase. The authority now sends the received rows as the settlement's Made.
#include "EICamp.h"
#include "EICampScreen.h"
#include "EIGameData.h"
#include "EIFormats_coop.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopCampReceivedTest, "CursedLands.Coop.Camp.SettledDealMarksReceived",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopCampReceivedTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the camp screen is not built"));
		return true;
	}
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	UEICampSubsystem* Camp = UEICampSubsystem::Get(World);
	if (!TestNotNull(TEXT("the camp"), Camp)) return false;
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Camp);
	// switch_filters off: each arrival is counted as kept (FiltersKept), whatever the bag holds.
	const int32 Switch = EIOptions::Get("switch_filters");
	EIOptions::Set("switch_filters", 0);
	ON_SCOPE_EXIT {EIOptions::Set("switch_filters", Switch);};

	using ei::coopguest::Order;
	int32 Kept = Screen->FiltersKept;
	Screen->GuestSettled(uint8(Order::Construct), true, FString(), {TEXT("sword.iron")});
	TestEqual(TEXT("a settled build marks the built item (before: none on the settlement)"), Screen->FiltersKept - Kept, 1);
	Kept = Screen->FiltersKept;
	Screen->GuestSettled(uint8(Order::Deconstruct), true, FString(), {TEXT("bp_sword"), TEXT("material.iron")});
	TestEqual(TEXT("a take-apart marks its pieces"), Screen->FiltersKept - Kept, 2);
	Kept = Screen->FiltersKept;
	Screen->GuestSettled(uint8(Order::Trade), true, FString(), {TEXT("apple"), TEXT("bread")});
	TestEqual(TEXT("a settled trade marks the bought pieces"), Screen->FiltersKept - Kept, 2);
	Kept = Screen->FiltersKept;
	Screen->GuestSettled(uint8(Order::Trade), false, FString(), {TEXT("apple")});
	TestEqual(TEXT("a refused trade marks nothing"), Screen->FiltersKept - Kept, 0);
	Screen->GuestSettled(uint8(Order::Repair), true, FString(), {});
	TestEqual(TEXT("a repair receives nothing"), Screen->FiltersKept - Kept, 0);
	{
		// CL-505: every seat answers a settled deal through ei::camp::dealSettledSound: a refusal is silent, as the
		// host's camp is (before: the guest's refusal played cancel.wav), and counted as refused.
		const int32 Sounds = Camp->PressSounds.Num(), Refused = Screen->DealsRefused, Settled = Screen->DealsSettled;
		Screen->GuestSettled(uint8(Order::Trade), false, FString(), {TEXT("apple")});
		TestEqual(TEXT("a refused deal is counted as refused"), Screen->DealsRefused - Refused, 1);
		TestEqual(TEXT("a refused deal plays no sound (before: cancel.wav on a guest)"), Camp->PressSounds.Num(), Sounds);
		Screen->GuestSettled(uint8(Order::Repair), true, FString(), {});
		TestEqual(TEXT("a settled deal is counted as settled"), Screen->DealsSettled - Settled, 1);
	}
	// GitHub #324 item 4: the shared settlement (the host's and every guest's) leaves the deal's pieces piled: the
	// built item ready to take apart, the parts of a taken-apart item ready to build again (before: an empty pile).
	if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Camp); Data && Data->IsOpen() && Data->Game().db)
	{
		Screen->GuestSettled(uint8(Order::Construct), true, FString(), {TEXT("hammer.bronze")});
		TestEqual(TEXT("a settled build keeps the made item ready"), FString(UTF8_TO_TCHAR(Screen->Constr.ready.c_str())), FString(TEXT("hammer.bronze")));
		Screen->GuestSettled(uint8(Order::Deconstruct), true, FString(), {TEXT("bp:hammer"), TEXT("material.bronze")});
		TestEqual(TEXT("a take-apart keeps the blueprint"), FString(UTF8_TO_TCHAR(Screen->Constr.bp.c_str())), FString(TEXT("bp:hammer")));
		TestEqual(TEXT("a take-apart keeps the material"), FString(UTF8_TO_TCHAR(Screen->Constr.mat.c_str())), FString(TEXT("bronze")));
		TestTrue(TEXT("the kept parts build again"), Screen->Constr.ready.empty() && ei::camp::constrReadyBuilds(Screen->Constr));
		Screen->GuestSettled(uint8(Order::Deconstruct), false, FString(), {});
		TestEqual(TEXT("a refused deal keeps the pile"), FString(UTF8_TO_TCHAR(Screen->Constr.bp.c_str())), FString(TEXT("bp:hammer")));
	}
	else
	{
		AddWarning(TEXT("no game data: the GitHub #324 pile checks need EI_UE_DATA"));
	}
	return !HasAnyErrors();
}
#endif
