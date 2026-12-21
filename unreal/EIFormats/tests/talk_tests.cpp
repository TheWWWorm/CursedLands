// Conversations (briefings.gd Briefings, dialog_panel.gd DialogPanel)
// against values worked out by hand from the GDScript.
#include "../EIFormats_talk.h"
#include "../EIScript.h"
#include "ei_test.h"

#include <map>

using namespace ei;

EI_TEST_CASE(testTalkParse, "talk briefing parse") {
	const talk::Briefing b = talk::parse(
		"Title line\r\n#show Vor\n#camera 2\n#animation 5\n#phrase Hero 1\nHello there.\n  Second line.  \n#desc looks\n"
		"#nolips\n#show Shopper 3\n#camera 4 0.5 3 1.5\n#phrase Vor 2\nAnswer.\n#hide shopper\n#PHRASE Shopper\nBye.\n");
	CHECK(b.title == "Title line" && b.actors.size() == 2 && b.actors[0] == "vor" && b.actors[1] == "shopper");
	CHECK(b.phrases.size() == 3);
	const talk::Phrase& p0 = b.phrases[0];
	CHECK(p0.speaker == "Hero" && p0.actor == "hero" && p0.n == 1 && p0.text == "Hello there.\nSecond line." && p0.desc == "looks");
	CHECK(p0.anim == 5 && p0.camera == 2 && p0.camArgs.empty() && p0.shows.empty() && !p0.nolips);
	// #nolips, #show N and the free camera apply to the next phrase only.
	const talk::Phrase& p1 = b.phrases[1];
	CHECK(p1.speaker == "Vor" && p1.n == 2 && p1.text == "Answer." && p1.nolips && p1.anim == -1 && p1.camera == 4);
	CHECK(p1.camArgs.size() == 3 && near(p1.camArgs[0], 0.5f) && near(p1.camArgs[2], 1.5f));
	CHECK(p1.shows.size() == 1 && p1.shows[0].first == "shopper" && p1.shows[0].second == 3);
	const talk::Phrase& p2 = b.phrases[2];
	CHECK(p2.speaker == "Shopper" && p2.n == 0 && p2.text == "Bye." && !p2.nolips && p2.camera == -1);
	CHECK(p2.shows.size() == 1 && p2.shows[0].first == "shopper" && p2.shows[0].second == 0);
	CHECK(talk::parse("").phrases.empty() && talk::parse("Only a title").title == "Only a title");
}

EI_TEST_CASE(testTalkTopics, "talk pending topics, order and cast") {
	// Native _stricmp: n10 before n2, ASCII-only folding.
	CHECK(talk::topicCompare("n10", "n2") < 0 && talk::topicCompare("B", "a") > 0 && talk::topicCompare("abc", "ABC") == 0);
	CHECK(talk::topicCompare("ab", "abc") < 0 && talk::topicCompare("\xC0", "a") > 0);
	const std::vector<std::pair<std::string, float>> vars = {{"b.vor.n2", 1.0f}, {"b.vor.n10", 1.0f}, {"b.vor.constr1", 1.0f},
		{"b.vor.done", 2.0f}, {"b.other.x", 1.0f}, {"b.OrcC.talk", 1.0f}, {"q.vor.x", 1.0f}, {"b.vor", 1.0f}, {"b.vor.n2", 1.0f}};
	// The GS order, the trader last; sorted in a network game.
	const std::vector<talk::Topic> t = talk::pending(vars, "Vor", 7);
	CHECK(t.size() == 3 && t[0].id == "n2" && t[1].id == "n10" && t[2].id == "constr1");
	const std::vector<talk::Topic> net = talk::pending(vars, "Vor", 7, true);
	CHECK(net.size() == 3 && net[0].id == "n10" && net[1].id == "n2" && net[2].id == "constr1");
	// An owner naming the unit by its script id (OrcC is Shaivar).
	const std::vector<talk::Topic> s = talk::pending(vars, "Shaivar", script::nameId("OrcC"));
	CHECK(s.size() == 1 && s[0].owner == "OrcC" && s[0].id == "talk");
	CHECK(talk::pending(vars, "Nobody", 1).empty());
	// a the protagonist, b the first other actor, c the last distinct third.
	auto ids = [](const std::string& n) -> int64_t { return n == "hero" ? 1 : n == "vor" ? 2 : n == "shopper" ? 3 : n == "guard" ? 4 : -1; };
	const talk::Cast c = talk::castOf({"vor", "shopper", "ghost", "guard", "vor"}, ids, 9);
	CHECK(c.a == 1 && c.b == 2 && c.c == 4);
	auto noHero = [](const std::string& n) -> int64_t { return n == "vor" ? 2 : -1; };
	const talk::Cast d = talk::castOf({"vor"}, noHero, 9), e = talk::castOf({}, noHero, 9);
	CHECK(d.a == 2 && d.b == -1 && e.a == 9 && e.b == -1 && e.c == -1);
	// (13 + name + text) x 0.05 s, +1 s for the first phrase.
	CHECK(near(talk::phraseSeconds(3, 10, true), 2.3f) && near(talk::phraseSeconds(0, 0, false), 0.65f));
}

