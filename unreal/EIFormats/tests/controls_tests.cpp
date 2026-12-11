// The player's control rules (EIFormats_controls.h; game/game.gd, game/session.gd, ui/camera_rig.gd).
#include "../EIFormats_controls.h"
#include "ei_test.h"

using namespace ei::controls;

EI_TEST_CASE(testControlsVillageSteps, "controls village circle for steps, the exit corridor and the saved speed") {
	const Circle c{10, 10, 5};
	// GameUnit._outside_village_move: inside is free, out of the circle is not.
	CHECK(!outsideCircle(c, 10, 10, 12, 10));
	CHECK(!outsideCircle(c, 14.9f, 10, 15, 10));
	CHECK(outsideCircle(c, 14.9f, 10, 15.1f, 10));
	// Outside it (an older save) a step inward is allowed, one further out is not.
	CHECK(!outsideCircle(c, 20, 10, 19, 10));
	CHECK(outsideCircle(c, 20, 10, 21, 10));
	// No circle, no limit.
	CHECK(!outsideCircle(Circle{}, 0, 0, 99, 99));
	// Session.village_exit_path: the corridor from the circle to the open exit's rectangle.
	ei::daylight::ZoneExit e;
	e.to = "gz1g";
	e.hasRemove = true;
	e.removeRect[0] = 30; e.removeRect[1] = 8; e.removeRect[2] = 34; e.removeRect[3] = 12;
	CHECK(onExitPath(c, e, true, 20, 10));
	CHECK(onExitPath(c, e, true, 20, 11.4f));
	CHECK(!onExitPath(c, e, true, 20, 11.6f));
	CHECK(onExitPath(c, e, true, 29.6f, 8));   // the rectangle grown by 0.5
	CHECK(!onExitPath(c, e, false, 20, 10));   // closed
	ei::daylight::ZoneExit no = e;
	no.hasRemove = false;
	CHECK(!onExitPath(c, no, true, 20, 10));
	// Session.restore_play_clock: an older save and a bad value start at the normal rate.
	CHECK(savedFieldSpeed(0) == 0 && savedFieldSpeed(1) == 1 && savedFieldSpeed(-3) == 0 && savedFieldSpeed(9) == 1);
	CHECK(zoneSpeed(savedFieldSpeed(1), true, false) == 0);   // masked, not lost
	CHECK(zoneSpeed(savedFieldSpeed(1), false, false) == 1);
}

EI_TEST_CASE(testTalkClickSound, "GH-274: a village click on a unit ready to talk with no topics clicks (6030f0)") {
	Click c;
	c.village = c.unit = c.alive = c.talkReady = true;
	CHECK(orderOn(c) == Order::None && talkClickSounds(c, orderOn(c)));
	c.talkable = true;  // topics: the list opens and the dialog box clicks
	CHECK(orderOn(c) == Order::Talk && !talkClickSounds(c, orderOn(c)));
	c.talkable = c.talkReady = false;  // busy (walking, under an order): silent
	CHECK(!talkClickSounds(c, orderOn(c)));
	c.talkReady = true;
	c.village = false;  // a field: no talking
	CHECK(!talkClickSounds(c, orderOn(c)));
	c.village = true;
	c.alive = false;
	CHECK(!talkClickSounds(c, orderOn(c)));
}

EI_TEST_CASE(testControlsOrderOn, "controls click rules: friends are not attacked, villages talk or walk") {
	Click c;
	c.selection = c.unit = c.alive = true;
	// Game.order_on: world.is_enemy decides; a living friend is walked to, never attacked.
	CHECK(orderOn(c) == Order::Move);
	c.hostile = true;
	CHECK(orderOn(c) == Order::Attack);
	c.hostile = false;
	c.lever = true;  // a lever is picked through a friend standing in front of it
	CHECK(orderOn(c) == Order::Lever);

	Click dead;
	dead.selection = dead.unit = true;
	CHECK(orderOn(dead) == Order::Move);  // an empty corpse does not block a move
	dead.lootable = true;
	CHECK(orderOn(dead) == Order::Loot);

	Click own = c;
	own.lever = false;
	own.own = true;
	CHECK(orderOn(own) == Order::Select);
	Click none;
	none.unit = none.alive = true;
	CHECK(orderOn(none) == Order::None);  // nothing selected

	// A village: any living unit with topics talks, own party included; nothing is attacked.
	Click v;
	v.village = true;
	v.unit = v.alive = v.hostile = v.selection = true;
	CHECK(orderOn(v) == Order::None);
	v.talkable = true;
	CHECK(orderOn(v) == Order::Talk);
	v.own = true;
	CHECK(orderOn(v) == Order::Talk);
	Click ground;
	ground.village = true;
	CHECK(orderOn(ground) == Order::VillageMove);  // no selection needed: the leader walks
	ground.unit = true;
	CHECK(orderOn(ground) == Order::VillageMove);  // a corpse is only ground

	Click revive;
	revive.unit = revive.revivable = revive.village = true;
	CHECK(orderOn(revive) == Order::Revive);
	revive.add = true;
	CHECK(orderOn(revive) == Order::VillageMove);
}

