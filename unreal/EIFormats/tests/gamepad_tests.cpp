#include "../EIFormats_gamepad.h"
#include "../EIFormats_options.h"
#include "ei_test.h"

EI_TEST_CASE(testPadViewportOwner, "gamepad rejects a temporary world sharing the current viewport")
{
    int ActiveWorld=1, TemporaryWorld=2;
    CHECK(ei::pad::currentWorld(&ActiveWorld,&ActiveWorld));
    CHECK(!ei::pad::currentWorld(&TemporaryWorld,&ActiveWorld));
    CHECK(!ei::pad::currentWorld(&ActiveWorld,nullptr));
    CHECK(!ei::pad::currentWorld(nullptr,nullptr));
}
EI_TEST_CASE(testPadWalkGesture, "tactical turns, retries and changes of leader share one steering gesture")
{
    ei::pad::WalkGesture<int> walk;
    int orders = 0, starts = 0;
    std::vector<int> releases;
    bool allowed = false;
    auto sample = [&](int actor, double degrees, double now) {
        const double angle = degrees * std::acos(-1.) / 180.;
        walk.step(actor, {std::cos(angle), std::sin(angle)}, now,
            [&] { ++orders; return allowed; }, [&] { ++starts; },
            [&](int previous) { releases.push_back(previous); });
    };
    sample(1, 0, 0);
    CHECK(orders == 1 && starts == 0 && !walk.walking());
    allowed = true;
    sample(1, 10, .10);
    CHECK(orders == 1);
    sample(1, 21, .11);
    CHECK(orders == 2 && starts == 1 && walk.walking());
    sample(1, 36, .2);
    CHECK(orders == 2);
    sample(1, 36, .32);
    CHECK(orders == 3 && starts == 1);
    sample(2, 36, .33);
    CHECK(orders == 4 && starts == 2 && releases == std::vector<int>{1});
    sample(0, 0, .34);
    sample(0, 0, .35);
    CHECK(!walk.walking() && releases.size() == 2 && releases.back() == 2);
    sample(2, 36, .36);
    CHECK(orders == 5 && starts == 3);
}
EI_TEST_CASE(testPadExactOwnerDisconnect, "gamepad owning device disconnect cancels while another pad remains connected")
{
    using namespace ei::pad;
    State S;
    const bool AnyOtherPadConnected=true;
    S.axis(7,0,.8,0,Route::Field,20);
    S.button(7,"RT",true,0,Route::Field,20);
    S.take();
    CHECK(S.driving && S.device==7 && S.down("system"));
    // The UI may truthfully retain its any-pad status; lifecycle uses device7.
    CHECK(AnyOtherPadConnected);
    CHECK(!S.ownerConnection(false,false));
    const auto E=S.take();
    CHECK(S.device==-1 && !S.driving && S.movement().length()==0 && !S.down("system"));
    CHECK(E.size()==1 && E[0].cancelled && E[0].phase==Phase::Up);
    S.button(7,"RT",false,.1,Route::Field,20);
    CHECK(S.take().empty());
    S.axis(8,0,.6,.2,Route::Field,21);
    CHECK(S.ownerConnection(true,false) && S.driving && S.device==8);
    S.disconnect(8);
    S.axis(90,0,.6,.3,Route::Field,22);
    CHECK(S.ownerConnection(false,true) && S.driving && S.device==90);
    S.take();
    CHECK(!S.ownerConnection(false,false)); // simulation cannot claim a physical connection
    CHECK(!S.driving && S.device==-1 && S.movement().length()==0);
}

