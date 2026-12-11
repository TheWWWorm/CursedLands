#include "../EIFormats_arena_ui.h"
#include "../EIFormats_arena_icons.h"
#include "../EIFormats_hud.h"
#include "ei_test.h"
#include <cmath>

using namespace ei::arena::ui;
namespace { bool Near(double a, double b, double tolerance = 1e-6) { return std::abs(a - b) <= tolerance; } }

EI_TEST_CASE(testArenaStandingNumberHelp, "an eliminated player not yet placed is told when its place comes (PAR-bd090e1)") {
    CHECK(std::string(standingNumberHelp(0, 0)) == "Final place is determined when the round ends.");
    CHECK(std::string(standingNumberHelp(-3, 0)) == "Final place is determined when the round ends.");
    CHECK(standingNumberHelp(0, 4) == nullptr);   // placed: "#4" needs no help
    CHECK(standingNumberHelp(12, 0) == nullptr);  // alive: its health
}

EI_TEST_CASE(testArenaRoundCues, "arena round end and defeat cues as ArenaPveScreen (PAR-f2edecc)") {
    RoundCues c;
    CHECK(std::string(roundCue(c, 0, false, false, 3)) == CueWin);
    CHECK(std::string(roundCue(c, 1, false, false, 4)) == CueLose && c.lossCueWave == 4);
    CHECK(defeatCue(c, false, false, 4) == nullptr);
    // Defeated in the wave whose lose cue sounded: no second gameover; it is spent.
    CHECK(defeatCue(c, true, false, 4) == nullptr && defeatCue(c, true, false, 5) == nullptr);
    // A new defeat after rearming plays it once.
    RoundCues d;
    CHECK(runDefeated("lost", 3, 0) && runDefeated("prepare", 0, 0) && runDefeated("prepare", 3, 4) && !runDefeated("fight", 2, 1));
    CHECK(std::string(roundCue(d, 1, true, false, 6)) == CueLose && d.defeatPlayed);
    CHECK(defeatCue(d, true, false, 6) == nullptr);
    CHECK(defeatCue(d, true, true, 6) == nullptr && !d.defeatPlayed);  // landing rearms it
    CHECK(std::string(defeatCue(d, true, false, 7)) == CueLose);
}

EI_TEST_CASE(testArenaUiCanvas, "arena HUD scales as one canvas with ArenaPveScreen._layout_hud") {
    CHECK(Near(hudScale(1920, 1080), 1.2));
    CHECK(Near(hudScale(2560, 1440), 1.6));
    CHECK(Near(hudScale(3840, 2160), 2.4));
    CHECK(Near(hudScale(1280, 720), 1.0));
    CHECK(Near(2560 / hudScale(2560, 1440), 1600) && Near(1440 / hudScale(2560, 1440), 900));
    const Box field = battleScreenRect(2560, 1440, 1.6);
    CHECK(Near(field.x, 403.2) && Near(field.y, 128));
    CHECK(Near(field.right(), 2560 - 300.8) && Near(field.bottom(), 1440 - 92.8));
    // Below the old height-based 1080 reference the frame keeps Godot's fractions.
    const Box tiny = battleScreenRect(800, 600, 1.0);
    CHECK(Near(tiny.x, 176) && Near(tiny.w, 800 - 176 - 136));
}