EI_TEST_CASE(testControlsVillageGate, "controls village command gate") {
	for (Command c : {Command::Attack, Command::Cast, Command::Steal, Command::Use, Command::Aggression}) {
		CHECK(commandAllowed(false, c));
		CHECK(!commandAllowed(true, c));
	}
	CHECK(!commandAllowed(true, Command::Gait, 0) && !commandAllowed(true, Command::Gait, 1));
	CHECK(commandAllowed(true, Command::Gait, 2) && commandAllowed(true, Command::Gait, 3));
	CHECK(commandAllowed(false, Command::Gait, 0));
	CHECK(commandAllowed(true, Command::Move) && !commandAllowed(true, Command::Move, 2, true));
	CHECK(commandAllowed(false, Command::Move, 2, true));
	CHECK(commandAllowed(true, Command::Other));
	// Game.set_speed: only pause in a village or on the map.
	CHECK(speedAllowed(0, true, false) && !speedAllowed(1, true, false) && !speedAllowed(2, true, false));
	CHECK(!speedAllowed(2, false, true) && speedAllowed(2, false, false) && !speedAllowed(3, false, false));
	// Session.zone_speed: the choice survives, masked where the clock is absent.
	CHECK(zoneSpeed(1, false, false) == 1 && zoneSpeed(1, true, false) == 0 && zoneSpeed(1, false, true) == 0);
}

EI_TEST_CASE(testControlsForced, "controls forced modes and the armed aim") {
	CHECK(forcedMode(false, true, 1, true) == Forced::None);
	CHECK(forcedMode(true, true, 1, true) == Forced::Alt);
	CHECK(forcedMode(true, false, 1, true) == Forced::Aim);
	CHECK(forcedMode(true, false, -1, true) == Forced::Ctrl);
	CHECK(forcedMode(true, false, -1, false) == Forced::None);
	// TouchActions Force move / Force attack (Game.touch_force) come first, with or without a selection.
	CHECK(forcedMode(false, false, -1, false, 1) == Forced::Alt);
	CHECK(forcedMode(true, false, 2, false, 2) == Forced::Ctrl);
	CHECK(forcedMode(true, false, 2, false, 0) == Forced::Aim);
	CHECK(forcedMode(false, true, -1, false, 0) == Forced::None);
	CHECK(armedAimCancels(true, true, false));
	CHECK(!armedAimCancels(true, true, true));
	CHECK(!armedAimCancels(false, true, false));  // a held key still makes the group move
	CHECK(!armedAimCancels(true, false, false));
}

EI_TEST_CASE(testControlsPickedTakesClick, "CL-382: a picked choice takes the click before the box on both seats") {
	CHECK(pickedTakesClick(Forced::None, true, false, false, false));
	CHECK(pickedTakesClick(Forced::None, false, true, false, false));
	CHECK(pickedTakesClick(Forced::None, false, false, true, false));
	CHECK(pickedTakesClick(Forced::None, false, false, false, true));
	CHECK(!pickedTakesClick(Forced::None, false, false, false, false));  // nothing picked: the box
	for (const Forced f : {Forced::Alt, Forced::Aim, Forced::Ctrl})
		CHECK(!pickedTakesClick(f, true, true, true, true));  // a held forced order: the choice stays picked
	// The touch Force move comes first, with or without a selection.
	CHECK(!pickedTakesClick(forcedMode(false, false, -1, false, 1), true, false, false, false));
}