EI_TEST_CASE(testPadBindingPresentation,"gamepad binding values show complete primary and preserve aliases") {
 using namespace ei::pad;
 const auto Original=defaults();const auto View=bindingPresentation(Original,"view","ps");
 CHECK(View.primary=="VIEW" && View.token=="Create");
 CHECK((View.secondary==std::vector<std::string>{"TOUCHPAD","SHARE"}));
 CHECK(Original==defaults());
 auto Pending=Original;CHECK(rebind(Pending,"interact","B"));
 const auto Act=bindingPresentation(Pending,"interact","ps"),Cancel=bindingPresentation(Pending,"cancel","ps");
 CHECK(Act.primary=="B" && Act.token=="○" && Act.secondary.empty());
 CHECK(Cancel.primary=="A" && Cancel.token=="✕");
 CHECK(faceGlyph(Act.token)==FaceGlyph::Circle && faceGlyph(Cancel.token)==FaceGlyph::Cross);
 CHECK(faceGlyph("□")==FaceGlyph::Square && faceGlyph("△")==FaceGlyph::Triangle);
 CHECK(faceGlyph("Create")==FaceGlyph::None && faceGlyph("A")==FaceGlyph::None);
 CHECK(bindingPresentation(Pending,"view","ps").secondary==View.secondary);
 CHECK(bindingPresentation(Pending,"missing","ps").primary.empty());
 CHECK(bindingPresentation(Pending,"interact","nintendo").token=="A");
 CHECK(Pending!=Original && Original.at("A")=="interact");
}

