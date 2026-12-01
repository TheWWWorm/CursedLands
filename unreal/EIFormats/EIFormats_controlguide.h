#pragma once

#include <algorithm>
#include <string>

// DirectControl.Reticle._draw and keyboard_guides_visible, independent of UE.
// Only static keyboard instructions use the selected guide mode. Reticle,
// damage feedback and actionable interaction prompts are not guide rows.
namespace ei::controlguide {
enum class Layout { None, Tactical, Pointer, Compact, Full };
struct Context {
    int mode = 1;
    bool direct = false, usable = true, canSwitch = true;
    bool pointer = false, keyboard = true;
};
struct Presentation {
    Layout layout = Layout::None;
    bool reticle = false, interaction = false;
};
inline Presentation presentation(const Context& c) {
    Presentation out;
    if (!c.direct) {
        if (c.keyboard && c.canSwitch) out.layout = Layout::Tactical;
        return out;
    }
    if (!c.usable) return out;
    const int mode = std::clamp(c.mode, 0, 2);
    if (c.pointer) {
        if (c.keyboard && mode > 0) out.layout = Layout::Pointer;
        return out;
    }
    out.reticle = true;
    out.interaction = c.keyboard;
    if (c.keyboard && mode > 0) out.layout = mode == 1 ? Layout::Compact : Layout::Full;
    return out;
}
// The source keeps critical status in Off/Compact: only friendly wording and
// the noncritical recovery explanation are shortened. The host localizes the
// status; this enum never supplies player-visible English.
enum class Feedback { Keep, FriendlyShort, HideRecovery };
inline Feedback feedback(int mode, bool friendly, bool recoveryText) {
    if (mode >= 2) return Feedback::Keep;
    return friendly ? Feedback::FriendlyShort : recoveryText ? Feedback::HideRecovery : Feedback::Keep;
}

// DirectCombat.preview's verdict on what a strike now would meet (the reticle's kind and status key).
enum class Kind { Neutral, Friendly, Blocked, Reach, Far };
struct Preview { Kind kind = Kind::Neutral; const char* text = ""; };
struct PreviewIn {
    bool target = false, targetShown = false, enemy = false, ranged = false;
    bool wallBefore = false;          // scene_fraction(from, end) < 1
    bool cameraWall = false;          // the camera ray met the scene before 60 m
    bool aimUnit = false, aimShown = false;
    bool pointInReach = false;        // from.distance_to(point) < reach
};
inline Preview preview(const PreviewIn& p) {
    if (p.target && p.targetShown) {
        if (!p.enemy) return {Kind::Friendly, "Friendly in line of fire"};
        return {Kind::Reach, p.ranged ? "" : "In reach"};
    }
    if (p.wallBefore || (p.cameraWall && !p.aimUnit && p.pointInReach)) return {Kind::Blocked, "Obstructed"};
    if (!p.ranged && p.aimUnit && p.aimShown) return {Kind::Far, "Out of reach"};
    return {};
}
// Reticle._draw: the cross's colour (sRGB) and gap in pixels at k = 1.
struct Style { unsigned rgb = 0x8f9298; float gap = 5.0f; };
inline Style style(Kind kind, bool ready) {
    Style s{ready ? 0xeeeeceu : 0x8f9298u, ready ? 3.0f : 5.0f};
    if (kind == Kind::Friendly) s.rgb = 0xf4c45d;
    else if (kind == Kind::Blocked) s.rgb = 0xed9165;
    else if (kind == Kind::Reach) s.rgb = 0xa9e2b0;
    return s;
}
// Reticle._draw's status line: the text key ("" none) and whether " · Recovering" follows it.
struct Status { std::string key; bool addRecovering = false; };
inline Status status(int guide, Kind kind, const std::string& text, bool recovering) {
    Status s{text, false};
    if (guide < 2) {
        if (kind == Kind::Friendly) s.key = "Friendly";
        else if (text == "Recovering") s.key = "";
    }
    if (guide == 2 && recovering && text != "Recovering") s.addRecovering = true;
    return s;
}
// DirectControl.interaction_hint's verb for the target _interaction_target chose.
enum class Target { None, Unit, Lever, Exit };
inline const char* verb(Target t, bool revive, bool dead, bool leverLoot) {
    if (t == Target::Unit) return revive ? "Revive" : dead ? "Loot" : "Talk";
    if (t == Target::Lever) return leverLoot ? "Loot" : "Use";
    if (t == Target::Exit) return "Exit";
    return "";
}
}
