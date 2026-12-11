// The zone objectives screen (ui/zone_objectives.gd ZoneObjectives).
#include "../EIFormats.h"
#include "../EIFormats_hud.h"
#include "../EIFormats_sidequests.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testObjectivesLayout, "zone objectives layout") {
	// An 8 x 6 sector zone: the picture 300 x 225 round (580, 190), its UV the top 3/4 of the 256 square.
	const objectives::Picture p = objectives::picture(8, 6);
	CHECK(near(p.rect.x, 430.0f) && near(p.rect.y, 77.5f) && near(p.rect.w, 300.0f) && near(p.rect.h, 225.0f));
	CHECK(near(p.uv[1], 64.0f) && near(p.uv[2], 256.0f) && near(p.uv[3], 256.0f));
	Vec2 z = objectives::zonePoint({128, 96}, 8, 6);
	CHECK(near(z.x, 580.0f) && near(z.y, 190.0f));
	z = objectives::zonePoint({0, 0}, 8, 6);
	CHECK(near(z.x, 430.0f) && near(z.y, 302.5f));
	// Into the map from the nearest edge (the picture's y runs up).
	Vec2 d = objectives::edgeDir({128, 10}, 8, 6);
	CHECK(near(d.x, 0.0f) && near(d.y, 1.0f));
	d = objectives::edgeDir({250, 96}, 8, 6);
	CHECK(near(d.x, 1.0f) && near(d.y, 0.0f));
	const auto t = objectives::triangle({100, 100}, {0, 1}, 1.0f);
	CHECK(near(t[0].x, 100.0f) && near(t[1].x, 90.0f) && near(t[1].y, 120.0f) && near(t[2].x, 110.0f) && near(t[2].y, 120.0f));
	// Entrances: targets with deploy areas; the reachable one with the fewest hours is selected.
	daylight::Zone zone;
	zone.sectorsX = 8;
	zone.sectorsY = 6;
	zone.exits.resize(4);
	zone.exits[0].to = "none";
	zone.exits[1].to = "a";
	zone.exits[1].hasDeploy = true;
	zone.exits[1].deploy[0] = 10;
	zone.exits[1].deploy[1] = 96;
	zone.exits[2].to = "b";
	zone.exits[3].to = "c";
	zone.exits[3].hasDeploy = true;
	zone.exits[3].deploy[0] = 128;
	zone.exits[3].deploy[1] = 180;
	int sel = -2;
	const auto es = objectives::entrances(zone, [](int n, float& h) { h = n == 2 ? 5.0f : 1.0f; return true; }, true, sel);
	CHECK(es.size() == 2 && es[0].n == 2 && es[1].n == 4 && sel == 1 && near(es[0].hours, 5.0f));
	CHECK(near(es[0].dir.x, -1.0f) && near(es[1].dir.y, -1.0f));
	objectives::entrances(zone, [](int, float&) { return true; }, false, sel);
	CHECK(sel == -1);
	// Hits by mode.
	CHECK(objectives::hit(170, 540, true, true, false, 0, 0, {}, {}).what == objectives::Hit::Ok);
	CHECK(objectives::hit(170, 540, true, false, false, 0, 0, {}, {}).what == objectives::Hit::None);
	CHECK(objectives::hit(570, 540, true, true, false, 0, 0, {}, {}).what == objectives::Hit::Back);
	CHECK(objectives::hit(400, 550, false, false, false, 0, 0, {}, {}).what == objectives::Hit::Close);
	CHECK(objectives::hit(420, 390, false, false, true, 0, 0, {}, {}).what == objectives::Hit::Prev);
	CHECK(objectives::hit(420, 390, false, false, false, 0, 0, {}, {}).what == objectives::Hit::None);
	const auto row = objectives::hit(100, 60, true, true, false, 2, 6, {}, {});
	CHECK(row.what == objectives::Hit::Row && row.index == 3);
	std::vector<objectives::Entrance> one(1);
	one[0].at = {300, 300};
	one[0].dir = {0, 1};
	CHECK(objectives::hit(300, 312, true, true, false, 0, 0, one, {}).what == objectives::Hit::Entrance);
	CHECK(objectives::hit(200, 400, true, true, false, 0, 0, {}, {{200, 400}}).what == objectives::Hit::Area);
}