namespace gamepad_oracle
{
#include "gamepad_oracle.inl"
inline bool close(ei::pad::Vec A, ei::pad::Vec B, double E = 2e-5)
{
    return std::abs(A.x - B.x) < E && std::abs(A.y - B.y) < E;
}
} // namespace gamepad_oracle
EI_TEST_CASE(testPadStickOracle, "gamepad source radial deadzone and stick swap oracle")
{
    using namespace ei::pad;
    for (const auto &R : gamepad_oracle::sticksRows)
    {
        Config C;
        C.movementDeadzone = R.deadzone;
        C.swap = R.swap;
        CHECK(gamepad_oracle::close(stick(R.input, {-R.input.y, R.input.x}, R.left, C, R.aim), R.out));
    }
    Config Disabled;
    Disabled.enabled = false;
    CHECK(stick({1, 1}, {1, 1}, true, Disabled).length() == 0);
    CHECK(radial({std::numeric_limits<double>::infinity(), 0}, .18).length() == 0);
    CHECK(deadzone(-5) == .05 && deadzone(100) == .45);
}
EI_TEST_CASE(testPadLookOracle, "gamepad source aiming curves gains and inversion oracle")
{
    using namespace ei::pad;
    for (const auto &R : gamepad_oracle::looksRows)
    {
        Config C;
        C.curve = R.curve;
        C.lookX = R.gain;
        C.lookY = 100 - R.gain;
        C.invertX = C.invertY = R.inverse != 0;
        CHECK(gamepad_oracle::close(lookDelta(R.input, C, .016), R.out));
    }
    CHECK(gain(0) == .25 && gain(50) == 1 && gain(100) == 4);
    Config C;
    CHECK(gamepad_oracle::close(lookDelta({1, 0}, C, 3), lookDelta({1, 0}, C, .1)));
}
EI_TEST_CASE(testPadPointerOracle, "gamepad source physical scale pointer acceleration oracle")
{
    using namespace ei::pad;
    for (const auto &R : gamepad_oracle::pointersRows)
    {
        Config C;
        C.cursorSpeed = R.speed;
        double Acceleration = 0;
        CHECK(gamepad_oracle::close(pointerDelta(R.input, .016, R.height, C, Acceleration, R.slow), R.out));
        CHECK(Acceleration == (R.input.length() > 0 ? .016 : 0));
    }
    Config C;
    double T = .7;
    CHECK(pointerDelta({}, .016, 2160, C, T).length() == 0 && T == 0);
}
EI_TEST_CASE(testPadWheelOracle, "gamepad source radial sector selection and hysteresis oracle")
{
    using namespace ei::pad;
    constexpr double Pi = 3.14159265358979323846;
    for (const auto &R : gamepad_oracle::sectorRows)
    {
        std::vector<double> Angles;
        for (int I = 0; I < R.count; ++I)
            Angles.push_back(360. * I / R.count);
        // Godot's Vector2 is float32, while atan2 and angles are float64.
        Vec V = {float(std::sin(R.angle * Pi / 180)), float(-std::cos(R.angle * Pi / 180))};
        CHECK(wheelSector(V, Angles, R.old) == R.out);
    }
    CHECK(wheelSector({.1, .1}, {0, 90, 180, 270}, 2) == 2);
}
EI_TEST_CASE(testPadFamilyOracle, "gamepad source glyph family and button names")
{
    using namespace ei::pad;
    for (const auto &R : gamepad_oracle::familyRows)
        CHECK(family(R.choice, R.vendor, R.name, false) == R.out);
    CHECK(family(0, 0, "Generic", true) == "deck");
    // Windows GameInput's configured pads (Config/DefaultInput.ini OverriddenHardwareDeviceId).
    CHECK(family(0, 0, "GameInput::DualSense", false) == "ps");
    CHECK(family(0, 0, "GameInput::DualShock4", false) == "ps");
    CHECK(family(0, 0, "GameInput::SwitchPro", false) == "nintendo");
    CHECK(family(0, 0, "GameInput::Hid", false) == "xbox");
    CHECK(family(2, 0, "GameInput::SwitchPro", false) == "ps");
    CHECK(digitalTriggers("GameInput::SwitchPro"));
    CHECK(!digitalTriggers("GameInput::DualSense"));
    CHECK(!digitalTriggers("XInputController::SwitchPro"));
    CHECK(!digitalTriggers(""));
    // pad_field.gd _on_connection
    CHECK(disconnectNotice(false, 3, 3, true, true));
    CHECK(disconnectNotice(false, 5, -1, true, true));
    CHECK(!disconnectNotice(true, 3, 3, true, true));
    CHECK(!disconnectNotice(false, 4, 3, true, true));
    CHECK(!disconnectNotice(false, 3, 3, false, true));
    CHECK(!disconnectNotice(false, 3, 3, true, false));
    CHECK(disconnectPauses(false, false));
    CHECK(!disconnectPauses(true, false));
    CHECK(!disconnectPauses(false, true));
    // AUD-28a3b7b: paused only by the wheel, which the owner's loss closes: the game must still pause.
    CHECK(disconnectPauses(false, true, true));
    CHECK(!disconnectPauses(true, true, true));
    CHECK(label("A", "ps") == "✕");
    CHECK(label("VIEW", "nintendo") == "−");
    CHECK(label("A", "nintendo") == "B");
    CHECK(label("VIEW", "xbox") == "View");
    CHECK(label("UP", "deck") == "↑");
}
EI_TEST_CASE(testPadTriggerOwnership, "gamepad real press ownership resting triggers and hysteresis")
{
    using namespace ei::pad;
    State S;
    CHECK(!S.axis(8, 4, -1, 0, Route::Field));
    CHECK(S.device == -1);
    CHECK(!S.button(8, "A", false, 0, Route::Field));
    CHECK(S.device == -1);
    S.axis(1, 0, .7, 0, Route::Field);
    CHECK(S.device == 1 && S.driving);
    CHECK(!S.axis(8, 0, .29, 0, Route::Field));
    CHECK(S.device == 1);
    S.axis(1, 5, .49, 0, Route::Field);
    CHECK(!S.down("system"));
    S.axis(1, 5, .5, .1, Route::Field, 42);
    CHECK(S.down("system"));
    S.take();
    S.axis(1, 5, .36, .2, Route::Ui, 99);
    CHECK(S.down("system"));
    CHECK(S.take().empty());
    S.axis(1, 5, .35, .25, Route::Ui, 99);
    CHECK(!S.down("system"));
    const auto Events = S.take();
    CHECK(Events.size() == 2 && Events[0].route == Route::Field && Events[1].token == 42);
    CHECK(!S.axis(8, 4, std::numeric_limits<double>::quiet_NaN(), 0, Route::Field));
}
EI_TEST_CASE(testPadDeviceActivation, "a held trigger and a neutral stick do not renew pad ownership")
{
    using namespace ei::pad;
    State S;
    CHECK(S.axis(1, 0, .9, 0, Route::Field).activated);
    S.mouse(24, 18, .1);
    const auto neutral = S.axis(1, 0, 0, .11, Route::Field);
    CHECK(neutral.accepted && !neutral.activated && S.mouseRun == 30);
    CHECK(S.axis(1, 5, .8, .2, Route::Field).activated && S.mouseRun == 0);
    S.mouse(30, 0, .3);
    const auto held = S.axis(1, 5, .9, .4, Route::Field);
    CHECK(held.accepted && !held.activated && S.mouseRun == 30);
    CHECK(!S.axis(1, 5, 0, .5, Route::Field).activated);
    S.mouse(10, 0, .6);
    CHECK(!S.driving);
    CHECK(S.button(1, "A", true, .7, Route::Field).activated);
    const auto release = S.button(1, "A", false, .8, Route::Field);
    CHECK(release.accepted && !release.activated);
    const auto noise = S.axis(2, 4, -.95, .9, Route::Field);
    CHECK(!noise.accepted && !noise.activated && S.device == 1);
}
EI_TEST_CASE(testPadRoutingCancellation,
             "gamepad menu press cannot leak field tap after cancel focus or unplug")
{
    using namespace ei::pad;
    State S;
    S.button(1, "A", true, 0, Route::Ui, 10);
    S.take();
    S.button(1, "A", false, .1, Route::Field, 11);
    auto E = S.take();
    CHECK(E.size() == 2 && E[0].route == Route::Ui && E[1].token == 10);
    S.button(1, "A", true, 1, Route::Field, 20);
    S.take();
    S.deactivate();
    E = S.take();
    CHECK(E.size() == 1 && E[0].cancelled && E[0].phase == Phase::Up);
    S.button(1, "A", false, 1.1, Route::Field, 20);
    CHECK(S.take().empty());
    S.button(1, "A", true, 2, Route::Field, 30);
    S.take();
    S.disconnect(1);
    E = S.take();
    CHECK(!S.driving && S.device == -1 && E.size() == 1 && E[0].cancelled);
    S.button(1, "A", true, 3, Route::Field, 40);
    S.take();
    S.axis(2, 0, .8, 3.1, Route::Field, 40);
    E = S.take();
    CHECK(S.device == 2 && E.size() == 1 && E[0].cancelled && !S.down("interact"));
}
EI_TEST_CASE(testPadTiming, "gamepad tap double hold repeat and mouse threshold")
{
    using namespace ei::pad;
    State S;
    S.button(1, "A", true, 0, Route::Field);
    S.take();
    S.button(1, "A", false, .1, Route::Field);
    auto E = S.take();
    CHECK(E.size() == 2 && E[1].phase == Phase::Tap && !E[1].doubled);
    S.button(1, "A", true, .2, Route::Field);
    S.take();
    S.button(1, "A", false, .3, Route::Field);
    E = S.take();
    CHECK(E.size() == 2 && E[1].doubled);
    S.button(1, "VIEW", true, 1, Route::Field);
    S.take();
    S.tick(1.36, .36);
    E = S.take();
    CHECK(E.size() == 1 && E[0].phase == Phase::Hold);
    S.button(1, "VIEW", false, 1.4, Route::Field);
    E = S.take();
    CHECK(E.size() == 1 && E[0].phase == Phase::Up);
    S.button(1, "DOWN", true, 2, Route::Ui);
    S.take();
    S.tick(2.41, .41);
    E = S.take();
    CHECK(E.size() == 2 && E[1].phase == Phase::Repeat);
    S.mouse(20, 0, 3);
    CHECK(S.driving);
    S.ignoreMouseUntil = 10;
    S.mouse(100, 100, 4);
    CHECK(S.driving);
    S.mouse(19, 0, 11);
    CHECK(S.driving);
    S.mouse(1, 0, 12);
    CHECK(!S.driving);
}
EI_TEST_CASE(testPadBindings, "gamepad versioned bindings migration deterministic swap and transaction")
{
    using namespace ei::pad;
    const auto D = defaults();
    CHECK(D.size() == 14 && buttonOf(D, "gait") == "L3" && buttonOf(D, "cursor") == "R3");
    CHECK(parse(serialize(D)) == D);
    const auto Legacy = parse("version 1\nL3 cursor\nR3 gait\nVIEW view\n");
    CHECK(Legacy.at("L3") == "gait" && Legacy.at("R3") == "cursor" && Legacy.at("SHARE") == "view");
    CHECK(parse("version 1\nA interact\n").size() == 1);
    CHECK(parse("version 2\nA interact\n").size() == 1);
    CHECK(parse("UNKNOWN bad\n") == D);
    auto Pending = D;
    CHECK(rebind(Pending, "interact", "B"));
    CHECK(Pending.count("B") && Pending.count("A") && Pending.at("B") == "interact" &&
          Pending.at("A") == "cancel");
    CHECK(!rebind(Pending, "pause", "MENU"));
    CHECK(D.at("A") == "interact");
    Pending = D;
    CHECK(Pending == D); // cancellation discards the pending map
    CHECK(rebind(Pending, "view", "Y"));
    CHECK(!buttonOf(Pending, "pause").empty());
}
EI_TEST_CASE(testPadRumble, "gamepad source rumble scale gating and actual damage thresholds")
{
    using namespace ei::pad;
    Config C;
    C.rumble = 70;
    auto R = rumble(.4, 1.5, .15, C, true);
    CHECK(std::abs(R.weak - .28) < 1e-9 && R.strong == 1 && R.seconds == .15);
    CHECK(rumble(1, 1, .1, C, false).seconds == 0);
    C.enabled = false;
    CHECK(rumble(1, 1, .1, C, true).seconds == 0);
    C.enabled = true;
    C.rumble = 0;
    CHECK(rumble(1, 1, .1, C, true).seconds == 0);
    C.rumble = 100;
    CHECK(damageRumble(100, 99.6, 100, C, true).seconds == 0);
    R = damageRumble(100, 90, 100, C, true);
    CHECK(std::abs(R.strong - .3) < 1e-9 && std::abs(R.weak - .15) < 1e-9);
}
EI_TEST_CASE(testPadOptions, "gamepad and direct aiming options retain display guide and DLSS settings")
{
    using namespace ei::options;
    const char *Names[] = {"pad_enabled",         "pad_rumble",          "pad_deadzone",
                           "pad_cursor_speed",    "pad_target_radius",   "pad_wheel_pause",
                           "pad_glyphs",          "pad_swap_sticks",     "direct_pad_x",
                           "direct_pad_y",        "direct_pad_deadzone", "direct_pad_curve",
                           "direct_pad_invert_x", "direct_pad_invert_y"};
    for (const char *Name : Names)
    {
        CHECK(find(Name) && applied(Name) && !live(Name));
    }
    CHECK(parent(PadButtonsGroup) == GamepadGroup && parent(DirectPadGroup) == -1 &&
          parent(GamepadGroup) == -1);
    CHECK(choices("pad_glyphs").size() == 5 && choices("direct_pad_curve").size() == 3);
    CHECK(find("cursor_size")->def == 0 && find("direct_hints")->def == 1 && live("rtx_upscaling") &&
          live("display_mode") && live("resolution"));
}

