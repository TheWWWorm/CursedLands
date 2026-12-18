#if WITH_DEV_AUTOMATION_TESTS
// Rules of the touch screen, the travel map, the traders, the AI, the particles and Autochess, run in the game so a
// package's build of them is checked too (before, only the native EIFormats tests covered them).
#include "EIBriefings.h"
#include "EIFormats.h"
#include "EIFormats_aiopts.h"
#include "EIFormats_arena.h"
#include "EIFormats_arena_content.h"
#include "EIFormats_arena_online.h"
#include "EIFormats_hud.h"
#include "EIFormats_shops.h"
#include "EIFormats_touch.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIScript.h"
#include "EITutorial.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitView.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include <array>
#include <cmath>
#include <string>
#include <vector>

// AUD-2041286: after the first of three fingers is lifted, the pinch goes on from where the other two stand. Before, the
// next move was measured from the lifted finger, so the view jumped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedLiftedFingerTest, "CursedLands.Rules.Touch.LiftedFingerDoesNotZoom",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedLiftedFingerTest::RunTest(const FString& Parameters)
{
	ei::touch::Gesture Touch(48.f);
	Touch.press(0, {100, 100}, false);
	Touch.press(1, {150, 100}, false);
	Touch.press(2, {350, 100}, false);
	Touch.release(0, {100, 100}, 100);
	const std::vector<ei::touch::Event> Moved = Touch.move(2, {351, 100});
	if (!TestTrue(TEXT("the two fingers left pinch"), Moved.size() == 1 && Moved[0].kind == ei::touch::Kind::Pair)) return false;
	TestEqual(TEXT("from the first one's place (before: the lifted finger's, 100)"), float(Moved[0].before[0].x), 150.0f);
	TestEqual(TEXT("and the second one's"), float(Moved[0].before[1].x), 350.0f);
	TestEqual(TEXT("to its new place"), float(Moved[0].after[1].x), 351.0f);
	return !HasAnyErrors();
}

// AUD-4d90c30: of two travel map pieces that overlap on the screen the pointer takes the nearer. Before, the depth was
// mixed linearly from the corners, so a sloped piece in front lost to a flat one behind it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedTravelPickTest, "CursedLands.Rules.TravelMap.PointerTakesTheNearerPiece",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedTravelPickTest::RunTest(const FString& Parameters)
{
	using ei::Vec3;
	const ei::hud::CamPoint Pivot = ei::hud::interfacePoint(ei::travel::CenterX, ei::travel::CenterY, ei::travel::Dist);
	const float C = std::cos(ei::travel::Tilt), S = std::sin(ei::travel::Tilt);
	// A point of the view, back in the island's space at angle 0.
	const auto Island = [&](float X, float Y, float Z)
	{
		const float Y2 = Y - Pivot.y, Z2 = Z - Pivot.z;
		return Vec3{X - Pivot.x, Y2 * C + Z2 * S, -Y2 * S + Z2 * C};
	};
	// A flat piece at depth 5 and a sloped one whose depth at its middle on the screen is 2.86.
	const std::vector<Vec3> Flat = {Island(Pivot.x - 50, Pivot.y - 50, 5), Island(Pivot.x + 50, Pivot.y - 50, 5), Island(Pivot.x, Pivot.y + 50, 5)};
	const std::vector<Vec3> Sloped = {Island(Pivot.x - 1, Pivot.y - 1, 2), Island(Pivot.x + 1, Pivot.y - 1, 2), Island(Pivot.x, Pivot.y + 10, 20)};
	float PX = 0, PY = 0;
	for (const Vec3& Corner : Sloped)
	{
		float X = 0, Y = 0;
		if (!TestTrue(TEXT("the sloped piece is on the screen"), ei::travel::project(ei::travel::viewPoint(Corner, 0.0f), X, Y))) return false;
		PX += X / 3.0f;
		PY += Y / 3.0f;
	}
	TestEqual(TEXT("the sloped piece in front is taken (before: the flat one behind)"), ei::travel::pickPiece({Flat, Sloped}, 0.0f, PX, PY), 1);
	TestEqual(TEXT("in either order"), ei::travel::pickPiece({Sloped, Flat}, 0.0f, PX, PY), 0);
	float FX = 0, FY = 0;
	TestTrue(TEXT("a point beside the sloped piece"), ei::travel::project(ei::travel::viewPoint(Island(Pivot.x + 30, Pivot.y - 40, 5), 0.0f), FX, FY));
	TestEqual(TEXT("takes the flat one"), ei::travel::pickPiece({Flat, Sloped}, 0.0f, FX, FY), 0);
	return !HasAnyErrors();
}

