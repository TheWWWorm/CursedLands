// Side quests (EIFormats_sidequests.h): a quest map's record and the village's
// offers, the active quest of a zone and the reward due (SideQuests).
#include "../EIFormats_sidequests.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testSideQuests, "side quest offers and rewards") {
	reg::File r;
	r["Briefing Complete"]["Exp"].numbers = {350.0};
	r["Briefing Complete"]["Money"].numbers = {120.0};
	r["briefing receive"]["give quests"].strings = {" q.gz12k.z12q1 ", ""};
	r["briefing receive"]["give items"].strings = {"ring.gold"};
	const sidequests::Quest q = sidequests::makeQuest("Z12Q1", "The lost ring\r\nFind the ring by the lake.\r\nmore", "#res\nzone12 zone12\n", r);
	CHECK(q.id == "z12q1" && q.mpr == "zone12" && q.title == "The lost ring" && q.desc == "Find the ring by the lake.");
	CHECK(q.exp == 350.0f && q.money == 120);
	CHECK(q.receiveQuests.size() == 1 && q.receiveQuests[0] == "q.gz12k.z12q1" && q.receiveItems == std::vector<std::string>{"ring.gold"});

	std::vector<sidequests::Quest> all(4);
	all[0].id = "z1q1"; all[0].mpr = "zone1";
	all[1].id = "z3q1"; all[1].mpr = "zone3";
	all[2].id = "z12q1"; all[2].mpr = "zone12";
	all[3].id = "z9q1"; all[3].mpr = "nomap";
	auto zoneOf = [](const std::string& m) { return m == "zone1" ? std::string("gz1g") : m == "zone3" ? std::string("gz3g") : m == "zone12" ? std::string("gz12k") : std::string(); };
	auto allodOf = [](const std::string& z) { return z == "gz12k" ? std::string("ingos") : z.empty() ? std::string() : std::string("gipat"); };
	auto visited = [](const std::string& z) { return z == "gz1g" || z == "gz12k"; };
	std::map<std::string, std::string> states;
	// Gipat's village: zone1's quest (visited); not zone3's (unvisited), zone12's (Ingos) nor a map without a zone.
	auto o = sidequests::offers(all, states, zoneOf, visited, allodOf, "gipat");
	CHECK(o.size() == 1 && o[0]->id == "z1q1");
	CHECK(sidequests::offers(all, states, zoneOf, visited, allodOf, "ingos").size() == 1);
	// Rewarded quests are not offered again; an active or done one blocks every offer.
	states["z1q1"] = "rewarded";
	CHECK(sidequests::offers(all, states, zoneOf, visited, allodOf, "gipat").empty());
	states["z12q1"] = "active";
	CHECK(sidequests::offers(all, states, zoneOf, visited, allodOf, "ingos").empty());
	CHECK(sidequests::activeIn(all, states, "gz12k", zoneOf) == "z12q1" && sidequests::activeIn(all, states, "gz1g", zoneOf).empty());
	CHECK(sidequests::rewardDue(all, states, zoneOf, allodOf, "ingos").empty());
	states["z12q1"] = "done";
	CHECK(sidequests::offers(all, states, zoneOf, visited, allodOf, "ingos").empty());
	CHECK(sidequests::rewardDue(all, states, zoneOf, allodOf, "ingos") == "z12q1");
	CHECK(sidequests::rewardDue(all, states, zoneOf, allodOf, "gipat").empty());
	CHECK(sidequests::activeIn(all, states, "gz12k", zoneOf).empty());
	CHECK(sidequests::questOfBriefing("Z12Q1_3") == "z12q1");
}

EI_TEST_CASE(testSideQuestOnTerrain, "AUD-66cd140: an active side quest is found by its zone's terrain") {
	sidequests::Quest split;
	split.id = "cq1";
	split.mpr = "zonecustom";  // #res zonecustom zonecustomobj
	sidequests::Quest other;
	other.id = "q2";
	other.mpr = "zone2";
	const std::vector<sidequests::Quest> quests = {other, split};
	std::map<std::string, std::string> states = {{"cq1", "active"}, {"q2", "offered"}};
	CHECK(sidequests::activeOnTerrain(quests, states, "ZoneCustom") == "cq1");
	CHECK(sidequests::activeOnTerrain(quests, states, "zonecustomobj").empty());  // its .mob is not its terrain
	CHECK(sidequests::activeOnTerrain(quests, states, "zone2").empty());  // offered, not active
	states["q2"] = "active";
	CHECK(sidequests::activeOnTerrain(quests, states, "zone2") == "q2");  // a same-name zone still plays
	CHECK(sidequests::activeOnTerrain(quests, states, "").empty());
}

EI_TEST_CASE(testSideQuestBriefingRewards, "AUD-6f14bd8: a quest map's briefings carry their quest.reg rewards") {
	reg::File r;
	r["Briefing Complete"]["Exp"].numbers = {700.0};
	r["Briefing Complete"]["Money"].numbers = {50.0};
	r["Briefing Complete"]["Remove Items"].strings = {"orc.head"};
	r["briefing receive"]["give quests"].strings = {"q.gz7.z7q1"};
	const sidequests::Quest q = sidequests::makeQuest("Z7Q1", "Orc Delta\r\nClear the delta.", "#res\nzone7 zone7\n", r);
	// The hand-in (_3): before, the dialog read only briefings.db, which has no row for it, and showed nothing.
	const talk::Reward done = sidequests::questBriefingReward(q, "z7q1_3");
	CHECK(done.found && done.experience == 700.0f && done.money == 50);
	CHECK(done.takeItems == std::vector<std::string>{"orc.head"} && done.giveItems.empty());
	const talk::Reward offer = sidequests::questBriefingReward(q, "Z7Q1_1");
	CHECK(offer.found && offer.experience == 0.0f && offer.giveQuests == std::vector<std::string>{"q.gz7.z7q1"});
	// No reject section, another quest's briefing, or no part: nothing.
	CHECK(!sidequests::questBriefingReward(q, "z7q1_2").found);
	CHECK(!sidequests::questBriefingReward(q, "z8q1_3").found && !sidequests::questBriefingReward(q, "z7q1").found);
	CHECK(!sidequests::questBriefingReward(q, "z7q1_4").found);
}