EI_TEST_CASE(testPadSnapNavigation, "pad snap targets move spatially, as PadUI._snap") {
	using ei::pad::SnapRect;
	// The main menu's shape: two campaign stones on top, a column of boards, the Mods stone low on the left.
	const std::vector<SnapRect> t = {
		{300, 20, 440, 60}, {460, 20, 600, 60},      // 0, 1: campaign stones
		{400, 150, 520, 190}, {400, 220, 520, 260},  // 2, 3: boards
		{400, 290, 520, 330},                        // 4: board
		{100, 500, 240, 540}};                       // 5: Mods
	CHECK(ei::pad::snap(t, -1, 0, 450, 230) == 3);   // nothing focused: the nearest to the pointer
	CHECK(ei::pad::snap(t, 3, 2, 0, 0) == 4);        // down the column
	CHECK(ei::pad::snap(t, 3, 1, 0, 0) == 2);        // up the column
	CHECK(ei::pad::snap(t, 2, 1, 0, 0) == 1);        // up from the top board: the nearer stone above it
	CHECK(ei::pad::snap(t, 1, 3, 0, 0) == 0);        // left along the stones
	CHECK(ei::pad::snap(t, 4, 3, 0, 0) == 5);        // left and down to Mods (within 89 degrees)
	CHECK(ei::pad::snap(t, 0, 1, 0, 0) == 0);        // nothing above: it stays
	CHECK(ei::pad::snap(t, 3, 0, 0, 0) == 3);        // no direction keeps the focus
	CHECK(ei::pad::snap({}, -1, 2, 0, 0) == -1);
}

