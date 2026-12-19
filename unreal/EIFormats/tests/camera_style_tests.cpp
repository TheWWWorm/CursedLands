// The Original camera style and the view-dependent options (EIFormats_camera.h).
#include <map>
#include "../EIFormats_camera.h"
#include "../EIFormats_options.h"
#include "ei_test.h"

EI_TEST_CASE(testCameraFarViewLimit, "camera far view option sets the modern camera's farthest view") {
	CHECK(ei::camera::modernMaxDistance(true) == 72.0f);
	CHECK(ei::camera::modernMaxDistance(false) == 45.0f);
}

using namespace ei::camera;

EI_TEST_CASE(testCameraOriginalRate, "the camera speed row scales the original camera, the midpoint its own rates") {
	CHECK(originalRate(50) == 1.0f);
	CHECK(std::fabs(originalRate(100) - 4.0f) < 1e-5f);
	CHECK(std::fabs(originalRate(0) - 0.25f) < 1e-5f);
	CHECK(std::fabs(originalRate(75) - 2.0f) < 1e-5f);
}

EI_TEST_CASE(testCameraOriginalMotion, "original camera easing and limits") {
	// Turn and tilt start at once and stop eased; the pan and zoom ease both ways.
	CHECK(easeV(0.0f, 5.0f, TurnRate, 1.0f, true) == 5.0f);
	CHECK(std::fabs(easeV(5.0f, 0.0f, TurnRate, 1.0f, true) - (5.0f - 5.0f / 3.0f)) < 1e-4f);
	CHECK(std::fabs(easeV(0.0f, 1.0f, PanRate, 1.0f, false) - 0.1333f) < 1e-4f);
	CHECK(easeV(0.5f, 1.0f, PanRate, 100.0f, false) == 1.0f);
	// CL-257: the CD 1.06 limits, field 10 / 50 soft and 3 / 70 hard, village 6 / 27 and 3 / 30.
	CHECK(std::fabs(panFactor(10.0f) - 0.2f) < 1e-5f);
	CHECK(panFactor(50.0f) > panFactor(30.0f));
	CHECK(std::fabs(panFactor(6.0f, VillageDistance) - 0.2f) < 1e-5f);
	CHECK(limitDistance(2.0f, 1.0f) == 3.0f);
	CHECK(limitDistance(90.0f, 1.0f) == 70.0f);
	CHECK(limitDistance(30.0f, 1.0f) == 30.0f);
	CHECK(limitDistance(5.0f, 1.0f) > 5.0f && limitDistance(5.0f, 1.0f) < 10.0f);
	CHECK(limitDistance(5.0f, 100.0f) == 10.0f);
	// Above the soft maximum it springs back: 60 m loses 10 x 1.1 / 20 a tick and settles at 50.
	CHECK(std::fabs(limitDistance(60.0f, 1.0f) - 59.45f) < 1e-3f);
	CHECK(limitDistance(60.0f, 100.0f) == 50.0f);
	CHECK(limitDistance(29.0f, 100.0f, VillageDistance) == 27.0f && limitDistance(40.0f, 1.0f, VillageDistance) == 30.0f);
	CHECK(std::fabs(wheelDistance(30.0f, 1.0f, 1.0f) - 30.0f / 1.05f) < 1e-3f);
	CHECK(wheelDistance(49.0f, -5.0f, 1.0f) == 50.0f && wheelDistance(11.0f, 5.0f, 1.0f) == 10.0f);
	CHECK(wheelDistance(26.0f, -5.0f, 1.0f, VillageDistance) == 27.0f);
}