EI_TEST_CASE(testControlsMembersAndStand, "controls select keys take living members, double clicks stand up") {
	const std::vector<bool> alive = {false, true, true};
	CHECK(livingMember(alive, 0) == 1 && livingMember(alive, 1) == 2 && livingMember(alive, 2) == -1);
	CHECK(livingMember({}, 0) == -1);
	// CL-380: the selection's aggression fold both seats use.
	CHECK(selectionAggression({}) == -1 && selectionAggression({true}) == 1 && selectionAggression({false, false}) == 0);
	CHECK(selectionAggression({true, false}) == -2 && selectionAggression({false, true, true}) == -2);
	// CL-470: the gait page's mode: the selection's when it agrees, else the leader's.
	CHECK(selectionGait({2, 2}, 1) == 2 && selectionGait({3}, -1) == 3);   // a selection with no leader keeps its gait
	CHECK(selectionGait({2, 1}, 1) == 1 && selectionGait({}, 2) == 2 && selectionGait({}, -1) == -1);
	// rosterOrder: hero, then companions by the roster; a unit off the roster keeps its place after them.
	CHECK((rosterOrder<long long>({41, 7, 30, 99}, {30, 41, 7}) == std::vector<long long>{30, 41, 7, 99}));
	CHECK((rosterOrder<long long>({7, 99}, {30, 41, 7}) == std::vector<long long>{7, 99}));   // the dead are absent
	CHECK((rosterOrder<long long>({}, {1, 2}).empty()));
	// select1..3 move the camera with Ctrl/Alt or in the modern style, not on a plain classic press.
	CHECK(selectMemberFollows(true, false) && selectMemberFollows(false, true) && selectMemberFollows(true, true));
	CHECK(!selectMemberFollows(false, false));
	CHECK(doubleStands(true, false, 5.0f, 2.0f));
	CHECK(!doubleStands(false, false, 5.0f, 2.0f));
	CHECK(!doubleStands(true, true, 5.0f, 2.0f));
	CHECK(!doubleStands(true, false, 1.0f, 2.0f));
	ScreenRect frame{10, 10, 20, 20};
	CHECK(frame.meets({19, 19, 40, 40}) && !frame.meets({21, 10, 40, 20}));
	CHECK(frame.has(10, 20) && !frame.has(9, 20));
}

EI_TEST_CASE(testControlsLevers, "controls lever pick, operator and requirement") {
	std::vector<LeverSight> l(3);
	CHECK(pickLever(l) == -1);
	l[0].inFront = true;
	l[0].originPixels = 39.0f;
	CHECK(pickLever(l) == 0);  // the 40 pixel assist
	l[0].originPixels = 40.0f;
	CHECK(pickLever(l) == -1);
	l[1].inFront = l[2].inFront = true;
	l[1].originPixels = 5.0f;
	l[2].originPixels = 30.0f;
	l[2].inRect = true;
	l[2].depth = 9.0f;
	CHECK(pickLever(l) == 2);  // a rectangle beats any assist
	l[0].inRect = true;
	l[0].depth = 3.0f;
	CHECK(pickLever(l) == 0);  // the nearest rectangle

	CHECK(leverOperator({{false, false}}) == 0);
	CHECK(leverOperator({{false, true}, {true, true}}) == 1);  // the first unit cannot open it
	CHECK(leverOperator({{true, false}, {true, true}}) == 1);  // nor reach it
	CHECK(leverOperator({{false, false}, {true, false}}) == 0);  // nobody: the usual failure
	CHECK(leverSkillRequired({1, 0, 7}) == 7);
	CHECK(leverSkillRequired({1, 0, 0}) == 0 && leverSkillRequired({8, 3, 7}) == 0 && leverSkillRequired({1, 0}) == 0);
}

EI_TEST_CASE(testControlsSpellDoubleTap, "controls double tap self cast") {
	CHECK(spellRepeated(false, true, true, true, 0.3));
	CHECK(!spellRepeated(true, true, true, true, 0.3));
	CHECK(!spellRepeated(false, false, true, true, 0.3));  // option off: the second press cancels
	CHECK(!spellRepeated(false, true, false, true, 0.3));
	CHECK(!spellRepeated(false, true, true, false, 0.3));
	CHECK(!spellRepeated(false, true, true, true, 0.4));
	CHECK(selfCastTapBlocked(true, 0.2f, 1.0f, false, 9.0));
	CHECK(!selfCastTapBlocked(true, 0.5f, 1.0f, false, 9.0));
	CHECK(selfCastTapBlocked(false, 0, 0, true, 9.0));
	CHECK(selfCastTapBlocked(false, 0, 0, false, 0.1));
	CHECK(!selfCastTapBlocked(false, 0, 0, false, 0.4));
}

