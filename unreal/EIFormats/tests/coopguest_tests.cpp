#include "../EIFormats_progression.h"
#include "../EIFormats_coopguest.h"
#include "../EIFormats_coopcharacter.h"
#include "../EIFormats_coop.h"
#include "../EIFormats_audio.h"
#include "../EIFormats_marks.h"
#include "../EIFormats.h"
#include "ei_test.h"
#include <limits>
using namespace ei::coopguest;

EI_TEST_CASE(testCoopGuestPanelRequest, "coop guest panel requests are baseline-fenced and coalesced") {
    int64_t value=0;
    CHECK(parsePanelGeneration("7",value) && value==7);
    CHECK(parsePanelGeneration("9223372036854775807",value) && value==INT64_MAX);
    for (const char* bad:{"", "0", "07", "+7", "-7", " 7", "7 ", "7x", "9223372036854775808"})
        CHECK(!parsePanelGeneration(bad,value) && value==INT64_MAX);

    PanelRequest current;
    CHECK(!acceptPanelRequest(current,{2,4,1,91},3,4));
    CHECK(!acceptPanelRequest(current,{3,3,1,91},3,4));
    CHECK(!acceptPanelRequest(current,{3,4,1,-1},3,4));
    CHECK(acceptPanelRequest(current,{3,4,1,91},3,4) && current.entity==91);
    CHECK(!acceptPanelRequest(current,{3,4,1,99},3,4) && current.entity==91);
    CHECK(acceptPanelRequest(current,{3,4,2,0},3,4) && current.entity==0);
    CHECK(!acceptPanelRequest(current,{3,4,1,91},3,4) && current.entity==0);
    CHECK(!acceptPanelRequest(current,{3,4,3,91},3,5));
    CHECK(acceptPanelRequest(current,{3,5,1,99},3,5) && current.entity==99);
    CHECK(!orderAllowed(Order::InspectPanel,true,true,false,true));
}

EI_TEST_CASE(testCoopGuestHitFeedback, "coop guest hit batches preserve order and reject stale or malformed feedback") {
    HitFeedback hits[] = {{2, 11, 13, 2, 0, 1, 0.3f, 0.1f},
                          {4, 11, 0, 4},
                          {5, 11, 25, 8}};
    int64_t last=0;
    CHECK(!acceptHitFeedbackBatch(2, 4, 3, 4, hits, 3, last) && last==0);
    CHECK(!acceptHitFeedbackBatch(3, 4, 3, 5, hits, 3, last) && last==0);
    CHECK(!acceptHitFeedbackBatch(3, 4, 3, 4, hits, HitFeedbackMaxBatch+1, last) && last==0);

    hits[2].age=std::numeric_limits<float>::quiet_NaN();
    CHECK(!acceptHitFeedbackBatch(3, 4, 3, 4, hits, 3, last) && last==0);
    hits[2].age=HitFeedbackMaxAge+0.1f;
    CHECK(!acceptHitFeedbackBatch(3, 4, 3, 4, hits, 3, last) && last==0);
    hits[2].age=HitFeedbackMaxAge;
    hits[2].sequence=3;
    CHECK(!acceptHitFeedbackBatch(3, 4, 3, 4, hits, 3, last) && last==0);
    hits[2].sequence=5;
    hits[2].flags=12;
    CHECK(!acceptHitFeedbackBatch(3, 4, 3, 4, hits, 3, last) && last==0);
    hits[2].flags=8;
    hits[0].bloodType=9;
    CHECK(!acceptHitFeedbackBatch(3, 4, 3, 4, hits, 3, last) && last==0);
    hits[0].bloodType=1;
    CHECK(acceptHitFeedbackBatch(3, 4, 3, 4, hits, 3, last) && last==5);
    CHECK(!acceptHitFeedbackBatch(3, 4, 3, 4, hits, 3, last) && last==5);
    hits[0].sequence=6;
    CHECK(acceptHitFeedbackBatch(3, 4, 3, 4, hits, 1, last) && last==6);

    last=0;  // a new active baseline accepts its own stream
    CHECK(acceptHitFeedbackBatch(3, 5, 3, 5, hits, 1, last) && last==6);
}

EI_TEST_CASE(testCoopGuestOrderGates, "coop guest orders follow Session.apply_command's gates") {
    CHECK(orderAllowed(Order::Travel, false, true, false, false));
    CHECK(orderAllowed(Order::Travel, false, true, true, false));
    CHECK(!orderAllowed(Order::Travel, false, false, false, false));
    CHECK(leadsCampaign(2, 2));CHECK(!leadsCampaign(2, 1));CHECK(!leadsCampaign(0, 0));CHECK(!leadsCampaign(-1, -1));
    CHECK(canPickRoute(2, 2, 42, 42, 1, 2));
    CHECK(canPickRoute(2, 2, 42, 42, -1, 2));
    CHECK(!canPickRoute(2, 1, 42, 42, 1, 2));
    CHECK(!canPickRoute(0, 0, 42, 42, 1, 2));
    CHECK(!canPickRoute(2, 2, 41, 42, 1, 2));
    CHECK(!canPickRoute(2, 2, 0, 0, 0, 2));
    CHECK(!canPickRoute(2, 2, 42, 42, -2, 2));
    CHECK(!canPickRoute(2, 2, 42, 42, 2, 2));
    // In the field only the belt, the weapon choice and clicks reach the host.
    CHECK(!orderAllowed(Order::Press, false, false, false, false));
    // PlayerSwap: offers in a village or the map's camp; a withdrawal anywhere; the trader flag always.
    CHECK(!orderAllowed(Order::Swap, false, false, false, false, 0) && orderAllowed(Order::Swap, true, false, false, false, 0));
    CHECK(orderAllowed(Order::Swap, false, false, false, false, 1) && orderAllowed(Order::Trading, false, false, true, false));
    CHECK(orderAllowed(Order::MovieDone, true, false, true, false) && orderAllowed(Order::MovieDone, false, false, true, false));
    CHECK(!orderAllowed(Order::Train, false, false, false, false));
    CHECK(orderAllowed(Order::Belt, false, false, false, false));
    CHECK(orderAllowed(Order::Weapon, false, false, false, false));
    CHECK(orderAllowed(Order::Click, false, false, false, false));
    // A village and the map's camp both dress and train the hero.
    CHECK(orderAllowed(Order::Press, true, false, false, false));
    CHECK(orderAllowed(Order::Train, false, true, false, false));
    // Trades need a known trader in a village, never the map's camp.
    CHECK(!orderAllowed(Order::Trade, false, true, false, true));
    CHECK(!orderAllowed(Order::Trade, true, false, false, false));
    CHECK(orderAllowed(Order::Trade, true, false, false, true));
    // A dead hero does nothing but close a conversation that is up.
    CHECK(!orderAllowed(Order::Press, true, false, true, true));
    CHECK(!orderAllowed(Order::Click, true, false, true, true));
    CHECK(orderAllowed(Order::DialogDone, false, false, true, false));
    CHECK(orderAllowed(Order::LeaveExit, false, false, true, false));
    CHECK(!orderAllowed(Order::Count, true, true, false, true));
}