EI_TEST_CASE(testArenaUiTopRow, "shop, purse, badge and Menu follow the numbers measured in Godot at 1600x900") {
    const double round = roundPanelLeft(1600, 174);
    CHECK(Near(round, 1310));
    CHECK(Near(roundPanelWidth(90), 160));
    CHECK(Near(roundPanelBottom(30), 60) && Near(roundPanelBottom(105), 121));
    const double actions = actionsLeft(round, 150);
    CHECK(Near(actions, 1098));
    CHECK(Near(shopRight(actions), 960));
    CHECK(Near(shopRight(900), 884));
    // 936 wide: 6 offers of 134 + the tools, as in the 2560x1440 capture (pitch 227 px).
    CHECK(Near(offerWidth(936, 6), 134));
    CHECK(Near((offerWidth(936, 6) + OfferGap) * 1.6, 227.2));
    CHECK(Near(offerWidth(300, 6), OfferMinWidth));
    // CL-229: the shop always ends before the purse; below its natural width it draws smaller.
    CHECK(Near(shopWidth(1600), 936) && Near(shopScale(shopWidth(1600), 6), 1.0));
    CHECK(Near(shopWidth(1280), 738) && Near(shopNaturalWidth(offerWidth(738, 6), 6), 804));
    for (double hud : {1024.0, 1152.0, 1280.0, 1346.0, 1366.0, 1440.0, 1600.0})
        for (int n = 1; n <= 7; ++n)
        {
            const double room = shopWidth(hud);
            CHECK(shopNaturalWidth(offerWidth(room, n), n) * shopScale(room, n) <= room + 1e-6);
            CHECK(ShopLeft + room <= actionsLeft(roundPanelLeft(hud, 174), 196) - 16 + 1e-6);
        }
    CHECK(shopScale(shopWidth(1280), 6) < 1.0 && Near(shopScale(shopWidth(1280), 5), 1.0));
    CHECK(Near(ShopHeight, 154));
    // CL-197: just below the shop, padded, instead of below the room for a hovered name (216).
    CHECK(Near(SidebarTop, 182));
    CHECK(SidebarTop >= ShopTop + ShopHeight + 12 && SidebarTop < ShopTop + ShopHeight + HoverTitleHeight);
    CHECK(Near(bannerTop(true), 204) && Near(bannerTop(false), 28));
    CHECK(Near(bannerWidth(1600), 460) && Near(bannerWidth(700), 240));
}

EI_TEST_CASE(testArenaUiBench, "reserve slots fit the row and match the offer width") {
    CHECK(Near(reserveSlotWidth(2000, 8, 134), 134));
    CHECK(Near(reserveSlotWidth(960, 8, 134), 113));
    CHECK(reserveSlotWidth(1200, 8, 134) * 8 + SlotGap * 7 <= 1200);
}

EI_TEST_CASE(testArenaUiSideColumns, "standings, rail and outcome boxes match ArenaPveScreen's layout functions") {
    const Box compact = standingsBox(1600, 900, 121, false, 240);
    CHECK(Near(compact.x, 1600 - 180) && Near(compact.y, 133) && Near(compact.w, 164) && Near(compact.h, 240));
    CHECK(Near(standingsBox(1600, 900, 121, true, 900).w, 240));
    CHECK(Near(standingsBox(1600, 300, 121, false, 900).h, 120));
    const Box creature = railBox(1600, 900, true, true, 121, 780, 700, 2000);
    CHECK(Near(creature.x, 1600 - 16 - 400) && Near(creature.y, 133) && Near(creature.bottom(), 692));
    const Box company = railBox(1600, 900, true, false, 121, 780, 700, 300);
    CHECK(Near(company.x, 1600 - 368 - 400) && Near(company.y, 174) && Near(company.h, 320));
    const Box reward = outcomeBox("reward", 1600, 900, 400);
    CHECK(Near(reward.x, 350) && Near(reward.y, 250) && Near(reward.w, 900));
    const Box result = outcomeBox("result", 1600, 900, 100);
    CHECK(Near(result.w, 248) && Near(result.x, 1336) && Near(result.y, 158));
    CHECK(Near(outcomeBox("won", 1600, 900, 100).w, 292));
}

EI_TEST_CASE(testArenaUiRailBesideStandings, "the company rail leaves the standings in view; the creature rail covers them (CL-585)") {
    for (const double width : {1440.0, 1600.0, 2560.0}) {
        for (const bool expanded : {false, true}) {
            CHECK(!railCoversStandings(width, 900, true, false, expanded));
            CHECK(railCoversStandings(width, 900, true, true, expanded));
            CHECK(railCoversStandings(width, 900, false, false, expanded));
        }
    }
}