EI_TEST_CASE(testTalkPhraseFollowsPlayback, "a voiced phrase ends with its playback, not its predicted length (AUD-7f21755)") {
	// Voiced, with playback to follow: still preparing or playing holds it whatever the timer; the end of the playback
	// ends it with time left (a line cut short, or one that never started).
	CHECK(!talk::phraseOver(true, true, true, -2.0f));  // a late start: the predicted time is up, the line plays
	CHECK(talk::phraseOver(true, true, false, 5.0f));   // ended early or failed to start
	// No playback to follow (no device, a muted voice) or no voice: the countdown.
	CHECK(!talk::phraseOver(true, false, false, 0.5f) && talk::phraseOver(true, false, true, -0.01f));
	CHECK(!talk::phraseOver(false, true, false, 0.5f) && talk::phraseOver(false, true, true, -0.01f));
}

EI_TEST_CASE(testTalkBoundOwner, "talk owner stays bound to its script id") {
	const std::vector<std::pair<std::string, float>> vars = {{"b.pig.p0", 1.0f}, {"b..stray", 1.0f}};
	const auto namedId = script::nameId("Pig");
	CHECK(namedId == 1000002436);
	const auto adult = talk::pending(vars, "", namedId);
	CHECK(adult.size() == 1 && adult[0].id == "p0");
	for (const int64_t id : {848411, 182595, 399469}) {
		CHECK(talk::pending(vars, "", id).empty());
	}
}

EI_TEST_CASE(testTalkTopicTitle, "talk topic titles from the local texts") {
	// AUD-307965f: a guest titles the host's rows with its own texts.res, by the same rule as the host's rows.
	const std::map<std::string, std::string> texts = {{"briefing n2", "  Title two \nBody"}, {"briefing constr", "Trade\nBuy"}};
	const auto textOf = [&texts](const std::string& k) { const auto it = texts.find(k); return it != texts.end() ? it->second : std::string(); };
	CHECK(talk::topicTitle("n2", textOf) == "Title two");
	CHECK(talk::topicTitle("constr7", textOf) == "Trade" && talk::topicTitle("Constr", textOf) == "Trade");
	CHECK(talk::topicTitle("gone", textOf).empty());
	const std::vector<talk::TopicRow> rows = talk::visibleTopics({{"vor", "n2"}, {"vor", "gone"}, {"vor", "constr1"}}, textOf);
	CHECK(rows.size() == 2 && rows[0].title == "Title two" && rows[0].topic.id == "n2" && rows[1].title == "Trade");
}