EI_TEST_CASE(testCoopGuestVillageCommands, "a village refuses a guest's belt, aggression and low gaits as Session.command_allowed") {
    CHECK(!orderAllowed(Order::Belt, true, false, false, false));
    CHECK(!orderAllowed(Order::Aggression, true, false, false, false));
    CHECK(!orderAllowed(Order::Gait, true, false, false, false, 1));
    CHECK(orderAllowed(Order::Gait, true, false, false, false, 2));
    CHECK(orderAllowed(Order::Gait, true, false, false, false, 3));
    CHECK(orderAllowed(Order::Gait, false, false, false, false, 0));
    CHECK(orderAllowed(Order::Aggression, false, false, false, false));
    // The clock and the offers do not ask the hero.
    CHECK(orderAllowed(Order::Clock, true, false, true, false));
    CHECK(orderAllowed(Order::SideQuest, true, false, true, false));
    CHECK(!orderAllowed(Order::Gait, false, false, true, false));
}

EI_TEST_CASE(testCoopGuestBeltCastTarget, "a belt cast keeps the spell's range in place on every seat") {
    using ei::controls::CastTarget;
    BeltItem wand;
    wand.wand = true;
    wand.charge = 10.0f;
    wand.mana = 5.0f;
    // A unit spell on another living unit: ordered; in place only within the spell's range.
    CHECK(beltCastTarget(wand, true, true, false, false, false, 30.0, 10.0) == CastTarget::Unit);
    CHECK(beltCastTarget(wand, true, true, false, false, true, 8.0, 10.0) == CastTarget::Unit);
    CHECK(beltCastTarget(wand, true, true, false, false, true, 30.0, 10.0) == CastTarget::None);
    // The item's own gate still applies.
    wand.mana = 11.0f;
    CHECK(beltCastTarget(wand, true, true, false, false, false, 1.0, 10.0) == CastTarget::None);
    BeltItem potion;
    potion.potion = true;
    potion.point = true;
    // A point potion on the ground: in place only within range.
    CHECK(beltCastTarget(potion, false, false, false, true, false, 30.0, 10.0) == CastTarget::Point);
    CHECK(beltCastTarget(potion, false, false, false, true, true, 30.0, 10.0) == CastTarget::None);
    CHECK(beltCastTarget(potion, false, false, false, false, false, 1.0, 10.0) == CastTarget::None);
}

EI_TEST_CASE(testCoopGuestBeltAim, "a belt item's target follows Game.pending_target") {
    BeltItem potion;
    potion.potion = true;
    // A unit-target potion: its holder only.
    CHECK(beltAim(potion, true, true, true) == BeltAim::Unit);
    CHECK(beltAim(potion, true, false, true) == BeltAim::None);
    CHECK(beltAim(potion, false, false, true) == BeltAim::None);
    // A point potion: a living unit's feet or the ground.
    potion.point = true;
    CHECK(beltAim(potion, true, false, false) == BeltAim::Point);
    CHECK(beltAim(potion, false, false, true) == BeltAim::Point);
    CHECK(beltAim(potion, false, false, false) == BeltAim::None);
    // A wand: any living unit, with the charge for the spell and a caster that can cast.
    BeltItem wand;
    wand.wand = true;
    wand.charge = 10.0f;
    wand.mana = 5.0f;
    CHECK(beltAim(wand, true, false, false) == BeltAim::Unit);
    wand.mana = 11.0f;
    CHECK(beltAim(wand, true, false, false) == BeltAim::None);
    wand.mana = 5.0f;
    wand.cannotCast = true;
    CHECK(beltAim(wand, true, false, false) == BeltAim::None);
    // Anything else on the belt is never aimed.
    CHECK(beltAim(BeltItem{}, true, true, true) == BeltAim::None);
    CHECK(beltArms(5, true) && beltArms(8, true));
    CHECK(!beltArms(8, false) && !beltArms(4, true));
}

EI_TEST_CASE(testCoopGuestPermissions, "a guest's clock and quick keys ask the host's permissions") {
    CHECK(clockPermitted(0, 1) && !clockPermitted(0, 2));
    // AUD-93ee3bd: the co-op clock exists only with sharing on and never in LMP; solo play always has it.
    CHECK(sharedClock(false, false) && sharedClock(true, true));
    CHECK(!sharedClock(true, false));
    // CL-166: a co-op village keeps the world running; solo play keeps its own clock rules.
    CHECK(!sharedClock(true, true, true) && sharedClock(true, true, false) && sharedClock(false, false, true));
    CHECK(clockPermitted(1, 2) && clockPermitted(2, 2) && !clockPermitted(1, 1));
    CHECK(clockKeepsPause(1, true, 2) && !clockKeepsPause(1, true, 3) && !clockKeepsPause(0, true, 2) && !clockKeepsPause(1, false, 2));
    CHECK(quickRefusal(true, 4, false, false) == QuickRefusal::None && quickRefusal(false, 8, false, false) == QuickRefusal::None);
    CHECK(quickRefusal(true, 8, false, false) == QuickRefusal::Host && quickRefusal(false, 4, false, false) == QuickRefusal::Host);
    // GitHub #314 stage 2 (owner Q-143): no save while the party is split, whatever the permission; a load brings the
    // player back (owner Q-154; before, a guest refused its own load and the host did not).
    CHECK(quickRefusal(true, 15, false, true) == QuickRefusal::Split && quickRefusal(true, 0, false, true) == QuickRefusal::Split);
    CHECK(quickRefusal(false, 15, false, true) == QuickRefusal::None && quickRefusal(false, 0, false, true) == QuickRefusal::Host);
    // PAR-7727972: LMP keeps no saves, and says so before anything else.
    CHECK(quickRefusal(true, 15, true, true) == QuickRefusal::Lmp && quickRefusal(false, 0, true, false) == QuickRefusal::Lmp);
}

EI_TEST_CASE(testSoloTripToTheBase, "GitHub #314 stage 2: a guest's own trip to the base and back follows soloTrip") {
    SoloTripCase c;
    c.guest = true; c.heroAlive = true; c.exitOpen = true; c.baseStored = true;
    c.playerZone = "gz4h"; c.hostZone = "GZ4H"; c.exitTarget = "bz4h"; c.base = "BZ4H";
    CHECK(soloTrip(c) == SoloTrip::ToBase);
    // The host's own exits, LMP's travel, a fallen hero, a closed exit, an unvisited base, another target: none.
    auto t = c; t.guest = false; CHECK(soloTrip(t) == SoloTrip::None);
    t = c; t.lmp = true; CHECK(soloTrip(t) == SoloTrip::None);
    t = c; t.heroAlive = false; CHECK(soloTrip(t) == SoloTrip::None);
    t = c; t.exitOpen = false; CHECK(soloTrip(t) == SoloTrip::None);
    t = c; t.baseStored = false; CHECK(soloTrip(t) == SoloTrip::None);
    t = c; t.exitTarget = "gz5g"; CHECK(soloTrip(t) == SoloTrip::None);
    // A guest who is not with the host takes no new trip from there.
    t = c; t.playerZone = "gz5g"; CHECK(soloTrip(t) == SoloTrip::None);
    // At the base without the host: every exit goes back, even one the story keeps closed, so no one is stranded.
    t = c; t.playerZone = "bz4h"; t.exitOpen = false; t.exitTarget = "gz9"; CHECK(soloTrip(t) == SoloTrip::BackToHost);
    t.heroAlive = false; CHECK(soloTrip(t) == SoloTrip::BackToHost);
    // The whole party at the base: ordinary travel.
    t = c; t.playerZone = "bz4h"; t.hostZone = "bz4h"; CHECK(soloTrip(t) == SoloTrip::None);
}