EI_TEST_CASE(testArenaUiLanding, "landing panel keeps 940 wide and shrinks the portrait first") {
    const LandingFit full = landingFit(1600, 798, 480);
    CHECK(Near(full.width, 940) && Near(full.portraitHeight, 220) && Near(full.scale, 1));
    const LandingFit short_ = landingFit(1600, 620, 480);
    CHECK(Near(short_.portraitHeight, 116) && Near(short_.scale, 1));
    const LandingFit tiny = landingFit(800, 400, 480);
    CHECK(Near(tiny.width, 752) && Near(tiny.portraitHeight, 112) && tiny.scale < 1);
}

EI_TEST_CASE(testArenaUiTooltip, "tooltips follow the pointer, flip above near the bottom and stay on screen") {
    const Box a = tooltipBox(100, 100, 500, 60, false, 1600, 900);
    CHECK(Near(a.x, 118) && Near(a.y, 124) && Near(a.w, 310));
    CHECK(Near(tooltipBox(100, 100, 500, 60, true, 1600, 900).w, 350));
    CHECK(Near(tooltipBox(100, 100, 10, 60, false, 1600, 900).w, 80));
    const Box b = tooltipBox(1590, 880, 100, 60, false, 1600, 900);
    CHECK(Near(b.y, 804) && Near(b.right(), 1588));
}

EI_TEST_CASE(testArenaUiHover, "the inspector opens after 0.25 s and closes after 0.22 or 0.8 s") {
    HoverTracker hover;
    CHECK(!hover.update(.1, "preview:a", false) && hover.shown.empty());
    CHECK(hover.update(.16, "preview:a", false) && hover.shown == "preview:a");
    CHECK(!hover.update(.2, "", false) && hover.shown == "preview:a");
    CHECK(hover.update(.03, "", false) && hover.shown.empty());
    hover.update(.3, "alliance:beast", false);
    CHECK(hover.shown == "alliance:beast");
    hover.update(.5, "", false);
    CHECK(hover.shown == "alliance:beast");
    hover.update(.31, "", false);
    CHECK(hover.shown.empty());
    hover.update(.3, "company", false);
    hover.update(5, "", true);
    CHECK(hover.shown == "company");
    hover.clear(true);
    CHECK(hover.dismissed == "company");
    hover.update(5, "company", false);
    CHECK(hover.shown.empty());
    hover.update(0, "other", false);
    CHECK(hover.dismissed.empty());
    hover.pin("alliance:mage");
    hover.update(9, "", false);
    CHECK(hover.shown == "alliance:mage");
    TooltipTimer tip;
    CHECK(!tip.update(.1, "x", false));
    CHECK(!tip.update(.2, "x", false));
    CHECK(tip.update(.2, "x", false));
    CHECK(!tip.update(.1, "x", true));
    CHECK(!tip.update(.1, "y", false));
}

EI_TEST_CASE(testArenaUiBanner, "the round banner keeps the battle title for a second before an early result") {
    RoundBanner banner;
    banner.update(1, "prepare", false, -1, 0, 0.0, false);
    CHECK(banner.current.kind == "prepare" && banner.visible && Near(banner.current.duration, 2.6));
    banner.update(1, "prepare", false, -1, 0, 2.7, false);
    CHECK(!banner.visible);
    banner.update(1, "fight", false, -1, 0, .1, false);
    CHECK(banner.current.kind == "fight" && Near(banner.current.duration, 1.0));
    banner.update(1, "fight", true, 0, 0, .5, false);
    CHECK(banner.current.kind == "fight" && banner.hasPending);
    banner.update(1, "fight", true, 0, 0, .6, false);
    CHECK(banner.current.kind == "result" && banner.current.result == 0 && Near(banner.current.duration, 2.0));
    banner.update(1, "fight", true, 0, 0, 1.9, false);
    CHECK(banner.visible && banner.opacity < 1);
    banner.update(1, "fight", true, 0, 0, .2, false);
    CHECK(!banner.visible);
    banner.update(2, "prepare", false, -1, 0, 0, true);
    CHECK(!banner.visible);
}