EI_TEST_CASE(testObjectivesCaveLmp, "LMP Cave journal retains a live quest across allods") {
	const auto allodOf = [](const std::string&) { return std::string("suslanger"); };
	for (const std::string quest : {"z19q1", "z19q2", "z19q3"}) {
		const std::string key = "q." + quest + "." + quest;
		const std::vector<std::pair<std::string, float>> vars = {{key, 1}, {key + ".1", 1}, {"q.z17q3.z17q3", 2}};
		CHECK(objectives::browseZones(vars, allodOf, "gipat", "", {}).empty());
		CHECK((objectives::browseZones(vars, allodOf, "gipat", "", {}, false) == std::vector<std::string>{quest}));
	}
}

EI_TEST_CASE(testObjectivesQuests, "zone objectives quests") {
	const std::vector<std::pair<std::string, float>> vars = {{"q.gz1g.q1g", 1}, {"q.gz1g.q0g", 2}, {"q.gz1g.q1g.1", 1},
		{"q.gz2g.q5g", 1}, {"q.gz1g.qx", 0}, {"q.gz11k.q20k", 1}, {"z.gz1g", 2}};
	CHECK((objectives::questRows(vars, "gz1g", {}) == objectives::QuestZones{{"q0g", "gz1g"}, {"q1g", "gz1g"}}));
	{
		// PAR-0648c19: SortQuests, by the record's order field, the highest first; a quest without a record first.
		// Before, the screen kept the id order (a_side, q0g, q1g, q2g, q9g).
		const objectives::QuestZones rows{{"q0g", "gz1g"}, {"q1g", "gz1g"}, {"q2g", "gz1g"}, {"q9g", "gz1g"}, {"a_side", "gz1g"}, {"m_mod", "gz1g"}};
		const std::map<std::string, float> order{{"q0g", 2}, {"q1g", 4}, {"q2g", 5}, {"q9g", 4}};
		const auto orderOf = [&](const std::string& id, float& o) { const auto it = order.find(id); if (it == order.end()) return false; o = it->second; return true; };
		CHECK((objectives::sortedQuests(rows, orderOf) == std::vector<std::string>{"a_side", "m_mod", "q2g", "q1g", "q9g", "q0g"}));
		CHECK((objectives::sortedQuests(rows, nullptr) == std::vector<std::string>{"a_side", "m_mod", "q0g", "q1g", "q2g", "q9g"}));
	}
	auto allodOf = [](const std::string& z) { return z == "gz11k" ? std::string("ingos") : std::string("gipat"); };
	CHECK((objectives::browseZones(vars, allodOf, "gipat", "", {}) == std::vector<std::string>{"gz1g", "gz2g"}));
	CHECK((objectives::browseZones(vars, allodOf, "suslanger", "q20k", {}) == std::vector<std::string>{"gz11k"}));
	CHECK(objectives::browseZones(vars, allodOf, "suslanger", "", {}).empty());
	// The description: text, experience (white), then the objectives with a state.
	play::QuestDoc doc;
	doc.text = "Find the hut.";
	doc.objectives[1] = {"Hut", "It is east."};
	doc.objectives[2] = {"Key", "Under a stone."};
	const objectives::Labels labels{"Experience:", "Money:", "Completed", "Failed"};
	const auto lines = objectives::description(doc, 100.0f, 0.0f, labels, {{1, 2.0f}, {2, 0.0f}});
	CHECK(lines.size() == 6);
	if (lines.size() == 6) {
		CHECK(lines[0][0].text == "Find the hut." && lines[0][0].color == 0xe4d7a7u);
		CHECK(lines[1][0].text == "Experience: 100" && lines[1][0].color == 0xffffffu);
		CHECK(lines[2].size() == 2 && lines[2][0].text == "Hut" && lines[2][0].color == 0xffb331u && lines[2][1].text == "Completed" && lines[2][1].color == 0x74dc01u);
		CHECK(lines[3].empty() && lines[4][0].text == "It is east." && lines[5].empty());
	}
	const auto failed = objectives::description(doc, 0.0f, 50.0f, labels, {{2, 3.0f}});
	CHECK(failed.size() == 6 && failed[1][0].text == "Money: 50" && failed[2][1].color == 0xff6048u && failed[2][0].text == "Key");
	// map.txt's quest areas (the "#quest" second line).
	const daylight::Campaign c = daylight::parseCampaign("#quest q1g\n-2.391 0.335 0.222\n44 250 60 240\n#quest q2g\n1 2 3\n");
	CHECK(c.questAreas.count("q1g") && c.questAreas.at("q1g").size() == 2 && near(c.questAreas.at("q1g")[1].x, 60.0f) && !c.questAreas.count("q2g"));
}