EI_TEST_CASE(testCoopGuestRoles, "a guest's role in the story's temporary parties follows CoopGuestRoles") {
    CHECK(temporaryParty(false, "HeroAlone") && temporaryParty(false, "Pretty") && temporaryParty(false, "JunParty"));
    CHECK(!temporaryParty(false, "") && !temporaryParty(false, "Shaina"));
    CHECK(temporaryParty(true, "Shaina") && !temporaryParty(true, "HeroAlone") && !temporaryParty(true, "FSusel"));
    const Role alone = seedRole("HeroAlone");
    CHECK(alone.prototype == "Human Hero Hadagan" && alone.copyStats && !alone.copyItems && !alone.moveBag);
    const Role pretty = seedRole("Pretty");
    CHECK(pretty.prototype == "Human Hadagan Pretty" && !pretty.copyStats);
    const Role jun = seedRole("JunParty");
    CHECK(jun.prototype == "Jun Male Hero" && jun.copyStats && jun.copyItems && jun.moveBag);
    CHECK(seedRole("Shaina").prototype == "merc8");
    CHECK(seedRole("").prototype.empty());
    CHECK(roleFindsGoToHost(true, true) && !roleFindsGoToHost(false, true) && !roleFindsGoToHost(true, false));
}

EI_TEST_CASE(testCoopGuestTravelRule, "only the host decides a zone exit and the travel map") {
    CHECK(mayLeaveZone(0) && !mayLeaveZone(1));
    CHECK(mayPickTravel(0, true) && !mayPickTravel(1, true) && mayPickTravel(1, false));
}

EI_TEST_CASE(testCoopGuestAloneExit, "a guest alone in an exit hears no_way once per stay") {
    int told = -1;
    const auto report = [](std::initializer_list<int> exits, bool open, int leader, int& previous) {
        PartyExits party;
        for (int n : exits) party.include(n);
        return aloneExit(open ? party.shared() : -1, leader, previous);
    };
    CHECK(report({3}, true, -1, told) == 3 && told == 3);
    CHECK(report({3}, true, -1, told) == -1);        // once per stay
    CHECK(report({-1}, true, -1, told) == -1 && told == -1);
    CHECK(report({3}, true, -1, told) == 3);         // back in: told again
    told = -1;
    CHECK(report({3}, true, 3, told) == -1);         // the host's party is there too
    CHECK(report({3}, false, -1, told) == -1);       // the exit is closed
    CHECK(report({3, 4}, true, -1, told) == -1);     // heroes in different exits
    CHECK(report({}, true, -1, told) == -1);
    CHECK(report({3, -1, 3}, true, -1, told) == -1 && told == -1);
    CHECK(report({3, 3}, true, -1, told) == 3 && told == 3);
    CHECK(report({3, 3}, true, 3, told) == -1 && told == -1);
}

EI_TEST_CASE(testCoopGuestDeathRules, "session death: all dead ends it, revive waits, else respawn with a toll") {
    CHECK(onHeroDied(0, true) == Death::GameOver);
    CHECK(onHeroDied(0, false) == Death::GameOver);
    CHECK(onHeroDied(1, true) == Death::WaitForHelp);
    CHECK(onHeroDied(2, false) == Death::Respawn);
    const Toll t = respawnToll(1000, 500.0f, 0.05f, 0.05f);
    CHECK(t.money == 50 && near(t.debt, 25.0f));
    CHECK(respawnToll(0, 0.0f, 0.05f, 0.05f).money == 0);
    using ei::progression::canHelp;
    CHECK(canHelp(true, true, true, false));
    CHECK(!canHelp(false, true, true, false) && !canHelp(true, false, true, false));
    CHECK(!canHelp(true, true, false, false) && !canHelp(true, true, true, true));
    using ei::progression::revivable;
    CHECK(revivable(true, true, true) && !revivable(false, true, true) && !revivable(true, false, true) && !revivable(true, true, false));
}

EI_TEST_CASE(testCoopGuestShareLoot, "shared loot copies as CoopProgress._give_copies") {
    CHECK((foundItems({"a", "b", "a"}, {"a", "b", "a", "c", "a"}) == std::vector<std::string>{"c", "a"}));
    CHECK(foundItems({"a"}, {}).empty());
    // AUD-987927e: the counts form gives the flattened form's answer without a string per copy.
    CHECK((foundCounts({{"a", 2}, {"b", 1}}, {{"a", 3}, {"b", 1}, {"c", 1}}) == foundItems({"a", "b", "a"}, {"a", "a", "a", "b", "c"})));
    CHECK((foundCounts({{"a", 2}, {"b", 1}}, {{"a", 3}, {"b", 1}, {"c", 1}}) == std::vector<std::string>{"a", "c"}));
    CHECK(foundCounts({{"a", 5}}, {{"a", 2}}).empty());
    CHECK((foundCounts({}, {{"x", 2}}) == std::vector<std::string>{"x", "x"}));
    {
        // 10,000 of one material and one new item: one item found (the flattened snapshots held 20,001 strings).
        const std::vector<std::string> got = foundCounts({{"material", 10000}}, {{"material", 10000}, {"sword", 1}});
        CHECK((got == std::vector<std::string>{"sword"}));
    }
    CHECK(sharing(1, 2) && !sharing(0, 2) && !sharing(1, 1));
    CHECK(purseKey(0, true) == "campaign" && purseKey(1, false) == "campaign" && purseKey(1, true) == "p1");
    // A class hero and the host share a bag: nothing to copy, nobody told.
    Copies c = copiesFor(1, "campaign", {{0, "campaign"}, {1, "campaign"}});
    CHECK(c.purses.empty() && c.told.empty());
    // A guest with its own purse finds: the campaign gets one copy, the host hears of it.
    c = copiesFor(1, "p1", {{0, "campaign"}, {1, "p1"}, {2, "campaign"}});
    CHECK((c.purses == std::vector<std::string>{"campaign"}));
    CHECK((c.told == std::vector<int>{0, 2}));
    // The host finds: each own purse gets a copy, the class hero shares the host's.
    c = copiesFor(0, "campaign", {{0, "campaign"}, {1, "p1"}, {2, "campaign"}});
    CHECK((c.purses == std::vector<std::string>{"p1"}));
    CHECK((c.told == std::vector<int>{1}));
}

