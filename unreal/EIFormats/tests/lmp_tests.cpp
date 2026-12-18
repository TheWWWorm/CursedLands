// The original multiplayer game's rules. Values marked "oracle" were read from
// Godot with unreal/godot/lmp_oracle.gd on the English data.
#include "../EIFormats_lmp.h"
#include "ei_test.h"

EI_TEST_CASE(testLmpPlainStoryFace, "a story NPC whose character a player plays wears the plain face; Kir, Zak, Kel keep theirs (GitHub #311)") {
    using ei::lmp::plainStoryFace;
    const std::vector<std::string> heroes{"aliana", "drawer"};
    // Before: nothing changed the zone's NPC of the hero's prototype (the same face twice).
    CHECK(plainStoryFace("Aliana", "aliana1", false, heroes));
    CHECK(!plainStoryFace("Aliana", "aliana1", true, heroes));   // the player's own hero
    CHECK(!plainStoryFace("Torn", "torn", false, heroes));        // nobody plays it
    CHECK(!plainStoryFace("Human Hero", "zak", false, {"human hero"}));  // Zak and Kir
    CHECK(!plainStoryFace("Kel", "merc2", false, {"kel"}));       // Kel
    CHECK(!plainStoryFace("", "x", false, {""}));
    // The face: 07 for a man, 15 for a woman, on the body and the head alike.
    CHECK(ei::gear::plainSkin("unhuma") == 7 && ei::gear::plainSkin("unhufe") == 15);
    CHECK(ei::gear::skinIndex(ei::gear::PlainSkin, "unhufe", 3) == 15);
    CHECK(ei::gear::skinIndex(-1, "unhuma", 3) == 3 && ei::gear::skinIndex(5, "unhuma", 3) == 5);
}

EI_TEST_CASE(testLmpBodyLoot, "an LMP hero's body is its owner's and carries the toll and the bag") {
    using namespace ei::lmp;
    CHECK(bodyLootable(-1, 0) && bodyLootable(-1, 3));
    CHECK(bodyLootable(2, 2) && !bodyLootable(2, 0) && !bodyLootable(0, 2));
    const std::vector<std::string> loot = bodyLoot(25, {{"tiny potion 1", 2}, {"nothing", 0}});
    CHECK(loot.size() == 2 && loot[0] == "money[25]" && loot[1] == "tiny potion 1[2]");
    CHECK(bodyLoot(0, {}).empty());
}

EI_TEST_CASE(testLmpPlayerExit, "a player's own exit follows LmpTravel.check_exits") {
    using namespace ei::lmp;
    // Arriving inside an exit with auto_exit: no leaving until it is entered anew.
    PlayerExit o;
    CHECK(exitStep(o, 0, true, false, false) == ExitStep::None);
    CHECK(exitStep(o, 0, true, false, false) == ExitStep::None);
    CHECK(exitStep(o, -1, true, false, false) == ExitStep::None && o.autoExit == -1);
    // A field zone asks with the box, a village-type zone leaves at once.
    CHECK(exitStep(o, 0, true, false, false) == ExitStep::Box);
    CHECK(exitStep(o, -1, true, false, false) == ExitStep::None);
    CHECK(exitStep(o, 1, true, false, false) == ExitStep::None && o.pending == 0);
    CHECK(!answerExit(o, 1, true) && answerExit(o, 0, true));
    CHECK(!answerExit(o, 0, true));
    CHECK(exitStep(o, 0, true, false, false) == ExitStep::Box);
    CHECK(!answerExit(o, 0, false) && !answerExit(o, 0, true));
    PlayerExit v;
    CHECK(exitStep(v, -1, true, true, false) == ExitStep::None);
    CHECK(exitStep(v, 1, true, true, false) == ExitStep::Leave);
    // Without auto_exit only an armed exit counts; a conversation holds it back.
    PlayerExit a;
    CHECK(exitStep(a, -1, false, false, false) == ExitStep::None);
    CHECK(exitStep(a, 2, false, false, false) == ExitStep::None);
    armExit(a, 2, true, true);
    CHECK(exitStep(a, 2, false, false, true) == ExitStep::None && a.armed == 2);
    CHECK(exitStep(a, 2, false, false, false) == ExitStep::Box && a.armed == -1);
    armExit(a, 2, false, true);
    CHECK(a.armed == -1);
}
using namespace ei::lmp;

