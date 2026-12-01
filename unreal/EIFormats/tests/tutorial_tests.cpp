// The tutorial hints (EIFormats_tutorial.h, ui/tutorial_panel.gd TutorialPanel).
#include "../EIFormats_tutorial.h"
#include "../EIFormats_tutorial_cue.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testTutorialTopics, "tutorial topics and pages") {
	CHECK(tutorial::topics().size() == 36);
	const tutorial::Topic* t = tutorial::topic("zt4");
	CHECK(t && std::string(t->title) == "Tactical pause");
	CHECK(tutorial::canonical("global_map_nocamp") == "global_map" && tutorial::canonical("zt3") == "zt3");
	CHECK(tutorial::available("zt1", false) && !tutorial::available("lmp", true) && tutorial::available("zt99", true) && !tutorial::available("zt99", false));
	CHECK(tutorial::prompt("zt1") == "Click the ground to move; double-click to run.");
	CHECK(tutorial::prompt("zt4") == "Pause when you need time to plan your orders.");
	CHECK(tutorial::tips("zt7").size() == 2 && tutorial::tips("zt3").size() == 1 && tutorial::tips("nope").empty());
	// "tutorial <id>": the title's key, then #screen pages (a page without #text is dropped).
	std::string title;
	const auto pages = tutorial::pages("zt1_name\n#screen\nzt1_head1\n#text\nzt1_text1\n#position 1 2 3\n#screen\nzt1_head2\n", title);
	CHECK(title == "zt1_name" && pages.size() == 1 && pages[0].headKey == "zt1_head1" && pages[0].textKey == "zt1_text1");
}

EI_TEST_CASE(testTutorialHints, "tutorial hint timing and progress") {
	tutorial::Progress p;
	tutorial::Hints h;
	// A request waits for a usable, quiet moment; then 9 s, fading over the last 0.45 s.
	h.request("zt1", true, true, p);
	CHECK(h.pending == "zt1" && tutorial::has(p, "zt1") && !tutorial::has(p, "zt1", "shown"));
	CHECK(!h.tick(0.5f, false, true, p) && !h.visible);
	CHECK(h.tick(0.1f, true, true, p) && h.visible && h.current == "zt1" && tutorial::has(p, "zt1", "shown"));
	CHECK(!h.tick(8.8f, true, true, p) && h.visible && h.alpha() < 1.0f && h.alpha() > 0.0f);
	CHECK(!h.tick(0.3f, true, true, p) && !h.visible && h.quiet > 7.0f);
	// Shown once: asking again does nothing; the next topic waits for the quiet.
	h.request("zt1", true, true, p);
	CHECK(h.pending.empty());
	h.request("zt4", true, true, p);
	CHECK(!h.tick(5.0f, true, true, p) && !h.visible && h.tick(3.5f, true, true, p) && h.current == "zt4");
	// The tutorial key: the card expanded and kept; again: closed.
	h.showLast(p);
	CHECK(h.visible && h.expanded && h.manual && tutorial::has(p, "zt4", "read"));
	CHECK(!h.tick(30.0f, true, false, p) && h.visible);
	h.showLast(p);
	CHECK(!h.visible);
	// Hints off: requests are remembered, none shown; a stale one is dropped.
	h.request("zt5", true, false, p);
	CHECK(h.pending.empty() && h.last == "zt5");
	h.request("zt6", true, true, p);
	CHECK(!h.tick(25.0f, false, true, p) && h.pending.empty());
	// The dismiss button; the file.
	h.request("zt9", true, true, p);
	h.quiet = 0;
	h.tick(0.1f, true, true, p);
	h.close(true, p);
	CHECK(tutorial::has(p, "zt9", "dismissed"));
	const tutorial::Progress back = tutorial::parseProgress(tutorial::serializeProgress(p) + "bad\n=x\n");
	CHECK(back == p);
	CHECK(tutorial::serializeProgress(p).find("zt4=encountered,read,shown\n") != std::string::npos);
}

