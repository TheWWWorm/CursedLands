#if WITH_DEV_AUTOMATION_TESTS
// AUD-1beaee0: the message window's Messages and Collected items tips named L and K, the original defaults, also
// after the player rebound w_text1 / w_text2 in Options. As message_log.gd, the tip names the bound key; an unbound
// action names none.
#include "CanvasTypes.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EnhancedActionKeyMapping.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "EICampaignSubsystem.h"
#include "EIFormats_hud.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Misc/App.h"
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

	// AUD-b6e415c and AUD-baf0d88: the minimap, the spell column and the belt by the same rule. First the keys
	// themselves, on the running host's controller: each action follows its new key and leaves the default.
	AEIPlayerController* Live = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Running = Context.World(); Running && Running != World && Running->IsGameWorld())
			if ((Live = Cast<AEIPlayerController>(Running->GetFirstPlayerController())) != nullptr) break;
	if (!TestTrue(TEXT("the host's player controller"), Live && Live->MappingContext())) return false;
	ON_SCOPE_EXIT { EIOptions::Commit(EIOptions::Values(), &Before); Live->ApplyKeyBindings(); };
	const auto KeysOf = [Live](const TCHAR* Action)
	{
		TArray<FKey> Out;
		for (const FEnhancedActionKeyMapping& M : Live->MappingContext()->GetMappings())
			if (M.Action && M.Action->GetName() == Action) Out.Add(M.Key);
		return Out;
	};
	const auto Rebind = [&](bool bBound)
	{
		return Bind("w_minimap", bBound ? std::vector<std::string>{"K"} : std::vector<std::string>())
			&& Bind("camera_norm", bBound ? std::vector<std::string>{"J"} : std::vector<std::string>())
			&& Bind("spell1", bBound ? std::vector<std::string>{"Y"} : std::vector<std::string>())
			&& Bind("item1", bBound ? std::vector<std::string>{"U"} : std::vector<std::string>());
	};
	if (!TestTrue(TEXT("rebind the minimap, north, first spell and first belt cell"), Rebind(true))) return false;
	Live->ApplyKeyBindings();
	TestEqual(TEXT("the minimap opens on its new key alone (before: M)"), KeysOf(TEXT("IA_Minimap")), TArray<FKey>{EKeys::K});
	TestEqual(TEXT("the camera turns north on its new key alone (before: N)"), KeysOf(TEXT("IA_CameraNorth")), TArray<FKey>{EKeys::J});
	TestEqual(TEXT("the first spell"), KeysOf(TEXT("IA_Spell1")), TArray<FKey>{EKeys::Y});
	TestEqual(TEXT("and the first belt cell"), KeysOf(TEXT("IA_Item1")), TArray<FKey>{EKeys::U});

	constexpr float Width = 1600.0f, Height = 1200.0f;
	auto* Canvas = NewObject<UCanvas>(Hud);
	Canvas->ClipX = Width;
	Canvas->ClipY = Height;
	Hud->SetCanvas(Canvas, nullptr);
	ON_SCOPE_EXIT { Hud->SetCanvas(nullptr, nullptr); };
	Hud->BeltItems.Init(FString(), 8);
	Hud->BeltItems[0] = TEXT("tiny potion 1");
	Hud->BeltTipAt(0, 100.0f, 1.0f);
	const FString Belt = Hud->BeltTip;
	TestTrue(TEXT("the belt tip names the bound key (before: the default)"), Belt.Contains(TEXT("  ( U )")));

	// The minimap's and the spells' tips are made while they are drawn, which takes textures with a resource: only with
	// a renderer (the package; not the editor's -nullrhi game).
	const bool bDrawn = FApp::CanEverRender();
	if (!bDrawn) AddInfo(TEXT("no renderer: the drawn minimap and spell tips are checked on the package"));
	FCanvas Surface(nullptr, nullptr, World, World->GetFeatureLevel());  // collects the draws, never flushed
	Canvas->Canvas = &Surface;
	ON_SCOPE_EXIT { Canvas->Canvas = nullptr; };
	const ei::hud::Minimap SavedMap = AEIHUD::SavedMap;
	ON_SCOPE_EXIT { AEIHUD::SavedMap = SavedMap; };
	AEIPlayerController* Host = World->SpawnActor<AEIPlayerController>();
	if (!TestNotNull(TEXT("the drawn HUD's seat"), Host)) return false;
	const auto MapTipOf = [&](ei::hud::MapButton Button)
	{
		ei::hud::MapLayout L;
		L.width = Width;
		L.height = Height;
		for (float Y = 1.0f; Y < 165.0f; Y += 2.0f)
			for (float X = 781.0f; X < 800.0f; X += 2.0f)
				if (ei::hud::minimapButtonAt(Hud->MapPanel, X, Y) == Button)
				{
					Hud->PaintMinimap(Host, nullptr,
						[](const FVector&, std::vector<ei::hud::MapUnit>&, std::vector<ei::Vec2>&, std::vector<ei::Vec2>&) {},
						true, L.x(X), L.y(Y), 1.0f);
					return Hud->MapTip;
				}
		return FString();
	};
	const auto MapRaw = [&](ei::hud::MapButton Button) { return Data->TipText(FString::Printf(TEXT("tip %d"), ei::hud::minimapTipId(Button))); };
	const auto SpellTipNow = [&] { Hud->DrawSpells(Host, 1.0f); return Hud->SpellTip; };
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(Host);
	const int32 ViewMode = Campaign ? Campaign->LocalViewMode : 1, ControlMode = EIOptions::Get("control_mode");
	ON_SCOPE_EXIT
	{
		Host->Destroy();
		EIOptions::Set("control_mode", ControlMode);
		if (Campaign) Campaign->LocalViewMode = ViewMode;
	};
	FString Spell;
	if (bDrawn)
	{
		Hud->bMapPictureTried = true;
		Hud->MapPicture = EIUnreal::MakeTexture(Data->Game().loadImage("battle00"), true, true);
		Hud->MapSize = {64.0f, 64.0f};
		if (!TestNotNull(TEXT("a minimap picture"), Hud->MapPicture.Get())) return false;
		TestTrue(TEXT("the minimap's button names its key (before: M)"), MapTipOf(ei::hud::MapButton::Toggle).Contains(TEXT("  ( K )")));
		TestTrue(TEXT("the north button names its key (before: N)"), MapTipOf(ei::hud::MapButton::North).Contains(TEXT("  ( J )")));
		TestEqual(TEXT("the zoom button names none"), MapTipOf(ei::hud::MapButton::In), MapRaw(ei::hud::MapButton::In));

		FActorSpawnParameters Spawn;
		Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
		if (!TestNotNull(TEXT("a hero"), Hero)) return false;
		Hero->bPlayerUnit = true;
		Hero->Prototype = TEXT("Human Hero");
		Hero->HP = 100.0f;
		Hero->Skills = {0, 0, 0, 100, 100, 100};
		Hero->Spells = {TEXT("healing"), TEXT("fireball")};
		Host->SelectOnly(Hero);
		// Option control_mode's shoulder view: the spell tiles carry their keys there.
		EIOptions::Set("control_mode", 2);
		// An isolated controller has no net driver. Give it a local player so
		// BeginPlay initializes this seat's view as it does in a running game.
		Host->Player = NewObject<ULocalPlayer>(GEngine);
		if (!TestTrue(TEXT("the drawn HUD belongs to a local player"), Host->IsLocalController())) return false;
		Host->DispatchBeginPlay();
		TestEqual(TEXT("the seat takes the shoulder setting"), Host->DirectViewMode(), 2);
		if (!TestTrue(TEXT("the hero's spells in a direct view"), Host->SpellCaster() == Hero && Host->FieldDirectView())) return false;
		const ei::hud::Rect Cell = ei::hud::spellCell(0, 2, Width, Height);
		Host->PlaceCursor(int32(Cell.x + Cell.w * 0.5f), int32(Cell.y + Cell.h * 0.5f));
		Spell = SpellTipNow();
		TestTrue(TEXT("the spell tip names the bound key (before: the default)"), Spell.Contains(TEXT("  ( Y )")));
		TestTrue(TEXT("and so does its tile in direct control (before: no key)"),
			Hud->SpellShortcutLabels.Num() == 2 && Hud->SpellShortcutLabels[0] == TEXT("Y"));
	}

	// Cleared bindings: no key acts, no tip names one.
	if (!TestTrue(TEXT("clear the four bindings"), Rebind(false))) return false;
	Live->ApplyKeyBindings();
	for (const TCHAR* Action : {TEXT("IA_Minimap"), TEXT("IA_CameraNorth"), TEXT("IA_Spell1"), TEXT("IA_Item1")})
		TestTrue(FString::Printf(TEXT("%s has no key once cleared"), Action), KeysOf(Action).IsEmpty());
	Hud->BeltTipAt(0, 100.0f, 1.0f);
	TestEqual(TEXT("an unbound belt cell names no key"), Hud->BeltTip, Belt.Replace(TEXT("  ( U )"), TEXT("")));
	if (bDrawn)
	{
		TestEqual(TEXT("an unbound minimap button names no key"), MapTipOf(ei::hud::MapButton::Toggle), MapRaw(ei::hud::MapButton::Toggle));
		TestEqual(TEXT("an unbound north button names no key"), MapTipOf(ei::hud::MapButton::North), MapRaw(ei::hud::MapButton::North));
		TestEqual(TEXT("an unbound spell names no key"), SpellTipNow(), Spell.Replace(TEXT("  ( Y )"), TEXT("")));
		TestTrue(TEXT("nor does its tile"), Hud->SpellShortcutLabels.Num() == 2 && Hud->SpellShortcutLabels[0].IsEmpty());
	}
	return !HasAnyErrors();
}
#endif