namespace {
std::vector<QuestZone> sampleQuests() {
    return {{"z9q1", "zone9", {"bz1mpg"}}, {"z3q1", "zone3obr", {"bz1mpg"}}, {"z3q2", "zone3obr", {"bz1mpg"}},
        {"z3q3", "zone3obr", {"bz1mpg"}}, {"z12q1", "zone12", {"bz2mpg"}}, {"z10q1", "zone10", {"bz1mpg"}},
        {"lobby", "zone3obr", {"bz1mpg"}, false}};
}
Cycle sampleCycle() {
    Cycle c;
    c.reset("BZ1MPG");
    c.giverOf = [](const std::string& q) { return q == "z3q1" ? std::string("Nsheriff") : std::string("Elder"); };
    c.nextOffers = [] { return std::vector<std::string>{"z3q2", "z9q1"}; };
    return c;
}
float opValue(const std::vector<VarOp>& ops, const std::string& key, float fallback = -1) {
    float out = fallback;
    for (const VarOp& op : ops) if (op.key == key) out = op.erase ? -2 : op.value;
    return out;
}
}

EI_TEST_CASE(lmpBases, "lmp has the four bases and their trader variables") {
    CHECK(bases().size() == 4);
    CHECK(baseIndex("BZ3MPG") == 2 && baseIndex("gz1g") == -1);
    CHECK(traderVar(0) == "b.smith.constr_1" && traderVar(3) == "b.golem.constr_5" && traderVar(9).empty());
}

EI_TEST_CASE(lmpExitVariable, "lmp pseudo-zone exit uses the original's fixed spelling") {
    CHECK(exitVar("MPGame1") == "z.MPGame1");
    CHECK(exitVar("mpgame1") == "z.MPGame1");
    CHECK(exitVar("bz1mpg") == "z.bz1mpg");
}

EI_TEST_CASE(lmpQuestOrder, "lmp quests of a base sort naturally and skip other bases") {
    const auto q = questsOf(sampleQuests(), "BZ1MPG");
    CHECK((q == std::vector<std::string>{"z3q1", "z3q2", "z3q3", "z9q1", "z10q1"}));
    CHECK(questsOf(sampleQuests(), "bz2mpg") == std::vector<std::string>{"z12q1"});
    CHECK(naturalLess("z9q3", "z10q1") && !naturalLess("z10q1", "z9q3") && !naturalLess("z3q1", "z3q1"));
}

EI_TEST_CASE(lmpOffers, "lmp offers one quest per zone and avoid the last taken") {
    auto firstPick = [](int) { return 0; };
    const auto more = offers(sampleQuests(), "bz1mpg", "z3q1", firstPick, [](const auto&, int) { return 2; });
    CHECK((more == std::vector<std::string>{"z10q1", "z3q2", "z3q3", "z9q1"}));
    const auto full = offers(sampleQuests(), "bz1mpg", "z3q1", firstPick, [](const auto&, int n) { return n; });
    CHECK((full == std::vector<std::string>{"z10q1", "z3q1", "z3q2", "z3q3", "z9q1"}));
    auto out = offers(sampleQuests(), "bz1mpg", "", firstPick);
    CHECK((out == std::vector<std::string>{"z10q1", "z3q1", "z9q1"}));  // groups sorted by mpr
    out = offers(sampleQuests(), "bz1mpg", "Z3Q1", firstPick);
    CHECK((out == std::vector<std::string>{"z10q1", "z3q2", "z9q1"}));
    // A group with one quest keeps it even when it was the last.
    out = offers(sampleQuests(), "bz1mpg", "z9q1", firstPick);
    CHECK(std::find(out.begin(), out.end(), "z9q1") != out.end());
    int asked = 0;
    offers(sampleQuests(), "bz1mpg", "", [&](int n) { asked = std::max(asked, n); return n - 1; });
    CHECK(asked == 3);
}