EI_TEST_CASE(testTalkRewards, "talk zone briefings and rewards") {
	// The first b.<zone>.<id> at 1: the asked zone lower-cased, the key as written
	// (the original executable's trace: tools/parity dialogue_zone/zone_case_in_key).
	const std::vector<std::pair<std::string, float>> vars = {{"b.zone1.done", 2.0f}, {"b.ZONE1.intro", 1.0f}, {"b.zone1.next", 1.0f},
		{"b.zone10.x", 1.0f}, {"b.zone1", 1.0f}};
	CHECK(talk::zoneBriefing(vars, "zone1") == "b.zone1.next" && talk::zoneBriefing(vars, "Zone10") == "b.zone10.x" && talk::zoneBriefing(vars, "zone2").empty());
	// An empty id still starts (dialogue_zone/empty_id).
	CHECK(talk::zoneBriefing({{"b.zone1.", 1.0f}}, "zone1") == "b.zone1.");
	// A string list or ';' text, trimmed, empty entries dropped, lower-cased unless asked not to.
	DbValue s;
	s.kind = DbValue::Kind::String;
	s.s = " Sword [2]; ;Q.Zone1.Q1 ";
	CHECK(talk::list(s).size() == 2 && talk::list(s)[0] == "sword [2]" && talk::list(s, false)[1] == "Q.Zone1.Q1");
	DbRow row;
	auto num = [](double n) { DbValue v; v.kind = DbValue::Kind::Number; v.n = n; return v; };
	auto strs = [](std::vector<std::string> l) { DbValue v; v.kind = DbValue::Kind::Strings; v.strings = std::move(l); return v; };
	row["unknown"] = num(150);
	row["money"] = num(75.9);
	row["give_items"] = strs({"Potion [3]", ""});
	row["take_items"] = strs({"Key"});
	row["give_quests"] = strs({"q.zone1.q1"});
	row["give_quests2"] = strs({"q.zone1.q0.2"});
	row["open_zones"] = strs({"z.zone2"});
	row["unknown2"] = strs({"z.zone3"});
	row["bonus"] = num(2);
	const talk::Reward r = talk::reward(&row);
	CHECK(r.found && near(r.experience, 150.0f) && r.money == 75 && r.bonus == 2);
	CHECK(r.giveItems.size() == 1 && r.giveItems[0] == "potion [3]" && r.takeItems.size() == 1 && r.takeItems[0] == "key");
	CHECK(r.sets.size() == 4 && r.sets[0].first == "q.zone1.q1" && r.sets[0].second == 1 && r.sets[1].first == "q.zone1.q0.2" && r.sets[1].second == 2);
	CHECK(r.sets[2].first == "z.zone2" && r.sets[2].second == 1 && r.sets[3].first == "z.zone3" && r.sets[3].second == 2);
	CHECK(r.giveQuests.size() == 1 && r.completeQuests.size() == 1 && !talk::reward(nullptr).found);
}

EI_TEST_CASE(testTalkLayout, "talk justified phrase layout") {
	std::vector<talk::Item> items;
	talk::addText(items, "aa bb\tcc dd\n\nee", [](const std::string& w) { return float(w.size()) * 5.0f; });
	CHECK(items.size() == 7 && items[4].newline && items[5].newline && items[6].text == "ee" && near(items[0].width, 10.0f));
	const std::vector<talk::Line> l = talk::layout(items, 35, 5);
	CHECK(l.size() == 4);
	// A full line is justified: floor((35 - 20) / 1).
	CHECK(l[0].from == 0 && l[0].to == 2 && !l[0].paragraphEnd && near(l[0].gap, 15.0f));
	// A paragraph's last line keeps the space; an empty paragraph is an empty line.
	CHECK(l[1].from == 2 && l[1].to == 5 && l[1].paragraphEnd && near(l[1].gap, 5.0f));
	CHECK(l[2].from == 5 && l[2].to == 6 && l[2].paragraphEnd && l[3].from == 6 && l[3].to == 7 && near(l[3].gap, 5.0f));
	// The text's last line is not justified; a single long word still takes its line.
	std::vector<talk::Item> two = {{"aa", 10}, {"bb", 10}};
	const std::vector<talk::Line> t = talk::layout(two, 100, 5);
	CHECK(t.size() == 1 && near(t[0].gap, 5.0f));
	std::vector<talk::Item> wide = {{"long", 80}, {"x", 5}};
	const std::vector<talk::Line> w = talk::layout(wide, 50, 5);
	CHECK(w.size() == 2 && w[0].to == 1 && w[1].from == 1);
}

