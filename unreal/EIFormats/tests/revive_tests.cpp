// Remake option "revive" (game/revive.gd Revive, GameUnit.rise) and the unit
// panel's buff icons (ui/unit_panel.gd _draw_buff_icons, option
// character_buff_icons), the death notice (ui/game_over_notice.gd) and the
// credits (ui/credits_panel.gd).
#include "../EIFormats.h"
#include "../EIFormats_hud.h"
#include "../EIScript.h"
#include "ei_test.h"

#include <cstring>

using namespace ei;

EI_TEST_CASE(testRiseBody, "revive rise body") {
	std::array<play::PartSpec, 6> specs{};
	const int types[6] = {0, 1, 2, 2, 3, -1};  // head, torso, arms, a leg, no sixth part
	const float lethal[6] = {0.3f, 0.5f, 0.1f, 0.1f, 0.2f, 0.0f};
	for (int i = 0; i < 6; ++i) {
		specs[size_t(i)].type = types[i];
		specs[size_t(i)].size = 1.0f;
		specs[size_t(i)].lethal = lethal[i];
	}
	play::Body b = play::makeBody(specs, 40.0f);
	CHECK(b.parts[5].state == 0);
	// A body hurt to death with a severed arm and a disabled leg.
	b.parts[2].state = 1;
	b.parts[2].cur = -1.0f;
	b.parts[4].state = 2;
	b.parts[4].cur = 0.0f;
	b.parts[0].cur = 0.0f;
	play::riseBody(b, play::ReviveHp);
	for (int i = 0; i < 5; ++i) CHECK(b.parts[size_t(i)].state == 3);
	CHECK(b.parts[5].state == 0);
	CHECK(near(play::bodyHp(b), 1.0f, 1e-3f));
	// Every part at the same fraction.
	CHECK(near(b.parts[0].cur / b.parts[0].max, b.parts[4].cur / b.parts[4].max));
	// More than the maximum: whole.
	play::riseBody(b, 100.0f);
	CHECK(near(play::bodyHp(b), 40.0f, 1e-3f) && near(b.parts[1].cur, b.parts[1].max));

	CHECK(play::reviveStep(0.1f, play::ReviveSeconds) == 0);
	CHECK(play::reviveStep(2.5f, play::ReviveSeconds) == 10);
	CHECK(play::reviveStep(5.0f, play::ReviveSeconds) == play::ReviveSteps);
	CHECK(play::reviveStep(9.0f, play::ReviveSeconds) == play::ReviveSteps);
}

EI_TEST_CASE(testPanelBuffIcons, "unit panel buff icons") {
	CHECK(near(hud::panelBuffSide(1), 24.0f) && near(hud::panelBuffSide(6), 23.0f) && near(hud::panelBuffSide(10), 13.0f));
	const hud::Rect r = hud::panelBuffIcon(1, 24.0f);
	CHECK(near(r.x, 154.0f) && near(r.y, 54.0f) && near(r.w, 24.0f) && near(r.h, 24.0f));
	// The column stays between the name and the health bars (28 .. 178).
	const float side = hud::panelBuffSide(10);
	const hud::Rect last = hud::panelBuffIcon(9, side);
	CHECK(last.y + last.h <= 178.0f + 1e-3f);
	CHECK(hud::panelBuffSeconds(20) == 2 && hud::panelBuffSeconds(0) == 0 && hud::panelBuffSeconds(-5) == 0);
	CHECK(hud::panelBuffSeconds(200) == 11 && hud::panelBuffSeconds(1) == 1 && hud::panelBuffSeconds(19) == 2);
	CHECK(hud::panelBuffFontPx(24.0f, 1.0f) == 12 && hud::panelBuffFontPx(13.0f, 2.4f) == 16 && hud::panelBuffFontPx(8.0f, 0.5f) == 6);
}