EI_TEST_CASE(lmpSpeaker, "lmp conversation speaker is the first shown actor but the hero") {
    CHECK(speaker("#show Hero\n#show Nsheriff 1\ntext") == "Nsheriff");  // oracle: z3q1 giver
    CHECK(speaker("#SHOW Huber\n") == "Huber");
    CHECK(speaker("#show hero\nno actors") == "elder");
    CHECK(speaker("") == "elder");
}

EI_TEST_CASE(lmpBaseVars, "lmp base variables open the trader and close the exit") {
    Cycle c = sampleCycle();
    const auto ops = c.baseVars({"b.Nsheriff.intro_1q", "b.Smith.intro_1k"}, [](const std::string& k) { return k == "b.Smith.intro_1k" ? 2.0f : 0.0f; });
    CHECK(opValue(ops, "b.smith.constr_1") == 1);
    CHECK(opValue(ops, "b.Nsheriff.intro_1q") == 1);
    CHECK(opValue(ops, "b.Smith.intro_1k") == 2);  // raised to at least 1, never lowered
    CHECK(opValue(ops, GameZoneVar) == 1);
}

EI_TEST_CASE(lmpCycle, "lmp quest cycle offers takes finishes and completes") {
    Cycle c = sampleCycle();
    auto ops = c.offer();
    CHECK(opValue(ops, "b.Elder.z3q2_1") == 1 && opValue(ops, "b.Elder.z9q1_1") == 1);
    CHECK(c.action("z9q1_1") == 1 && c.action("z3q1_1") == 0 && c.action("intro_1q") == 0);
    CHECK(c.route("mpgame1").empty());  // no quest: the pseudo-zone has no destination

    ops = c.take("Z3Q1", {{"q.z3q1.z3q1", "q.z3q1.z3q1.1"}});
    CHECK(c.quest == "z3q1" && c.last == "z3q1");
    CHECK(opValue(ops, GameZoneVar) == -2);  // erased: the exit opens
    CHECK(opValue(ops, "b.Elder.z3q2_1") == 0 && opValue(ops, "b.Nsheriff.z3q1_2") == 1);
    CHECK(opValue(ops, "q.z3q1.z3q1") == 1);
    CHECK(c.action("z3q1_2") == 2 && c.action("z3q2_1") == 0);
    CHECK(c.route("MPGame1") == "z3q1" && c.route("bz1mpg") == "bz1mpg" && c.route("gz1g").empty());

    ops = c.finish("z3q1");
    CHECK(opValue(ops, "q.z3q1.z3q1.1") == 2 && opValue(ops, "b.Nsheriff.z3q1_3") == 1 && opValue(ops, GameZoneVar) == 1);
    CHECK(c.action("z3q1_3") == 3);
    CHECK(c.quest == "z3q1");  // Still the server's quest until the reward conversation.

    ops = c.complete("z3q1");
    CHECK(c.quest.empty() && c.last == "z3q1");
    CHECK(opValue(ops, "q.z3q1.z3q1") == 2 && opValue(ops, GameZoneVar) == 1);
    CHECK(opValue(ops, "b.Nsheriff.z3q1_3") == 0 && opValue(ops, "b.Elder.z3q2_1") == 1);
}

EI_TEST_CASE(lmpCancel, "lmp cancelling gives the quest back with its variables at zero") {
    Cycle c = sampleCycle();
    c.offer();
    c.take("z3q1", {{"q.z3q1.z3q1"}});
    const auto ops = c.cancel({{"q.z3q1.z3q1"}});
    CHECK(c.quest.empty() && c.last == "z3q1");
    CHECK(opValue(ops, "q.z3q1.z3q1") == 0 && opValue(ops, GameZoneVar) == 1 && opValue(ops, "b.Elder.z9q1_1") == 1);
}

EI_TEST_CASE(lmpFinishOtherQuest, "lmp finishing a quest that is not the server's leaves the topics alone") {
    Cycle c = sampleCycle();
    c.offer();
    const auto ops = c.finish("z9q9");
    CHECK(opValue(ops, "q.z9q9.z9q9.1") == 2 && opValue(ops, GameZoneVar) == -1);
    CHECK(c.action("z9q1_1") == 1);
}