EI_TEST_CASE(testTutorialHintsOffKeepLesson, "AUD-d9f1f9c: hints switched off leave a queued lesson unseen") {
	tutorial::Progress p;
	tutorial::Hints h;
	h.request("zt2", true, true, p);
	CHECK(h.pending == "zt2");
	// Hints off while it waits: no cue, no card, not marked shown (before: cue, shown, closed at once).
	CHECK(!h.tick(0.1f, true, false, p) && !h.visible && h.presented == 0 && !tutorial::has(p, "zt2", "shown"));
	// On again before it goes stale: it shows then.
	CHECK(h.tick(0.1f, true, true, p) && h.visible && h.current == "zt2" && tutorial::has(p, "zt2", "shown"));
	h.close(false, p);
	// Off for longer than the wait: dropped, still unseen.
	h.quiet = 0;
	h.request("zt3", true, true, p);
	CHECK(!h.tick(25.0f, true, false, p) && h.pending.empty() && !tutorial::has(p, "zt3", "shown"));
	// A queued lesson read with the tutorial key and closed is not presented again automatically.
	h.request("zt4", true, true, p);
	h.quiet = 5.0f;  // still waiting
	h.showLast(p);
	CHECK(h.visible && h.manual && h.current == "zt4" && h.pending.empty());
	h.showLast(p);
	const int shown = h.presented;
	CHECK(!h.tick(20.0f, true, true, p) && !h.visible && h.presented == shown);
}

EI_TEST_CASE(testTutorialContext, "tutorial context observer") {
	// TutorialContext.sample: the actions done (zt1 / zt2 / zt5 / zt9 / zt13),
	// the fight, the won fight with a wounded party and a healer (zt7).
	tutorial::Context c;
	tutorial::Sample s;
	tutorial::HeroSample h;
	h.uid = 7;
	h.x = 10;
	h.y = 10;
	h.hp = 30;
	h.maxHp = 30;
	s.heroes = {h};
	s.distance = 24;
	tutorial::Observed o = c.sample(s);
	CHECK(o.acted.empty() && !o.combat);
	s.heroes[0].x = 10.5f;     // moved
	s.heroes[0].gait = 1;      // another gait
	s.heroes[0].aggressive = false;
	s.yaw = 0.1f;              // the camera turned
	o = c.sample(s);
	auto did = [&o](const char* id) { return std::find(o.acted.begin(), o.acted.end(), id) != o.acted.end(); };
	CHECK(did("zt1") && did("zt13") && did("zt9") && did("zt2") && !did("zt5"));
	s.heroes[0].orderFailed = true;  // a failed order's slide is no move
	s.heroes[0].x = 11.0f;
	o = c.sample(s);
	CHECK(!did("zt1"));
	s.heroes[0].orderFailed = false;
	// A fight: an attack begun, the hero hurt by the enemy 9.
	s.combat = true;
	s.opponents = {9};
	s.opponentState.clear();  // the adapter did not already track this new opponent
	s.heroes[0].actions = 1;
	s.heroes[0].hp = 20;
	o = c.sample(s);
	CHECK(o.combat && did("zt5") && o.battleDamage && !o.healingReady);
	CHECK(c.tracked() == std::vector<int64_t>{9});
	// The enemy dies, the fight ends; a healer is ready, 2.5 s of calm later zt7.
	s.combat = false;
	s.opponents.clear();
	s.opponentState = {{9, 1}};
	s.heroes[0].healSpell = "healing";
	o = c.sample(s);
	CHECK(!o.combat && o.needsHealing && !o.healingReady && o.wounded == 7 && o.healer == 7);
	s.opponentState.clear();
	for (int i = 0; i < 10; ++i) o = c.sample(s);
	CHECK(o.healingReady && o.spell == "healing");
	// Healed: recovered, no more need.
	s.heroes[0].hp = 30;
	o = c.sample(s);
	CHECK(o.recovered && !o.needsHealing && !o.healingReady);

	// The card: a fight closes an automatic card and holds the pending one;
	// a done topic closes its card and is not shown; zt7 after the won fight.
	tutorial::Progress p;
	tutorial::Hints hints;
	hints.request("zt1", true, true, p);
	CHECK(hints.tick(0.1f, true, true, p) && hints.current == "zt1");
	tutorial::Observed fight;
	fight.combat = true;
	hints.observe(fight, true, true, p);
	hints.tick(0.1f, true, true, p);
	CHECK(!hints.visible);
	hints.quiet = 0;
	hints.request("zt13", true, true, p);
	hints.tick(0.1f, true, true, p);
	CHECK(!hints.visible && hints.pending == "zt13");  // held while fighting
	tutorial::Observed calm;
	calm.acted = {"zt13"};
	hints.observe(calm, true, true, p);
	hints.tick(0.1f, true, true, p);
	CHECK(!hints.visible && hints.pending.empty() && tutorial::has(p, "zt13", "acted"));
	tutorial::Observed ready;
	ready.healingReady = ready.needsHealing = true;
	hints.observe(ready, true, true, p);
	CHECK(hints.tick(0.1f, true, true, p) && hints.current == "zt7");
	tutorial::Observed healed;
	healed.recovered = true;
	hints.observe(healed, true, true, p);
	CHECK(!hints.visible);
}