EI_TEST_CASE(testDeathNoticeLayout, "death notice layout") {
	// game_over_notice.gd _layout: title 18, two message lines of 16, no hint, three buttons.
	hud::DeathNoticeLayout l = hud::deathNotice(18.0f, 32.0f, 0.0f, 3);
	CHECK(l.buttons.size() == 3);
	CHECK(near(l.buttons[0].x, 255.0f) && near(l.buttons[1].x, 354.0f) && near(l.buttons[2].x, 453.0f) && near(l.buttons[0].y, 176.0f));
	CHECK(near(l.panel.x, 245.0f) && near(l.panel.y, 112.0f) && near(l.panel.w, 310.0f) && near(l.panel.h, 91.0f));
	CHECK(near(l.frame.x, 240.0f) && near(l.frame.y, 107.0f) && near(l.frame.w, 320.0f) && near(l.frame.h, 101.0f));
	CHECK(near(l.title.y, 118.0f) && near(l.message.y, 138.0f));
	CHECK(hud::deathNoticeHit(l, 260.0f, 180.0f) == 0 && hud::deathNoticeHit(l, 360.0f, 190.0f) == 1);
	CHECK(hud::deathNoticeHit(l, 450.0f, 180.0f) == -1 && hud::deathNoticeHit(l, 460.0f, 180.0f) == 2);
	CHECK(hud::deathNoticeTakes(l, 241.0f, 108.0f) && !hud::deathNoticeTakes(l, 239.0f, 108.0f) && !hud::deathNoticeTakes(l, 400.0f, 300.0f));
	// A co-op guest's two buttons; a hint of one line (16 + 2) moves them down.
	l = hud::deathNotice(18.0f, 32.0f, 18.0f, 2);
	CHECK(l.buttons.size() == 2 && near(l.buttons[0].x, 255.0f) && near(l.buttons[1].x, 453.0f) && near(l.buttons[0].y, 194.0f));
	CHECK(near(l.hint.y, 172.0f) && near(l.hint.h, 18.0f));
	// AUD-df92494: without the Load permission the notice has Main menu and Hide only.
	CHECK((hud::deathNoticeActions(false) == std::vector<int>{1, 2}));
	CHECK((hud::deathNoticeActions(true) == std::vector<int>{0, 1, 2}));
}