EI_TEST_CASE(testTalkDialogBox, "talk dialog box geometry") {
	// 2560 x 1440: k = 2.4, the frame centred (x 320).
	const talk::Frame f = talk::fitFrame(2560, 1440);
	CHECK(near(f.k, 2.4f) && near(f.ox, 320.0f) && near(f.oy, 0.0f) && near(f.x(155), 692.0f) && near(f.toY(f.y(416)), 416.0f));
	const talk::Frame p = talk::fitFrame(1080, 2400);  // portrait: the width fits
	CHECK(near(p.k, 1.35f) && near(p.ox, 0.0f) && near(p.oy, 1200 - 405.0f));
	CHECK(talk::fontPx(2.4f) == 36 && talk::fontPx(0.2f) == 6 && near(talk::shadowPx(2.4f), 2.0f) && near(talk::shadowPx(0.4f), 1.0f));
	// Five rows of 24 from y 440; only rows that exist take the mouse.
	CHECK(talk::topicAt(300, 445, 0, 3) == 0 && talk::topicAt(300, 490, 2, 6) == 4 && talk::topicAt(300, 505, 0, 2) == -1);
	CHECK(talk::topicAt(205, 445, 0, 3) == -1 && talk::topicText(1).y == 466 && talk::topicText(1).w == 365);
	// Four mitred strips: the top one from the outer corners to the inner ones.
	const std::vector<talk::Quad> q = talk::frameQuads(talk::PhraseFrame);
	CHECK(q.size() == 4 && q[0].x[0] == 150 && q[0].x[1] == 650 && q[0].x[2] == 645 && q[0].y[2] == 416 && q[0].v[0] == 254 && q[0].v[2] == 249);
	CHECK(q[1].x[0] == 650 && q[1].y[1] == 585 && q[1].u[1] == 180 && q[3].x[1] == 150 && q[3].y[1] == 411);
}

EI_TEST_CASE(testTalkClearShot, "talk camera fallback eyes and probes") {
	const float eye[3] = {4, 0, 3}, target[3] = {0, 0, 1};
	const auto c = talk::eyeCandidates(eye, target);
	CHECK(c.size() == 91 && near(c[0][0], 4) && near(c[1][0], 4) && near(c[1][2], 3));
	// 30 degrees counter-clockwise, then the lifts, then the closer scales.
	CHECK(near(c[2][0], 4 * std::cos(0.5236f), 1e-3f) && near(c[2][1], 2, 1e-3f) && near(c[2][2], 3));
	CHECK(near(c[10][0], -4, 1e-3f) && near(c[10][1], 0, 1e-3f) && near(c[11][2], 4) && near(c[21][2], 5));
	CHECK(near(c[31][0], 3) && near(c[31][2], 1 + 2 * 0.75f) && near(c[90][0], -2, 1e-3f) && near(c[90][2], 1 + 1 + 2));
	// The probes: the target, then 0.35 up and 0.18 to either side (here along y).
	const auto p = talk::probeTargets(eye, target);
	CHECK(near(p[0][2], 1) && near(p[1][0], 0) && near(std::fabs(p[1][1]), 0.18f) && near(p[1][2], 1.35f) && near(p[2][1], -p[1][1]));
	// CL-180: no clear eye -> the above-ground candidate with the most clear probes; none above ground -> -1.
	CHECK(talk::fallbackEye({0, 2, 1, 2}, {true, false, true, true}) == 3);
	CHECK(talk::fallbackEye({0, 0, 0}, {true, true, false}) == 0);
	CHECK(talk::fallbackEye({3, 2}, {false, false}) == -1);
	CHECK(talk::fallbackEye({}, {}) == -1);
	// CL-485: a new speaker's shot is a cut; the same shot again, or the first shot from the game view, as below.
	{
		const float e0[3] = {10, 20, 3}, t0[3] = {12, 21, 1}, e1[3] = {14, 18, 2.5f}, t1[3] = {12, 21, 1};
		const float near0[3] = {10.02f, 20.0f, 3.0f};
		CHECK(talk::shotIsCut(e0, t0, e1, t1, false));      // the eye moves to the other speaker
		CHECK(talk::shotIsCut(e0, t0, e0, e1, false));      // the same eye looks elsewhere
		CHECK(!talk::shotIsCut(e0, t0, e0, t0, false));     // the same shot kept for the next phrase
		CHECK(!talk::shotIsCut(e0, t0, near0, t0, false));  // 2 cm is not a cut
		CHECK(talk::shotIsCut(e0, t0, e0, t0, true));       // the first shot after the game's own view
	}
}