EI_TEST_CASE(testTutorialGuide, "tutorial guide entries and articles") {
	// TutorialProgress.recent: the latest met first; the order survives the file.
	tutorial::Progress p;
	tutorial::record(p, "zt4");
	tutorial::record(p, "zt1", "shown");
	tutorial::record(p, "zt4", "read");  // not a new encounter
	tutorial::record(p, "zt21");
	const std::vector<std::string> r = tutorial::recent(p);
	CHECK(r.size() == 3 && r[0] == "zt21" && r[1] == "zt1" && r[2] == "zt4");
	const tutorial::Progress back = tutorial::parseProgress(tutorial::serializeProgress(p));
	CHECK(back == p && tutorial::recent(back) == r && !tutorial::has(back, tutorial::OrderKey, "encountered"));
	// An older history (no order): its topics after the ordered ones.
	tutorial::Progress old = tutorial::parseProgress("zt9=shown\n");
	tutorial::record(old, "zt2");
	CHECK(tutorial::recent(old) == std::vector<std::string>({"zt2", "zt9"}));
	// The guide's entries: the recent hints, then the topics; zt21 is in
	// (met), zt19 / zt22 / zt24 are not; an unavailable topic is left out.
	const std::vector<std::string> e = tutorial::guideEntries(p, [](const std::string& id) { return id != "camp_repair"; });
	CHECK(!e.empty() && e[0] == "recent" && e[1] == "zt1" && e.size() == 1 + 36 - 3 - 1);
	CHECK(std::find(e.begin(), e.end(), "zt21") != e.end() && std::find(e.begin(), e.end(), "zt19") == e.end());
	CHECK(std::find(e.begin(), e.end(), "camp_repair") == e.end() && e.back() == "options");
	// The article: prompt, tips, the help line, then the original's pages.
	std::vector<tutorial::Block> a = tutorial::article("zt7", {});
	CHECK(a.size() == 4 && a[0].text == tutorial::prompt("zt7") && a[1].kind == tutorial::Block::Text && a[3].kind == tutorial::Block::Help);
	a = tutorial::article("zt1", {{"Moving", "First paragraph.\n\n  Second one. \n\n\n"}, {"Running", ""}});
	CHECK(a.size() == 2 + 1 + 2 + 3 + 1);
	CHECK(a[3].kind == tutorial::Block::Heading && a[3].text == "Classic edition reference");
	CHECK(a[5].kind == tutorial::Block::PageHeading && a[5].text == "Moving" && a[6].text == "First paragraph." && a[7].text == "Second one.");
	CHECK(a[8].kind == tutorial::Block::PageHeading && a[8].text == "Running");
}

EI_TEST_CASE(testGuideColumns, "AUD-3b9ca73: the guide stacks its list above the article in a narrow window") {
	using namespace ei::tutorial;
	// 1280x720: K 1.2, the panel's inner width 912 - 2*16.8: side by side.
	const float k = 1.2f;
	const GuideColumns wide = guideColumns(200 + 16.8f, 160, 200 + 912 - 16.8f, 600 - 16.8f, 16.8f, 210 * k, 280 * k);
	CHECK(!wide.stacked && wide.articleX0 > wide.listX1 && wide.articleX1 - wide.articleX0 >= 280 * k && wide.listY1 == wide.articleY1);
	// 360x800 (portrait): K 1.33, the panel 306 px wide. Before: list 280 px, article -29 px.
	const float kp = 800.0f / 600.0f, pad = 14 * kp;
	const GuideColumns tall = guideColumns(27 + pad, 120, 333 - pad, 700 - pad, pad, 210 * kp, 280 * kp);
	CHECK(tall.stacked && tall.articleX1 - tall.articleX0 > 200 && tall.listX1 - tall.listX0 == tall.articleX1 - tall.articleX0);
	CHECK(tall.listY1 + pad <= tall.articleY0 + 0.01f && tall.articleY1 - tall.articleY0 > tall.listY1 - tall.listY0);
	// A degenerate panel still gives positive boxes.
	const GuideColumns tiny = guideColumns(10, 10, 5, 5, 4, 210, 280);
	CHECK(tiny.listX1 > tiny.listX0 && tiny.listY1 > tiny.listY0 && tiny.articleX1 > tiny.articleX0 && tiny.articleY1 > tiny.articleY0);
}