EI_TEST_CASE(testCreditsRtf, "credits rtf and scroll") {
	// outro.rtf's shape: the tables skipped, centred lines with bold, size and colour.
	const std::string rtf = R"({\rtf1\ansi{\fonttbl{\f0 Times New Roman;}}{\colortbl;\red0\green0\blue0;\red255\green200\blue10;})"
		R"({\info{\title Nival}}{\*\pnseclvl1 x}\qc {\b\fs32\cf2 Nival Interactive)" "\r\n" R"(\par }{\fs20 )" "\r\n" R"(\par })"
		R"({\cf1 Game Design:\par }{\b \'c8\'e2\'e0\'ed\par }{\b0 a\tab b\par }})";
	const Bytes b(rtf.begin(), rtf.end());
	const auto lines = credits::parseRtf(b, [](const std::string& s) {
		std::string o;
		for (unsigned char c : s) o += c >= 0xc0 ? std::string("#") : std::string(1, char(c));
		return o;
	});
	CHECK(lines.size() == 6);
	if (lines.size() == 6) {
		CHECK(lines[0].text == "Nival Interactive" && lines[0].bold && lines[0].fs == 32 && lines[0].color == 0xffc80au);
		CHECK(lines[1].text.empty());
		CHECK(lines[2].text == "Game Design:" && !lines[2].bold && lines[2].fs == 24 && lines[2].color == 0x000000u);
		// A line of escaped bytes (the Russian edition) keeps its state too.
		CHECK(lines[3].text == "####" && lines[3].bold);
		CHECK(lines[4].text == "a b" && !lines[4].bold);
		CHECK(lines[5].text.empty());
	}
	const credits::Scroll s = credits::parseScroll("#scroll 25 outro.rtf\r\n");
	CHECK(near(s.speed, 25.0f) && s.file == "outro.rtf");
	CHECK(credits::parseScroll("junk").file == "outro.rtf");
	// 25 twips a 55 ms tick (just over one tick: 25); toward zero while negative.
	CHECK(credits::advance(0, 0.0551f, 25.0f) == 25 && credits::advance(-4500, 0.016f, 25.0f) == -4492);
	CHECK(credits::fontPx(24) == 16 && credits::fontPx(32) == 21 && credits::fontPx(1) == 1);
	// GraphicsAttribution.credits_bbcode: only what the package carries, title first, licences last.
	CHECK(credits::graphicsCredits(false, false, false).empty());
	const auto stock = credits::graphicsCredits(false, false, true);
	CHECK(stock.size() == 9 && stock[0].text == "Graphics technologies" && credits::fontPx(stock[0].fs) == 26);
	CHECK(stock[2].text.rfind("AMD FSR Upscaling", 0) == 0 && credits::fontPx(stock[2].fs) == 20 && credits::fontPx(stock[3].fs) == 16);
	CHECK(stock[5].text.rfind("Full license", 0) == 0);
	for (const auto& l : stock) CHECK(l.text.find("NVIDIA") == std::string::npos);
	const auto rtx = credits::graphicsCredits(true, true, true);
	CHECK(rtx.size() == 16 && rtx[2].text.rfind("NVIDIA DLSS", 0) == 0 && rtx[3].text.rfind("NVIDIA RTXDI", 0) == 0);
	CHECK(rtx[4].text.rfind("This software contains", 0) == 0 && rtx[9].text.rfind("AMD FSR", 0) == 0 && rtx[12].text.rfind("Full license", 0) == 0);
	CHECK(credits::finished(-1000.0f, 900.0f, 30.0f) && !credits::finished(-990.0f, 900.0f, 30.0f));
	// config/movie.ini's ending lists.
	const std::string ini = "[Start]\r\nmovies=fishtank.bik,Nival.bik\r\n\r\n[Crdtfin]\r\nmovies=Outtro1.bik,Crdtfin.bik\r\n[CRDTFOUT]\r\nMovies= Crdtfout.bik , Movies\\Outtro2.bik\r\n";
	CHECK((credits::iniMovies(ini, "Crdtfin") == std::vector<std::string>{"outtro1", "crdtfin"}));
	CHECK((credits::iniMovies(ini, "crdtfout") == std::vector<std::string>{"crdtfout", "outtro2"}));
	CHECK(credits::iniMovies(ini, "Titlesfin").empty());
	CHECK((credits::iniMovies("[Start]\r\n\tmovies=\tNival.bik\t\r\n", "Start") == std::vector<std::string>{"nival"}));
}