EI_TEST_CASE(testControlsExits, "controls zone exit rectangles and the leave flow") {
	using namespace ei::daylight;
	const Campaign map = parseCampaign(
		"#zone gz1 a game\n#exit\nedge1 2\n#deploy\n1 1 3 3\n#remove\n10 20 5 15\n"
		"#exit\nnone 0\n#remove\n30 30 40 40\n"
		"#exit\ngz2 1\n#deploy\n50 50 60 60\n"
		"#zone bz1 a brief\n#restrict\n100 120 25\n#exit\ngz1 1\n#remove\n0 0 4 4\n");
	const Zone* z = map.zone("gz1");
	CHECK(z && z->exits.size() == 3);
	if (z && z->exits.size() == 3) {
		CHECK(exitAt(*z, 7, 17) == 0);       // #remove, normalized as Rect2.abs
		CHECK(exitAt(*z, 2, 2) == -1);       // the deploy of an exit with a #remove does not trigger
		CHECK(exitAt(*z, 10, 15) == -1);     // Rect2.has_point: the far edge is out
		CHECK(exitAt(*z, 5, 15) == 0);
		CHECK(exitAt(*z, 35, 35) == -1);     // to "none": a one-way entrance
		CHECK(exitAt(*z, 55, 55) == 2);      // only #deploy: it doubles as the trigger
		CHECK(!z->hasRestrict && villageCircle(*z).r == 0.0f);
	}
	// PAR-38a191b: a fifth word turns the area about its centre (gz4g "To Tunnel", texts.res).
	const Campaign turned = parseCampaign(
		"#zone gz4 a game\n#exit\ngz3 1\n#remove\n113 196 116 200 45\n"
		"#exit\ngz5 1\n#deploy\n52.6 80.1 55.4 85.4 30\n");
	const Zone* tz = turned.zone("gz4");
	CHECK(tz && tz->exits.size() == 2);
	if (tz && tz->exits.size() == 2) {
		CHECK(std::fabs(tz->exits[0].removeAngle - 0.7853982f) < 1e-5f);
		CHECK(exitAt(*tz, 114.5f, 198.0f) == 0);     // the centre does not move
		CHECK(exitAt(*tz, 113.1f, 196.1f) == -1);    // a corner of the unturned box is outside the turned area
		CHECK(exitAt(*tz, 114.15f, 200.3f) == 0);    // past the unturned box, inside the turned area
		CHECK(std::fabs(tz->exits[1].removeAngle - 0.5235988f) < 1e-5f);  // a #deploy-only trigger keeps its angle
		CHECK(exitAt(*tz, 52.7f, 80.2f) == -1);
		CHECK(exitAt(*tz, 54.0f, 82.75f) == 1);
		const Circle village{114.5f, 150.0f, 10.0f};
		CHECK(!onExitPath(village, tz->exits[0], true, 112.7f, 196.0f));  // the corridor's area test turns too
		CHECK(onExitPath(village, tz->exits[0], true, 114.15f, 200.3f));
	}
	const Zone* b = map.zone("bz1");
	CHECK(b && b->hasRestrict);
	if (b) {
		const Circle c = villageCircle(*b);
		CHECK(c.x == 100.0f && c.y == 120.0f && c.r == 25.0f);
		float x = 100.0f, y = 200.0f;
		clampToCircle(c, x, y);
		CHECK(near(x, 100.0f) && near(y, 145.0f));
		x = 110.0f;
		y = 125.0f;
		clampToCircle(c, x, y);
		CHECK(x == 110.0f && y == 125.0f);
	}

	// A click inside an open exit arms it; another move clears it.
	ExitWatch w;
	armExit(w, 1, true, false, -1);
	CHECK(w.armed == -1);  // walking there without the exit click
	armExit(w, 1, true, false, 1);
	CHECK(w.armed == 1);
	armExit(w, -1, true, false, -1);
	CHECK(w.armed == -1);
	armExit(w, 1, false, false, 1);
	CHECK(w.armed == -1);  // no unit took the order
	armExit(w, 1, true, true, -1);
	CHECK(w.armed == 1);  // auto_exit: any move there

	// The box waits for every living hero, opens once and disarms.
	ExitWatch f;
	armExit(f, 2, true, false, 2);
	FieldExits v;
	v.armedOpen = v.anyHero = true;
	CHECK(checkFieldExit(f, v) == -1 && f.armed == 2);
	v.busy = true;
	v.allInArmed = true;
	CHECK(checkFieldExit(f, v) == -1 && f.armed == 2);
	v.busy = false;
	CHECK(checkFieldExit(f, v) == 2 && f.armed == -1);
	CHECK(checkFieldExit(f, v) == -1);
	// An exit a script closed disarms.
	armExit(f, 2, true, false, 2);
	v.armedOpen = false;
	CHECK(checkFieldExit(f, v) == -1 && f.armed == -1);

	// auto_exit: not on arrival inside; once per stay after stepping out.
	ExitWatch a;
	FieldExits au;
	au.autoExit = true;
	au.partyExit = 3;
	CHECK(checkFieldExit(a, au) == -1);
	CHECK(checkFieldExit(a, au) == -1);
	au.partyExit = -1;
	CHECK(checkFieldExit(a, au) == -1);
	au.partyExit = 3;
	CHECK(checkFieldExit(a, au) == 3);
	CHECK(checkFieldExit(a, au) == -1);

	// A village needs the click (or auto_exit), then leaves at once.
	ExitWatch t;
	VillageExits vx;
	vx.first = 0;
	vx.inside = true;
	CHECK(checkVillageExit(t, vx) == -1);
	armExit(t, 0, true, false, 0);
	CHECK(checkVillageExit(t, vx) == 0 && t.armed == -1);
	CHECK(checkVillageExit(t, vx) == -1);
	armExit(t, 0, true, false, 0);
	vx.closed = true;
	CHECK(checkVillageExit(t, vx) == -1);
	ExitWatch t2;
	VillageExits vy;
	vy.first = 0;
	vy.automatic = vy.inside = true;
	CHECK(checkVillageExit(t2, vy) == -1);  // starting inside does not leave
	vy.inside = false;
	CHECK(checkVillageExit(t2, vy) == -1);
	vy.inside = true;
	CHECK(checkVillageExit(t2, vy) == 0);
}

