#include "../EIFormats_enemybars.h"
#include "../EIFormats_gamepad.h"
#include "ei_test.h"

namespace {
ei::enemybars::Unit barEnemy(ei::enemybars::Id id, double x = 0) {
    ei::enemybars::Unit u;
    u.id = id; u.instance = static_cast<ei::enemybars::Identity>(id+100);
    u.position = {x,0}; u.enemyToParty = true;
    return u;
}
bool barClose(double a, double b) { return std::abs(a-b) < 0.000001; }
}

EI_TEST_CASE(testEnemyBarInputAndGates, "enemy bars input modes, direct override and presentation gates") {
    using namespace ei::enemybars;
    for (int mode = Off; mode <= Always; ++mode) {
        for (bool pad : {false,true}) for (bool touch : {false,true})
            CHECK(shows(mode,pad,touch) == (mode == Always || (mode == Auto && (pad || touch))));
    }
    Context c; c.mode = Off;
    CHECK(!active(c)); c.direct = true; CHECK(active(c));
    c.direct = false; c.mode = Auto;
    CHECK(!active(c)); c.pad = true; CHECK(active(c)); c.pad = false; c.touch = true; CHECK(active(c));
    c = {}; c.direct = true;
    for (bool Context::*gate : {&Context::village,&Context::loading,&Context::remoteLoading,&Context::zoneHolding,&Context::movie}) {
        c.*gate = true; CHECK(!active(c)); c.*gate = false; CHECK(active(c));
    }
    c.session = false; CHECK(!active(c)); c.session = true; c.world = false; CHECK(!active(c));
}

EI_TEST_CASE(testEnemyBarCapCountsDrawableBars, "enemy bars: the tactical twelve go to bars on the screen first") {
    using namespace ei::enemybars;
    View v; v.focus = Point{};
    std::vector<Unit> crowd;
    // Twelve wounded enemies nearer the camera, all off the screen, and a thirteenth farther away on it.
    for (Id i = 1; i <= 12; ++i) { Unit u = barEnemy(i, double(i)); u.hp = 0.5; u.inView = false; crowd.push_back(u); }
    Unit seen = barEnemy(13, 20); seen.hp = 0.5;
    crowd.push_back(seen);
    const auto out = entries(v, crowd);
    CHECK(out.size() == Maximum);
    // Before: the nearest twelve, none of which can be drawn.
    CHECK(!out.empty() && out[0].unit.id == 13);
    CHECK(std::count_if(out.begin(), out.end(), [](const Entry& e) { return e.unit.id == 13; }) == 1);
    // The rest keep their order (nearest first) behind it.
    CHECK(out.size() > 2 && out[1].unit.id == 1 && out[2].unit.id == 2);
    // Panned into view: the nearest twelve again, the far one left out.
    for (Unit& u : crowd) u.inView = true;
    const auto panned = entries(v, crowd);
    CHECK(panned.size() == Maximum && panned.front().unit.id == 1 && panned.back().unit.id == 12);
    // Under the cap nothing changes: off-screen units keep their entries (and fades).
    crowd.resize(5);
    for (Unit& u : crowd) u.inView = false;
    CHECK(entries(v, crowd).size() == 5);
    // A direct view has no cap.
    v.direct = true;
    std::vector<Unit> many;
    for (Id i = 1; i <= 14; ++i) { Unit u = barEnemy(i, double(i)); u.hp = 0.5; u.inView = i > 13; many.push_back(u); }
    CHECK(entries(v, many).size() == 14);
}