EI_TEST_CASE(testCameraOriginalMouse, "original camera mouse targets") {
	MouseTargets t = mouseTargets(80, 0, 800, 600, false, 1, 1, false, false, false);
	CHECK(std::fabs(t.yaw - (-80.0f * 0.025f / Tick)) < 1e-3f);
	CHECK(t.pitch == 0.0f);
	// Mostly vertical: tilt starts; mostly horizontal: only a running tilt goes on.
	t = mouseTargets(10, 40, 800, 600, false, 1, 1, false, false, false);
	CHECK(t.pitch != 0.0f);
	t = mouseTargets(40, 10, 800, 600, false, 1, 1, false, false, false);
	CHECK(t.pitch == 0.0f);
	t = mouseTargets(40, 10, 800, 600, false, 1, 1, false, false, true);
	CHECK(t.pitch != 0.0f);
	// Reversed axes flip; Ctrl or Alt pans and neither turns nor tilts.
	CHECK(mouseTargets(80, 0, 800, 600, false, 1, 1, true, false, false).yaw > 0.0f);
	t = mouseTargets(80, 30, 800, 600, true, 1, 1, false, false, false);
	CHECK(t.panX > 0.0f && t.panY > 0.0f && t.yaw == 0.0f && t.pitch == 0.0f);
	// In the 800 x 600 space: a 4K drag is a quarter of the same pixels.
	CHECK(std::fabs(mouseTargets(160, 0, 3200, 600, false, 1, 1, false, false, false).yaw - mouseTargets(40, 0, 800, 600, false, 1, 1, false, false, false).yaw) < 1e-3f);
}

EI_TEST_CASE(testHoverOutline, "glow outline: the unit under the pointer, then the selected ones") {
	// CL-543: Off marks nothing; under the pointer marks only the hovered unit; the third choice also the selection.
	CHECK(outlineStencil(0, true, true, true) == 0);
	CHECK(outlineStencil(1, true, false, true) == 1 && outlineStencil(1, false, true, true) == 0);
	CHECK(outlineStencil(2, false, true, true) == 2 && outlineStencil(2, true, true, true) == 1 && outlineStencil(2, false, false, true) == 0);
	// A dead unit has no outline, hovered or selected.
	CHECK(outlineStencil(1, true, false, false) == 0 && outlineStencil(2, false, true, false) == 0);
	// talk_outline: a character with something to say is ringed 3 with it on, whatever hover_outline is, and the
	// pointer and the selection come first; off, or a dead talker, none.
	CHECK(outlineStencil(0, false, false, true, true, 1) == 3 && outlineStencil(0, false, false, true, true, 0) == 0);
	CHECK(outlineStencil(1, true, false, true, true, 1) == 1 && outlineStencil(2, false, true, true, true, 1) == 2);
	CHECK(outlineStencil(1, false, false, false, true, 1) == 0 && outlineStencil(0, true, true, true, false, 1) == 0);
}

EI_TEST_CASE(testOutlineBoxes, "the outline rings only the screen areas of its marked figures") {
	// GitHub #341: off-view areas go, the rest are clipped to the view.
	auto b = outlineBoxes({{0.4f, 0.4f, 0.5f, 0.6f}, {1.2f, 0.1f, 1.4f, 0.3f}, {-0.1f, 0.9f, 0.05f, 1.2f}});
	CHECK(b.size() == 2);
	CHECK(b[0].x0 == 0.4f && b[0].y1 == 0.6f);
	CHECK(b[1].x0 == 0.0f && b[1].y0 == 0.9f && b[1].x1 == 0.05f && b[1].y1 == 1.0f);
	CHECK(outlineBoxes({}).empty());
	// A figure behind the eye stands for the whole view.
	b = outlineBoxes({{0.0f, 0.0f, 1.0f, 1.0f}});
	CHECK(b.size() == 1 && b[0].x0 == 0.0f && b[0].x1 == 1.0f);
	// Past four, the nearest pair merges: two neighbours in one corner, the far ones stay apart.
	b = outlineBoxes({{0.10f, 0.1f, 0.12f, 0.2f}, {0.13f, 0.1f, 0.15f, 0.2f}, {0.8f, 0.1f, 0.82f, 0.2f},
	                  {0.1f, 0.8f, 0.12f, 0.9f}, {0.8f, 0.8f, 0.82f, 0.9f}});
	CHECK(b.size() == 4);
	CHECK(b[0].x0 == 0.10f && b[0].x1 == 0.15f);
	float covered = 0;
	for (const auto& x : b) covered += (x.x1 - x.x0) * (x.y1 - x.y0);
	CHECK(covered < 0.02f);
}