EI_TEST_CASE(testGuideListScroll, "AUD-ee99d5e: the guide's list scrolls the chosen row into view") {
	using namespace ei::tutorial;
	// 800x600: rows 22 px after a 4 px pad, a 400 px list, 33 entries (734 px of rows).
	const float h = 22, pad = 4, list = 400;
	CHECK(guideListScroll(3, 0, h, pad, list, 33) == 0);  // in view: kept
	// Options at index 32: before, the scroll stayed 0 and its row began at 708, below the list.
	const float last = guideListScroll(32, 0, h, pad, list, 33);
	CHECK(last > 0 && pad + 32 * h - last >= 0 && pad + 33 * h - last <= list);
	CHECK(last == 33 * h + 2 * pad - list);  // the end of the list
	// Up from a list scrolled to the end: row 10 is above the view, it comes to the top.
	const float up = guideListScroll(10, last, h, pad, list, 33);
	CHECK(up == 10 * h && pad + 10 * h - up >= 0);
	// A manual scroll that keeps the row visible is left alone; a scroll past the end is clamped.
	CHECK(guideListScroll(12, 100, h, pad, list, 33) == 100);
	CHECK(guideListScroll(-1, 9999, h, pad, list, 33) == last);
	CHECK(guideListScroll(0, 50, h, pad, 1000, 33) == 0);  // everything fits
}

EI_TEST_CASE(testTutorialCue, "tutorial cue rects") {
	// TutorialPanel.cue_rect at 1280 x 720 (k 1.2) with a 120-pixel dial.
	tutorial::CueState s;
	s.width = 1280;
	s.height = 720;
	s.dial = 120;
	s.faces = 2;
	s.weapons = 2;
	s.spells = 3;
	auto is = [](const hud::Rect& r, float x, float y, float w, float h) {
		return std::fabs(r.x - x) < 0.01f && std::fabs(r.y - y) < 0.01f && std::fabs(r.w - w) < 0.01f && std::fabs(r.h - h) < 0.01f;
	};
	CHECK(is(tutorial::cueRect("zt1", s), 0, 600, 120, 120) && is(tutorial::cueRect("zt13", s), 0, 600, 120, 120));
	CHECK(is(tutorial::cueRect("zt4", s), 1160, 600, 120, 120));
	CHECK(is(tutorial::cueRect("zt10", s), 1064, 0, 192, 192));              // the minimap's map
	CHECK(is(tutorial::cueRect("zt11", s), 382, 0, 36, 24));                 // the log's Messages tab
	CHECK(is(tutorial::cueRect("zt12", s), 0, 156, 24, 36));                 // the panel's Parts tab
	CHECK(is(tutorial::cueRect("zt17", s), 120, 600, 120, 120));             // two weapon cells
	CHECK(is(tutorial::cueRect("zt18", s), 860, 570, 300, 150));             // the belt's eight cells
	CHECK(is(tutorial::cueRect("zt20", s), 572.8f, 612, 134.4f, 108));       // two faces
	// Closed panels: the toggles; zt7 needs the healing spell's cell.
	s.mapOpen = s.logOpen = s.panelOpen = false;
	s.mapSlide = s.logSlide = s.panelSlide = 1;
	CHECK(is(tutorial::cueRect("zt10", s), 1256, 0, 24, 36));
	CHECK(is(tutorial::cueRect("zt12", s), 0, 0, 24, 36));
	CHECK(tutorial::cueRect("zt11", s).w > 0 && tutorial::cueRect("zt7", s).w == 0);
	s.healSlot = 1;
	CHECK(is(tutorial::cueRect("zt7", s), hud::spellCell(1, 3, 1280, 720).x, hud::spellCell(1, 3, 1280, 720).y, hud::spellCell(1, 3, 1280, 720).w,
		hud::spellCell(1, 3, 1280, 720).h));
	// No cue for topics without an element (the port has no action column).
	CHECK(tutorial::cueRect("zt14", s).w == 0 && tutorial::cueRect("zt3", s).w == 0);
	CHECK(std::fabs(tutorial::cueBreath(9.0f) - 0.65f) < 1e-5f && std::fabs(tutorial::cueBreath(9.0f - 0.6f) - 0.9f) < 1e-4f);
}