EI_TEST_CASE(testMenuRules, "main menu boards and camera") {
	CHECK(std::string(menu::Boards[0].reg) == "NewGame" && std::string(menu::Boards[0].action) == "new" && menu::Boards[0].anim == 1);
	CHECK(std::string(menu::Boards[4].part) == "button06_credits" && menu::Boards[4].anim == 11);
	// The window's centre is the menu's (400, 300); a wider window keeps the height's scale.
	const Vec2 c = menu::to800(640.0f, 360.0f, 1280.0f, 720.0f);
	CHECK(near(c.x, 400.0f) && near(c.y, 300.0f));
	const Vec2 l = menu::to800(0.0f, 1080.0f, 1920.0f, 1080.0f);
	CHECK(near(l.x, 400.0f - 960.0f * 600.0f / 1080.0f, 1e-3f) && near(l.y, 600.0f));
	// AUD-abe3887: a board's window rectangle (the gamepad's snap target) is to800's inverse in every window shape,
	// so the cursor a snap places is over that board for the pointer too. Before: 800 x 600 letterboxed; at 900 x 900
	// two stacked boards' centres landed on the next board and in the gap.
	{
		const std::vector<std::array<float, 4>> stacked = {{330, 300, 470, 340}, {330, 345, 470, 385}, {330, 390, 470, 430}, {330, 500, 470, 540}};
		for (const auto& [w, h] : std::vector<std::pair<float, float>>{{800, 600}, {1280, 720}, {900, 900}, {600, 1000}, {3840, 2160}}) {
			for (size_t i = 0; i < stacked.size(); ++i) {
				const auto r = menu::windowRect(stacked[i], w, h);
				const Vec2 q = menu::to800((r[0] + r[2]) * 0.5f, (r[1] + r[3]) * 0.5f, w, h);
				CHECK(menu::boardAt(stacked, q.x, q.y) == int(i));
				CHECK(near(q.x, (stacked[i][0] + stacked[i][2]) * 0.5f, 1e-2f) && near(q.y, (stacked[i][1] + stacked[i][3]) * 0.5f, 1e-2f));
			}
		}
		// The letterboxed placement the pad used: at 900 x 900 the low board's centre is not over it.
		const float k = std::min(900.0f / 800.0f, 900.0f / 600.0f), y0 = (900.0f - 600.0f * k) * 0.5f;
		const Vec2 old = menu::to800(50.0f + 400.0f * k, y0 + 520.0f * k, 900.0f, 900.0f);
		CHECK(menu::boardAt(stacked, old.x, old.y) != 3);
	}
	reg::File f;
	f["MainMenu"]["NewGame"].numbers = {10, 20, 110, 60};
	f["MainMenu"]["Credits"].numbers = {10, 20, 300, 400};
	const auto rects = menu::regRects(f);
	CHECK(rects.size() == 6);
	CHECK(menu::boardAt(rects, 10.0f, 20.0f) == 0);   // the first rectangle wins
	CHECK(menu::boardAt(rects, 110.0f, 20.0f) == 4);  // right edge outside NewGame's
	CHECK(menu::boardAt(rects, 360.0f, 270.0f) == 5); // the restored Multiplayer area
	CHECK(menu::boardAt(rects, 700.0f, 500.0f) == -1);
	// In LiA the visible top of New Game lands above the archive's hot area.
	const std::vector<std::array<float, 4>> astral = {{366, 162, 507, 207}, {361, 199, 512, 253}};
	CHECK(menu::closestBoardAt(astral, 425, 168) == 0);
	CHECK(menu::closestBoardAt(astral, 425, 206) == 1);
	CHECK(menu::closestBoardAt(astral, 360, 168) == -1);
	Bytes cam(36, 0);
	const float vals[7] = {1.5f, 2.5f, 3.5f, 0.5f, 0.1f, 0.2f, 0.3f};
	std::memcpy(cam.data() + 8, vals, sizeof(vals));
	const menu::CamPose pose = menu::camPose(cam);
	CHECK(pose.valid && near(pose.pos.x, 1.5f) && near(pose.pos.z, 3.5f) && near(pose.rot.w, 0.5f / 0.6245f) && near(pose.rot.z, 0.3f / 0.6245f));  // normalised, w first
	CHECK(!menu::camPose(Bytes(35, 0)).valid);
	CHECK(menu::rainAtStart(6.5f, true) && !menu::rainAtStart(7.0f, true) && !menu::rainAtStart(3.0f, false));
	// The night rain: 23 -> 0 starts it, 6 -> 7 stops it, only with the bit.
	CHECK(menu::rainChange(23, 0, true) == 1 && menu::rainChange(6, 7, true) == 0);
	CHECK(menu::rainChange(0, 0, true) == -1 && menu::rainChange(23, 0, false) == -1 && menu::rainChange(12, 13, true) == -1);
	// Lightning before 6 at night with the bit; not at 6, by day or at 22.
	CHECK(menu::strikeWindow(3.5f, true) && !menu::strikeWindow(6.2f, true) && !menu::strikeWindow(3.5f, false));
	CHECK(!menu::strikeWindow(12.0f, true) && !menu::strikeWindow(22.0f, true));
	CHECK(menu::strikeTry(4) && menu::strikeTry(45) && !menu::strikeTry(5));
	// Draws (as _weather_tick / _strike): x, y, ground dx, dy, thunder bit, sound.
	std::vector<uint32_t> draws = {0x80000000u, 0x40000000u, 0x80000000u, 0u, 1u, 5u};
	size_t at = 0;
	const weather::Strike st = menu::strike([&] { return draws[at++]; });
	CHECK(!st.thunderOnly && near(st.tx, 10.0f) && near(st.ty, 15.0f) && near(st.tz, 17.0f));
	CHECK(near(st.x, 10.0f) && near(st.y, 13.0f) && near(st.z, 1.0f) && st.sound == 3);
	CHECK(weather::strikeSound(st) == "nature\\lightning\\3.wav");
	draws = {0u, 0u, 0u, 0u, 4u, 7u};
	at = 0;
	const weather::Strike th = menu::strike([&] { return draws[at++]; });
	CHECK(th.thunderOnly && th.sound == 4 && weather::strikeSound(th) == "nature\\thunder\\4.wav");
	// Game setup: title 38, a two-line summary 54, label 27, help lines 21 / 21.
	const menu::SetupLayout s = menu::setup(38.0f, 54.0f, 27.0f, 21.0f, 21.0f);
	CHECK(near(s.title.x, 24.0f) && near(s.title.y, 24.0f) && near(s.title.w, 602.0f));
	CHECK(near(s.summary.y, 78.0f) && near(s.card.y, 148.0f) && near(s.label.y, 164.0f) && near(s.label.x, 40.0f) && near(s.label.w, 570.0f));
	CHECK(near(s.choice[0].y, 203.0f) && near(s.help[0].y, 261.0f) && near(s.choice[1].y, 294.0f) && near(s.help[1].y, 352.0f));
	CHECK(near(s.card.y + s.card.h, 389.0f));
	CHECK(near(s.back.x, 24.0f) && near(s.back.y, 520.0f) && near(s.back.w, 295.0f) && near(s.start.x, 331.0f));
	CHECK(menu::setupHit(s, 41.0f, 204.0f) == 0 && menu::setupHit(s, 600.0f, 300.0f) == 1 && menu::setupHit(s, 30.0f, 530.0f) == 2);
	CHECK(menu::setupHit(s, 620.0f, 560.0f) == 3 && menu::setupHit(s, 322.0f, 530.0f) == -1 && menu::setupHit(s, 300.0f, 30.0f) == -1);
	// UiScale.dialog and the centred surface: 1280 x 720 at 1, 2560 x 1440 at 1.833, 3840 x 2160 at 2.75.
	CHECK(near(menu::setupScale(1248.0f, 688.0f), 1.0f) && near(menu::setupScale(2528.0f, 1408.0f), 1408.0f / 768.0f) && near(menu::setupScale(3808.0f, 2128.0f), 2128.0f / 768.0f));
	const hud::Rect sf = menu::setupSurface(1280.0f, 720.0f, 1.0f);
	CHECK(near(sf.x, 315.0f) && near(sf.y, 65.0f) && near(sf.w, 650.0f) && near(sf.h, 590.0f));
	const hud::Rect small = menu::setupSurface(800.0f, 600.0f, 1.0f);
	CHECK(near(small.h, 568.0f) && near(small.y, 16.0f));
}