EI_TEST_CASE(testEnemyBarEligibility, "enemy bars eligibility, priority, strict range and tactical twelve limit") {
    using namespace ei::enemybars;
    View v; v.focus = Point{};
    Unit u = barEnemy(1);
    auto idle = entries(v,{u});
    CHECK(idle.size() == 1 && idle[0].targetAlpha == 0);  // Always is about input, not healthy idle units.
    u.hp = 0.98; CHECK(entries(v,{u})[0].targetAlpha == 1);
    u.hp = 0.995; CHECK(entries(v,{u})[0].targetAlpha == 0);
    u.hp = 1; u.fighting = true; CHECK(entries(v,{u})[0].targetAlpha == 1);
    u.fighting = false; u.enemyToParty = false; CHECK(entries(v,{u}).empty());
    u.partyEnemyTo = true; CHECK(entries(v,{u}).size() == 1);
    u.controller = 0; CHECK(entries(v,{u}).empty()); u.controller = -1;
    for (bool Unit::*flag : {&Unit::dead,&Unit::hidden}) {
        u.*flag = true; CHECK(entries(v,{u}).empty()); u.*flag = false;
    }
    u.visible = false; CHECK(entries(v,{u}).empty()); u.visible = true;
    u.model = false; CHECK(entries(v,{u}).empty()); u.model = true;
    u.maxHp = 0; CHECK(entries(v,{u}).empty()); u.maxHp = 1;
    u.position = {25,0}; CHECK(entries(v,{u}).empty());
    u.position = {24.999,0}; CHECK(entries(v,{u}).size() == 1);
    v.selected = {{50,0}}; u.position = {50,0}; CHECK(entries(v,{u}).size() == 1);
    v.focus.reset(); CHECK(entries(v,{u})[0].distance == 0);
    v.selected.clear(); CHECK(entries(v,{u}).empty());
    v.focus = Point{}; v.party = false; CHECK(entries(v,{barEnemy(2)}).empty()); v.party = true;

    std::vector<Unit> many;
    for (Id i = 1; i <= 15; ++i) many.push_back(barEnemy(i,double(i)));
    many.back().fighting = true;
    const auto limited = entries(v,many);
    CHECK(limited.size() == 12 && limited[0].unit.id == 15 && limited[1].unit.id == 1 && limited.back().unit.id == 11);
    // Equal priorities/distances have a deterministic input-order tie break.
    u = barEnemy(20); Unit same = barEnemy(21);
    CHECK(entries(v,{u,same})[0].unit.id == 20);
}

EI_TEST_CASE(testEnemyBarRealInputSwitches, "enemy bars Auto ownership ignores jitter, warps and touch compatibility events") {
    using namespace ei::enemybars;
    InputUse input;
    ei::pad::State driver;
    const auto refresh = [&] { input.gamepad(driver.driving && driver.config.enabled); };
    const auto gamepad = [&] { driver.active(); refresh(); };
    const auto move = [&](double x, double y, double now, bool emulated = false) {
        if (!emulated) driver.mouse(x, y, now);
        input.mouse(x, y, now, emulated || now < driver.ignoreMouseUntil);
        refresh();
    };
    const auto key = [&](bool repeat = false, bool bridge = false) {
        if (ei::pad::keyboardTakesOver(true, repeat, bridge)) driver.deactivate();
        refresh();
    };
    gamepad(); CHECK(shows(Auto,input.pad,input.touch));
    move(12,16,0); CHECK(input.pad);  // 20 px of motion
    move(0,19.9,0); CHECK(input.pad);
    move(.1,0,0); CHECK(!input.pad);
    gamepad(); driver.ignoreMouseUntil = 3;
    move(100,0,2); CHECK(input.pad); move(0,40,3); CHECK(!input.pad);
    gamepad(); key(true); CHECK(input.pad); key(false,true); CHECK(input.pad);
    key(); CHECK(!input.pad);
    input.touching(10); move(100,0,10.9); CHECK(input.touch);
    move(100,0,11,true); CHECK(input.touch);
    key(); CHECK(input.touch);  // TouchInput.enabled is independent of PadInput.active.
    move(39,0,11); CHECK(input.touch); move(1,0,11); CHECK(!input.touch);
    input.touching(12); input.pinnedTouch = true; move(100,0,14); CHECK(input.touch);
    gamepad(); CHECK(input.pad && !input.touch);
    driver.device = 1;
    CHECK(!driver.ownerConnection(false, false)); refresh();
    CHECK(!shows(Auto,input.pad,input.touch));
    gamepad(); driver.config.enabled = false; refresh();
    CHECK(!input.pad);
}