// ACC-d895faa: a trader picks a thing's material most readily at a seventh of the thing's price. Before, that price had
// the least chance.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedTraderMaterialTest, "CursedLands.Rules.Trade.MaterialChancePeaksAtTheFittingPrice",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedTraderMaterialTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("the fitting price (before: 0)"), ei::shops::materialChance(700.0f, 100.0f), 109);
	const int32 Dearer = ei::shops::materialChance(700.0f, 120.0f);
	TestTrue(TEXT("half the way to the dearest, half the chance"), Dearer >= 59 && Dearer <= 60);
	TestTrue(TEXT("half the way to the cheapest too"), ei::shops::materialChance(700.0f, 80.0f) >= 59);
	for (const float Price : {0.0f, 59.0f, 60.0f, 140.0f, 141.0f})
		TestEqual(*FString::Printf(TEXT("a price of %.0f keeps the least"), Price), ei::shops::materialChance(700.0f, Price), 10);
	return !HasAnyErrors();
}

// AUD-7657fc9: the AI's damage estimate drops a channel whose 16-bit difference is negative (0x522ae0), so a difference
// of 32777 counts nothing. Before, it counted in full.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedAiDamageTest, "CursedLands.Rules.AI.DamageEstimateIsSixteenBits",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedAiDamageTest::RunTest(const FString& Parameters)
{
	const std::array<int, 7> Bare{};
	ei::aiopts::Option Blow;
	Blow.v = {32777, 0, 0, 0, 0, 0, 0};
	TestEqual(TEXT("a blow past 16 bits counts nothing (before: 32777)"), ei::aiopts::damage(Blow, Bare), 0);
	Blow.v = {32767, 0, 0, 0, 0, 0, 0};
	TestEqual(TEXT("the greatest that fits counts"), ei::aiopts::damage(Blow, Bare), 32767);
	Blow.v = {5, 10, 0, 0, 0, 0, 0};
	TestEqual(TEXT("armour takes each channel down to nothing, not below"), ei::aiopts::damage(Blow, {10, 3, 0, 0, 0, 0, 0}), 7);
	return !HasAnyErrors();
}

// AUD-be71a6d: the flame of a carrier that is gone (no release came) stays where it was. Before, its offset from the
// carrier was read as its place in the world, so it jumped to the map's corner.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedLostCarrierTest, "CursedLands.Rules.Effects.LostCarrierLeavesTheFlameInPlace",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedLostCarrierTest::RunTest(const FString& Parameters)
{
	for (const bool bReleased : {false, true})
	{
		const FString Case = bReleased ? TEXT("released") : TEXT("lost");
		ei::fx::Emitter Flame;
		if (!TestTrue(Case + TEXT(": a campfire's flame"), ei::fx::create(Flame, 0x2001, 5))) return false;
		Flame.ofs = {0.0f, 0.0f, 0.5f};
		ei::fx::attach(Flame, true);
		const ei::Vec3 Held{40.0f, 50.0f, 5.0f};
		const auto At = [&Flame] { return FVector(Flame.wp.x, Flame.wp.y, Flame.wp.z); };
		ei::fx::update(Flame, &Held);
		TestTrue(Case + TEXT(": burns at its carrier"), At().Equals(FVector(40.0, 50.0, 5.5), 1e-3));
		if (bReleased) ei::fx::attach(Flame, false);
		ei::fx::update(Flame, nullptr);
		ei::fx::update(Flame, nullptr);
		TestFalse(Case + TEXT(": no carrier any more"), Flame.hasCarrier);
		TestTrue(Case + TEXT(": and stays there (before, lost: at (0, 0, 0.5))"), At().Equals(FVector(40.0, 50.0, 5.5), 1e-3));
	}
	return !HasAnyErrors();
}