EI_TEST_CASE(testCameraViewOptions, "view-dependent options") {
	// selection_glow: auto and on in the classic view, off hides it.
	CHECK(selectionGlow(0, false, 1));
	CHECK(selectionGlow(2, false, 1));
	CHECK(!selectionGlow(1, false, 1));
	// Direct views: only On, and never in first person.
	CHECK(!selectionGlow(0, true, 2));
	CHECK(selectionGlow(2, true, 2));
	CHECK(!selectionGlow(2, true, 3));
	// Auto follows the camera and renderer. Off and On are explicit overrides.
	CHECK(characterLight(0, false, false));
	CHECK(!characterLight(0, true, false));
	CHECK(!characterLight(0, false, true));
	CHECK(!characterLight(0, true, true));
	CHECK(!characterLight(1, false, false));
	CHECK(!characterLight(1, false, true));
	CHECK(characterLight(2, true, false));
	CHECK(characterLight(2, false, true));
	// CL-642 (camera_rig.gd _edge_scroll): only a pointer inside a focused window scrolls at the edges.
	CHECK(edgeScrollHeard(true, true));
	CHECK(!edgeScrollHeard(false, true));
	CHECK(!edgeScrollHeard(true, false));
	CHECK(!edgeScrollHeard(false, false));
	// control_mode: auto asks for third person with a gamepad only.
	CHECK(viewFor(0, false) == 1);
	CHECK(viewFor(0, true) == 2);
	CHECK(viewFor(1, true) == 1);
	CHECK(viewFor(2, false) == 2);
	CHECK(viewFor(3, false) == 3);
	// First-person actions: off shows an action clip from the shoulder.
	CHECK(eyeViewDuringAction(3, true, true));
	CHECK(!eyeViewDuringAction(3, false, true));
	CHECK(eyeViewDuringAction(3, false, false));
	CHECK(!eyeViewDuringAction(2, true, false));
	CHECK(postureTap(0) == 2);
	CHECK(postureTap(1) == 2);
	CHECK(postureTap(2) == 1);
	CHECK(postureTap(3) == 1);
	// distant_ai: near or attentive units think every tick.
	CHECK(distantInterval(10.0f, false) == 1);
	CHECK(distantInterval(100.0f, false) == 4);
	CHECK(distantInterval(200.0f, false) == 8);
	CHECK(distantInterval(200.0f, true) == 1);
}

EI_TEST_CASE(testKeyLayouts, "key layouts keep their own bindings") {
	using namespace ei::options;
	CHECK(layoutAction("camera_up", true) == "classic/camera_up");
	CHECK(layoutAction("camera_up", false) == "camera_up");
	CHECK(layoutAction("direct_forward", true) == "direct_forward");
	CHECK(plainAction("classic/camera_up") == "camera_up");
	KeyMap m;
	m["camera_up"] = {"W"};
	m["classic/weapon2"] = {"W"};
	m["direct_forward"] = {"W"};
	// A key is taken from the same layout only.
	CHECK(ownerLike(m, "W", "classic/swarm") == "classic/weapon2");
	CHECK(ownerLike(m, "W", "swarm") == "camera_up");
	CHECK(ownerLike(m, "W", "direct_back") == "direct_forward");
	assign(m, "direct_back", "W");
	CHECK(m["direct_forward"].empty());
	CHECK(m["direct_back"] == std::vector<std::string>{"W"});
	CHECK(m["camera_up"] == std::vector<std::string>{"W"});
	CHECK(m["classic/weapon2"] == std::vector<std::string>{"W"});
	// The file keeps both layouts.
	KeyMap Saved;
	Saved["classic/swarm"] = {"G"};
	Saved["direct_forward"] = {"Up"};
	const KeyMap Back = parseKeys(serializeKeys(Saved));
	CHECK(Back == Saved);
	// Every remake action has its page and the direct page has twelve.
	CHECK(findAction("direct_quests") != nullptr);
	CHECK(findAction("camera_rotate_left") != nullptr);
	int directRows = 0;
	for (const Action& a : actions()) directRows += a.group == DirectKeysGroup ? 1 : 0;
	CHECK(directRows == 12);
	CHECK(parent(DirectKeysGroup) == 2);
}