EI_TEST_CASE(testEnemyBarDirectPolicy, "enemy bars direct friendly units, first-person self and uncapped candidates") {
    using namespace ei::enemybars;
    View v; v.focus = Point{}; v.direct = true;
    Unit hero = barEnemy(1); hero.enemyToParty = false; hero.controller = 0; hero.directLeader = true; hero.hp = .5;
    Unit friendUnit = barEnemy(2); friendUnit.enemyToParty = false; friendUnit.hp = .5;
    Unit healthy = barEnemy(3); healthy.enemyToParty = false;
    auto direct = entries(v,{hero,friendUnit,healthy});
    CHECK(direct.size() == 3 && direct[0].targetAlpha == 1 && direct[1].targetAlpha == 1 && direct[2].targetAlpha == 0);
    v.firstPerson = true; CHECK(entries(v,{hero,friendUnit}).size() == 1);
    v.firstPerson = false;
    std::vector<Unit> many;
    for (Id i = 0; i < 20; ++i) many.push_back(barEnemy(i));
    CHECK(entries(v,many).size() == 20);
}

EI_TEST_CASE(testEnemyBarRelationships, "enemy bars issued, committed, paid and remote combat relationships") {
    using namespace ei::enemybars;
    Relationship r;
    CHECK(combatTarget(r) == -1);
    const Target a{10,true,true,false}, b{11,true,true,false};
    r.current = {true,OrderKind::Attack,a}; CHECK(combatTarget(r) == 10);  // before the first logic tick
    r.current.kind = OrderKind::Cast; CHECK(combatTarget(r) == 10);
    r.current = {true,OrderKind::Other,b}; CHECK(combatTarget(r) == -1);  // stale pointer/stance is insufficient
    r.pendingHit = a; CHECK(combatTarget(r) == 10);  // committed hit remains while moving
    r.current = {true,OrderKind::Attack,b}; CHECK(combatTarget(r) == 10);  // pending hit takes precedence
    r.pendingHit = {}; r.current = {}; r.queued = {{true,OrderKind::Attack,b}}; CHECK(combatTarget(r) == 11);
    r.current = {true,OrderKind::Other,{}}; CHECK(combatTarget(r) == -1);  // do not peek past an active move
    r.paidCast = a; r.time = 5; r.castUntil = 6; CHECK(combatTarget(r) == 10);
    r.time = 6; CHECK(combatTarget(r) == -1);  // exact expiry, not a permanent cast target
    r.time = 5; r.world = false; CHECK(combatTarget(r) == -1); r.world = true;
    r.pendingHit = {10,true,true,true}; CHECK(combatTarget(r) == -1);  // a dead valid target does not fall through
    r.pendingHit = {10,true,false,false}; CHECK(combatTarget(r) == -1);  // nor a valid non-unit object
    r.pendingHit = a; r.dead = true; CHECK(combatTarget(r) == -1);
    r.authority = false; r.remote = 11; CHECK(combatTarget(r) == 11);  // snapshot is authoritative for presentation
    r.remote = -1; CHECK(combatTarget(r) == -1);  // old/cleared snapshot carries no stale relationship
}