EI_TEST_CASE(testArenaUiText, "unit values mark the current rank and name differing armor as Godot does") {
    CHECK(series({"46", "96", "227"}, 0) == "<b>46</>/96/227");
    CHECK(series({"46", "96", "227"}, 2) == "46/96/<b>227</>");
    CHECK(armorBase(7, 7, 8) == 7 && armorBase(9, 7, 7) == 7 && armorBase(3, 2, 1) == 1);
    CHECK(number(15) == "15" && number(15.5) == "15.5");
    CHECK(costAccent(1) == 0xf0eadc && costAccent(3) == 0x8fc8ee && costAccent(5) == 0xd6b66f);
    CHECK(trayVisibleRows(150, 3) == 1 && trayVisibleRows(84, 12) == 2 && trayVisibleRows(10, 12) == 1);
}

EI_TEST_CASE(testArenaUiGuide, "the deployment fire has the source's edge and rooted tongue") {
    // ArenaRun.DEPLOY = (20, 20, 10.5, 24): v130 is half the side less 0.2.
    CHECK(Near(DeployGuide::X, 20 + 10.5) && Near(DeployGuide::CentreY, 20 + 12) && Near(DeployGuide::HalfY, 12 - 0.2));
    CHECK(DeployGuide::MaxParticles == 256 && DeployGuide::EmitEvery == 2 && DeployGuide::PrewarmTicks == 16);
    CHECK(Near(DeployGuide::halfWidth(1), 0.65) && Near(DeployGuide::height(1), 2.2) && Near(DeployGuide::centreLift(1), 1.115));
    CHECK(Near(DeployGuide::phase(2, 3), 2 * 3.7 + 3 * 7.1));
}

EI_TEST_CASE(testArenaUiRewardItemView, "a reward card's item fills an orthographic view, height or width") {
    ei::hud::ItemFit fit;
    fit.extentX = 2; fit.extentY = 1;
    CHECK(Near(ei::hud::itemOrthoHeight(fit, 1.0f), 2 * 1.12, 1e-5));
    CHECK(Near(ei::hud::itemOrthoHeight(fit, 4.0f), 1 * 1.12, 1e-5));
    fit.extentX = fit.extentY = 0;
    CHECK(Near(ei::hud::itemOrthoHeight(fit, 1.0f), 0.1, 1e-5));
    // The box is that of the rest pose, here a turn of pi about x: y and z change sign, the box its place.
    const std::vector<ei::Vec3> box{{-1, -2, -3}, {1, 2, 3}};
    const ei::hud::ItemFit made = ei::hud::itemFit(box, ei::hud::quatAxis(1, 0, 0, 3.14159265f), ei::hud::CamPoint{}, 80, 37.5f, 0);
    CHECK(Near(made.extentX, 2, 1e-4) && Near(made.extentY, 4, 1e-4));
}

EI_TEST_CASE(testArenaUiSkins, "only the two heroes have appearances to choose") {
    CHECK(commanderSkins("hero").size() == 2 && commanderSkins("hero")[1] == "hero:jun");
    CHECK(commanderSkins("lia_hero").size() == 3 && commanderSkins("merc1").size() == 1);
}

EI_TEST_CASE(testArenaWikiCreatureOfAHover, "AUD-4ee5a66: a hovered Arena card or rail names its creature's wiki page") {
    CHECK(previewCreature("preview:Goblin Archer:offer3") == "Goblin Archer");
    CHECK(previewCreature("preview:Ogre") == "Ogre");
    CHECK(previewCreature("world:42").empty() && previewCreature("company").empty() && previewCreature("").empty());
}

EI_TEST_CASE(testArenaVolleyBelongsToItsRun, "AUD-614cba0: results effects go with the landing page or another run") {
    int a = 0, b = 0;
    CHECK(!volleyOutlived(false, &a, &a));  // the same run on screen: they go on
    CHECK(volleyOutlived(true, &a, &a));    // the landing page
    CHECK(volleyOutlived(false, &b, &a));   // another run
    CHECK(volleyOutlived(false, nullptr, &a));
}