EI_TEST_CASE(testExtraOptionRows, "the remake's camera, interface and gameplay rows") {
	using namespace ei::options;
	struct Row { const char* name; int group, row, def, max; };
	for (const Row& r : std::initializer_list<Row>{
		// The port's own menu (owner, 2026-11-13): the rows a player sets stand on the tabs, the rest keep their keys
		// and stored values without a row (row -1 here).
		{"camera_style", CameraGroup, 0, 1, 2}, {"cam_see_through", CameraGroup, 4, 1, 2}, {"cam_wasd", CameraGroup, 1, 1, 2},
		{"village_start_view", HiddenGroup, -1, 0, 2}, {"control_mode", CameraGroup, 2, 0, 4}, {"character_light", CameraGroup, 8, 0, 3},
		{"selection_glow", HiddenGroup, -1, 0, 3}, {"direct_first_person_actions", HiddenGroup, -1, 1, 2}, {"confine_mouse", ScreenGroup, 8, 1, 2},
		{"ui_active_buttons", HiddenGroup, -1, 1, 2}, {"original_rune_layout", HiddenGroup, -1, 1, 2}, {"hide_remake_hints", HiddenGroup, -1, 0, 2},
		{"show_player_status", HiddenGroup, -1, 1, 2}, {"skill_reset_button", HiddenGroup, -1, 1, 2}, {"unit_fog", GameplayGroup, 2, 1, 2},
		{"esc_menu_rise", HiddenGroup, -1, 0, 2}}) {
		const Option* o = find(r.name);
		CHECK(o != nullptr);
		CHECK(o->group == r.group);
		CHECK(r.row < 0 || o->row == r.row);
		CHECK(o->def == r.def);
		CHECK(o->max == r.max);
		// The player list itself belongs to the co-op screen, not ported yet: a grey row.
		CHECK(applied(r.name));
		CHECK(int(choices(r.name).size()) == r.max);
	}
}

EI_TEST_CASE(testClearancePitchFollowsTheSlope, "camera_rig.gd _needed_terrain_pitch: bisected, the eye line samples, no 3-degree jumps (CL-176)") {
	using namespace ei::camera;
	const auto flat = [](float) { return 0.0f; };
	CHECK(neededTerrainPitch(30.0f, 20.0f, 2.0f, flat) == 0.0f);
	// A slope rising behind the look-at point: the need grows continuously with its grade, never in 3-degree steps.
	float last = -1.0f;
	bool fine = false;
	for (float grade = 0.30f; grade <= 0.80f; grade += 0.02f) {
		const auto slope = [grade](float r) { return r * grade; };
		const float need = neededTerrainPitch(20.0f, 20.0f, 2.0f, slope);
		CHECK(need >= last && need < 60.0f);
		if (need > 0.0f && std::fmod(need, 3.0f) > 0.05f && std::fmod(need, 3.0f) < 2.95f) fine = true;
		CHECK(eyeLineClear(20.0f + need, 20.0f, 2.0f, slope));
		if (need >= 0.2f) CHECK(!eyeLineClear(20.0f + need - 0.2f, 20.0f, 2.0f, slope));
		last = need;
	}
	CHECK(fine);
	// A wall the line cannot clear: the coarse search ends at 60 without refining (the view goes steep, capped at 86).
	CHECK(neededTerrainPitch(20.0f, 20.0f, 2.0f, [](float) { return 50.0f; }) == 60.0f);
}

EI_TEST_CASE(testViewSlotsPerStyle, "camera_rig.gd view_slot: modern and original shortcuts are kept apart") {
	using namespace ei::viewslots;
	std::map<std::string, View> file;
	const auto stored = [&file](const std::string& k, View& v) { const auto it = file.find(k); if (it == file.end()) return false; v = it->second; return true; };
	CHECK(key(true, 3) == "modern3" && key(false, 3) == "orig3");
	const auto at = [&stored](bool modern, int slot) { View v{-1.0f, -1.0f}; return recall(modern, slot, stored, v) ? v : View{-1.0f, -1.0f}; };
	// CL-167: a modern slot never stored recalls nothing (the view stays); the original's has its defaults.
	View untouched{-1.0f, -1.0f};
	CHECK(!recall(true, 1, stored, untouched) && untouched.distanceCm == -1.0f);
	// AUD-d9e950d: the default pitch is 45 read as radians and wrapped (-fposmod(45, TAU)): 58.31 degrees, not 45.
	CHECK(at(false, 1).distanceCm == 3000.0f && std::fabs(at(false, 1).angle - 58.3099f) < 0.01f);
	file["orig1"] = {1200.0f, 70.0f};
	file["modern1"] = {5000.0f, -8.0f};
	CHECK(at(false, 1).distanceCm == 1200.0f && at(false, 1).angle == 70.0f);
	CHECK(at(true, 1).distanceCm == 5000.0f && at(true, 1).angle == -8.0f);
	// An earlier single slot goes to the style it was stored from.
	file["view2"] = {2000.0f, 60.0f};
	CHECK(at(false, 2).distanceCm == 2000.0f && at(true, 2).distanceCm == -1.0f);
	file["view3"] = {2500.0f, 5.0f};
	CHECK(at(true, 3).distanceCm == 2500.0f && at(false, 3).angle == shortcutPitchDegrees());
}