EI_TEST_CASE(testCampaignClock, "gtime is the campaign clock") {
	// CampaignState.get_var(0, "gtime") / set_var: scripts read the host's
	// clock (bz1g GTwolf, bz2g FrTime) and set it; other vars stay plain.
	struct ClockHost : script::Host {
		float hours = 30.25f;
		script::Value call(const std::string&, const std::vector<script::Value>&, bool& known) override { known = false; return {}; }
		bool valid(int64_t) const override { return true; }
		bool gameHours(float& out) const override { out = hours; return true; }
		void setGameHours(float h) override { hours = h; }
	} host;
	script::VM vm(script::Program::parse("WorldScript\n(\nGSSetVar(0, \"t0\", GSGetVar(0, \"gtime\"))\n"
		"GSSetVar(0, \"gtime\", 48)\nGSSetVar(0, \"t1\", Add(GSGetVar(0, \"gtime\"), 12))\n)\n"), &host);
	vm.start();
	vm.tick(script::Poll);
	CHECK(near(vm.vars["t0"], 30.25f) && near(host.hours, 48.0f) && near(vm.vars["t1"], 60.0f));
	// Port audit AUD-4174ec4 (original_campaign_clock.json): a maximum raises the clock and a lower one leaves it;
	// a deletion reads 0. Before, both changed only the table, and the clock still read 48.
	script::VM mv(script::Program::parse("WorldScript\n(\nGSSetVarMax(0, \"gtime\", 50.5)\nGSSetVar(0, \"m1\", GSGetVar(0, \"gtime\"))\n"
		"GSSetVarMax(0, \"gtime\", 10)\nGSSetVar(0, \"m2\", GSGetVar(0, \"gtime\"))\n"
		"GSDelVar(0, \"gtime\")\nGSSetVar(0, \"d\", GSGetVar(0, \"gtime\"))\n)\n"), &host);
	mv.start();
	mv.tick(script::Poll);
	CHECK(near(mv.vars["m1"], 50.5f) && near(mv.vars["m2"], 50.5f) && near(mv.vars["d"], 0.0f) && near(host.hours, 0.0f));
	{
		// AUD-a9f766c: a NaN write (Div(0, 0)) is the original's zero write; a later maximum of 5 reads 5 for a new
		// and for an existing key (before: NaN stayed and the maximum never won).
		script::VM nv(script::Program::parse("WorldScript\n(\nGSSetVar(0, \"old\", 3)\nGSSetVar(0, \"old\", Div(0, 0))\n"
			"GSSetVar(0, \"new\", Div(0, 0))\nGSSetVarMax(0, \"old\", 5)\nGSSetVarMax(0, \"new\", 5)\n)\n"), &host);
		nv.start();
		nv.tick(script::Poll);
		CHECK(near(nv.vars["old"], 5.0f) && near(nv.vars["new"], 5.0f));
	}
	// A host without a clock: "gtime" is a plain variable.
	struct PlainHost : script::Host {
		script::Value call(const std::string&, const std::vector<script::Value>&, bool& known) override { known = false; return {}; }
		bool valid(int64_t) const override { return true; }
	} plain;
	script::VM pv(script::Program::parse("WorldScript\n(\nGSSetVar(0, \"gtime\", 5)\nGSSetVar(0, \"t\", GSGetVar(0, \"gtime\"))\n)\n"), &plain);
	pv.start();
	pv.tick(script::Poll);
	CHECK(near(pv.vars["t"], 5.0f));
}