EI_TEST_CASE(testPadSoftTarget, "the pad's soft target scores units and objects as PadField._candidates") {
	using namespace ei::pad;
	TargetContext field;  // nothing pending, out in the field
	bool any = false;
	UnitCandidate wolf;
	wolf.dist = 3.0; wolf.enemy = true;
	CHECK(unitTargetScore(field, wolf, any) == 0.0 && any);  // an enemy 3 m away: 3 - 3
	UnitCandidate stranger;
	stranger.dist = 1.0;
	any = false;
	CHECK(unitTargetScore(field, stranger, any) == NoCandidate);  // a neutral with no talk is no target
	UnitCandidate body;
	body.dist = 2.0; body.dead = true; body.lootOrRevive = true;
	CHECK(unitTargetScore(field, body, any) == 3.5);
	body.lootOrRevive = false;
	CHECK(unitTargetScore(field, body, any) == NoCandidate);
	UnitCandidate mate;
	mate.dist = 1.0; mate.mine = true;
	CHECK(unitTargetScore(field, mate, any) == NoCandidate);  // own party: D-pad up or the ring
	// CL-439: the leader leads the list while a friendly choice may target it (pad_field.gd:373-375).
	TargetContext selfHeal = field;
	selfHeal.pendNone = false; selfHeal.friendly = true;
	CHECK(leaderTargetScore(selfHeal, true) == LeaderFirst);
	CHECK(leaderTargetScore(selfHeal, false) == NoCandidate);  // a choice that may not target the leader
	CHECK(leaderTargetScore(field, true) == NoCandidate);  // nothing picked: the leader is never the target
	TargetContext selfStrike = selfHeal;
	selfStrike.friendly = false; selfStrike.offensive = true;
	CHECK(leaderTargetScore(selfStrike, true) == NoCandidate);  // an offensive spell
	UnitCandidate far = wolf;
	far.dist = 9.0;
	CHECK(unitTargetScore(field, far, any) == NoCandidate);   // beyond 4 + pad_target_radius
	// The stick: a wolf behind costs 8 m more.
	UnitCandidate behind = wolf;
	behind.hasDir = true; behind.dirDot = -1.0;
	CHECK(unitTargetScore(field, behind, any) == 8.0);
	// A village: talkers count, own party with topics too.
	TargetContext village;
	village.village = true; village.radius = 80.0;
	UnitCandidate trader;
	trader.dist = 10.0; trader.canTalk = true;
	CHECK(unitTargetScore(village, trader, any) == 7.0);
	mate.canTalk = true;
	CHECK(unitTargetScore(village, mate, any) == 0.0);
	// A friendly spell: friends that take it, never enemies.
	TargetContext heal;
	heal.pendNone = false; heal.friendly = true;
	UnitCandidate hurt;
	hurt.dist = 2.0; hurt.mine = true; hurt.pendingTargetOk = true;
	CHECK(unitTargetScore(heal, hurt, any) == 0.0);
	CHECK(unitTargetScore(heal, wolf, any) == NoCandidate);
	// Objects: nothing pending or Use/Steal; 2 m later when an enemy is about.
	CHECK(leverTargetScore(field, 2.0, false, false, 1.0) == 2.5);
	CHECK(leverTargetScore(field, 2.0, true, false, 1.0) == 4.5);
	CHECK(leverTargetScore(heal, 2.0, false, false, 1.0) == NoCandidate);
	// _update_target keeps a target within 2 m of the best, or one picked on the D-pad.
	CHECK(chooseTarget({5.0, 3.5}, 0, false) == 0);
	CHECK(chooseTarget({6.0, 3.5}, 0, false) == 1);
	CHECK(chooseTarget({6.0, 3.5}, 0, true) == 0);
	CHECK(chooseTarget({NoCandidate, NoCandidate}, -1, false) == -1);
	CHECK(cycleTarget(3, 2, 1) == 0 && cycleTarget(3, -1, -1) == 2 && cycleTarget(0, -1, 1) == -1);
	// B: the pending choice, then the examination, then the stop; never two in one press.
	CHECK(cancelStep(true, true) == CancelStep::Target && cancelStep(true, false) == CancelStep::Target);
	CHECK(cancelStep(false, true) == CancelStep::Examine && cancelStep(false, false) == CancelStep::Stop);
}