EI_TEST_CASE(lmpToll, "lmp death toll follows the original's numbers") {
    // oracle: Lost Money and Lost XP are .05 in the LMP database.
    const Toll t = toll(533, 0.05f, 0.05f, tollBase(1500, 100, true, 500));
    CHECK(t.moneyLost == 27);
    // PAR-ab7abd7: exact halves round to even, as 66f480's FISTP (before: 1 and 3).
    CHECK(toll(10, 0.05f, 0, 0).moneyLost == 0 && toll(50, 0.05f, 0, 0).moneyLost == 2 && toll(30, 0.05f, 0, 0).moneyLost == 2);
    CHECK(std::fabs(t.debtAdded - 45.0f) < 0.001f);
    CHECK(tollBase(400, 0, true, 500) == 0);  // the starting experience is never lost
    CHECK(tollBase(400, 0, false, 500) == 400);
}

EI_TEST_CASE(lmpCharacter, "lmp character attributes stay within the creation limits") {
    Character c;
    reshape(c);
    // oracle: a new character's complexion with 25 / 25 / 25 is .6, .5.
    CHECK(std::fabs(c.fat - 0.6f) < 0.001f && std::fabs(c.muscle - 0.5f) < 0.001f && c.height == 0.7f);
    CHECK(pointsLeft(c) == 0);
    CHECK(!stepAttr(c, 0, 1));  // the balance is spent
    CHECK(stepAttr(c, 1, -1) && pointsLeft(c) == 1);
    CHECK(stepAttr(c, 0, 1) && c.str == 26);
    for (int i = 0; i < 20; ++i) stepAttr(c, 2, -1);
    CHECK(c.intel == AttrMin);
    for (int i = 0; i < 40; ++i) stepAttr(c, 0, 1);
    CHECK(c.str == AttrMax);
    CHECK(!stepAttr(c, 9, 1));
    CHECK(!complete(c));
    c.name = "Ann";
    c.intel += pointsLeft(c);
    CHECK(complete(c));
}

EI_TEST_CASE(lmpCharacterKit, "lmp character kit is cut to the chosen pieces") {
    Character c;
    c.weapons = {"a", "b"};
    c.quick = {"p"};
    c.spells = {"s", "t"};
    finish(c, "b", "none", "t");
    CHECK(c.weapons == std::vector<std::string>{"b"});
    CHECK(c.quick.empty());
    CHECK(c.spells == std::vector<std::string>{"t"});
}

EI_TEST_CASE(lmpCharacterNames, "lmp character names and files follow the character list") {
    CHECK(nameCharOk(U'Z') && nameCharOk(U'7') && nameCharOk(U' ') && nameCharOk(0x416));  // cyrillic Zhe
    CHECK(!nameCharOk(U'|') && !nameCharOk(U'.') && !nameCharOk(0x2603));
    CHECK(fullName("Ann", "") == "Ann" && fullName("Ann", "Red") == "Ann | Red");
    CHECK(nextFileNumber({}) == 1);
    CHECK(nextFileNumber({"1.mp", "10.MP", "2.mp", "temp.mp", "x3.mp", "selected.cfg"}) == 11);
}

EI_TEST_CASE(lmpAccept, "lmp server refuses a foreign face and clamps a client's numbers") {
    const auto isFace = [](const std::string& p) { return p == "Face"; };
    Character c;
    c.prototype = "Other";
    CHECK(!accept(c, isFace));
    c.prototype = "Face";
    c.money = -5;
    c.exp = -1;
    c.expTotal = NAN;
    c.str = 9000;
    c.name = std::string(80, 'a');
    CHECK(accept(c, isFace));
    CHECK(c.money == 0 && c.exp == 0 && c.expTotal == 0 && c.str == 500 && c.name.size() == 64);
    // PAR-dcc24e4: the experience debt is clamped with the experience (before: a negative debt was kept).
    c.debt = -1.0e6f;
    CHECK(accept(c, isFace) && c.debt == 0);
    c.debt = NAN;
    CHECK(accept(c, isFace) && c.debt == 0);
    c.debt = 5e9f;
    CHECK(accept(c, isFace) && c.debt == 1.0e9f);
    c.debt = 250.0f;
    CHECK(accept(c, isFace) && c.debt == 250.0f);
}