EI_TEST_CASE(testArenaUiPlacement, "the placing target is the point or the nearest clear ring") {
    double x = 0, y = 0;
    CHECK(placementPoint(5, 5, [](double, double) { return true; }, x, y) && Near(x, 5) && Near(y, 5));
    CHECK(!placementPoint(5, 5, [](double, double) { return false; }, x, y));
    // The first clear place: the inner ring, its first step at angle 0.
    CHECK(placementPoint(5, 5, [](double px, double) { return px > 5.1; }, x, y) && Near(x, 5.25) && Near(y, 5));
    int tried = 0;
    placementPoint(0, 0, [&tried](double, double) { ++tried; return false; }, x, y);
    CHECK(tried == 1 + (12 + 16 + 20 + 24 + 28 + 32));
}

EI_TEST_CASE(testArenaUiFigureLight, "slot and bust figures have the source's own lights") {
    // Ry(-20) Rx(-25) (0, 0, 1), Godot (x, y, z) as capture (x, z, y).
    const V3 bust = figureLight(-25, -20);
    CHECK(Near(bust.x, -0.30997, 1e-4) && Near(bust.y, 0.85165, 1e-4) && Near(bust.z, 0.42262, 1e-4));
    CHECK(Near(figureLighting(false, false).ambient, srgbToLinear(0.7)) && Near(figureLighting(false, false).key, 0.65));
    CHECK(Near(figureLighting(true, false).ambient, srgbToLinear(0.65)) && Near(figureLighting(true, false).key, 1));
    CHECK(Near(figureLighting(true, true).ambient, 1) && Near(figureLighting(true, true).key, 0));
}

EI_TEST_CASE(testArenaUiPortraitMotion, "the bust reacts once, blends its face and glances on its own stream") {
    PortraitMotion m;
    m.reset(1234);
    m.setResult(-2, "battle:1", true);
    double most = 0;
    for (int i = 0; i < 60 * 12; ++i) most = std::max(most, std::abs(m.update(1.0 / 60).yaw));
    CHECK(most > 0.12 && most < 0.3);  // 9 to 15 degrees and the slow sway.
    m.setResult(0, "battle:2", true);
    PortraitPose p = m.update(PortraitMotion::ExpressionSeconds * 0.5);
    CHECK(p.smile > 0.3 && p.smile < 0.7 && p.frown == 0 && p.nod);
    p = m.update(PortraitMotion::ExpressionSeconds);
    CHECK(Near(p.smile, 1));
    double nod = 0;
    for (int i = 0; i < 60; ++i) nod = std::max(nod, m.update(1.0 / 60).gesture);
    CHECK(nod > 0.05 && nod <= 0.18);
    p = m.update(2.0);  // ReactionSeconds has passed.
    p = m.update(PortraitMotion::ExpressionSeconds);
    CHECK(Near(p.smile, 0) && p.gesture == 0);
    // The same event does not smile twice; a new loss frowns, and shakes.
    m.setResult(0, "battle:2", true);
    CHECK(Near(m.update(0.1).smile, 0));
    m.setResult(1, "battle:3", true);
    p = m.update(PortraitMotion::ExpressionSeconds);
    CHECK(Near(p.frown, 1) && Near(p.smile, 0) && !p.nod);
    // Scouting: silent, and at once.
    m.setResult(0, "battle:4", false);
    p = m.update(0.001);
    CHECK(Near(p.smile, 0) && Near(p.frown, 0));
    m.celebrate();
    p = m.update(PortraitMotion::ExpressionSeconds);
    CHECK(Near(p.smile, 1) && p.nod);
    const HeadQuat q = headTurn(PortraitPose{0, 0.2, 0, 0, 0, 0, false});
    CHECK(Near(q.w, std::cos(0.1)) && Near(q.z, std::sin(0.1)) && Near(q.x, 0) && Near(q.y, 0));
}

