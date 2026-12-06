#if WITH_DEV_AUTOMATION_TESTS
// AUD-db942d1: the host asked every unit on the map for its hostility to the party and its engagement with each party
// member before the bar selector dropped the dead, hidden, unshown and distant ones. AEIHUD::EnemyBarMayShow is the
// selector's own rule with the relationship granted; the host's loop asks it first and skips the queries for a unit
// it rejects. Every candidate the selector can keep passes it, and each rejected kind is rejected.
#include "EIHUD.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIEnemyBarGateTest, "CursedLands.Campaign.Hud.EnemyBarGateBeforeRelations",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIEnemyBarGateTest::RunTest(const FString& Parameters)
{
	using namespace ei::enemybars;
	View V;
	V.focus = Point{0, 0};
	Unit Near;
	Near.id = 1;
	Near.position = {Range * 0.5, 0};
	TestTrue(TEXT("a near, shown, living stranger may show"), AEIHUD::EnemyBarMayShow(V, Near));
	Unit Far = Near;
	Far.position = {Range * 2.0, 0};
	TestFalse(TEXT("one beyond the bars' range is gated before the queries"), AEIHUD::EnemyBarMayShow(V, Far));
	V.selected.push_back({Range * 2.0, 0});
	TestTrue(TEXT("unless a selected unit stands near it"), AEIHUD::EnemyBarMayShow(V, Far));
	V.selected.clear();
	Unit Dead = Near; Dead.dead = true;
	Unit Hidden = Near; Hidden.hidden = true;
	Unit Fogged = Near; Fogged.visible = false;
	Unit NoModel = Near; NoModel.model = false;
	Unit Party = Near; Party.controller = 0;
	for (const Unit& U : {Dead, Hidden, Fogged, NoModel, Party})
		TestFalse(TEXT("dead, hidden, fogged, modelless and party units are gated"), AEIHUD::EnemyBarMayShow(V, U));
	V.direct = true;
	TestTrue(TEXT("direct control shows a party unit's bar"), AEIHUD::EnemyBarMayShow(V, Party));
	V.direct = false;
	// The gate never drops what the selector keeps: for each case, a kept entry implies the gate passed.
	for (bool bEnemy : {false, true})
		for (const Unit& Base : {Near, Far, Dead, Hidden, Fogged, NoModel, Party})
		{
			Unit U = Base;
			U.partyEnemyTo = bEnemy;
			if (!entries(V, {U}).empty()) TestTrue(TEXT("a kept bar passes the gate"), AEIHUD::EnemyBarMayShow(V, U));
		}
	V.party = false;
	TestFalse(TEXT("no party: no bars and no queries"), AEIHUD::EnemyBarMayShow(V, Near));
	return !HasAnyErrors();
}
#endif