EI_TEST_CASE(testTalkStage, "talk conversation staging marks") {
	// The partner at the origin facing +y with 0.5 m of camera distance: the
	// protagonist's mark 3 m in front, facing back at it.
	const float a[2] = {10, 10}, b[2] = {0, 0}, c[2] = {5, -5};
	const talk::Stage s = talk::stage(a, 0.0f, b, 3.14159265f * 0.5f, 0.5f, false, c);
	CHECK(s.moveA && !s.moveB && s.moveC && near(s.a[0], 0, 1e-4f) && near(s.a[1], 3) && near(s.b[0], 0) && near(s.b[1], 0));
	CHECK(near(s.angleA, -3.14159265f * 0.5f) && near(s.angleB, 3.14159265f * 0.5f));
	// c: mid (0, 1.5) + (0 - 1.5, 0 - 0) = (-1.5, 1.5), facing +x.
	CHECK(near(s.c[0], -1.5f) && near(s.c[1], 1.5f) && near(s.angleC, 0.0f));
	// #cage: the partner goes in front of the protagonist (facing +x), no c.
	const talk::Stage k = talk::stage(a, 0.0f, b, 1.0f, 0.5f, true);
	CHECK(!k.moveA && k.moveB && !k.moveC && near(k.b[0], 13) && near(k.b[1], 10) && near(k.a[0], 10) && near(std::fabs(k.angleB), 3.14159265f));
}

EI_TEST_CASE(testTalkCamera, "talk conversation camera shots") {
	talk::ShotCast c;
	c.hasB = true;
	c.pos[0][0] = 0;
	c.pos[0][1] = 0;
	c.pos[1][0] = 2;
	c.pos[1][1] = 0;
	c.z[0] = 1;
	c.z[1] = 3;
	// The first phrase: the two-shot from the side at 3 x the actors' distance, 1.5 up.
	const talk::Shot s1 = talk::shot(c, -1, {}, 0, true);
	CHECK(near(s1.target[0], 1) && near(s1.target[1], 0) && near(s1.target[2], 2) && s1.hide.empty());
	CHECK(near(s1.eye[0], 1) && near(s1.eye[1], 6) && near(s1.eye[2], 3.5f));
	// a speaking: preset 2, a's shot towards b turned -30 degrees at 4 m, b hidden.
	c.camHeight[0] = 1.7f;
	c.camDistance[0] = 0.5f;
	const talk::Shot s2 = talk::shot(c, -1, {}, 0, false);
	CHECK(near(s2.target[0], 0.5f) && near(s2.target[1], 0) && near(s2.target[2], 2.7f) && s2.hide == "b");
	CHECK(near(s2.eye[0], 0.5f + 4 * std::cos(0.5236f)) && near(s2.eye[1], 4 * std::sin(0.5236f), 1e-3f) && near(s2.eye[2], 4.2f));
	// b speaking: preset 3 hides a; a c speaker without c is b's shot (3).
	CHECK(talk::shot(c, -1, {}, 1, false).hide == "a" && talk::shot(c, -1, {}, 2, false).hide == "a");
	// Preset 12 hides both; an unknown preset is 1.
	CHECK(talk::shot(c, 12, {}, 0, false).hide == "ba" && near(talk::shot(c, 40, {}, 0, false).eye[1], 6));
	// A free camera on b: 90 degrees, 2 m, 1 up.
	const talk::Shot f = talk::shot(c, 3, {90, 2, 1}, 1, false);
	CHECK(near(f.target[0], 2) && near(f.target[2], 4.5f) && near(f.eye[0], 2, 1e-3f) && near(f.eye[1], 2) && near(f.eye[2], 5.5f) && f.hide.empty());
	// PAR-74d614e: a third-actor preset (4, 8, 12) without a third actor keeps the camera; 12 still takes a and b out
	// of view. A preset or a free camera on b without b keeps it too, and so does a speaker not among the shown ones.
	CHECK(talk::shot(c, 4, {}, 0, false).keep && talk::shot(c, 8, {}, 0, false).keep && talk::shot(c, 4, {}, 0, false).hide.empty());
	CHECK(talk::shot(c, 12, {}, 0, false).keep && talk::shot(c, 12, {}, 0, false).hide == "ba");
	CHECK(talk::shot(c, 4, {0, 3, 1}, 0, false).keep && !talk::shot(c, 3, {0, 3, 1}, 1, false).keep);
	CHECK(talk::shot(c, -1, {}, -1, false).keep && talk::shot(c, -1, {}, -1, false).hide.empty() && talk::shot(c, 2, {}, -1, true).keep);
	CHECK(!talk::shot(c, -1, {}, 0, false).keep && !talk::shot(c, 1, {}, 0, false).keep);
	// A shown speaker outside the cast: the partner's shot (3), as before.
	const talk::Shot other = talk::shot(c, -1, {}, talk::ShownSpeaker, false);
	CHECK(!other.keep && other.hide == "a" && near(other.eye[0], talk::shot(c, 3, {}, 1, false).eye[0]));
	talk::ShotCast trio = c;
	trio.hasC = true;
	trio.pos[2][0] = 1;
	trio.pos[2][1] = 2;
	CHECK(!talk::shot(trio, 4, {}, 0, false).keep && !talk::shot(trio, 12, {}, 0, false).keep);
	// Without b the two-shot is a's own, along a's facing.
	talk::ShotCast solo;
	solo.facingA = 3.14159265f * 0.5f;
	const talk::Shot s = talk::shot(solo, 1, {}, 0, false);
	CHECK(near(s.target[1], 0) && near(s.target[2], 1.5f) && near(s.eye[0], 0, 1e-3f) && near(s.eye[1], 3) && near(s.eye[2], 3));
}