EI_TEST_CASE(testTutorialCueDrawnFaces, "ONE-c51fa46: the faces cue frames the drawn strip, the other players' smaller cells included") {
	tutorial::CueState s;
	s.width = 800;
	s.height = 600;
	s.dial = 100;
	s.faces = 1;
	s.faceCells = hud::faceStrip({true, false});
	const hud::Rect r = tutorial::cueRect("zt20", s);
	CHECK(std::fabs(r.x - s.faceCells[0].x) < 0.01f && std::fabs(r.w - (56.0f + 40.0f)) < 0.01f && std::fabs(r.h - 90.0f) < 0.01f);
	s.faceCells.clear();
	CHECK(std::fabs(tutorial::cueRect("zt20", s).w - 56.0f) < 0.01f);
}

EI_TEST_CASE(testTutorialPromptFollowsTheDevice, "AUD-69bc865: the card's prompt follows the device, its bindings and the usable spell") {
	tutorial::Device mouse;
	CHECK(tutorial::prompt("zt1", mouse).key == "Click the ground to move; double-click to run." && tutorial::prompt("zt1", mouse).args.empty());
	tutorial::Device pad;
	pad.pad = true;
	pad.stickLeft = "L";
	pad.actions = "LB";
	pad.interact = "A";
	pad.system = "Menu";
	pad.mod = "View";
	const auto move = tutorial::prompt("zt1", pad);
	CHECK(move.key == "Move with %s." && move.args.size() == 1 && move.args[0].first == "L" && !move.args[0].second);
	tutorial::Device touch;
	touch.touch = true;
	CHECK(tutorial::prompt("zt1", touch).key == "Tap the ground to move your selected hero.");
	CHECK(tutorial::prompt("zt2", touch).key == tutorial::topic("zt2")->brief);  // no right-drag on a touch screen
	tutorial::Device direct;
	direct.direct = true;
	direct.directKeys = "I / J / K / L";
	CHECK(tutorial::prompt("zt1", direct).args[0].first == "I / J / K / L");
	CHECK(tutorial::prompt("zt2", direct).key == "Move the mouse to look around.");
	// zt7: the healing spell the context found; without one, the pad names the topic (a key).
	tutorial::Device heal = mouse;
	heal.spell = "Heal";
	CHECK(tutorial::prompt("zt7", heal).key == "Choose %s, then your wounded hero." && tutorial::prompt("zt7", heal).args[0].first == "Heal");
	CHECK(tutorial::prompt("zt7", mouse).key == tutorial::topic("zt7")->brief);
	const auto wheel = tutorial::prompt("zt7", pad);
	CHECK(wheel.args.size() == 2 && wheel.args[0].first == "LB" && wheel.args[1].second);
	CHECK(tutorial::tips("zt7", pad)[0].args[0].first == "A");
	CHECK(tutorial::gameWheel(pad) == "Menu");
	pad.direct = true;
	CHECK(tutorial::gameWheel(pad) == "View+Menu" && tutorial::prompt("zt5", pad).args[0].first == "Menu");
	// The guide: the pad's game wheel line in place of the help key.
	const auto a = tutorial::article("zt1", {}, pad);
	CHECK(a[0].text == "Move with %s." && a.back().kind == tutorial::Block::Text && a.back().args[0].first == "View+Menu");
	// The old mouse entry points stay the mouse's.
	CHECK(tutorial::prompt("zt1") == "Click the ground to move; double-click to run." && tutorial::tips("zt7").size() == 2);
}