EI_TEST_CASE(testObjectivesQuestArchive, "side quest archive on the campaign objectives map") {
	reg::File reg;
	reg["Quest"]["QuestPlaces"].strings = {" {240;210} ", "{ -12.5 ; +239.75 }", "broken", "{1;2;3}", "{x;2}",
		"{nan;1}", "{1;inf}", "{1;2x}", "{1;1e999}", "{0xff;2}", "{+-1;2}"};
	reg["Quest"]["Exp"].numbers = {150.0};
	reg["Quest"]["Money"].numbers = {40.0};
	reg["Briefing Complete"]["Exp"].numbers = {350.0};
	const auto q = sidequests::makeQuest("Z3Q2", "Buried cache\r\nFind the cache.\r\n#subobj 1\r\nRetrieve it\r\nIn the hills.",
		"#res\nzone3obr zone3obr\n", reg);
	CHECK(q.objectiveExp == 150 && q.objectiveMoney == 40 && q.exp == 350);
	CHECK(q.document.title == "Buried cache" && q.document.text == "Find the cache.");
	CHECK(q.document.objectives.count(1) && q.document.objectives.at(1).text == "In the hills.");
	CHECK(q.places.size() == 2);
	if (q.places.size() == 2) {
		CHECK(q.places[0].x == 240 && q.places[0].y == 210 && q.places[1].x == -12.5f && q.places[1].y == 239.75f);
		const auto markers = objectives::areaPoints({}, q.places, 8, 6);
		CHECK(markers.size() == 2 && near(markers[0].x, 711.25f) && near(markers[0].y, 56.40625f));
		const auto overridden = objectives::areaPoints({{128, 96}}, q.places, 8, 6);
		CHECK(overridden.size() == 1 && near(overridden[0].x, 580) && near(overridden[0].y, 190));
	}
	CHECK(objectives::areaPoints({}, {}, 8, 6).empty());
	reg["Quest"]["QuestPlaces"].strings = {"{1;2}"};
	CHECK(sidequests::makeQuest("Z3Q2", "", "", reg).places.size() == 1);

	const objectives::QuestZones zones{{q.id, "gz3g"}, {"z12q1", "gz12k"}};
	std::vector<std::pair<std::string, float>> vars{{"q.z3q2.z3q2", 1}, {"q.z3q2.z3q2.1", 2}, {"q.z12q1.z12q1", 1},
		{"q.gz3g.q6g", 2}, {"q.z3q2.other", 1}};
	auto allodOf = [](const std::string& z) { return z == "gz3g" ? "gipat" : z == "gz12k" ? "ingos" : ""; };
	CHECK((objectives::browseZones(vars, allodOf, "gipat", "", zones) == std::vector<std::string>{"gz3g"}));
	CHECK((objectives::browseZones(vars, allodOf, "suslanger", q.id, zones) == std::vector<std::string>{"gz3g"}));
	const auto rows = objectives::questRows(vars, "gz3g", zones);
	CHECK((rows == objectives::QuestZones{{"q6g", "gz3g"}, {q.id, q.id}})); // subobjective state is still q.z3q2.z3q2.1
	CHECK((objectives::questRows(vars, "z3q2", {}) == objectives::QuestZones{{"other", "z3q2"}, {q.id, q.id}}));
	vars.emplace_back("q.gz3g.z3q2", 2);
	CHECK(objectives::questRows(vars, "gz3g", zones).at(q.id) == "gz3g");
}