EI_TEST_CASE(lmpMergedMap, "lmp map text joins the base map and the quest maps") {
    CHECK(mergedMap("#zone a", {"#zone b\n", "#zone c"}) == "#zone a\n#zone b\n#zone c");
    CHECK(mergedMap("", {"#zone b"}) == "#zone b");
}

EI_TEST_CASE(testLmpSeparateWorlds, "LmpTravel's separate worlds over one world a process: refuse, away, rejoin") {
	using ei::lmp::Departure;
	ei::lmp::DepartureCase c;
	c.base = "bz1mpg";
	// host_can_leave: the host's world stays in the quest while a guest plays it.
	c.host = true; c.here = "z3q1"; c.to = "bz1mpg"; c.guestsHere = 1;
	CHECK(ei::lmp::departure(c) == Departure::Refuse);
	c.guestsHere = 0;
	CHECK(ei::lmp::departure(c) == Departure::Everyone);
	// The host into the quest takes everyone; an unrouted target is refused.
	c.here = "bz1mpg"; c.to = "z3q1"; c.guestsHere = 2;
	CHECK(ei::lmp::departure(c) == Departure::Everyone);
	c.to = "";
	CHECK(ei::lmp::departure(c) == Departure::Refuse);
	// A guest leaving the quest for the base goes to its own base; the host plays on.
	c.host = false; c.here = "z3q1"; c.to = "BZ1MPG";
	CHECK(ei::lmp::departure(c) == Departure::AwayToBase);
	// A guest's exit from the host's base goes alone: the host and the others stay (AUD-039769e).
	c.here = "bz1mpg"; c.to = "z3q1";
	CHECK(ei::lmp::departure(c) == Departure::Independent);
	c.here = "BZ1MPG"; c.to = "Z3Q1";
	CHECK(ei::lmp::departure(c) == Departure::Independent);
	// The guest's own base: the way to the quest rejoins the host.
	c.host = true; c.away = true; c.here = "bz1mpg"; c.to = "z3q1";
	CHECK(ei::lmp::departure(c) == Departure::RejoinQuest);
	c.to = "bz1mpg";
	CHECK(ei::lmp::departure(c) == Departure::Everyone);
}

EI_TEST_CASE(lmpHandInPayees, "an LMP hand-in pays connected guests and credits a guest at its base, never an orphan") {
    // AUD-13463fe: guest 2 connected, 3 disconnected (its hero kept), 4 at its own base; 5 connected without a
    // cached character yet.
    const HandInPayees p = handInPayees({2, 3, 4}, {2, 5}, {4});
    CHECK((p.live == std::vector<long long>{2, 5}) && (p.atBase == std::vector<long long>{4}));
    CHECK(handInPayees({3}, {}, {}).live.empty() && handInPayees({3}, {}, {}).atBase.empty());
    // PAR-94b7f79: the reward is shared by the players (game.exe CompleteZone): 1000 gold and 2000 exp give two
    // players 500 and 1000 each, three players 333 and 666.67; alone (or a count of 0) the whole.
    CHECK(handInShare(1000, 2000.0f, 2).money == 500 && handInShare(1000, 2000.0f, 2).exp == 1000.0f);
    CHECK(handInShare(1000, 2000.0f, 3).money == 333 && std::abs(handInShare(1000, 2000.0f, 3).exp - 2000.0f / 3.0f) < 0.001f);
    CHECK(handInShare(1000, 2000.0f, 1).money == 1000 && handInShare(1000, 2000.0f, 0).exp == 2000.0f);
    Character c;
    c.money = 100; c.exp = 50; c.expTotal = 900;
    applyCredit(c, {25, 700});
    CHECK(c.money == 125 && c.exp == 750 && c.expTotal == 1600);
    Limits tight; tight.maxMoney = 120; tight.maxExp = 1000;
    applyCredit(c, {25, 700}, tight);
    CHECK(c.money == 120 && c.exp == 1000 && c.expTotal == 1000);
}