EI_TEST_CASE(testTalkSpeech, "talk phrase speech keys") {
	// The Russian archive: both sets, picked; the id lower-cased.
	const std::function<bool(const std::string&)> ru = [](const std::string& k) {
		return k == "t/briefing/z17_2/3.mp3" || k == "s/briefing/z17_2/3.mp3";
	};
	CHECK(talk::speechKey(ru, "Z17_2", 3, 0) == "t/briefing/z17_2/3.mp3");
	CHECK(talk::speechKey(ru, "z17_2", 3, 1) == "s/briefing/z17_2/3.mp3");
	CHECK(talk::speechKey(ru, "z17_2", 4, 0).empty() && talk::speechKey(ru, "z17_2", 0, 0).empty());
	// The English / German archive's plain key wins over a set.
	const std::function<bool(const std::string&)> en = [](const std::string& k) {
		return k == "briefing/z1/10.mp3" || k == "s/briefing/z1/10.mp3";
	};
	CHECK(talk::speechKey(en, "z1", 10, 1) == "briefing/z1/10.mp3");
}

EI_TEST_CASE(testTalkShows, "talk quest-item shows") {
	const std::function<bool(const std::string&)> quest = [](const std::string& i) { return i != "sword"; };
	std::vector<talk::ItemShow> shown;
	// "#show map00 4", "#show knife 7": slots 3 and 6; a non-quest item and N 0 show nothing.
	talk::applyShows(shown, {{"map00", 4}, {"knife", 7}, {"sword", 2}, {"awl", 0}}, quest);
	CHECK(shown.size() == 2 && shown[0].item == "map00" && shown[0].slot == 3 && shown[1].item == "knife" && shown[1].slot == 6);
	// Shown again it moves (to the list's end); "#hide" (0) removes it.
	talk::applyShows(shown, {{"map00", 5}}, quest);
	CHECK(shown.size() == 2 && shown[1].item == "map00" && shown[1].slot == 4);
	talk::applyShows(shown, {{"knife", 0}}, quest);
	CHECK(shown.size() == 1 && shown[0].item == "map00");
	// Slot 3: (400, 300); slot 6 (725, 500); slot 9 wraps to slot 2's point, unbacked and translucent.
	const talk::Rect sq = talk::showSquare(3), fr = talk::showFrame(6);
	CHECK(near(sq.x, 340) && near(sq.y, 240) && near(sq.w, 120) && near(fr.x, 660) && near(fr.y, 435) && near(fr.w, 130));
	CHECK(talk::showBacked(6) && !talk::showBacked(7) && !talk::showBacked(9) && near(talk::showAlpha(7), 1) && near(talk::showAlpha(8), 130.0f / 255.0f));
	// 1920 x 1080: k 1.8, origin (240, 0).
	const talk::Frame f = talk::fitFrame(1920, 1080);
	const hud::ItemPlace p = talk::showPlace(9, f);
	CHECK(near(p.sx, 200) && near(p.sy, 300) && near(p.depth, 12) && near(p.view.x, 80) && near(p.view.w, 240));
	CHECK(near(p.pixels.x, 240 + 80 * 1.8f) && near(p.pixels.y, 180 * 1.8f) && near(p.pixels.w, 432));
	CHECK(near(p.turn.w, 0, 1e-6f) && near(p.turn.x, 1));
}