// AUD-713b068: creep rounds past the thirtieth are that round again, places included. Before, an odd late round stood the
// creeps on the other side of the middle line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedLateCreepsTest, "CursedLands.Rules.Arena.LateCreepsKeepTheLastFormation",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedLateCreepsTest::RunTest(const FString& Parameters)
{
	const ei::Database* Db = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db) { Db = Data->Game().db.get(); break; }
	if (!TestNotNull(TEXT("the installed database"), Db)) return false;
	const ei::arena::ContentView View(*Db);
	const ei::arena::Content Creatures = View.stateContent();
	const auto Same = [](const std::vector<ei::arena::Placement>& A, const std::vector<ei::arena::Placement>& B)
	{
		if (A.size() != B.size()) return false;
		for (size_t I = 0; I < A.size(); ++I)
			if (A[I].id != B[I].id || A[I].point.x != B[I].point.x || A[I].point.y != B[I].point.y) return false;
		return true;
	};
	const std::vector<ei::arena::Placement> Last = ei::arena::enemies(30, 7191, Creatures);
	if (!TestFalse(TEXT("round 30 has creeps"), Last.empty())) return false;
	TestTrue(TEXT("round 35 is round 30 again (before: mirrored)"), Same(ei::arena::enemies(35, 7191, Creatures), Last));
	TestTrue(TEXT("round 36 too"), Same(ei::arena::enemies(36, 7191, Creatures), Last));
	TestFalse(TEXT("round 29 is its own"), Same(ei::arena::enemies(29, 7191, Creatures), Last));
	return !HasAnyErrors();
}

// AUD-ce9da59: when the board's ground refuses a bot's new formation, its last one stays if the reserve could not hold
// the units left over. Before, all thirteen went to reserve and the saved run could not be read back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedBotFormationTest, "CursedLands.Rules.Arena.RefusedBotFormationKeepsTheLast",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedBotFormationTest::RunTest(const FString& Parameters)
{
	const ei::Database* Db = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db) { Db = Data->Game().db.get(); break; }
	if (!TestNotNull(TEXT("the installed database"), Db)) return false;
	const ei::arena::ContentView View(*Db);
	const ei::arena::ContentRules Rules(View);
	ei::arena::BotPlanner Planner(Rules);
	ei::arena::Run Bot(View.stateContent());
	Bot.begin(31);
	Bot.training = ei::arena::MaxTraining;
	Bot.army.clear();
	for (int32 I = 0; I < 13; ++I) Bot.recruit(I / 2, 0, 1);  // two of a family at most: nothing combines
	Planner.arrange(Bot, "");
	const int32 Placed = Bot.deployedCount();
	if (!TestTrue(FString::Printf(TEXT("open ground takes a formation (%d of 13)"), Placed), Placed > 0 && 13 - Placed <= ei::arena::savedReserveLimit(false))) return false;
	Planner.cellOpen = [](const ei::arena::Run&, ei::arena::Point, int) { return false; };
	Planner.arrange(Bot, "");
	TestEqual(TEXT("ground that refuses every spot leaves the last formation (before: none on the board)"), Bot.deployedCount(), Placed);
	ei::arena::Run Back(View.stateContent());
	TestTrue(TEXT("the saved run reads back (before: refused)"), Back.restore(Bot.snapshot()));
	TestEqual(TEXT("with the same formation"), Back.deployedCount(), Placed);
	return !HasAnyErrors();
}