EI_TEST_CASE(testEnemyBarPartyEngagement, "enemy bars party hostility, reciprocal targets and actual direct actions") {
    using namespace ei::enemybars;
    PartyLink ally{1,20,true,false};
    CHECK(engaged(20,-1,{ally}) && engaged(20,1,{{1,-1,true,false}}));
    CHECK(engaged(20,-1,{{1,-1,false,true}},20));
    CHECK(!engaged(20,-1,{{1,-1,false,false}},20));  // a healthy friendly under the crosshair is insufficient
    CHECK(!engaged(20,-1,{{1,-1,true,false}}));
    CHECK(engaged(20,2,{{1,-1,false,false},{2,-1,true,false}}));  // every local party member, not only the leader
    // CL-651: fighting(engaged without the aim, aimed, hostileToParty) is engaged with the aim, so a guest that gets the
    // host's two facts and picks its own aim decides as the host does.
    const std::vector<std::vector<PartyLink>> parties{{}, {{1,-1,false,false}}, {{1,-1,true,false}}, {{1,-1,false,true}},
        {{1,20,false,false}}, {{1,20,true,false}}, {{1,-1,false,false},{2,-1,false,true}}};
    for (const auto& party : parties)
        for (const Id target : {Id(-1), Id(1), Id(2)})
            for (const Id aimed : {Id(-1), Id(20), Id(21)})
                CHECK(fighting(engaged(20,target,party), aimed == 20, hostileToParty(party)) == engaged(20,target,party,aimed));
    CHECK(fighting(false, true, true) && !fighting(false, true, false) && !fighting(false, false, true));
    CHECK(!engaged(20,3,{{1,-1,true,false},{2,-1,true,false}}));
    CHECK(!engaged(-1,-1,{{1,-1,true,false}}));
    Aim aim; aim.direct = true; aim.usable = true;
    CHECK(!wantsAimedTarget(aim)); aim.fire = true; CHECK(wantsAimedTarget(aim));
    aim.fire = false; aim.attackAction = true; CHECK(wantsAimedTarget(aim));
    aim.attackAction = false; aim.castAction = true; CHECK(wantsAimedTarget(aim));
    aim.pointerReleased = true; CHECK(!wantsAimedTarget(aim)); aim.pointerReleased = false;
    aim.usable = false; CHECK(!wantsAimedTarget(aim)); aim.usable = true;
    aim.actor = false; CHECK(!wantsAimedTarget(aim));
}

EI_TEST_CASE(testEnemyBarFadeAndIdentity, "enemy bars quarter-second fade, inactive reset and world identity") {
    using namespace ei::enemybars;
    State s; Unit u = barEnemy(1);
    s.step({{u,1,0}},.05); CHECK(barClose(s.alpha.at(1),.2));
    s.step({{u,1,0}},.2); CHECK(barClose(s.alpha.at(1),1));
    s.step({},.125); CHECK(barClose(s.alpha.at(1),.5) && s.health.count(1) == 1 && s.units.empty());
    s.step({},.125); CHECK(s.alpha.empty() && s.health.empty());
    s.step({{u,1,0}},.25); u.instance += 1;
    s.step({{u,1,0}},.05); CHECK(barClose(s.alpha.at(1),.2));  // replacement does not inherit fully visible alpha
    s.step({{u,0,0}},.05); CHECK(s.alpha.empty());
    s.step({{u,1,0}},.25); s.step({{u,1,0}},0,false);
    CHECK(s.alpha.empty() && s.health.empty() && s.units.empty());  // Off/village/movie hides immediately
    s.setWorld(1); s.step({{u,1,0}},.25); s.setWorld(1); CHECK(s.alpha.size() == 1);
    s.setWorld(2); CHECK(s.alpha.empty() && s.health.empty() && s.units.empty());
}

EI_TEST_CASE(testEnemyBarPaintOrder, "enemy bars preserve insertion paint order through fading and replacement") {
    using namespace ei::enemybars;
    State s; Unit a = barEnemy(20), b = barEnemy(10);
    s.step({{a,1,0},{b,1,0}},.25);
    CHECK((s.alphaOrder == std::vector<Id>{20,10}));
    s.step({{b,1,0},{a,1,0}},.05); CHECK((s.alphaOrder == std::vector<Id>{20,10}));
    a.instance += 1;
    s.step({{a,1,0},{b,1,0}},.05); CHECK((s.alphaOrder == std::vector<Id>{10,20}));
    s.step({{b,1,0}},.25); CHECK((s.alphaOrder == std::vector<Id>{10}));
    s.clear(); CHECK(s.alphaOrder.empty());
}