EI_TEST_CASE(lmpGuestOverlayQuest, "an LMP guest loads the host's quest overlay, never one it hosted before") {
    // AUD-8420459: a process that hosted z7q1 and then joined a session on z7q2 built z7q1's overlay.
    using namespace ei::lmp;
    CHECK(overlayQuest(true, "z7q1", "z7q2") == "z7q2");
    CHECK(overlayQuest(true, "z7q1", "").empty());
    CHECK(overlayQuest(false, "z7q1", "z7q2") == "z7q1");
    CHECK(overlayQuest(false, "", "z7q2") == "z7q2");
}

EI_TEST_CASE(testLmpExitAutomaticForEveryPlayer, "ONE-b2e11a9: every player's village exit leaves while the player steers, the host's rule") {
    using namespace ei::lmp;
    CHECK(exitAutomatic(true, false, false) && exitAutomatic(true, true, false));
    CHECK(exitAutomatic(false, true, true) && !exitAutomatic(false, true, false) && !exitAutomatic(false, false, true));
    // A guest walking (direct control) into a village exit with auto_exit off leaves without arming it.
    PlayerExit o;
    CHECK(exitStep(o, -1, exitAutomatic(false, true, true), true, false) == ExitStep::None);
    CHECK(exitStep(o, 0, exitAutomatic(false, true, true), true, false) == ExitStep::Leave);
    PlayerExit clicked;
    CHECK(exitStep(clicked, -1, exitAutomatic(false, true, false), true, false) == ExitStep::None);
    CHECK(exitStep(clicked, 0, exitAutomatic(false, true, false), true, false) == ExitStep::None);
}

EI_TEST_CASE(testVillageExitOneRule, "the campaign's and a network player's village exit are one decision (CL-321)") {
    // Each step: the exit the party stands in (-1 none), automatic, busy, and an armed click before the step.
    struct Step { int exit; bool automatic, busy; int arm; };
    const std::vector<std::vector<Step>> runs = {
        {{0, true, false, -1}, {0, true, false, -1}, {-1, true, false, -1}, {0, true, false, -1}},   // start inside, step out, back in
        {{-1, false, false, -1}, {0, false, false, -1}, {0, false, false, 0}, {0, false, false, -1}},  // manual: only an armed exit
        {{-1, true, false, -1}, {0, true, true, -1}, {0, true, false, -1}},                          // a talk holds it
        {{0, false, false, -1}, {0, true, false, -1}, {-1, true, false, -1}, {1, true, false, -1}},
    };
    for (const auto& run : runs) {
        ei::controls::ExitWatch campaign;
        ei::lmp::PlayerExit network;
        for (const Step& s : run) {
            campaign.armed = s.arm >= 0 ? s.arm : campaign.armed;
            network.armed = s.arm >= 0 ? s.arm : network.armed;
            ei::controls::VillageExits v;
            v.automatic = s.automatic;
            v.first = s.exit >= 0 ? s.exit : 0;
            v.inside = s.exit >= 0;
            v.busy = s.busy;
            const bool a = ei::controls::checkVillageExit(campaign, v) >= 0;
            const bool b = ei::lmp::exitStep(network, s.exit, s.automatic, true, s.busy) == ei::lmp::ExitStep::Leave;
            CHECK(a == b);
            CHECK(campaign.armed == network.armed);
        }
    }
    // The shared decision itself: a closed exit holds without consuming; first sight inside does not leave.
    int shown = -2, armed = -1;
    CHECK(!ei::controls::villageExitLeaves(shown, armed, 0, true, false, false) && shown == 0);
    CHECK(!ei::controls::villageExitLeaves(shown, armed, -1, true, false, false) && shown == -1);
    CHECK(!ei::controls::villageExitLeaves(shown, armed, 0, true, false, true) && shown == -1);
    CHECK(ei::controls::villageExitLeaves(shown, armed, 0, true, false, false) && shown == 0);
}