EI_TEST_CASE(testWorldLabelPlacement, "L3 world labels keep the middle's place and lift the overlapping ones")
{
    using ei::pad::LabelBox;
    // Two labels on the same spot: the one nearer the middle stays, the other rises just above it.
    std::vector<LabelBox> in = {{100, 200, 60, 14, 900.0f, 0}, {110, 205, 50, 14, 100.0f, 1}};
    const auto out = ei::pad::placeLabels(in);
    CHECK(out.size() == 2 && out[0].index == 1 && out[0].y == 205.0f);
    CHECK(out[1].index == 0 && out[1].y == 205.0f - 14.0f - 1.0f);
    // Apart: nothing moves; a third stacked under both climbs over them.
    const auto apart = ei::pad::placeLabels({{0, 0, 10, 10, 1.0f, 0}, {100, 0, 10, 10, 2.0f, 1}});
    CHECK(apart[0].y == 0.0f && apart[1].y == 0.0f);
    const auto three = ei::pad::placeLabels({{0, 100, 40, 10, 1.0f, 0}, {0, 100, 40, 10, 2.0f, 1}, {0, 100, 40, 10, 3.0f, 2}});
    CHECK(three[1].y == 89.0f && three[2].y == 78.0f);
    CHECK(ei::pad::WorldLabelRange == 30.0f);
}