namespace
{
// The open campaign's game instance and an isolated world of its own for the unit tests below.
struct FPackagedUnitWorld
{
	UWorld* World = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	~FPackagedUnitWorld()
	{
		if (!World) return;
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}
	bool Begin(FAutomationTestBase& Test)
	{
		UGameInstance* Game = nullptr;
		if (GEngine)
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
				if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db && Open->Game().texts)
				{
					Game = Context.World()->GetGameInstance();
					Data = Open;
					break;
				}
		if (!Test.TestTrue(TEXT("the open campaign"), Game && Data)) return false;
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
			.CreateNavigation(false).CreateAISystem(true);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!Test.TestNotNull(TEXT("an isolated world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		World->InitializeActorsForPlay(FURL());
		return true;
	}
	AEIUnit* Person(double X, bool bParty = false) const
	{
		FEIUnitSpawn Spawn;
		Spawn.Prototype = TEXT("Human Hero");
		const FEIUnitStats Stats = Data->UnitStats(Spawn.Prototype);
		Spawn.Template = Stats.Figure;
		Spawn.Complexion = Stats.Complexion;
		Spawn.Texture = TEXT("default0");
		Spawn.Location.X = X;
		return AEIPlayGameMode::SpawnUnitIn(World, Spawn, bParty);
	}
};
}

// AUD-81b773a: the healing lesson asks for the stamina the cast takes, which follows the caster's intelligence. Before,
// it compared the spell's raw cost, so a clever healer was passed over and a dull one was taught a cast it cannot pay.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedReadyHealTest, "CursedLands.Rules.Tutorial.HealLessonAsksTheRealCost",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedReadyHealTest::RunTest(const FString& Parameters)
{
	FPackagedUnitWorld Fix;
	if (!Fix.Begin(*this)) return false;
	AEIUnit* Healer = Fix.Person(0.0, true);
	if (!TestNotNull(TEXT("a healer"), Healer)) return false;
	const ei::Database* Db = Fix.Data->Game().db.get();
	const float Raw = float(ei::spells::parse(*Db, "healing").mana);
	if (!TestTrue(TEXT("healing costs stamina"), Raw > 1.0f)) return false;
	Healer->bPlayerUnit = true;
	Healer->HP = Healer->Stats.MaxHP = 100.0f;
	Healer->Stats.MaxMana = 1000.0f;
	Healer->Skills.Init(100, 6);
	Healer->Spells = {TEXT("healing")};
	const auto Ready = [&](float Intelligence, float Stamina)
	{
		Healer->Stats.Intel = Intelligence;
		Healer->Mana = Stamina;
		return EITutorial::ReadyHeal(*Healer, Db) == TEXT("healing");
	};
	TestTrue(TEXT("intelligence 50 heals for half the raw cost (before: not ready)"), Ready(50.0f, Raw * 0.75f));
	TestFalse(TEXT("but not for less"), Ready(50.0f, Raw * 0.25f));
	TestTrue(TEXT("intelligence 20 is ready with stamina to spare (control)"), Ready(20.0f, Raw * 2.0f));
	TestFalse(TEXT("but not with the raw cost, a quarter short (before: ready)"), Ready(20.0f, Raw * 1.1f));
	return !HasAnyErrors();
}

// AUD-7623ec8: a village person's shown name belongs to its script id. Before, it was looked up by the map record's
// name, so every unit called Trader was shown as the one trader the texts describe.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedPersonaTest, "CursedLands.Rules.Village.PersonaBelongsToTheScriptId",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedPersonaTest::RunTest(const FString& Parameters)
{
	FPackagedUnitWorld Fix;
	if (!Fix.Begin(*this)) return false;
	// A person the installed texts name.
	std::string Name;
	for (const std::string& Key : Fix.Data->Game().texts->namesWithSuffix(""))
		if (Key.rfind("pers ", 0) == 0 && Key.size() > 5 && Fix.Data->VillagePersona(ei::script::nameId(Key.substr(5))))
		{
			Name = Key.substr(5);
			break;
		}
	if (!TestFalse(TEXT("a named village person in the texts"), Name.empty())) return false;
	AEIUnit* Person = Fix.Person(0.0);
	AEIUnit* Namesake = Fix.Person(500.0);
	if (!TestTrue(TEXT("two villagers"), Person && Namesake)) return false;
	for (AEIUnit* U : {Person, Namesake})
	{
		U->MobName = UTF8_TO_TCHAR(Name.c_str());
		U->HP = U->Stats.MaxHP = 100.0f;
		if (!Cast<AEIUnitAI>(U->GetController()))
			if (auto* AI = Fix.World->SpawnActor<AEIUnitAI>()) AI->Possess(U);
	}
	Person->ScriptId = ei::script::nameId(Name);
	Namesake->ScriptId = 1000535;  // one of the Black Market's four traders
	if (!TestTrue(TEXT("both stand ready to talk"), UEIBriefingSubsystem::VillageTalkReady(Person) && UEIBriefingSubsystem::VillageTalkReady(Namesake)
		&& Person->ScriptId != Namesake->ScriptId)) return false;
	TestTrue(TEXT("the person itself shows its name"), UEIBriefingSubsystem::VillagePersonaReady(Person, Fix.Data));
	TestFalse(TEXT("another unit of the same record name does not (before: it showed it too)"),
		UEIBriefingSubsystem::VillagePersonaReady(Namesake, Fix.Data));
	for (const int64 Trader : {int64(1044438), int64(10000565)})
		TestNull(TEXT("nor do the market's other traders"), Fix.Data->VillagePersona(Trader));
	return !HasAnyErrors();
}

// WPT-e6b1fc2: the panel's doll of a map person wears what its figure wears. Before, it took the person's own armour
// list, which is empty for one who wears the prototype's clothes, and showed it naked.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedDollClothesTest, "CursedLands.Rules.Portrait.MapPersonKeepsItsClothes",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedDollClothesTest::RunTest(const FString& Parameters)
{
	FPackagedUnitWorld Fix;
	if (!Fix.Begin(*this)) return false;
	AEIUnit* Person = Fix.Person(0.0);
	if (!TestNotNull(TEXT("a map person"), Person)) return false;
	Person->bPlayerUnit = false;
	Person->Armors.Reset();
	Person->Weapons.Reset();
	const auto Look = [&] { return EIUnitView::ReadNative(*Person, {}, {}, true).appearance; };
	TestFalse(TEXT("no list of its own: the prototype's clothes (before: an empty list, naked)"), Look().ownArmors);
	TestFalse(TEXT("and the prototype's weapon"), Look().ownWeapons);
	// Control: a party member without armour is shown without it.
	Person->bPlayerUnit = true;
	TestTrue(TEXT("a hero who wears nothing is shown so"), Look().ownArmors && Look().armors.empty());
	Person->Armors = {TEXT("boots")};
	TestTrue(TEXT("and with what it wears"), Look().ownArmors && Look().armors == std::vector<std::string>{"boots"});
	return !HasAnyErrors();
}

// AUD-f9f0b42: two games whose data could not be fingerprinted are not taken for the same game. Before, two empty
// fingerprints matched and the player was let in.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedFingerprintTest, "CursedLands.Rules.Arena.EmptyFingerprintIsRefused",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedFingerprintTest::RunTest(const FString& Parameters)
{
	ei::arena::online::Hello Guest;
	Guest.protocol = ei::arena::online::Protocol;
	Guest.version = "1";
	Guest.hash = "x";
	ei::arena::online::Room Host;
	Host.version = "1";
	Host.hash = "x";
	if (!TestTrue(TEXT("the same game is let in"), ei::arena::online::refusal(Guest, Host).empty())) return false;
	const std::string Differs = "Online autochess requires the same game version and original game data.";
	Host.hash.clear();
	TestTrue(TEXT("a host without a fingerprint refuses"), ei::arena::online::refusal(Guest, Host) == Differs);
	Guest.hash.clear();
	TestTrue(TEXT("a guest without one too (before: let in)"), ei::arena::online::refusal(Guest, Host) == Differs);
	return !HasAnyErrors();
}

// AUD-ee94da2: a save plays with the sandbox switches it was made with. Before, the save held none and took the rule
// profile's present ones.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPackagedSandboxSaveTest, "CursedLands.Campaign.Saves.SandboxSwitchesStayWithTheSave",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIPackagedSandboxSaveTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen()) { World = Context.World(); Data = Open; break; }
	if (!TestTrue(TEXT("the open campaign"), World && Data)) return false;
	EIRulesProfiles::Bind(World, Data->CampaignId());
	if (!TestTrue(TEXT("the rule profiles are ready"), EIRulesProfiles::Ready())) return false;
	const FString Campaign = Data->CampaignId(), Profile = EIRulesProfiles::SelectedId();
	const auto SaveOf = [&Campaign](const FString& Rules)
	{
		UEISaveGame* Save = NewObject<UEISaveGame>();
		Save->CampaignId = Campaign;
		Save->RulesSnapshot = Rules;
		return Save;
	};
	FString Error;
	const FString Before = EIRulesProfiles::Capture();
	ON_SCOPE_EXIT
	{
		FString Ignored;
		if (Before.IsEmpty()) EIRulesProfiles::EndRun();
		else EIRulesProfiles::Restore(*SaveOf(Before), Ignored);
	};
	const auto Snapshot = [&](int32 Invulnerable, int32 Mana)
	{
		ei::ruleprofiles::Snapshot Run{TCHAR_TO_UTF8(*Campaign), TCHAR_TO_UTF8(*Profile), ei::ruleprofiles::defaults()};
		Run.sandbox = ei::ruleprofiles::Sandbox{true, Invulnerable, Mana};
		return FString(UTF8_TO_TCHAR(ei::ruleprofiles::encode(Run).c_str()));
	};
	// Two saves of one profile: made with invulnerability on, and with free mana on.
	const FString First = Snapshot(1, 0), Second = Snapshot(0, 1);
	for (const bool bFirst : {true, false, true})
	{
		const FString Name = bFirst ? TEXT("the first save") : TEXT("the second save");
		if (!TestTrue(Name + TEXT(" loads"), EIRulesProfiles::Restore(*SaveOf(bFirst ? First : Second), Error))) return false;
		const ei::ruleprofiles::Sandbox Now = EIRulesProfiles::ActiveSandbox();
		TestTrue(Name + TEXT(" plays with its own switches (before: the profile's)"), Now.on && Now.invulnerable == (bFirst ? 1 : 0) && Now.mana == (bFirst ? 0 : 1));
		// Saved again, they go along.
		ei::ruleprofiles::Snapshot Again;
		TestTrue(Name + TEXT(" keeps them when saved again"), ei::ruleprofiles::decode(TCHAR_TO_UTF8(*EIRulesProfiles::Capture()), Again)
			&& Again.sandbox && *Again.sandbox == Now);
	}
	// A new game takes the profile's switches and its saves hold them.
	EIRulesProfiles::EndRun();
	const ei::ruleprofiles::Sandbox Own = EIRulesProfiles::ActiveSandbox();
	if (!TestTrue(TEXT("a new game begins"), EIRulesProfiles::BeginRun(EIRulesProfiles::PreferenceRules(), Error))) return false;
	ei::ruleprofiles::Snapshot Fresh;
	TestTrue(TEXT("its saves hold the profile's switches (before: none)"), ei::ruleprofiles::decode(TCHAR_TO_UTF8(*EIRulesProfiles::Capture()), Fresh)
		&& Fresh.sandbox && *Fresh.sandbox == Own);
	return !HasAnyErrors();
}
#endif