EI_TEST_CASE(testEnemyBarHealthSmoothing, "enemy bars 120ms interpolation, changing targets and reused unit IDs") {
    using namespace ei::enemybars;
    State s; Unit u = barEnemy(1);
    s.step({{u,1,0}},.25); u.hp = .5;
    s.step({{u,1,0}},.03); CHECK(barClose(s.healthFraction(u),.875));
    u.hp = .75; s.step({{u,1,0}},.06); CHECK(barClose(s.healthFraction(u),.8125));
    s.step({{u,1,0}},.06); CHECK(barClose(s.healthFraction(u),.75));
    Unit replacement = u; replacement.instance += 1; replacement.hp = .1;
    CHECK(barClose(s.healthFraction(replacement),.1));
    s.step({{replacement,1,0}},.03); CHECK(barClose(s.healthFraction(replacement),.1));
    replacement.hp = 20; CHECK(fraction(replacement) == 1); replacement.hp = -1; CHECK(fraction(replacement) == 0);
    // Healthy combat targets retain alpha while health heals to full; ending
    // combat fades only the bar, independently of its smoothed health.
    s.clear(); u.hp = .5; s.step({{u,1,0}},.25); u.hp = 1;
    s.step({{u,1,0}},.12); CHECK(s.healthFraction(u) == 1 && s.alpha.at(1) == 1);
    s.step({{u,0,0}},.125); CHECK(barClose(s.alpha.at(1),.5));
}

EI_TEST_CASE(testEnemyBarGeometryAndCulling, "enemy bars full-strip gradient UVs, high-resolution scale and culling") {
    using namespace ei::enemybars;
    CHECK(barClose(scale(640,480),.8) && barClose(scale(2560,1440),1.68) && barClose(scale(3840,2160),2.52));
    CHECK(barClose(stackPixels(3840,2160),18*2.52));
    for (Point size : {Point{1280,720},Point{2560,1440},Point{3840,2160}}) {
        const double k = scale(size.x,size.y);
        for (double f : {0.0,.25,.5,.75,1.0}) {
            const auto g = geometry({400,300},f,size.x,size.y);
            CHECK(barClose(g.frame.w,60*k) && barClose(g.frame.h,5*k) && barClose(g.frame.y,300-15*k));
            CHECK(barClose(g.fill.x,g.frame.x+5*k) && barClose(g.fill.w,50*f*k));
            CHECK(g.source.x == 64 && g.source.y == 154 && barClose(g.source.w,100*f) && g.source.h == 5);
        }
    }
    CHECK(FrameUv.x == 59 && FrameUv.y == 119 && FrameUv.w == 60 && FrameUv.h == 5);
    Rect touching{-60,0,60,5}, outside{-60.01,0,60,5};
    CHECK(onScreen(touching,800,600) && !onScreen(outside,800,600));
    Unit u = barEnemy(1); Rect r{10,10,60,5};
    CHECK(drawable(u,1,true,r,800,600) && !drawable(u,1,false,r,800,600) && !drawable(u,0,true,r,800,600));
    u.dead = true; CHECK(!drawable(u,1,true,r,800,600)); u.dead = false;
    u.hidden = true; CHECK(!drawable(u,1,true,r,800,600)); u.hidden = false;
    u.visible = false; CHECK(!drawable(u,1,true,r,800,600));
}