EI_TEST_CASE(lmpOwnersGenerations, "LmpTravel owners: one guest's departure advances only its own generation") {
	// AUD-039769e: host 0 and guests 2, 3 in the base; guest 2 takes the quest alone.
	Owners o;
	o.base = "bz1mpg"; o.quest = "z3q2";
	o.adopt("BZ1MPG", 1, {0, 2, 3});
	CHECK(!o.loading(0) && o.loading(2) && o.loading(3));
	CHECK(o.loaded(2, "bz1mpg", 1) && o.loaded(3, "bz1mpg", 1));
	CHECK(o.accepts(2, "bz1mpg", 1) && o.accepts(3, "bz1mpg", 1));
	CHECK(o.request(2, "MPGame1") == "z3q2");
	CHECK(o.request(2, "z3q3").empty());  // not the taken quest
	CHECK(o.request(2, "bz1mpg").empty());  // already there
	CHECK(o.perform(2, "z3q2", 2, 1) == 2);
	CHECK(o.perform(2, "z3q2", 2, 1) == 0);  // a stale request after it never moves the party again
	CHECK(o.zoneOf(2) == "z3q2" && o.generationOf(2) == 2 && o.entranceOf(2) == 2 && o.loading(2));
	// The others keep their place and generation; the old map's orders from guest 2 are dropped.
	CHECK(o.zoneOf(0) == "bz1mpg" && o.generationOf(0) == 1 && o.accepts(3, "bz1mpg", 1));
	CHECK(!o.accepts(2, "bz1mpg", 1) && !o.accepts(2, "z3q2", 2));
	CHECK(!o.loaded(2, "z3q2", 1) && o.loaded(2, "z3q2", 2) && o.accepts(2, "z3q2", 2));
	CHECK(o.questHeld() == "z3q2" && (o.registered("z3q2") == std::vector<long long>{2}));
	CHECK((o.registered("bz1mpg") == std::vector<long long>{0, 3}));
	CHECK(o.samePlace(0, 3) && !o.samePlace(0, 2));
	// Guest 3 joins the same quest separately; the host stays in the base.
	CHECK(o.request(3, "z3q2") == "z3q2" && o.perform(3, "z3q2", 2, 1) == 2 && o.loaded(3, "z3q2", 2));
	CHECK(o.samePlace(2, 3) && o.zoneOf(0) == "bz1mpg");
	// host_can_leave: the host in the quest with guests there may not go to the base.
	CHECK(o.request(0, "z3q2") == "z3q2" && o.perform(0, "z3q2", 1, 1) == 2);
	CHECK(!o.loading(0) && !o.hostCanLeave() && o.request(0, "bz1mpg").empty());
	CHECK(o.perform(2, "bz1mpg", 1, 2) == 3 && o.perform(3, "bz1mpg", 1, 2) == 3);
	CHECK(o.hostCanLeave() && o.request(0, "bz1mpg") == "bz1mpg");
	// A disconnected player leaves the table; its orders are refused.
	o.leave(3);
	CHECK(!o.has(3) && !o.accepts(3, "bz1mpg", 3) && o.request(3, "z3q2").empty());
	// GitHub #314 stage 2: split while a placed guest is in a zone other than the host's; together it is not.
	CHECK(o.zoneOf(0) == "z3q2" && o.zoneOf(2) == "bz1mpg" && o.split());
	CHECK(o.perform(2, "z3q2", 2, 3) == 4 && !o.split());
	CHECK(o.perform(2, "bz1mpg", 1, 4) == 5 && o.split());
	o.leave(2);
	CHECK(!o.split());
}

EI_TEST_CASE(lmpOwnersHeldQuest, "LmpTravel owners: a quest held for its players is never replaced, an empty one is dropped") {
	Owners o;
	o.base = "bz1mpg"; o.quest = "z3q2";
	o.adopt("bz1mpg", 1, {0, 2});
	CHECK(o.loaded(2, "bz1mpg", 1));
	CHECK(o.perform(2, "z3q2", 1, 1) == 2 && o.loaded(2, "z3q2", 2));
	o.quest = "z3q3";  // the host took another quest in the base
	CHECK(o.request(0, "z3q3").empty());  // z3q2 is still held for guest 2
	CHECK(!o.dropEmptyQuest());
	CHECK(o.perform(2, "bz1mpg", 1, 2) == 3);
	CHECK(o.dropEmptyQuest() && o.questHeld().empty() && o.request(0, "z3q3") == "z3q3");
}
