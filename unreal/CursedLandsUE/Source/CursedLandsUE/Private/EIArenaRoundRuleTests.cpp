#if WITH_DEV_AUTOMATION_TESTS
// The Autochess round's rules on the installed game's own creatures, run in the game so a package's build of them is
// checked too (before, only the native EIFormats tests covered them, over made-up prototypes).
#include "EIFormats.h"
#include "EIFormats_arena.h"
#include "EIFormats_arena_content.h"
#include "EIFormats_arena_online.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

#include <array>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace EIArenaRoundRules
{
const ei::Database* Installed()
{
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db) return Data->Game().db.get();
	return nullptr;
}
int32 Last(const ei::arena::Run& Company, const char* Key)
{
	return Company.history.empty() ? -99 : int32(Company.history.back().get(Key).integer(-99));
}
}

// CL-492 (owner, Q-69): one settlement for every company. A company whose board drew, or won into its mirror's draw, has
// a draw (-1) in its history, with the health the round cost it, offline as online. Before, only an online game wrote
// either: an offline rival's draw was a loss (1) without health_lost.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaRivalHistoryTest, "CursedLands.Rules.Arena.EveryCompanyRecordsDrawsAndHealthLost",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIArenaRivalHistoryTest::RunTest(const FString& Parameters)
{
	const ei::Database* Db = EIArenaRoundRules::Installed();
	if (!TestNotNull(TEXT("the installed database"), Db)) return false;
	const ei::arena::ContentView Content(*Db);
	struct FCase { const TCHAR* Name; bool bLive, bOnline; };
	for (const FCase& Case : {FCase{TEXT("offline, every board fought"), true, false}, FCase{TEXT("offline, duel results"), false, false},
		FCase{TEXT("online"), true, true}})
	{
		const FString Name(Case.Name);
		ei::arena::Tournament League(Content.stateContent());
		League.begin(7191);
		League.wave = 11;
		League.choosePairings();
		League.liveBoards = Case.bLive;
		League.stage = "fight";
		int32 DrawA = -1, DrawB = -1, Lost = -1, Won = -1, DrawPair = -1, LostPair = -1;
		for (int32 I = 0; I < int32(League.pairings.size()); ++I)
		{
			const auto& Pair = League.pairings[size_t(I)];
			if (Pair.a <= 0 || Pair.b <= 0 || Pair.ghost) continue;
			if (DrawPair < 0) { DrawA = Pair.a; DrawB = Pair.b; DrawPair = I; }
			else if (LostPair < 0) { Lost = Pair.a; Won = Pair.b; LostPair = I; }
		}
		if (!TestTrue(Name + TEXT(": two duels between rivals"), DrawPair >= 0 && LostPair >= 0)) return false;
		// Online, one person plays a company that draws and one a company that loses; the others are the computer's.
		if (Case.bOnline) League.humans = {0, DrawA, Lost};
		League.resolve(0, 5.0, {0.0, 0.0}, {3, 0});
		if (Case.bLive)
		{
			for (const int Player : League.alivePlayers())
			{
				if (Player == 0) continue;
				// DrawB's own board is won: the joint draw makes it a draw too.
				if (Player == DrawA) League.recordBoard(Player, -1, {2, 2});
				else if (Player == Lost) League.recordBoard(Player, 1, {0, 3});
				else League.recordBoard(Player, 0, {3, 0});
			}
		}
		else
			for (int32 I = 0; I < int32(League.pairings.size()); ++I)
			{
				if (I == DrawPair) League.recordDuel(I, -1, {2, 2});
				else if (I == LostPair) League.recordDuel(I, 1, {0, 3});
				else League.recordDuel(I, 0, {3, 0});
			}
		if (!TestTrue(Name + TEXT(": the round is settled"), League.stage == "result")) return false;
		using EIArenaRoundRules::Last;
		for (const int32 Player : {DrawA, DrawB})
		{
			TestEqual(FString::Printf(TEXT("%s: company %d drew (before: an offline loss, 1)"), *Name, Player), Last(League.company(Player), "winner"), -1);
			TestEqual(FString::Printf(TEXT("%s: company %d's draw cost its health (before: nothing offline)"), *Name, Player),
				Last(League.company(Player), "health_lost"), int32(League.drawDamage()));
		}
		TestEqual(Name + TEXT(": the beaten company lost"), Last(League.company(Lost), "winner"), 1);
		TestEqual(Name + TEXT(": and the health its enemies left"), Last(League.company(Lost), "health_lost"), int32(League.defeatDamage(3)));
		TestEqual(Name + TEXT(": the winner won"), Last(League.company(Won), "winner"), 0);
		TestEqual(Name + TEXT(": and lost no health"), Last(League.company(Won), "health_lost"), 0);
		TestEqual(Name + TEXT(": the player's own result is its win"), int32(League.lastResult.get("winner").integer(-99)), 0);
		TestEqual(Name + TEXT(": without a loss of health"), int32(League.lastResult.get("health_lost").integer(-99)), 0);
	}
	return !HasAnyErrors();
}