EI_TEST_CASE(testPadCursorClearsTheBar, "pad target cursor stacks over the enemy bar at the shared head anchor") {
    using namespace ei::enemybars;
    // AUD-f04611e: with the bar and the cursor on one head point the cursor covered the bar's whole height (4, 8.4
    // and 12.6 px at these sizes); pad_prompts.gd lifts a unit's mark by stack_px first.
    for (Point size : {Point{360,800},Point{2560,1440},Point{3840,2160}}) {
        const Point head{size.x/2,size.y/2};
        const Rect bar = geometry(head,1.0,size.x,size.y).frame;
        const PadMarkRect unit = padCursorRect(head,true,size.x,size.y);
        CHECK(unit.y + unit.h <= bar.y);
        CHECK(barClose(unit.w,26*size.y/600) && barClose(unit.x,head.x-unit.w/2));
        CHECK(unit.nameY < unit.y + unit.h);
        // Without the stack (an object, which has no bar) the square sits right over the point.
        const PadMarkRect object = padCursorRect(head,false,size.x,size.y);
        CHECK(barClose(object.y + object.h, head.y - 4*size.y/600) && object.y + object.h > bar.y);
    }
}

EI_TEST_CASE(testEnemyBarAnimatedHead, "enemy bars rendered head bounds, frame/model identity and fallback") {
    using namespace ei::enemybars;
    const std::vector<int> tree{-1,0,1,2,1};
    CHECK(headDescendant(tree,2,2) && headDescendant(tree,3,2) && !headDescendant(tree,4,2));
    CHECK(!headDescendant(tree,20,2) && !headDescendant({1,0},0,-1) && !headDescendant({1,0,-1},0,2));
    CHECK(barClose(headTop(10,.9,true,{11.8,12},{13}),2));
    CHECK(barClose(headTop(10,.9,false,{}, {11.8,12.5}),2.5));
    CHECK(barClose(headTop(10,.9,true,{}, {13}),1.8));  // present head without geometry uses authored fallback
    HeadTopCache cache; int calls = 0; double top = 1.8;
    auto measure = [&] { ++calls; return top; };
    CHECK(cache.get(1,10,2,measure) == 1.8 && calls == 1);
    top = 2.0; CHECK(cache.get(1,10,2,measure) == 1.8 && calls == 1);
    CHECK(cache.get(1,11,2,measure) == 2.0 && calls == 2);  // next rendered pose, not a half-second height cache
    top = 2.2; CHECK(cache.get(1,11,3,measure) == 2.2 && calls == 3);
    top = 1.0; CHECK(cache.get(2,11,3,measure) == 1.0 && calls == 4);
    HeadTopCache bounded;
    for (Identity i = 0; i < 513; ++i) bounded.get(i,0,0,[] { return 1.; });
    CHECK(bounded.samples.size() == 513);
    bounded.get(514,0,0,[] { return 1.; }); CHECK(bounded.samples.size() == 1);
}

EI_TEST_CASE(testEnemyBarInactiveHealthEviction, "enemy bars drop the health row of a candidate that leaves with no bar (AUD-7161977)") {
    using namespace ei::enemybars;
    State s; Unit u = barEnemy(1);
    s.step({{u,0,0}},.03); CHECK(s.health.count(1) == 1 && s.alpha.empty());  // inactive: health row, no bar
    s.step({},.03); CHECK(s.health.empty());  // before: the row stayed
    u.hp = .25;  // damaged out of range
    s.step({{u,1,0}},.03); CHECK(barClose(s.healthFraction(u),.25));  // before: 0.8125, eased from the old health
    State cycled;
    for (Id i = 0; i < 2048; ++i) { Unit c = barEnemy(i); cycled.step({{c,0,0}},.03); }
    cycled.step({},.03); CHECK(cycled.health.empty() && cycled.alpha.empty());
    // A fading bar keeps its row until the fade ends.
    State fading; Unit f = barEnemy(2);
    fading.step({{f,1,0}},.25); fading.step({},.125); CHECK(fading.health.count(2) == 1);
}