// PAR-a6e0e27: a wheel opens on the page it had when it closed (PadField._page); before, always on page 0.
EI_TEST_CASE(testFieldPress, "pad field B, Menu and held A follow PadField._on_action") {
	using namespace ei::pad;
	CHECK(fieldPress("cancel", Phase::Down, false) == FieldPress::Cancel);  // before: on a short release only
	CHECK(fieldPress("cancel", Phase::Tap, false) == FieldPress::None);
	CHECK(fieldPress("cancel", Phase::Down, true) == FieldPress::Minimap);
	CHECK(fieldPress("cancel", Phase::Tap, true) == FieldPress::None);     // before: LT + B's release cancelled too
	CHECK(fieldPress("menu", Phase::Down, false) == FieldPress::Menu);     // before: on a short release only
	CHECK(fieldPress("menu", Phase::Tap, false) == FieldPress::None);
	CHECK(fieldPress("interact", Phase::Hold, false) == FieldPress::Forced);
	CHECK(fieldPress("interact", Phase::Hold, true) == FieldPress::Forced); // before: not with LT
	CHECK(fieldPress("interact", Phase::Tap, false) == FieldPress::None);
}

EI_TEST_CASE(testLevelRumble, "pad level-up pulse follows PadField._rumble_poll") {
	using namespace ei::pad;
	CHECK(levelRumble(3, 4).seconds == 0.1f && levelRumble(3, 4).weak == 0.4f && levelRumble(3, 4).strong == 0.0f);
	CHECK(levelRumble(3, 6).seconds == 0.1f);   // two levels at once: one pulse
	CHECK(levelRumble(-1, 4).seconds == 0.0f);  // the first poll only records the level
	CHECK(levelRumble(4, 4).seconds == 0.0f && levelRumble(5, 4).seconds == 0.0f);
}