EI_TEST_CASE(testTalkActorPoses, "talk actor poses: #animation for the speaker, unhuma's four specials, 1 / 2 otherwise") {
	CHECK(talk::dialogueSpecial("unmod", true, 5, 0) == 5);
	CHECK(talk::dialogueSpecial("unmod", true, -1, 3) == 1 && talk::dialogueSpecial("unmod", false, 0, 3) == 2);
	CHECK(talk::dialogueSpecial("UnHuMa", true, 0, 1) == 6 && talk::dialogueSpecial("unhuma", true, 0, 3) == 8);
	CHECK(talk::dialogueSpecial("unhuma", false, -1, 2) == 12 && talk::dialogueSpecial("unhuma", false, 0, 4) == 2);
	CHECK(near(talk::mouthToggleSeconds(0), 0.165f) && near(talk::mouthToggleSeconds(7), 0.55f) && near(talk::mouthToggleSeconds(8), 0.165f));
}

EI_TEST_CASE(testTalkMouth, "talk mouth: the race's spec, the atlas strips and the composite over the body atlas") {
	auto num = [](double n) { DbValue v; v.kind = DbValue::Kind::Number; v.n = n; return v; };
	DbRow race;
	DbValue mask;
	mask.kind = DbValue::Kind::String;
	mask.s = "UnHuMa";
	race["mask"] = mask;
	race["type_id"] = num(0x32);
	race["mouth_x"] = num(100);
	race["mouth_y"] = num(40);
	race["mouth_width"] = num(12);
	race["mouth_height"] = num(6);
	DbRow proto;
	proto["skin"] = num(3);
	talk::MouthSpec m = talk::mouthSpec(&proto, &race);
	CHECK(m.name == "unhumamouth_03" && near(m.x, 100) && near(m.y, 210) && near(m.w, 12) && near(m.h, 6));
	race["type_id"] = num(1);
	CHECK(talk::mouthSpec(&proto, &race).name == "unhumamouth");
	race["mouth_width"] = num(0);
	CHECK(!talk::mouthSpec(&proto, &race).valid() && !talk::mouthSpec(&proto, nullptr).valid());
	// A 16 px logical strip in a 32 x 16 atlas: density 2, the closed row at the bottom, the open one above.
	talk::MouthStrip st;
	CHECK(talk::mouthStrip(32, 32, 12, 6, false, st) && st.w == 24 && st.h == 12 && st.y == 20);
	CHECK(talk::mouthStrip(32, 32, 12, 6, true, st) && st.y == 8);
	CHECK(!talk::mouthStrip(16, 8, 12, 6, false, st));  // the two rows do not fit
	// The composite: the strip's colour over its rectangle only, the base kept elsewhere.
	Image base;
	base.width = base.height = 256;
	base.mips.push_back(std::vector<uint8_t>(size_t(256 * 256 * 4), 50));
	Image mouth;
	mouth.width = 16;
	mouth.height = 16;
	mouth.mips.push_back(std::vector<uint8_t>(size_t(16 * 16 * 4), 0));
	for (int y = 0; y < 16; ++y)
		for (int x = 0; x < 16; ++x)
			mouth.mips[0][size_t(y * 16 + x) * 4] = uint8_t(y >= 10 ? 200 : 120);  // the closed strip (rows 10..15), the open one above
	race["mouth_width"] = num(12);
	const talk::MouthSpec spec = talk::mouthSpec(&proto, &race);
	const Image closed = talk::composeMouth(base, mouth, spec, false, false), open = talk::composeMouth(base, mouth, spec, false, true);
	CHECK(closed.valid() && closed.mips.size() > 1 && open.valid());
	auto red = [](const Image& i, int x, int y) { return int(i.rgba()[size_t(y * i.width + x) * 4]); };
	CHECK(red(closed, 105, 212) == 200 && red(open, 105, 212) == 120);
	CHECK(red(closed, 99, 212) == 50 && red(closed, 112, 212) == 50 && red(closed, 105, 209) == 50 && red(closed, 105, 216) == 50);
	// With sharper artwork the garment in the authored mip differs from the 2x prediction.
	// Talking changes only the mouth rectangle at both scales.
	Image sharp;
	sharp.width = sharp.height = 512;
	sharp.mips.emplace_back(512 * 512 * 4, 90);
	sharp.mips.push_back(base.rgba());
	const Image speaking = talk::composeMouth(sharp, mouth, spec, false, true, true);
	CHECK(speaking.mips.size() == 10 && speaking.rgba()[0] == 90 && speaking.mips[1][0] == 50);
	CHECK(speaking.mips[1] == open.rgba());
	// A detailed head's face painting (128 px): the rectangle 28 higher, at half the scale.
	Image face;
	face.width = face.height = 128;
	face.mips.push_back(std::vector<uint8_t>(size_t(128 * 128 * 4), 50));
	talk::MouthSpec high = spec;
	high.y = 100;  // the face painting holds the body's y 28..156
	const Image faceClosed = talk::composeMouth(face, mouth, high, true, false);
	CHECK(faceClosed.valid() && red(faceClosed, 105, 74) == 200 && red(faceClosed, 99, 74) == 50 && red(faceClosed, 105, 71) == 50);
	CHECK(!talk::composeMouth(base, mouth, talk::MouthSpec(), false, false).valid());
}

