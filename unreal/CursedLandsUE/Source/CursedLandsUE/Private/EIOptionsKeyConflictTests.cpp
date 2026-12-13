#if WITH_DEV_AUTOMATION_TESTS
#include <algorithm>
#include "EIFormats_options.h"
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsKeyConflictTest, "CursedLands.Options.KeyConflictsReadAndAgree",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOptionsKeyConflictTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized()) { AddWarning(TEXT("no Slate: the options screen is not built")); return true; }
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& C : GEngine->GetWorldContexts())
		if (UWorld* Open = C.World(); Open && Open->GetGameInstance()) { GI = Open->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT { EIOptions::Commit(Before); };

	TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
	TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
	Panel->Setup(World, nullptr, nullptr, Box);
	Panel->Open(nullptr, false);
	ON_SCOPE_EXIT { Panel->Close(); };
	if (!TestTrue(TEXT("the screen is up"), Panel->IsUp())) return false;

	// AUD-6f15af4: the Classic layout (Original camera style), camera keys page (group 6): camera_up row 1, camera_down row 2.
	Panel->Values["camera_style"] = 0;
	if (!TestTrue(TEXT("the Classic layout is on"), Panel->ClassicLayout())) return false;
	Panel->Keys["classic/camera_up"] = {"Up"};
	Panel->Keys["classic/camera_down"] = {"Down"};
	for (auto& [Action, Keys] : Panel->Keys)
		if (Action.rfind("classic/", 0) == 0 && Action != "classic/camera_up" && Action != "classic/camera_down")
			Keys.erase(std::remove(Keys.begin(), Keys.end(), std::string("Up")), Keys.end());
	Panel->ShowGroup(6);
	const SEIOptions::FRow* UpRow = Panel->Rows.Find(1);
	if (!TestTrue(TEXT("the camera_up row is listed"), UpRow && UpRow->Name == TEXT("camera_up"))) return false;
	const FString UpLabel = UpRow->Label;
	Panel->Sel = 2;  // camera_down
	Panel->bWaiting = true;
	Panel->PressKey(EKeys::Up);
	TestEqual(TEXT("Up, bound to the classic camera_up, raised one prompt"), Panel->Boxes, 1);
	TestTrue(TEXT("the prompt is up"), Box->IsUp());
	TestFalse(TEXT("it does not print the layout's raw id (before: classic/camera_up)"), Box->Message.Contains(TEXT("classic/")));
	TestTrue(TEXT("it names that action's own label"), Box->Message.Contains(UpLabel));
	Box->Answer(false);

	// AUD-902dfe4: the direct keys page (group 25): direct_sprint row 9, direct_attack row 10.
	Panel->Keys["direct_sprint"] = {"LeftShift"};
	Panel->Keys["direct_attack"] = {"F"};
	for (auto& [Action, Keys] : Panel->Keys)
		if (Action.rfind("direct_", 0) == 0 && Action != "direct_sprint")
			Keys.erase(std::remove_if(Keys.begin(), Keys.end(), [](const std::string& K) { return K == "LeftShift" || K == "RightShift"; }), Keys.end());
	Panel->ShowGroup(ei::options::DirectKeysGroup);
	const FString SprintLabel = Panel->Rows.FindRef(9).Label;
	Panel->Sel = 10;  // direct_attack
	Panel->bWaiting = true;
	const int32 BoxesBefore = Panel->Boxes;
	Panel->PressKey(EKeys::RightShift);
	TestEqual(TEXT("RightShift is the key LeftShift sprint holds: a prompt (before: none)"), Panel->Boxes, BoxesBefore + 1);
	TestTrue(TEXT("the prompt is up and names sprint"), Box->IsUp() && Box->Message.Contains(SprintLabel));
	Box->Answer(true);
	TestTrue(TEXT("attack holds the key now"), ei::options::holdsKey(Panel->Keys["direct_attack"], "RightShift"));
	TestFalse(TEXT("sprint lost both shifts (before: LeftShift stayed, both fired)"),
		ei::options::holdsKey(Panel->Keys["direct_sprint"], "LeftShift") || ei::options::holdsKey(Panel->Keys["direct_sprint"], "RightShift"));
	// The other order: sprint on RightShift, attack asks for LeftShift.
	Panel->Keys["direct_sprint"] = {"RightShift"};
	Panel->Keys["direct_attack"] = {"F"};
	Panel->Sel = 10;
	Panel->bWaiting = true;
	const int32 BoxesNow = Panel->Boxes;
	Panel->PressKey(EKeys::LeftShift);
	TestEqual(TEXT("LeftShift against a RightShift owner: a prompt"), Panel->Boxes, BoxesNow + 1);
	Box->Answer(false);
	return !HasAnyErrors();
}
#endif