EI_TEST_CASE(testWheelButtons, "pad wheel buttons follow PadField._wheel_action") {
	using namespace ei::pad;
	// PAR-2b7917d: L3 again closes the gait ring, Menu closes any wheel and opens the game menu, LB / RB on the target
	// ring or the gait ring give way to the spells or items wheel.
	CHECK(wheelButton("gait", "gait", Phase::Tap) == WheelButton::Close);
	CHECK(wheelButton("context", "gait", Phase::Tap) == WheelButton::Ignore);
	for (const char* kind : {"actions", "items", "system", "context", "gait"})
		CHECK(wheelButton(kind, "menu", Phase::Down) == WheelButton::CloseMenu);
	CHECK(wheelButton("context", "actions", Phase::Down) == WheelButton::Reopen);
	CHECK(wheelButton("gait", "items", Phase::Down) == WheelButton::Reopen);
	// Unchanged: the pages, RT on the system wheel, the stick, cancel, confirm.
	CHECK(wheelButton("actions", "items", Phase::Down) == WheelButton::Turn);
	CHECK(wheelButton("system", "actions", Phase::Down) == WheelButton::Turn);
	CHECK(wheelButton("system", "system", Phase::Down) == WheelButton::Close);
	CHECK(wheelButton("actions", "system", Phase::Down) == WheelButton::Ignore);
	CHECK(wheelButton("items", "left", Phase::Repeat) == WheelButton::Cycle);
	CHECK(wheelButton("items", "cancel", Phase::Down) == WheelButton::Close);
	CHECK(wheelButton("items", "interact", Phase::Down) == WheelButton::Confirm);
	// PAR-cb7b965: on the press, so a long press acts and its release does not act again.
	CHECK(wheelButton("items", "cancel", Phase::Tap) == WheelButton::Ignore);
	CHECK(wheelButton("items", "interact", Phase::Tap) == WheelButton::Ignore);
	CHECK(wheelButton("items", "items", Phase::Up, true) == WheelButton::Confirm);
	CHECK(wheelButton("items", "items", Phase::Up, false) == WheelButton::Ignore);
	CHECK(wheelButton("items", "items", Phase::Hold) == WheelButton::Ignore);
}

EI_TEST_CASE(testWheelPagesRemembered, "pad wheels open on their last page, as PadField._page") {
	ei::pad::WheelPages p;
	CHECK(ei::pad::wheelPage(p, "actions") == 0 && ei::pad::wheelPage(p, "items") == 0 && ei::pad::wheelPage(p, "system") == 0);
	ei::pad::keepWheelPage(p, "actions", 1);
	ei::pad::keepWheelPage(p, "system", 1);
	CHECK(ei::pad::wheelPage(p, "actions") == 1);
	CHECK(ei::pad::wheelPage(p, "items") == 0);
	CHECK(ei::pad::wheelPage(p, "system") == 1);
	ei::pad::keepWheelPage(p, "gait", 1);
	CHECK(ei::pad::wheelPage(p, "gait") == 0 && ei::pad::wheelPage(p, "context") == 0);
}