EI_TEST_CASE(testSaveScreen, "save info and the load screen") {
	// info.sav round trip, the original's layout byte for byte.
	saves::Info in;
	in.gtime = 30.5f;
	in.allod = "gipat";
	in.zone = "zone1";
	in.time = 1700000000u;
	in.name = "Before the bridge";
	const Bytes b = saves::writeInfo(in);
	CHECK(b.size() == 4 + 4 + 4 + 6 + 6 + 4 + 18);
	CHECK(b[0] == 0x11 && b[1] == 0x01 && b[4] == 3 && b[12] == 'g' && b[17] == 0 && b[18] == 'z');
	const saves::Info out = saves::readInfo(b);
	CHECK(out.valid && near(out.gtime, 30.5f) && out.allod == "gipat" && out.zone == "zone1" && out.time == 1700000000u && out.name == "Before the bridge");
	// Version 1 (no time, no name) and a wrong magic.
	Bytes v1 = {0x11, 0x01, 0, 0, 1, 0, 0, 0, 0, 0, 0xc0, 0x40, 'a', 0, 'z', 0};
	const saves::Info old = saves::readInfo(v1);
	CHECK(old.valid && near(old.gtime, 6.0f) && old.zone == "z" && old.time == 0 && old.name.empty());
	v1[0] = 0x12;
	CHECK(!saves::readInfo(v1).valid && !saves::readInfo(Bytes{}).valid);
	CHECK(saves::newSlot({"quick", "autosave", "save2", "save10", "savex"}) == "save11" && saves::newSlot({}) == "save1");
	CHECK(saves::isProtected("quick") && saves::isProtected("autosave") && !saves::isProtected("save3"));
	CHECK(saves::dayText(30.5f, "Day") == "Day  2,  6:30" && saves::dayText(6.0f, "Day") == "Day  1,  6:00");
	CHECK(saves::dateText(5, 11, 9, 7) == "05/11, 09:07");
	// Rows, buttons and the scroll bar.
	CHECK((saves::hit(200, 110, 0, 3).what == saves::Hit::Row && saves::hit(200, 110, 0, 3).row == 0));
	CHECK((saves::hit(200, 160, 2, 30).row == 4 && saves::hit(200, 180, 0, 3).what == saves::Hit::None));
	CHECK((saves::hit(170, 530, 0, 0).what == saves::Hit::Ok && saves::hit(400, 560, 0, 0).what == saves::Hit::Delete && saves::hit(600, 540, 0, 0).what == saves::Hit::Cancel));
	CHECK((saves::hit(380, 110, 0, 30).what == saves::Hit::Up && saves::hit(380, 490, 0, 30).what == saves::Hit::Down));
	CHECK((saves::hit(380, 134, 0, 30).what == saves::Hit::Thumb && saves::hit(380, 300, 0, 30).what == saves::Hit::Track));
	CHECK(saves::maxTop(30) == 14 && saves::maxTop(5) == 0 && near(saves::thumbY(14, 30), 466.0f) && near(saves::thumbY(0, 30), 134.0f));
	// GitHub #163: the save's picture fits the preview box at 3840 x 2160 (before: 256 x 192 at every size).
	CHECK((saves::shotSize(3840, 2160) == std::pair<int, int>{1024, 768} && saves::shotSize(2560, 1440) == std::pair<int, int>{1024, 768}));
	CHECK((saves::shotSize(1280, 720) == std::pair<int, int>{960, 720} && saves::shotSize(800, 600) == std::pair<int, int>{800, 600}));
	CHECK((saves::shotSize(0, 720) == std::pair<int, int>{0, 0}));
	CHECK(saves::dragTop(466.0f, 0.0f, 30) == 14 && saves::dragTop(100.0f, 0.0f, 30) == 0 && saves::dragTop(300.0f, 0.0f, 30) == 7);
	CHECK(near(saves::boardDrop(0.0f, false), 150.0f) && near(saves::boardDrop(0.5f, true), 40.0f) && near(saves::boardDrop(1.0f, false), 0.0f));
	CHECK(near(saves::boardDrop(0.25f, false), 150.0f * (1.0f - 0.125f)));
	// The Esc signpost's boards.
	CHECK(std::string(esc::Boards[2].action) == "resume" && esc::Boards[2].anim == 6 && std::string(esc::Boards[3].part) == "exit2mainmenu");
	reg::File f;
	f["EscMenu"]["LoadGame"].numbers = {300, 200, 500, 240};
	const auto rects = esc::regRects(f);
	CHECK(rects.size() == 5 && near(rects[1][2], 500.0f) && near(rects[0][2], 0.0f));
	CHECK(menu::boardAt(rects, 310.0f, 210.0f) == 1);
}