EI_TEST_CASE(testArenaUiVolley, "the volley flies on the source's plane and its number stays clear of the edge") {
    const VolleyPoint m = volleyMetres(640, 320);
    CHECK(Near(m.x, 10) && Near(m.y, -5));
    const VolleyPoint px = volleyPixels(m.x, m.y);
    CHECK(Near(px.x, 640) && Near(px.y, 320));
    VolleyPoint at{0, 0};
    int ticks = 0;
    CHECK(!volleyStep(at, {2, 0}, ticks) && Near(at.x, VolleyStep) && ticks == 1);
    CHECK(!volleyStep(at, {2, 0}, ticks));
    CHECK(volleyStep(at, {2, 0}, ticks) && Near(at.x, 2));
    ticks = VolleyMaxTicks;
    at = {0, 0};
    CHECK(volleyStep(at, {100, 0}, ticks) && Near(at.x, 100));
    CHECK(Near(glyphScale(2560, 1440), 2.4) && Near(glyphScale(3840, 2160), 3.6) && Near(glyphScale(800, 600), 1.5));
    // Near the right edge, under the top: 124 + 2 digits x 4 glyph units in, 106 down.
    const VolleyPoint pop = volleyPopupAt(2500, 20, 2, 1.6, 2560, 1440);
    CHECK(Near(pop.x, 2560 - 132 * 2.4) && Near(pop.y, 106 * 2.4));
}

EI_TEST_CASE(testArenaUiSprites, "sprites are rasterized at their displayed size, additive atlases gain coverage") {
    CHECK(spriteFactor(19.2, 16) == 2 && spriteFactor(28.8, 20) == 2 && spriteFactor(43.2, 20) == 3 && spriteFactor(16, 16) == 1);
    // A hard 2-texel bar: the resampled edge rises within a little over one output pixel per k.
    std::vector<unsigned char> src(8 * 4 * 4, 255);
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 8; ++x) src[size_t(y * 8 + x) * 4 + 3] = (x >= 3 && x < 5) ? 255 : 0;
    const int k = 4;
    const auto big = resampleSprite(src.data(), 8, 4, k);
    CHECK(big.size() == size_t(8 * k) * (4 * k) * 4);
    int partial = 0, full = 0;
    for (int x = 0; x < 8 * k; ++x) { const int a = big[size_t(2 * k * (8 * k) + x) * 4 + 3]; if (a > 16 && a < 239) ++partial; if (a >= 239) ++full; }
    CHECK(full >= 2 * k - 2 && partial <= 4);  // Two edges: a plain enlargement would blur k texels each.
    CHECK(big[size_t(2 * k * (8 * k) + 0) * 4 + 3] == 0);
    unsigned char fire[8] = {200, 100, 50, 255, 0, 0, 0, 255};
    additiveToStraight(fire, 2);
    CHECK(fire[0] == 255 && fire[1] == 127 && fire[3] == 200 && fire[7] == 0);
}

EI_TEST_CASE(testArenaUiIcons, "every HUD icon comes from its SVG with visible strokes") {
    CHECK(ei::arena::icons::count == 19);
    for (const auto& icon : ei::arena::icons::all) {
        CHECK(icon.count > 0);
        for (int i = 0; i < icon.count; ++i) {
            CHECK(icon.lines[i].width > 0 && icon.lines[i].count >= 2);
            for (int p = 0; p < icon.lines[i].count * 2; ++p) CHECK(icon.lines[i].points[p] > -5 && icon.lines[i].points[p] < 30);
        }
    }
    CHECK(ei::arena::icons::find("coin") && ei::arena::icons::find("alliance_spirit") && !ei::arena::icons::find("nothing"));
    CHECK(ei::arena::icons::find("coin")->count == 2);
}
EI_TEST_CASE(testArenaPhaseLabel, "arena phase label follows the watched board, a guest's from the host") {
    // AUD-a761373: a guest's board fought while its label read the previous round's outcome.
    CHECK(std::string(phaseKey("fight", false, boardActive(false, false, true, false), 0)) == "Battle");
    CHECK(std::string(phaseKey("fight", false, boardActive(false, false, true, true), -1)) == "Draw");
    CHECK(std::string(phaseKey("fight", false, boardActive(true, false, false, false), 0)) == "Battle");
    CHECK(std::string(phaseKey("fight", false, boardActive(true, true, false, false), 1)) == "Defeat");
    CHECK(std::string(phaseKey("fight", true, true, 0)) == "Paused");
    CHECK(std::string(phaseKey("prepare", false, true, 0)) == "Preparing");
}
EI_TEST_CASE(testArenaDamageRows, "arena damage sidebar orders the round roster by damage and notices a change") {
    // AUD-8c6c399: the panel kept its first order and numbers through the fight.
    const std::vector<int> deployed{3, 5};
    auto rows = damageRows(deployed, {{3, 10.0}, {5, 4.0}});
    CHECK(rows.size() == 2 && rows[0].uid == 3 && rows[1].uid == 5);
    const std::string before = damageSignature(rows);
    rows = damageRows(deployed, {{3, 10.0}, {5, 12.0}, {9, 50.0}});  // 9 is not deployed
    CHECK(rows.size() == 2 && rows[0].uid == 5 && rows[1].uid == 3);
    CHECK(damageSignature(rows) != before);
    rows = damageRows(deployed, {});
    CHECK(rows[0].uid == 3 && rows[0].amount == 0);  // ties by uid
}