EI_TEST_CASE(testControlsCamera, "controls camera speed factors") {
	CHECK(near(speedFactor(50), 1.0f) && near(speedFactor(100), 4.0f) && near(speedFactor(0), 0.25f));
	// camera_rig.gd _process_modern: 1.6 per second, not four wheel notches (0.65 per second).
	CHECK(near(heldZoom(1000.0f, 1.0f, 1.0f, 1.0f), 1000.0f * std::exp(-1.6f), 0.01f));
	CHECK(near(heldZoom(1000.0f, -1.0f, 0.5f, 2.0f), 1000.0f * std::exp(1.6f), 0.01f));
	CHECK(near(cameraStep(0.02f), 0.02f) && near(cameraStep(0.5f), 0.1f));
}

EI_TEST_CASE(testControlsLeverTipActors, "CL-361: a direct view and its lever tip actors are one rule on every seat") {
	// direct_control.gd active(): a chosen direct view (2 third person, 3 first person), a usable leader or not.
	CHECK(!directView(0) && !directView(1) && directView(2) && directView(3));
	// Game.world_tooltip: tactical and the direct pointer ask every living own selected unit.
	CHECK(leverTipActors(1, false, 3) == 3);
	CHECK(leverTipActors(1, true, 3) == 3);
	CHECK(leverTipActors(3, true, 3) == 3);
	// Mouse look asks direct.leader() alone, and none without one.
	CHECK(leverTipActors(2, false, 3) == 1);
	CHECK(leverTipActors(3, false, 1) == 1);
	CHECK(leverTipActors(3, false, 0) == 0);
	CHECK(leverTipActors(1, false, 0) == 0);
}

EI_TEST_CASE(testControlsFlyingAnchor, "AUD-e76d8fc: floating numbers stand on the drawn anchor part, clipped, or none") {
	float x = 0, y = 0;
	const ScreenRect head{100, 50, 120, 70}, body{90, 70, 130, 150}, legs{95, 150, 125, 200};
	// flying_hp.gd _anchor: the first of hd / bd / hp, as drawn: its rectangle's centre.
	CHECK(flyingAnchor(true, &head, {head, body, legs}, 800, 600, x, y) && near(x, 110) && near(y, 60));
	// A head partly off the screen's top: the centre of the part still on it, not of the whole box.
	const ScreenRect clipped{100, -30, 120, 10};
	CHECK(flyingAnchor(true, &clipped, {}, 800, 600, x, y) && near(x, 110) && near(y, 5));
	// The part is not drawn (severed, hidden or wholly off the screen): the union of the drawn parts.
	CHECK(flyingAnchor(true, nullptr, {body, legs}, 800, 600, x, y) && near(x, 110) && near(y, 135));
	const ScreenRect off{900, 50, 950, 90};
	CHECK(flyingAnchor(true, &off, {body}, 800, 600, x, y) && near(x, 110) && near(y, 110));
	// Nothing drawn on the screen, or a model without hd / bd / hp: no number (before: a point above the capsule).
	CHECK(!flyingAnchor(true, nullptr, {off}, 800, 600, x, y));
	CHECK(!flyingAnchor(false, &head, {head, body}, 800, 600, x, y));
}