EI_TEST_CASE(testTalkReturnWalkTurns, "the walk back after a conversation ends facing the way the unit stood (GitHub #183)") {
	using talk::ReturnAction;
	// Walking: far from the spot and still moving.
	talk::ReturnWalk r;
	CHECK(talk::returnStep(r, 0.05f, 4.0f, false, 3.0f) == ReturnAction::Walk);
	// Arrived: the turn starts; the facing is still the walk's (half a turn off), so it keeps turning.
	CHECK(talk::returnStep(r, 0.05f, 0.05f, true, 3.0f) == ReturnAction::StartTurn);
	CHECK(talk::returnStep(r, 0.05f, 0.05f, true, 3.0f) == ReturnAction::Turn);
	CHECK(talk::returnStep(r, 0.05f, 0.05f, true, -0.05f) == ReturnAction::Done);
	// A blocked route: idle short of the spot, the turn starts after two ticks, not at once.
	talk::ReturnWalk blocked;
	CHECK(talk::returnStep(blocked, 0.05f, 2.0f, true, 1.0f) == ReturnAction::Walk);
	CHECK(talk::returnStep(blocked, 0.1f, 2.0f, true, 1.0f) == ReturnAction::StartTurn);
	// The 30-second deadline places and faces it.
	talk::ReturnWalk stuck;
	CHECK(talk::returnStep(stuck, 29.0f, 3.0f, false, 2.0f) == ReturnAction::Walk);
	CHECK(talk::returnStep(stuck, 1.5f, 3.0f, false, 2.0f) == ReturnAction::Place);
	CHECK(talk::ReturnTurnRate > 18.0f && talk::ReturnTurnRate < 18.3f);
}