EI_TEST_CASE(testArenaDamageReportKeepsTheFoughtRoster, "the damage report keeps the finished battle's roster through preparation") {
    // AUD-e66d1a7: 3 fought and was sold, 5 fought and stays, 7 is a new recruit.
    const std::vector<int> fought{3, 5}, now{5, 7};
    const std::map<int, double> totals{{3, 40.0}, {5, 12.0}};
    const auto report = damageRows(damageArmy(true, &fought, now), totals);
    CHECK(report.size() == 2 && report[0].uid == 3 && report[0].amount == 40 && report[1].uid == 5);
    // Before: the new roster beside the old totals, the sold unit gone and the recruit at 0.
    const auto before = damageRows(now, totals);
    CHECK(before.size() == 2 && before[0].uid == 5 && before[1].uid == 7 && before[1].amount == 0);
    CHECK(damageSignature(report) != damageSignature(before));
    // In a fight, or with no finished battle yet, the army now.
    CHECK(&damageArmy(false, &fought, now) == &now && &damageArmy(true, static_cast<const std::vector<int>*>(nullptr), now) == &now);
}

// CL-215: the health marker takes a click before any body only on its drawn stars, number and bar.
EI_TEST_CASE(testArenaMarkerHit, "a health marker takes the click only on what it draws") {
    const double number = 24, tall = 17;  // "120" in Sans 14
    CHECK(markerHit(0, 0, number, tall, 1));             // the bar
    CHECK(markerHit(26, 2, number, tall, 1));
    CHECK(markerHit(0, -15, number, tall, 1));           // the number
    CHECK(markerHit(0, -32, number, tall, 1));           // the star
    CHECK(!markerHit(0, -32, number, tall, 0));          // no rank, no star
    CHECK(markerHit(-18, -32, number, tall, 3));         // three stars are 40 wide
    CHECK(!markerHit(-18, -32, number, tall, 1));
    // The chess pair's run: the fighter behind, 25 px left of the front one's anchor and 11 above it, beside its number;
    // its old 58 x 44 frame (-29..29, -40..4) held the whole fighter.
    CHECK(!markerHit(-25, -11, number, tall, 1));
    CHECK(!markerHit(-22, -20, number, tall, 1));
    CHECK(!markerHit(0, 7, number, tall, 1));            // below the bar
    CHECK(markerStars(-1) == 0 && markerStars(0) == 1 && markerStars(5) == 3);
}

EI_TEST_CASE(testArenaOverlayLethalNumber,"arena overlay: a corpse keeps its flying numbers, not its marker") {
    // AUD-eb57673: the overlay skipped dead and zero-HP bodies before the flying numbers, so a lethal hit showed none.
    using ei::arena::ui::overlayParts;
    CHECK(overlayParts(true, true, 12).marker && overlayParts(true, true, 12).numbers);
    CHECK(!overlayParts(true, false, 0).marker && overlayParts(true, false, 0).numbers);  // the lethal hit's body
    CHECK(!overlayParts(true, true, 0).marker && overlayParts(true, true, 0).numbers);    // 0 HP before the death runs
    CHECK(!overlayParts(false, true, 12).marker && !overlayParts(false, true, 12).numbers);  // hidden: nothing
}

