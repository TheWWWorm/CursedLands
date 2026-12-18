// Side quests (EIFormats_sidequests.h): a quest map's record and the village's
// offers, the active quest of a zone and the reward due (SideQuests).
#include "../EIFormats_sidequests.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testQuestCodePage, "CL-741: a Russian quest on Western data keeps its title and briefings") {
	// Windows-1251 "Гоблины в развалинах", with an ASCII objective marker.
	const Bytes raw = {0xc3,0xee,0xe1,0xeb,0xe8,0xed,0xfb,' ',0xe2,' ',0xf0,0xe0,0xe7,0xe2,0xe0,0xeb,0xe8,0xed,0xe0,0xf5,
		'\n','#','s','u','b','o','b','j','1'};
	for (int edition : {1250, 1251, 1252}) {
		const int page = sidequests::questCodePage(raw, edition);
		CHECK(page == 1251);
		CHECK(play::parseQuestDoc(text::toUtf8(raw, page)).title == "Гоблины в развалинах");
		CHECK(text::toUtf8({0xc4,0xe0}, page) == "Да");
	}
	CHECK(sidequests::questCodePage({}, 1252) == 1252);
	CHECK(sidequests::questCodePage({0xc4,0xe0}, 1252) == 1252);
	CHECK(sidequests::questCodePage({'G','r',0xfc,0xdf,'e',' ','a','u','s',' ','K',0xf6,'l','n'}, 1252) == 1252);
	CHECK(sidequests::questCodePage({'Z','a',0xbf,0xf3,0xb3,0xe6,' ','g',0xea,0x9c,'l',0xb9}, 1250) == 1250);
	CHECK(sidequests::questCodePage({'A','S','C','I','I'}, 1251) == 1251);
}

EI_TEST_CASE(testJournalRenamedMap, "CL-740: a renamed quest terrain retains its unique campaign minimap") {
	auto campaign = daylight::parseCampaign(
		"#zone gz1g gipat game\n#res\nzone1 zone1\n#maps\n8 6\nzone1map zone1quest\n"
		"#zone elsewhere ingos game\n#maps\n8 6\nzone1map zone1quest\n"
		"#zone village gipat brief\n#maps\n8 6\nzone1map zone1quest\n");
	const auto network = daylight::parseCampaign(
		"#zone z1q1 gipat game\n#res\nzone3 zone3-LMP\n#maps\n8 6\nZone1Map zone1questM\n");
	CHECK(network.zone("z1q1") != nullptr);
	auto quest = *network.zone("z1q1");
	CHECK(sidequests::journalMapZone(campaign, quest) == "gz1g");
	quest.sectorsY = 7;
	CHECK(sidequests::journalMapZone(campaign, quest).empty());
	quest.sectorsY = 6;
	quest.minimap.clear();
	CHECK(sidequests::journalMapZone(campaign, quest).empty());
	quest.minimap = "zone1map";
	auto duplicate = campaign.zones.front();
	duplicate.id = "ambiguous";
	campaign.zones.push_back(duplicate);
	CHECK(sidequests::journalMapZone(campaign, quest).empty());
}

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

EI_TEST_CASE(testSideQuestOnTerrain, "AUD-66cd140 / CL-733: an active side quest is found by its zone's terrain or object map") {
	sidequests::Quest split;
	split.id = "cq1";
	split.mpr = "zonecustom";  // #res zonecustom zonecustomobj
	sidequests::Quest other;
	other.id = "q2";
	other.mpr = "zone2";
	sidequests::Quest six;
	six.id = "z6q1";
	six.mpr = "zone6";  // gz6g: zone6.mob, whose terrain is zone6_2
	const std::vector<sidequests::Quest> quests = {other, split, six};
	std::map<std::string, std::string> states = {{"cq1", "active"}, {"q2", "offered"}};
	CHECK(sidequests::activeOnZone(quests, states, "ZoneCustom", "zonecustomobj") == "cq1");
	CHECK(sidequests::activeOnZone(quests, states, "zone9", "zonecustomobj").empty());  // another zone sharing the objects
	CHECK(sidequests::activeOnZone(quests, states, "zone2", "zone2").empty());  // offered, not active
	states["q2"] = "active";
	CHECK(sidequests::activeOnZone(quests, states, "zone2", "zone2") == "q2");  // a same-name zone still plays
	CHECK(sidequests::activeOnZone(quests, states, "", "").empty());
	// CL-733: the quest names the object map (before: only the terrain zone6_2 counted, and z6q1-z6q3 never merged).
	states["z6q1"] = "active";
	CHECK(sidequests::activeOnZone(quests, states, "zone6_2", "zone6") == "z6q1");
	CHECK(sidequests::questPlaysOn("zone6", "zone6_2", "zone6") && !sidequests::questPlaysOn("zone6", "zone6_2", "zone6x"));
	CHECK(!sidequests::questPlaysOn("", "", ""));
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

EI_TEST_CASE(testSideQuestIdClash, "CL-729: a quest object sharing a NID with the zone's AddMob units moves") {
	// zone7.mob adds four files; the same one twice is read once; a call with no quote is skipped.
	const std::string zone = "AddMob( \"Zone7Zasada.mob\" )\nAddMob(\"Zone7Letter.mob\")\nAddMob( \"zone7zasada.mob\" )\nAddMobX( q )";
	CHECK(sidequests::addMobFiles(zone) == (std::vector<std::string>{"Zone7Zasada.mob", "Zone7Letter.mob"}));
	// z7q1: GoGo 1000084 and an orc 1000033 clash with the ambush; 1000062 (the board) does not.
	const std::set<uint32_t> taken = {1000084, 1000033, 4875, sidequests::QuestIdBase};
	const auto remap = sidequests::questIdRemap({1000062, 1000084, 1000033}, taken);
	CHECK(remap.size() == 2 && remap.at(1000084) == sidequests::QuestIdBase + 1 && remap.at(1000033) == sidequests::QuestIdBase + 2);
	CHECK(sidequests::questIdRemap({1000062, 1000084, 1000033}, taken) == remap);  // every seat and every visit alike
	const std::string script = "GoGo = GetObjectByID( \"1000084\" )\nBoard = GetObjectByID( \"1000062\" )\nQObjKillUnit( \"1000033\" ) \"z7q1\" \"10000840\"";
	CHECK(sidequests::remapObjectIds(script, remap) == "GoGo = GetObjectByID( \"2000000001\" )\nBoard = GetObjectByID( \"1000062\" )\nQObjKillUnit( \"2000000002\" ) \"z7q1\" \"10000840\"");
	CHECK(sidequests::remapObjectIds(script, {}) == script);
	// z3q2's objectives name the unit inside a literal; code calls it too. Other numbers and names stay.
	const std::string objectives = "QObjSeeUnit( \"GetObject(1000084)\" )\nQObjKillUnit(\"GetObjectByID( 1000033 )\")\nX = GetObject( 1000084 )\nMyGetObject(1000084) Sleep(1000084)";
	CHECK(sidequests::remapObjectIds(objectives, remap) == "QObjSeeUnit( \"GetObject(2000000001)\" )\nQObjKillUnit(\"GetObjectByID( 2000000002 )\")\nX = GetObject( 2000000001 )\nMyGetObject(1000084) Sleep(1000084)");
}
