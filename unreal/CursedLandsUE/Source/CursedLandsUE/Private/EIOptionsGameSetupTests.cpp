#if WITH_DEV_AUTOMATION_TESTS
// AUD-7408c94: Options opened Game setup and, on its return, took back only the difficulty it changed. A rule the setup
// saved (revive, start zones, ...) stayed at the screen's older draft, which the check mark then wrote over it. As
// options_panel.gd's DifficultyPanel.closed does, every rule the setup changed becomes the screen's value and snapshot.
#include "EIFormats_rule_profiles.h"
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsGameSetupTest, "CursedLands.Options.GameSetupRulesKept",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOptionsGameSetupTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the options screen is not built"));
		return true;
	}
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT {EIOptions::Commit(Before);};

	TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
	TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
	Panel->Setup(World, nullptr, nullptr, Box);
	Panel->Open(nullptr, false);
	ON_SCOPE_EXIT {Panel->Close();};
	Panel->ShowGroup(ei::options::GameplayGroup);
	int32 SetupRow = -1;
	for (const auto& [R, Row] : Panel->Rows) if (Row.Name == TEXT("game_setup")) SetupRow = R;
	if (!TestTrue(TEXT("the Game setup row"), SetupRow >= 0)) return false;

	// A setting changed on this screen and not yet applied, then Game setup.
	const int32 Fps = Panel->Values["show_fps"];
	Panel->SetValue(TEXT("show_fps"), Fps ? 0 : 1);
	Panel->Toggle(SetupRow);
	if (!TestTrue(TEXT("the setup's return is known"), bool(Panel->GameSetupReturn))) return false;

	// The setup saves its rules (as SEIGameSetup's Done does), then returns to Options.
	const int32 Revive = EIOptions::Get("revive"), Zones = EIOptions::Get("start_zones");
	if (!TestTrue(TEXT("the setup saves its rules"), EIOptions::Commit({{"revive", Revive ? 0 : 1}, {"start_zones", Zones ? 0 : 1}}))) return false;
	Panel->GameSetupReturn();
	TestEqual(TEXT("the screen takes the setup's revive"), Panel->Values["revive"], Revive ? 0 : 1);
	TestEqual(TEXT("and its start zones"), Panel->Values["start_zones"], Zones ? 0 : 1);
	TestEqual(TEXT("its own pending change stays"), Panel->Values["show_fps"], Fps ? 0 : 1);

	// The check mark: the setup's rules stay (before: the older draft wrote them back).
	Panel->Accept();
	TestEqual(TEXT("revive kept"), EIOptions::Get("revive"), Revive ? 0 : 1);
	TestEqual(TEXT("start zones kept"), EIOptions::Get("start_zones"), Zones ? 0 : 1);
	TestEqual(TEXT("and the screen's change saved"), EIOptions::Get("show_fps"), Fps ? 0 : 1);
	return !HasAnyErrors();
}
#endif