EI_TEST_CASE(testCoopGuestBroughtHero, "a brought hero's numbers are made safe as sanitize_hero") {
    CHECK(clampMoney(-5) == 0 && clampMoney(100000000) == MoneyMax && clampMoney(77) == 77);
    CHECK(near(clampExperience(-1.0f), 0.0f) && near(clampExperience(std::nanf("")), 0.0f) && near(clampExperience(12.0f), 12.0f));
    std::vector<std::string> belt{"a", "b", "c", "d", "e", "f"};
    CHECK((capBelt(belt) == std::vector<std::string>{"e", "f"}));
    CHECK(belt.size() == 4);
    std::vector<std::string> small{"a"};
    CHECK(capBelt(small).empty() && small.size() == 1);
    CHECK(mainParty(false, "x", true).empty());
    CHECK(mainParty(true, "Shaina", true) == "FSusel");
    CHECK(mainParty(true, "Shaina", false) == "Shaina");
    CHECK(mainParty(true, "Kir", true) == "Kir");
}

EI_TEST_CASE(testCoopGuestCredit, "progress credit follows CoopProgress._credit_var") {
    const Joiner shared{true, true, true}, behind{false, false, false}, sync{true, false, true};
    CHECK(excludedVar("gtime") && excludedVar("constr.current") && excludedVar("apartyn3") && excludedVar("zt.x") && !excludedVar("q.gz1g.q1"));
    CHECK(creditVar("gtime", 0, 1, 0, 0, shared, true) == Credit::Skip);
    CHECK(creditVar("x", 0, 1, 1, 0, behind, false) == Credit::Skip);  // has it already
    CHECK(creditVar("x", 0, 1, 0, 0, shared, true) == Credit::Give);
    CHECK(creditVar("x", 0, 1, 0, 0, sync, true) == Credit::Give);
    CHECK(creditVar("x", 0, 1, 0, 0, behind, false) == Credit::Dirty);
    // A quest: never after the joiner finished it, never before it reached the place.
    CHECK(creditVar("q.gz2g.q5", 0, 1, 0, 2, sync, true) == Credit::Dirty);
    CHECK(creditVar("q.gz2g.q5", 0, 1, 0, 0, behind, false) == Credit::Dirty);
    CHECK(creditVar("q.gz2g.q5", 0, 1, 0, 0, behind, true) == Credit::Give);
    CHECK(creditVar("q.gz2g.q5", 2, 1, 3, 0, sync, true) == Credit::Dirty);  // moves backwards
    // PAR-48a629c: an objective credited through the quest rule brings the host's open parent quest along.
    CHECK(creditVar("q.gz2g.q5.n1", 0, 1, 0, 0, behind, true, 1) == Credit::GiveWithQuest);  // before: Give alone
    CHECK(creditVar("q.gz2g.q5.n1", 0, 1, 0, 1, behind, true, 1) == Credit::Give);   // the joiner has the quest
    CHECK(creditVar("q.gz2g.q5.n1", 0, 1, 0, 0, behind, true, 2) == Credit::Give);   // the host finished it
    CHECK(creditVar("q.gz2g.q5.n1", 0, 1, 0, 0, behind, true, 0) == Credit::Give);   // the host has none
    CHECK(creditVar("q.gz2g.q5", 0, 1, 0, 0, behind, true, 1) == Credit::Give);      // the quest itself
    CHECK(creditVar("q.gz2g.q5.n1", 0, 1, 0, 0, shared, true, 1) == Credit::Give);   // the whole shared step
    CHECK(reachedZone(true, 0) && reachedZone(false, 1) && !reachedZone(false, 0));
    // AUD-bf4c5be: a player who left is credited nothing until it is back, then only where it is in step.
    Joiner gone{true, true, true};
    detach(gone);
    CHECK(!gone.active && !gone.present && !gone.clean);
    CHECK(creditVar("x", 0, 1, 0, 0, gone, true) == Credit::Skip);
    CHECK(creditVar("q.gz2g.q5", 0, 1, 0, 0, gone, true) == Credit::Skip);
    reattach(gone, false, true);
    CHECK(gone.active && gone.inSync && !gone.present && !gone.clean);
    CHECK(creditVar("x", 0, 1, 0, 0, gone, true) == Credit::Give);
    reattach(gone, false, false);
    CHECK(creditVar("x", 0, 1, 0, 0, gone, true) == Credit::Dirty);
}

EI_TEST_CASE(testCoopFallbackHero, "Session.coop_classes' Human Hero fallback builds only where no class exists") {
    ei::DbValue n;n.kind=ei::DbValue::Kind::String;n.s="Human Hero";
    ei::DbRow proto{{"name",n}},npc{{"name",n}};
    ei::coopcharacter::Draft d;std::string error;
    // The old rule: the fallback the Multiplayer screen offers is refused.
    CHECK(!ei::coopcharacter::build("Human Hero","Guest","Kir",&proto,&npc,d,error));
    CHECK(error=="character_class_invalid");
    CHECK(ei::coopcharacter::allowedIn("Human Hero",false));
    CHECK(!ei::coopcharacter::allowedIn("Human Hero",true));   // a campaign with classes has its list
    CHECK(ei::coopcharacter::allowedIn("Human Mercenary Thief",true));
    CHECK(!ei::coopcharacter::allowedIn("Something Else",false));
    CHECK(ei::coopcharacter::build("Human Hero","Guest","Kir",&proto,&npc,d,error,false));
    CHECK(d.prototype=="Human Hero"&&d.name=="Guest");
}

EI_TEST_CASE(testCoopGuestQuestAndZoneCredits, "coop_progress.gd _settle and zone_entered credit quest items and zones") {
    // A quest item the host gains or uses up is the joiner's when it shares the story and stood as the host.
    Joiner sync; sync.inSync = true;
    Joiner behind; behind.inSync = false;
    CHECK(creditQuestItem(sync, false, false, true));     // gained, the joiner had none
    CHECK(creditQuestItem(sync, true, true, false));      // used up, the joiner had it
    CHECK(!creditQuestItem(behind, false, false, true));  // not in step with the host's story
    CHECK(!creditQuestItem(sync, true, false, true));     // the joiner already had it
    CHECK(!creditQuestItem(sync, false, false, false));   // no change
    // PAR-e9ba709: a joiner that left keeps inSync, but is credited nothing until it is back (_settle: e.active).
    Joiner gone; gone.inSync = true; gone.present = true; gone.clean = true;
    detach(gone);
    CHECK(gone.inSync);
    CHECK(!creditQuestItem(gone, false, false, true));    // before: credited while away
    reattach(gone, false, true);
    CHECK(creditQuestItem(gone, false, false, true));     // back, and it reached the zone
    // The zone left is credited only after a clean, shared stay, never on the first zone or after a load.
    CHECK(creditZoneState(false, false, true, true, true));
    CHECK(!creditZoneState(true, false, true, true, true));
    CHECK(!creditZoneState(false, true, true, true, true));
    CHECK(!creditZoneState(false, false, true, false, true));
    CHECK(!creditZoneState(false, false, true, true, false));
    CHECK(!creditZoneState(false, false, false, true, true));
}