EI_TEST_CASE(testReviveWire, "a revival's progress reaches co-op peers in steps") {
	// AUD-4109dcd: guests saw the revival clip without its bar.
	CHECK(play::reviveWire(-1.0f) == 0 && play::reviveWire(0.0f) == 1 && play::reviveWire(1.0f) == 21 && play::reviveWire(2.0f) == 21);
	CHECK(near(play::reviveFromWire(11), 0.5f) && near(play::reviveFromWire(1), 0.0f) && near(play::reviveFromWire(21), 1.0f));
	CHECK(play::reviveFromWire(0) < 0.0f && play::reviveFromWire(22) < 0.0f);
	CHECK(near(play::reviveFromWire(play::reviveWire(0.35f)), 0.35f));
}

// PAR-b0996f1: with Save and Load locked, Down from nothing (or from Options) gave board 0, refused by the hover, so
// the next Down gave board 0 again; the step skips the locked boards.
EI_TEST_CASE(testEscStepSkipsLocked, "the Esc menu's arrow keys skip locked boards") {
	const bool locked[5] = {true, true, false, false, false};
	CHECK(esc::stepBoard(-1, 1, 5, locked) == 2);  // before: 0, the locked Save board
	CHECK(esc::stepBoard(4, 1, 5, locked) == 2);   // Options wraps past Save and Load
	CHECK(esc::stepBoard(2, -1, 5, locked) == 4);  // Up from Resume wraps to Options
	CHECK(esc::stepBoard(-1, -1, 5, locked) == 4);
	CHECK(esc::stepBoard(-1, 1, 5, nullptr) == 0 && esc::stepBoard(0, 1, 5, nullptr) == 1);  // unlocked: as before
	const bool all[2] = {true, true};
	CHECK(esc::stepBoard(-1, 1, 2, all) == -1);
}