// AUD-2870034: a claimed camp companion that completes its family's copies evolves at once. Before, the merge ran while
// the run was still at its reward, which refuses it, so the copies stayed apart until the next purchase.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaCompanionEvolvesTest, "CursedLands.Rules.Arena.ClaimedCompanionEvolvesAtOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIArenaCompanionEvolvesTest::RunTest(const FString& Parameters)
{
	const ei::Database* Db = EIArenaRoundRules::Installed();
	if (!TestNotNull(TEXT("the installed database"), Db)) return false;
	const ei::arena::ContentView Content(*Db);
	constexpr int32 Family = 13;  // the camp companion's
	const int32 Copies = ei::arena::evolutionCopies(Family, 1);
	if (!TestTrue(TEXT("the companion evolves from several copies"), Copies > 1)) return false;
	ei::arena::Run Run(Content.stateContent());
	Run.begin(31);
	for (int32 I = 0; I < Copies - 1; ++I) Run.recruit(Family, 1, 1);
	const auto Count = [&Run](int32 Rank)
	{
		int32 N = 0;
		for (const auto& E : Run.army) N += E.family == Family && E.rank == Rank ? 1 : 0;
		return N;
	};
	TestEqual(TEXT("one copy short of an evolution"), Count(1), Copies - 1);
	Run.stage = "reward";
	Run.rewards = {ei::arena::Value::Object{{"kind", "companion"}, {"prototype", ei::arena::prototype(Family, 1)}}};
	if (!TestTrue(TEXT("the companion is claimed"), Run.chooseReward(0).empty() && Run.stage == "prepare")) return false;
	TestEqual(TEXT("no copy is left apart (before: all of them)"), Count(1), 0);
	TestEqual(TEXT("they are one evolved ally"), Count(2), 1);
	ei::arena::Run Continued(Content.stateContent());
	TestTrue(TEXT("Continue has the same formation (before: it merged them there)"),
		Continued.restore(Run.snapshot()) && Continued.snapshot() == Run.snapshot());
	return !HasAnyErrors();
}