EI_TEST_CASE(testCoopGuestSideQuestsAndSources, "coop_progress.gd _settle side quests and _acknowledged_source") {
    // A side quest's change: the in-step joiner whose copy matched gets it; any other copy has diverged.
    CHECK(creditSideQuest(true, "", "", "active") == SideCredit::Give);
    CHECK(creditSideQuest(true, "active", "active", "") == SideCredit::Give);
    CHECK(creditSideQuest(true, "done", "active", "done") == SideCredit::Dirty);
    CHECK(creditSideQuest(false, "", "", "active") == SideCredit::Dirty);
    CHECK(creditSideQuest(true, "active", "active", "active") == SideCredit::None);
    // A brought save that took every package of the entry's tally replaces it; older or foreign ones do not.
    CHECK(acknowledgedSource(5, true, 5));
    CHECK(acknowledgedSource(5, true, 7));
    CHECK(!acknowledgedSource(5, true, 4));
    CHECK(!acknowledgedSource(5, false, 9));
    CHECK(!acknowledgedSource(0, true, 3));
}

EI_TEST_CASE(testCoopGuestNewOriginAdmission, "coop_progress.gd _admit_new_origin") {
    // The host still at the untouched opening: a pristine new hero shares the story and takes its variables.
    OriginHost h;
    h.originalCampaign = true;
    h.zone = "gz1g";
    h.leadHeroes = 1;
    h.leadPrototype = "Human Hero";
    h.vars = {{"Said1", 1.0f}, {"gtime", 512.0f}, {"zs.gz1g", 3.0f}};
    std::vector<std::pair<std::string, float>> opening;
    CHECK(admitNewOrigin(true, h, opening));
    CHECK(opening.size() == 1 && opening[0].first == "Said1");
    // Not for a hero with its own progress, after a load, or once the host has moved on.
    CHECK(!admitNewOrigin(false, h, opening));
    CHECK(opening.empty());
    OriginHost loading = h; loading.loading = true;
    CHECK(!admitNewOrigin(true, loading, opening));
    OriginHost astral = h; astral.originalCampaign = false;
    CHECK(!admitNewOrigin(true, astral, opening));
    OriginHost later = h; later.zone = "gz3g";
    CHECK(!admitNewOrigin(true, later, opening));
    OriginHost left = h; left.zones = {"gz1g", "gz2g"};
    CHECK(!admitNewOrigin(true, left, opening));
    OriginHost quest = h; quest.vars.push_back({"q.gz1g.Bandits", 1.0f});
    CHECK(!admitNewOrigin(true, quest, opening));
    OriginHost halfway = h; halfway.vars = {{"ZT1", 0.5f}};
    CHECK(!admitNewOrigin(true, halfway, opening));
    OriginHost merc = h; merc.followers = true;
    CHECK(!admitNewOrigin(true, merc, opening));
    OriginHost items = h; items.questItems = true;
    CHECK(!admitNewOrigin(true, items, opening));
    OriginHost sides = h; sides.sideQuests = true;
    CHECK(!admitNewOrigin(true, sides, opening));
    OriginHost other = h; other.leadPrototype = "Elf Hero";
    CHECK(!admitNewOrigin(true, other, opening));
    OriginHost two = h; two.leadHeroes = 2;
    CHECK(!admitNewOrigin(true, two, opening));
    // CampaignState.is_player_var: the opening's own mercenary talks are each player's, not the story.
    OriginHost talks = h; talks.vars.push_back({"b.merc1.n11_1", 1.0f}); talks.vars.push_back({"amerc_5", 2.0f});
    CHECK(admitNewOrigin(true, talks, opening));
    CHECK(excludedVar("b.merc10.n11_10"));
    CHECK(!excludedVar("b.merc2.brief_317"));
}

EI_TEST_CASE(testCoopGuestCheckpointSignatures, "coop_checkpoint.gd signature and eligible") {
    Story a;
    a.vars = {{"Said1", 1.0f}, {"q.gz1g.Bandits", 2.0f}, {"gtime", 33.0f}, {"b.merc1.n11_1", 1.0f}, {"zero", 0.0f}};
    a.visited = {"GZ3G", "gz1g", "gz3g"};
    a.sideQuests = {{"sq1", "active"}};
    a.questItems = {{"fragment", 1}, {"gone", 0}};
    a.zone = "GZ3G";
    a.leadPrototype = "Human Hero";
    // Time, per-player talks, zeros, case and repeats do not change the story; story fields do.
    Story same = a;
    same.vars["gtime"] = 99.0f;
    same.vars.erase("zero");
    same.vars.erase("b.merc1.n11_1");
    same.visited = {"gz1g", "gz3g"};
    same.questItems.erase("gone");
    same.zone = "gz3g";
    CHECK(storyText(a) == storyText(same));
    Story quest = a; quest.vars["q.gz1g.Bandits"] = 3.0f;
    CHECK(storyText(a) != storyText(quest));
    Story zone = a; zone.zone = "gz4g";
    CHECK(storyText(a) != storyText(zone));
    Story side = a; side.sideQuests["sq1"] = "done";
    CHECK(storyText(a) != storyText(side));
    Story item = a; item.questItems["fragment"] = 2;
    CHECK(storyText(a) != storyText(item));
    Story lead = a; lead.leadPrototype = "Elf Hero";
    CHECK(storyText(a) != storyText(lead));
    Story reached = a; reached.visited.push_back("gz4g");
    CHECK(storyText(a) != storyText(reached));
    // eligible: every part must hold.
    Eligibility e{"r", "r", "h", "h", "w", "w", "Human Hero", "Human Hero"};
    CHECK(checkpointEligible(e));
    Eligibility played = e; played.broughtSignature = "r2";
    CHECK(!checkpointEligible(played));
    Eligibility hostMoved = e; hostMoved.hostSignature = "h2";
    CHECK(!checkpointEligible(hostMoved));
    Eligibility worldChanged = e; worldChanged.worldSignature = "w2";
    CHECK(!checkpointEligible(worldChanged));
    Eligibility otherLead = e; otherLead.broughtLead = "Elf Hero";
    CHECK(!checkpointEligible(otherLead));
    Eligibility noReceipt = e; noReceipt.receipt.clear(); noReceipt.broughtSignature.clear();
    CHECK(!checkpointEligible(noReceipt));
    CHECK(clearedByCheckpoint("q.gz1g.Bandits"));
    CHECK(!clearedByCheckpoint("gtime"));
}