EI_TEST_CASE(testOriginalEyeClamp, "original camera eye over terrain and objects") {
	// game.exe 0x40e4c0: the eye at least the terrain's highest point around it plus the clearance; an eye already
	// above stays where it is.
	CHECK(near(eyeAboveObjects(0, 0, 5.0f, 12.0f, {}, 0.5f), 12.5f));
	CHECK(near(eyeAboveObjects(0, 0, 20.0f, 12.0f, {}, 0.5f), 20.0f));
	// A roof 18 m high whose footprint (radius 4) holds the eye lifts it over the roof.
	const std::vector<EyeObstacle> house{{3.0f, 0.0f, 4.0f, 18.0f}};
	CHECK(near(eyeAboveObjects(0, 0, 10.0f, 12.0f, house, 0.5f), 18.5f));
	// Outside the footprint its top fades over the next 10 m: 5 m out counts half (the original scales the top
	// itself, so half of 18 is below this terrain and the terrain rules); 10 m out nothing.
	const std::vector<EyeObstacle> away{{9.0f, 0.0f, 4.0f, 30.0f}};
	CHECK(near(eyeAboveObjects(0, 0, 10.0f, 12.0f, away, 0.5f), 12.0f + std::min(30.0f * 0.5f - 12.0f, 70.0f) + 0.5f));
	CHECK(near(eyeAboveObjects(0, 0, 10.0f, 12.0f, {{14.0f, 0.0f, 4.0f, 30.0f}}, 0.5f), 12.5f));
	// An object lifts it at most 70 over the terrain (CameraMaxHeight).
	CHECK(near(eyeAboveObjects(0, 0, 10.0f, 0.0f, {{0.0f, 0.0f, 2.0f, 500.0f}}, 0.0f), 70.0f));
}

EI_TEST_CASE(testArrivalHeading, "original camera: an arrival's #view heading as the view's yaw (PAR-8b08698)") {
	using namespace ei::camera;
	// ApplyView 0x40f8b0 by hand: the heading turns about z, then the view tips by -(90 + pitch) about the turned
	// right axis (cos h, sin h, 0); forward is the tipped (0, 0, 1): (-sin h cos p, cos h cos p, -sin p).
	for (const float h : {0.0f, 90.0f, 180.0f, -45.0f, 270.0f, 33.0f}) {
		for (const float p : {30.0f, 45.0f, 60.0f}) {
			const float hr = h * 3.14159265f / 180.0f, pr = p * 3.14159265f / 180.0f;
			const float fx = -std::sin(hr) * std::cos(pr), fy = std::cos(hr) * std::cos(pr);
			// The map's Y runs the other way in Unreal: the view's Unreal direction is (fx, -fy).
			const float yaw = std::atan2(-fy, fx) * 180.0f / 3.14159265f;
			float d = std::fmod(arrivalYaw(h) - yaw, 360.0f);
			if (d > 180.0f) d -= 360.0f;
			if (d < -180.0f) d += 360.0f;
			CHECK(std::fabs(d) < 1e-3f);
		}
	}
	// #view 0 faces the map's +Y (Unreal -90), 90 its -X.
	CHECK(near(arrivalYaw(0.0f), -90.0f));
	CHECK(near(arrivalYaw(90.0f), -180.0f));
	CHECK(near(FixedArrivalDistance, 23.0f) && near(FixedArrivalPitch, 30.0f));
}
