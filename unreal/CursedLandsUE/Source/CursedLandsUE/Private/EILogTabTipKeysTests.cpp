#if WITH_DEV_AUTOMATION_TESTS
// AUD-1beaee0: the message window's Messages and Collected items tips named L and K, the original defaults, also
// after the player rebound w_text1 / w_text2 in Options. As message_log.gd, the tip names the bound key; an unbound
// action names none.
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EIFormats_hud.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILogTabTipKeysTest, "CursedLands.Campaign.Hud.LogTabTipsNameBoundKeys",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILogTabTipKeysTest::RunTest(const FString& Parameters)
{
	const AEIHUD* Hud = GetDefault<AEIHUD>();
	const ei::options::KeyMap Before = EIOptions::Keys();
	ON_SCOPE_EXIT {EIOptions::Commit(EIOptions::Values(), &Before);};
	const auto Bind = [&](const char* Action, std::vector<std::string> Keys)
	{
		ei::options::KeyMap Map = EIOptions::Keys();
		Map[ei::options::layoutAction(Action, AEIPlayerController::ClassicKeyLayout())] = std::move(Keys);
		return EIOptions::Commit(EIOptions::Values(), &Map);
	};
	const FString Tip = TEXT("Messages\nThe field log.");
	if (!TestTrue(TEXT("rebind Messages"), Bind("w_text1", {"M"}))) return false;
	if (!TestTrue(TEXT("rebind Collected items"), Bind("w_text2", {"J"}))) return false;
	TestEqual(TEXT("Messages names its key (before: L)"), Hud->LogButtonTip(ei::hud::LogButton::Messages, Tip), FString(TEXT("Messages  ( M )\nThe field log.")));
	TestEqual(TEXT("Collected items names its key (before: K)"), Hud->LogButtonTip(ei::hud::LogButton::Items, TEXT("Items")), FString(TEXT("Items  ( J )")));
	if (!TestTrue(TEXT("unbind Messages"), Bind("w_text1", {}))) return false;
	TestEqual(TEXT("an unbound tab names no key"), Hud->LogButtonTip(ei::hud::LogButton::Messages, Tip), Tip);
	TestEqual(TEXT("another button keeps its plain tip"), Hud->LogButtonTip(ei::hud::LogButton::None, TEXT("Close")), FString(TEXT("Close")));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPanelTabTipKeysTest, "CursedLands.Campaign.Hud.PanelTabTipsNameBoundKeys",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPanelTabTipKeysTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	AEIHUD* Hud = World->SpawnActor<AEIHUD>();
	UEIGameDataSubsystem* Data = Hud ? UEIGameDataSubsystem::Get(Hud) : nullptr;
	if (!TestTrue(TEXT("a HUD with the game's tips"), Hud && Data && Data->IsOpen())) return false;
	const ei::options::KeyMap Before = EIOptions::Keys();
	ON_SCOPE_EXIT { EIOptions::Commit(EIOptions::Values(), &Before); };
	const auto Bind = [&](const char* Action, std::vector<std::string> Keys)
	{
		ei::options::KeyMap Map = EIOptions::Keys();
		Map[ei::options::layoutAction(Action, AEIPlayerController::ClassicKeyLayout())] = std::move(Keys);
		return EIOptions::Commit(EIOptions::Values(), &Map);
	};
	const auto Raw = [&](ei::hud::PanelTab Tab) { return Data->TipText(FString::Printf(TEXT("tip %d"), ei::hud::panelTipId(Tab))); };
	if (!TestTrue(TEXT("rebind Hit Locations"), Bind("w_info2", {"H"}))) return false;
	if (!TestTrue(TEXT("unbind Spell Effects"), Bind("w_info4", {}))) return false;
	TestTrue(TEXT("Hit Locations names the bound key (before: the original's)"),
		Hud->PanelTabTip(ei::hud::PanelTab::Parts).Contains(TEXT("( H )")));
	TestEqual(TEXT("an unbound Spell Effects names no key (before: the original's)"),
		Hud->PanelTabTip(ei::hud::PanelTab::Effects), Raw(ei::hud::PanelTab::Effects));
	TestEqual(TEXT("the toggle has no key"), Hud->PanelTabTip(ei::hud::PanelTab::Toggle), Raw(ei::hud::PanelTab::Toggle));
	return !HasAnyErrors();
}
#endif