EI_TEST_CASE(testCoopGuestTornadoReplica, "coop guest tornadoes follow the host's rows") {
    // AUD-c328995: the guest's copy shows the host's set where each is now and moves on between rows.
    namespace t = ei::weather::tornado;
    t::State s;
    const std::vector<float> one = {3, 10, 20, 0.5f, -0.25f, 200, 4};
    CHECK(t::validReplica(one) && t::validReplica({}));
    t::ReplicaStep step = t::applyReplica(s, one);
    CHECK(step.added.size() == 1 && step.added[0] == 3 && step.removed.empty() && s.list.size() == 1 && s.nextId == 4);
    t::advanceReplica(s);
    CHECK(s.list[0].p.x == 10.5f && s.list[0].p.y == 19.75f && s.list[0].life == 199 && s.list[0].age == 5 && s.tick == 1);
    // The host's next row corrects the place; the same id is no new tornado.
    step = t::applyReplica(s, {3, 11, 19, 0.5f, -0.25f, 190, 14, 5, 0, 0, 0, 0, 50, 0});
    CHECK(step.added.size() == 1 && step.added[0] == 5 && step.removed.empty() && s.list[0].p.x == 11.0f && s.list[0].life == 190);
    // A missing id ends; an empty set ends them all.
    step = t::applyReplica(s, {5, 0, 0, 0, 0, 40, 10});
    CHECK(step.removed.size() == 1 && step.removed[0] == 3 && s.list.size() == 1);
    step = t::applyReplica(s, {});
    CHECK(step.removed.size() == 1 && s.list.empty());
    // Refused: a partial row, a duplicate id, a fraction, a negative life, too many, not finite. Nothing changes.
    t::applyReplica(s, one);
    for (const std::vector<float>& bad : std::vector<std::vector<float>>{{3, 1, 2}, {3, 0, 0, 0, 0, 1, 0, 3, 0, 0, 0, 0, 1, 0},
             {1.5f, 0, 0, 0, 0, 1, 0}, {2, 0, 0, 0, 0, -1, 0}, {2, 0, 0, 0, 0, 1, 0, 0},
             {2, std::numeric_limits<float>::infinity(), 0, 0, 0, 1, 0}, {2, 0, 0, 20, 0, 1, 0}}) {
        CHECK(!t::validReplica(bad));
        step = t::applyReplica(s, bad);
        CHECK(step.added.empty() && step.removed.empty() && s.list.size() == 1 && s.list[0].id == 3);
    }
    std::vector<float> many;
    for (int i = 1; i <= t::MaxReplica + 1; ++i) many.insert(many.end(), {float(i), 0, 0, 0, 0, 1, 0});
    CHECK(!t::validReplica(many));
}

EI_TEST_CASE(testCoopGuestEffectLedger, "coop guest unit effects take only this world's newer, whole ledger") {
    // AUD-abf9c2a: unit.gd _apply_buff_snapshot shows the host's effects; a stale or torn ledger changes nothing.
    namespace g = ei::coopguest;
    CHECK(g::validEffectLedger(3, 7, 1, 3, 7, -1, 2, 2, 2, 2, 2));
    CHECK(g::validEffectLedger(3, 7, 0, 3, 7, -1, 0, 0, 0, 0, 0));    // a baseline's first ledger may be empty
    CHECK(!g::validEffectLedger(2, 7, 5, 3, 7, -1, 1, 1, 1, 1, 1));   // another world's epoch
    CHECK(!g::validEffectLedger(3, 6, 5, 3, 7, -1, 1, 1, 1, 1, 1));   // an earlier baseline
    CHECK(!g::validEffectLedger(3, 7, 4, 3, 7, 4, 1, 1, 1, 1, 1));    // not newer than the shown one
    CHECK(!g::validEffectLedger(3, 7, 5, 3, 7, 4, 2, 2, 1, 2, 2));    // a torn row
    CHECK(!g::validEffectLedger(3, 7, 5, 3, 7, 4, 2, 2, 2, 2, 3));
    const size_t over = g::MaxEffectRows + 1;
    CHECK(!g::validEffectLedger(3, 7, 5, 3, 7, 4, over, over, over, over, over));
    auto pages = g::effectPages(260);
    CHECK(pages.size()==2 && pages[0]==256 && pages[1]==4);
    CHECK(g::validEffectLedger(3,7,5,3,7,4,260,260,260,260,260,pages.data(),2));
    CHECK(!g::validEffectLedger(3,7,5,3,7,5,260,260,260,260,260,pages.data(),2));
    CHECK(!g::validEffectLedger(3,7,5,3,7,4,260,260,260,259,260,pages.data(),2));
    CHECK(!g::validEffectLedger(3,7,5,3,7,4,260,260,260,260,260,pages.data(),1));
    pages[1]=0;
    CHECK(!g::validEffectLedger(3,7,5,3,7,4,260,260,260,260,260,pages.data(),2));
    pages[1]=1;
    CHECK(g::validEffectLedger(3,7,5,3,7,4,257,257,257,257,257,pages.data(),2));
}

EI_TEST_CASE(testCoopGuestEffectLedgerNamed, "a joiner's effect replay keeps the host's named flag and ticks") {
    // ONE-fx-ledger: RestoreBuffs warns a named unit's ending effect; the guest's replay passed named=false.
    namespace g = ei::coopguest;
    CHECK(g::effectTicks(g::effectWord(250, true)) == 250);
    CHECK(g::effectNamed(g::effectWord(250, true)));
    CHECK(g::effectTicks(g::effectWord(250, false)) == 250);
    CHECK(!g::effectNamed(g::effectWord(250, false)));
    CHECK(g::effectNamed(g::effectWord(0, true)));
    CHECK(g::effectTicks(g::effectWord(-4, true)) == 0);   // a spent effect
    CHECK(g::effectTicks(-7) == 0);
    CHECK(!g::effectNamed(-7));
}

EI_TEST_CASE(testCoopGuestSceneryStream, "coop guest scenery takes newer whole sections and replays a lever's new state") {
    // AUD-42cb35c / AUD-15ef180 / AUD-e127d00: session.gd levers, objs and add_mob as one stream.
    namespace g = ei::coopguest;
    CHECK(g::acceptScenery(3, 7, 3, 7, 0, 0, -1, -1, 2, 1, 1));       // a baseline's first snapshot
    CHECK(g::acceptScenery(3, 7, 3, 7, -1, 4, 0, 3, 0, 2, 0));        // objects alone, as a lift moves
    CHECK(!g::acceptScenery(2, 7, 3, 7, 1, -1, 0, 0, 1, 0, 0));       // another world
    CHECK(!g::acceptScenery(3, 6, 3, 7, 1, -1, 0, 0, 1, 0, 0));       // an earlier baseline
    CHECK(!g::acceptScenery(3, 7, 3, 7, -1, -1, 0, 0, 0, 0, 0));      // no section
    CHECK(!g::acceptScenery(3, 7, 3, 7, 1, -1, 1, 0, 1, 0, 0));       // a lever revision already taken
    CHECK(!g::acceptScenery(3, 7, 3, 7, -1, 2, 0, 0, 1, 0, 0));       // lever rows without their section
    CHECK(!g::acceptScenery(3, 7, 3, 7, -1, 2, 0, 0, 0, 0, 1));       // files without the lever section
    CHECK(!g::acceptScenery(3, 7, 3, 7, 1, -1, 0, 0, 0, 1, 0));       // object rows without their section
    CHECK(!g::acceptScenery(3, 7, 3, 7, 1, 1, 0, 0, g::SceneryMaxLevers + 1, 0, 0));
    CHECK(!g::acceptScenery(3, 7, 3, 7, 1, 1, 0, 0, 0, g::SceneryMaxObjects + 1, 0));
    CHECK(!g::acceptScenery(3, 7, 3, 7, 1, 1, 0, 0, 0, 0, g::SceneryMaxFiles + 1));
    CHECK(g::leverApply(0, false, 1, true, false) == g::LeverApply::Resume);    // the host switched it
    CHECK(g::leverApply(0, false, 1, false, false) == g::LeverApply::Settle);   // and it has stopped
    CHECK(g::leverApply(1, true, 1, true, false) == g::LeverApply::Permission); // the same switch, still going
    CHECK(g::leverApply(1, false, 1, false, false) == g::LeverApply::Permission);
    CHECK(g::leverApply(1, false, 1, true, true) == g::LeverApply::Resume);     // a late joiner sees it move
    CHECK(g::leverApply(1, true, 1, false, true) == g::LeverApply::Settle);
}