namespace { struct LineSpell { std::string code; double damage = 0; bool pulsed = false; }; }
EI_TEST_CASE(testArenaUiSpellLine, "autochess tooltip lists the damaging spells at every rank (CL-584)") {
    const auto title = [](const std::string& code) { return code == "fb" ? std::string("Fireball") : std::string("Poison"); };
    std::vector<std::vector<LineSpell>> rows{{{"fb", 20}, {"ps", 2.5, true}}, {{"fb", 30}, {"ps", 4, true}}, {{"fb", 45.5}, {"ps", 6, true}}};
    CHECK(spellLine(rows, 1, title, "Spells: ", "per pulse") == "Spells: Fireball (20/<b>30</>/45.5); Poison (2.5/<b>4</>/6 \xC2\xB7 per pulse)");
    CHECK(spellLine(std::vector<std::vector<LineSpell>>{{{"fb", 12}}}, 0, title, "Spells: ", "per pulse") == "Spells: Fireball (12)");
    CHECK(spellLine(std::vector<std::vector<LineSpell>>{{}, {}, {}}, 2, title, "Spells: ", "per pulse").empty());
    CHECK(spellLine(std::vector<std::vector<LineSpell>>{}, 0, title, "Spells: ", "per pulse").empty());
}

#include "../EIFormats_arena_camera.h"
EI_TEST_CASE(testArenaCameraKeys, "autochess WASD pan and Q/E turn ease to Godot's speeds, scaled by the camera options (CL-578)") {
    using ei::arena::CameraKeyMotion;
    using ei::arena::CameraZoomDefault;
    // Held W at the opening view, default options: eases up to 14 m/s straight ahead (back is +y, so W goes -y).
    CameraKeyMotion m;
    double y = 0;
    for (int i = 0; i < 120; ++i) y += m.advance(1.0 / 60, 0, 0, -1, 1, 0, 0, 1, CameraZoomDefault, 1, 1, false).panY;
    CHECK(std::abs(m.panY + 14.0) < 0.01);  // before: 14 x 11 / 14.5 = 10.6 m/s, whatever the pan option
    CHECK(y < -20 && y > -28);              // two seconds, eased in
    // The pan option doubles it; a closer zoom slows it in proportion.
    CameraKeyMotion fast;
    for (int i = 0; i < 120; ++i) fast.advance(1.0 / 60, 0, 1, 0, 1, 0, 0, 1, CameraZoomDefault, 2, 1, false);
    CHECK(std::abs(fast.panX - 28.0) < 0.02);
    CameraKeyMotion close;
    for (int i = 0; i < 120; ++i) close.advance(1.0 / 60, 0, 1, 0, 1, 0, 0, 1, CameraZoomDefault / 2, 1, 1, false);
    CHECK(std::abs(close.panX - 7.0) < 0.01);
    // A diagonal is no faster.
    CameraKeyMotion diagonal;
    for (int i = 0; i < 120; ++i) diagonal.advance(1.0 / 60, 0, 1, -1, 1, 0, 0, 1, CameraZoomDefault, 1, 1, false);
    CHECK(std::abs(std::sqrt(diagonal.panX * diagonal.panX + diagonal.panY * diagonal.panY) - 14.0) < 0.02);
    // Let go: it glides to a stop.
    double glide = 0;
    for (int i = 0; i < 60; ++i) glide += m.advance(1.0 / 60, 0, 0, 0, 1, 0, 0, 1, CameraZoomDefault, 1, 1, false).panY;
    CHECK(m.panY == 0 && glide < 0 && glide > -1);
    // E turns at 2 rad/s (negative yaw), scaled by the rotate option and reversed by camera_reverse_x.
    CameraKeyMotion turn, reversed;
    for (int i = 0; i < 120; ++i) { turn.advance(1.0 / 60, 1, 0, 0, 1, 0, 0, 1, CameraZoomDefault, 1, 1.5, false); reversed.advance(1.0 / 60, 1, 0, 0, 1, 0, 0, 1, CameraZoomDefault, 1, 1, true); }
    CHECK(std::abs(turn.yaw + 3.0) < 0.01 && std::abs(reversed.yaw - 2.0) < 0.01);
    turn.stop();
    CHECK(turn.yaw == 0 && turn.panX == 0);
}