// AUD-61e1fa2: a rival that a finished board eliminates during the fight keeps its copies until the round settles: the
// fight's save restores it. Before, the pool had them at once, and buying them before Continue overdrew it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaPoolDuringFightTest, "CursedLands.Rules.Arena.EliminatedRivalKeepsItsCopiesThroughTheFight",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIArenaPoolDuringFightTest::RunTest(const FString& Parameters)
{
	const ei::Database* Db = EIArenaRoundRules::Installed();
	if (!TestNotNull(TEXT("the installed database"), Db)) return false;
	const ei::arena::ContentView Content(*Db);
	ei::arena::Tournament League(Content.stateContent());
	League.begin(7191);
	League.wave = 4;
	League.choosePairings();
	League.liveBoards = true;
	League.stage = "fight";
	League.rivalHealth[0] = 1;
	std::map<int, int> Held;
	for (const auto& E : League.company(1).army) Held[E.family] += ei::arena::rankCopies(E.family, E.rank);
	for (const auto& O : League.company(1).shop) if (O.family >= 0) Held[O.family] += ei::arena::rankCopies(O.family, O.rank);
	if (!TestFalse(TEXT("the rival holds copies of the pool"), Held.empty())) return false;
	const std::map<int, int> Fighting = League.poolLeft();
	League.recordBoard(1, 1, {0, 3});
	TestEqual(TEXT("its board eliminates it"), League.health(1), 0);
	TestTrue(TEXT("the pool is unchanged while the others fight (before: its copies were for sale)"), League.poolLeft() == Fighting);
	ei::arena::Tournament Continued(Content.stateContent());
	TestTrue(TEXT("Continue brings it back with the same pool"),
		Continued.restore(League.snapshot()) && Continued.health(1) == 1 && Continued.poolLeft() == Fighting);
	for (const int Player : League.alivePlayers()) if (Player > 0) League.recordBoard(Player, 0, {3, 0});
	League.resolve(0, 5.0, {0.0, 0.0}, {3, 0});
	if (!TestTrue(TEXT("the round is settled"), League.stage == "result")) return false;
	const std::map<int, int> Settled = League.poolLeft();
	for (const auto& [Family, N] : Held)
		TestTrue(FString::Printf(TEXT("family %d's copies are back once it is settled"), Family), Settled.at(Family) >= Fighting.at(Family) + N);
	return !HasAnyErrors();
}

// AUD-1f93c3f: an online round that starts early lets each bot finish its plan before the open equipment choices settle.
// Before, the settlement claimed every company's first offer first, so the bot's own choice was gone. A person who left
// the offer untouched still gets the first one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaEarlyStartTest, "CursedLands.Rules.Arena.EarlyStartKeepsTheBotsChoice",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIArenaEarlyStartTest::RunTest(const FString& Parameters)
{
	const ei::Database* Db = EIArenaRoundRules::Installed();
	if (!TestNotNull(TEXT("the installed database"), Db)) return false;
	const ei::arena::ContentView Content(*Db);
	ei::arena::Tournament League(Content.stateContent());
	League.begin(8123);
	constexpr int32 Bot = 1, Person = 4;
	League.humans = {0, Person};
	for (auto& Plan : League.botPlans) Plan.done = true;
	League.botPlans.at(Bot - 1).done = false;
	int32 Steps = 0;
	League.botStep = [&Steps](ei::arena::Run& Company, int, int, int, ei::arena::BotPlan& Plan)
	{
		++Steps;
		Company.chooseItem(1);  // it prefers the second offer
		Plan.done = true;
	};
	for (const int32 Player : {Bot, Person}) League.company(Player).offerItemsAfter(5);
	const std::vector<std::string> BotOffers = League.company(Bot).pendingItems, PersonOffers = League.company(Person).pendingItems;
	if (!TestTrue(TEXT("both companies have offers, and the bot's differ"),
		BotOffers.size() > 1 && !PersonOffers.empty() && BotOffers[0] != BotOffers[1])) return false;
	ei::arena::online::Game Room(League);
	Room.settleCompanies();
	TestEqual(TEXT("the bot finished its plan"), Steps, 1);
	const auto Kind = [&League](int32 Player)
	{
		const auto& Items = League.company(Player).items;
		return FString(UTF8_TO_TCHAR(Items.empty() ? "" : Items.back().kind.c_str()));
	};
	TestEqual(TEXT("the bot has the piece it chose (before: the first offer)"), Kind(Bot), FString(UTF8_TO_TCHAR(BotOffers[1].c_str())));
	TestEqual(TEXT("the person who left the offer open has the first piece"), Kind(Person), FString(UTF8_TO_TCHAR(PersonOffers[0].c_str())));
	TestTrue(TEXT("no choice is left open"), League.company(Bot).pendingItems.empty() && League.company(Person).pendingItems.empty());
	return !HasAnyErrors();
}
#endif