EI_TEST_CASE(testCoopGuestLeverAndTheftOrders, "coop guest lever and theft orders follow Session.command_allowed") {
    // AUD-799ba6c / AUD-98f78d7: "use_lever" and "steal" for the player's own hero, not in a village.
    namespace g = ei::coopguest;
    CHECK(g::Order::Lever > g::Order::InspectPanel && g::Order::Steal > g::Order::Lever && g::Order::Steal < g::Order::Count);
    CHECK(g::orderAllowed(g::Order::Lever, false, false, false, false));
    CHECK(g::orderAllowed(g::Order::Steal, false, false, false, false));
    CHECK(!g::orderAllowed(g::Order::Lever, true, false, false, false));
    CHECK(!g::orderAllowed(g::Order::Steal, true, false, false, false));
    CHECK(!g::orderAllowed(g::Order::Lever, false, false, true, false));
    CHECK(!g::orderAllowed(g::Order::Steal, false, false, true, false));
    CHECK(!g::orderAllowed(g::Order::InspectPanel, false, false, false, false));
}

EI_TEST_CASE(testCoopGuestOrderPathNotice, "coop guest order_path takes one unit's whole notice of the active world") {
    // AUD-953c469: unit.gd _send_motion_notice; the dots then the target, three values each.
    namespace g = ei::coopguest;
    CHECK(g::validOrderPath(5, 5, 1, 0, 3));               // a target alone
    CHECK(g::validOrderPath(5, 5, 1, 3, 3 * 4));           // three dots and the target
    CHECK(!g::validOrderPath(4, 5, 1, 0, 3));              // an older world's
    CHECK(!g::validOrderPath(0, 0, 1, 0, 3));
    CHECK(!g::validOrderPath(5, 5, 2, 0, 3));              // one unit
    CHECK(!g::validOrderPath(5, 5, 1, 4, 3));              // dots modes 0..3
    CHECK(!g::validOrderPath(5, 5, 1, -1, 3));
    CHECK(!g::validOrderPath(5, 5, 1, 0, 0));              // no target
    CHECK(!g::validOrderPath(5, 5, 1, 0, 4));              // a partial point
    CHECK(g::validOrderPath(5, 5, 1, 1, 3 * (g::MaxOrderPathTicks + 1)));
    CHECK(!g::validOrderPath(5, 5, 1, 1, 3 * (g::MaxOrderPathTicks + 2)));
}

EI_TEST_CASE(testCoopGuestLongOrderPath, "coop guest order marks span the reachable route within the packet budget") {
    namespace g = ei::coopguest;
    const auto trail = ei::marks::ghostDots({{4,16},{140,16},{140,60},{220,60}}, -1.0f);
    CHECK(trail.size() > g::MaxOrderPathTicks);
    CHECK(g::orderPathTickIndex(0, trail.size()) == 0);
    const auto final = trail[g::orderPathTickIndex(g::MaxOrderPathTicks - 1, trail.size())];
    CHECK(near(final.x, 220.0f) && near(final.y, 60.0f));
    std::size_t previous = 0;
    for (std::size_t i = 1; i < g::MaxOrderPathTicks; ++i) {
        const std::size_t next = g::orderPathTickIndex(i, trail.size());
        CHECK(next > previous && next < trail.size());
        CHECK(ei::marks::dist2(trail[previous], trail[next]) < 1.0f);
        previous = next;
    }
    // Short routes keep each original tick. A failed route can still send its target alone.
    for (std::size_t i = 0; i < 40; ++i) CHECK(g::orderPathTickIndex(i, 40) == i);
    CHECK(g::validOrderPath(5, 5, 1, ei::marks::NoDots, 3));
}

EI_TEST_CASE(testCoopGuestCampPile, "coop guest camp piles carry whole stacks as counted entries") {
    // AUD-a9c6f24: a Shift-click's 65 copies are one entry, not 65 the order refused.
    namespace g = ei::coopguest;
    std::vector<std::string> pile(65, "potion_hp1");
    pile.push_back("sword1");
    pile.push_back("potion_hp1");
    const auto packed = g::packPile(pile);
    CHECK(packed.size() == 2 && packed[0] == "potion_hp1*66" && packed[1] == "sword1");
    std::vector<std::string> back;
    CHECK(g::unpackPile(packed, 4096, back) && back.size() == 67);
    CHECK(std::count(back.begin(), back.end(), "potion_hp1") == 66 && std::count(back.begin(), back.end(), "sword1") == 1);
    CHECK(!g::unpackPile({"potion_hp1*66"}, 65, back) && back.empty());   // past the economy's limit
    CHECK(!g::unpackPile({"potion_hp1*1"}, 4096, back));                   // a count is two or more
    CHECK(!g::unpackPile({"potion_hp1*"}, 4096, back));
    CHECK(!g::unpackPile({"potion_hp1*x2"}, 4096, back));
    CHECK(!g::unpackPile({"*5"}, 4096, back));
    CHECK(!g::unpackPile({"a*999999"}, 4096 * 1000, back));                // six digits
    std::vector<std::string> kinds;
    for (int i = 0; i < 65; ++i) kinds.push_back("item" + std::to_string(i));
    CHECK(g::packPile(kinds).size() == 65 && !g::unpackPile(g::packPile(kinds), 4096, back));  // one order's kinds
    CHECK(g::unpackPile({}, 4096, back) && back.empty());
}

EI_TEST_CASE(testCoopGuestCompanionCampOrders, "coop guest camp orders may act for an own companion; field orders stay the hero's") {
    for (Order o : {Order::Press, Order::PressSpell, Order::Trade, Order::Repair, Order::RepairAll, Order::Construct,
             Order::Deconstruct, Order::SpellConstr, Order::Train, Order::Untrain, Order::Refund, Order::Weapon})
        CHECK(characterOrder(o));
    for (Order o : {Order::Click, Order::Topic, Order::DialogDone, Order::DialogSkip, Order::Belt, Order::Gait, Order::Aggression,
             Order::Clock, Order::SideQuest, Order::LeaveExit, Order::Swap, Order::Trading, Order::MovieDone, Order::InspectPanel,
             Order::Lever, Order::Steal})
        CHECK(!characterOrder(o));
}

EI_TEST_CASE(testCoopGuestTrainingAtCampOnly, "a coop guest trains, untrains and refunds only at a camp (AUD-1f8a004)") {
    for (Order o : {Order::Train, Order::Untrain, Order::Refund}) {
        CHECK(trainingOrder(o));
        CHECK(campOrderAllowed(o, true) && !campOrderAllowed(o, false));
    }
    // Other orders keep their own checks: the field's are not camp orders, the shop's check the camp themselves.
    for (Order o : {Order::Press, Order::Trade, Order::Repair, Order::SpellConstr, Order::Click, Order::Belt, Order::Weapon})
        CHECK(!trainingOrder(o) && campOrderAllowed(o, false));
}

EI_TEST_CASE(testCoopGuestOrderAcks, "a coop guest's field orders are acknowledged as Game.issue's ORDER_ACKS") {
    using ei::coop::Action;
    // game.gd ORDER_ACKS: move and swarm say MOVE, attack ATTACK, follow FOLLOW (ei::acks codes).
    CHECK(orderAck(uint8_t(Action::Move)) == ei::acks::MOVE);
    CHECK(orderAck(uint8_t(Action::Swarm)) == ei::acks::MOVE);
    CHECK(orderAck(uint8_t(Action::Attack)) == ei::acks::ATTACK);
    CHECK(orderAck(uint8_t(Action::Follow)) == ei::acks::FOLLOW);
    CHECK(orderAck(uint8_t(Action::FormationFollow)) < 0);
    // A cast acks when the AI takes it (CAST / CANT_CAST); stop and the direct steering say nothing here.
    for (Action a : {Action::Stop, Action::Cast, Action::DirectMove, Action::DirectAttack, Action::DirectRelease})
        CHECK(orderAck(uint8_t(a)) == -1);
    CHECK(orderAck(0) == -1);
    CHECK(orderAck(200) == -1);
    // The guest's quiet lines: a crawling or kneeling hero's MOVE says the 0x27 line, standing the order's own.
    CHECK(ei::acks::quietCode(ei::acks::MOVE, true, true) == ei::acks::MOVE);
    CHECK(ei::acks::quietCode(ei::acks::SELECTED, true, false) != ei::acks::SELECTED);
}

EI_TEST_CASE(testCoopGuestVillageOrdersAreTheHostCommands, "ONE-village: a guest's village refusals are the host's commandAllowed list") {
    using ei::controls::commandAllowed;
    for (const bool village : {false, true})
        for (int gait = 0; gait <= 3; ++gait)
            for (const Order o : {Order::Belt, Order::Aggression, Order::Gait, Order::Lever, Order::Steal, Order::Click})
                CHECK(orderAllowed(o, village, false, false, false, gait) == commandAllowed(village, orderCommand(o), gait));
    CHECK(!orderAllowed(Order::Steal, true, false, false, false) && orderAllowed(Order::Steal, false, false, false, false));
    CHECK(!orderAllowed(Order::Gait, true, false, false, false, 1) && orderAllowed(Order::Gait, true, false, false, false, 2));
}

EI_TEST_CASE(testCoopGuestMissRow, "ONE-miss: a missed blow rides the hit feedback alone, without a number or blood") {
    HitFeedback miss{1, 7, 0, HitMiss};
    CHECK(validHitFeedback(miss));
    HitFeedback numbered = miss;
    numbered.number = 3;
    CHECK(!validHitFeedback(numbered));
    HitFeedback mixed = miss;
    mixed.flags = HitMiss | 1;
    CHECK(!validHitFeedback(mixed));
    HitFeedback bleeding = miss;
    bleeding.bloodPart = 0;
    bleeding.bloodType = 1;
    bleeding.bloodLoss = .5f;
    CHECK(!validHitFeedback(bleeding));
    HitFeedback hit{2, 7, 12, 1};
    CHECK(validHitFeedback(hit));
}

EI_TEST_CASE(testCoopGuestLeverSounds, "CL-517 coop guest lever: a guest sounds only for the host's sounded switches") {
    using ei::coopguest::leverSounds;
    CHECK(leverSounds(3, 4, false));    // the host switched (and sounded) once more
    CHECK(!leverSounds(4, 4, false));   // a settle or restore without a switch (before: sounded on any state change)
    CHECK(!leverSounds(0, 4, true));    // the first snapshot takes the count silently
    CHECK(!leverSounds(5, 2, false));   // a count behind the seen one (a new host world) is no switch
}

EI_TEST_CASE(testCoopGuestHeroClaims, "GH-316: a guest continues, makes or brings its hero by choice, not by its name") {
    std::vector<SavedHero> rows(2);
    rows[0].key="naya";rows[0].name="Naya";rows[0].prototype="Human Mercenary Shaivar";rows[0].experience=1200;rows[0].classHero=true;
    rows[1].key="rint";rows[1].name="Rint";rows[1].prototype="Human Mercenary Hadagan Rogue";
    std::map<std::string,int64_t> holders{{"rint",7}};
    // Rint is taken by player 7: shown, marked occupied for anyone else, free for 7 itself.
    const auto offers=heroOffers(rows,holders,3);
    CHECK(offers.size()==2&&!offers[0].occupied&&offers[1].occupied&&offers[0].experience==1200.0f);
    CHECK(!heroOffers(rows,holders,7)[1].occupied);
    CHECK(claimAllowed(rows,holders,3,HeroClaim::Continue,"naya"));
    CHECK(!claimAllowed(rows,holders,3,HeroClaim::Continue,"rint"));
    CHECK(!claimAllowed(rows,holders,3,HeroClaim::Continue,"zak")&&!claimAllowed(rows,holders,3,HeroClaim::None,""));
    CHECK(claimAllowed(rows,holders,3,HeroClaim::New,"")&&claimAllowed(rows,holders,3,HeroClaim::Import,""));
    // The row read: the chosen one, whatever the player is called; none for a new or brought hero; the name without an answer.
    CHECK(claimedRowKey(HeroClaim::Continue,"naya","guest")=="naya");
    CHECK(claimedRowKey(HeroClaim::New,"naya","naya").empty()&&claimedRowKey(HeroClaim::Import,"","naya").empty());
    CHECK(claimedRowKey(HeroClaim::None,"","naya")=="naya");
    // Continuing a class hero never takes the brought save (before: its main hero, Zak, came instead).
    CHECK(!useBrought(HeroClaim::Continue,true)&&useBrought(HeroClaim::Continue,false));
    CHECK(!useBrought(HeroClaim::New,false)&&useBrought(HeroClaim::Import,true)&&useBrought(HeroClaim::None,true));
    CHECK(awaitClaim(true,HeroClaim::None,10,0)&&!awaitClaim(true,HeroClaim::None,HeroClaimWait+1,0));
    CHECK(!awaitClaim(false,HeroClaim::None,0,0)&&!awaitClaim(true,HeroClaim::Continue,0,0));
}
