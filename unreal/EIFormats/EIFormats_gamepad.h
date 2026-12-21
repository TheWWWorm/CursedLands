#pragma once
// Godot platform/pad_input.gd, pad_ui.gd, direct_control.gd and pad_wheel.gd.
// Pure input/persistence/math; no hardware or connection capability is inferred.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace ei::pad
{
// Identity, not merely an existing viewport: temporary worlds may share a GI.
inline bool currentWorld(const void* Owner,const void* ViewportWorld)
{
    return Owner != nullptr && Owner == ViewportWorld;
}
constexpr double HoldSeconds = .35, DoubleSeconds = .3, RepeatDelay = .4, RepeatSeconds = .09;
constexpr double TriggerOn = .5, TriggerOff = .35;
struct Vec
{
    double x = 0, y = 0;
    double length() const
    {
        return std::hypot(x, y);
    }
};
// PadField._direct_move. A hold belongs to one leader. Starting it chains the
// selection once, while turning can submit a new walk before the periodic refresh.
template <typename Leader>
class WalkGesture
{
public:
    bool walking() const { return accepted; }
    Leader actor() const { return leader; }

    template <typename Release>
    void stop(Release release)
    {
        if (accepted) release(leader);
        *this = {};
    }

    template <typename Issue, typename Start, typename Release>
    void step(Leader next, Vec direction, double now, Issue issue, Start start, Release release)
    {
        if (next == Leader{} || direction.length() < .01)
        {
            stop(release);
            return;
        }
        if (next != leader) stop(release);
        // The caller supplies camera-relative unit directions.
        constexpr double cosTwentyDegrees = .9396926207859084;
        if (next == leader && now < repeatAt && last.x * direction.x + last.y * direction.y >= cosTwentyDegrees)
            return;
        leader = next;
        last = direction;
        repeatAt = now + .2;
        if (issue() && !accepted)
        {
            accepted = true;
            start();
        }
    }

private:
    Leader leader{};
    Vec last{};
    double repeatAt = 0;
    bool accepted = false;
};
inline Vec radial(Vec value, double deadzone, bool enabled = true)
{
    const double length = value.length();
    deadzone = std::clamp(deadzone, 0., .95);
    if (!enabled || !std::isfinite(length) || length <= deadzone)
        return {};
    const double scale = std::clamp((length - deadzone) / (1 - deadzone), 0., 1.) / length;
    return {value.x * scale, value.y * scale};
}
inline double deadzone(int option)
{
    return .05 + std::clamp(option, 0, 40) / 100.;
}
inline double gain(int option)
{
    return std::pow(2., (std::clamp(option, 0, 100) - 50) / 25.);
}
struct Config
{
    bool enabled = true, swap = false, invertX = false, invertY = false, wheelPause = true;
    int movementDeadzone = 13, aimDeadzone = 13, curve = 1, lookX = 50, lookY = 50, cursorSpeed = 50,
        targetRadius = 6, rumble = 70, glyphs = 0;
};
inline Vec stick(Vec left, Vec right, bool wantLeft, const Config &c, double aimDeadzone = -1)
{
    if (c.swap)
        wantLeft = !wantLeft;
    return radial(wantLeft ? left : right, aimDeadzone >= 0 ? aimDeadzone : deadzone(c.movementDeadzone),
                  c.enabled);
}
inline Vec lookDelta(Vec value, const Config &c, double realSeconds)
{
    const double length = value.length();
    if (length == 0 || !c.enabled)
        return {};
    constexpr double powers[] = {1., 1.6, 2.2};
    const double shaped = std::pow(std::min(length, 1.), powers[std::clamp(c.curve, 0, 2)]) / length;
    const double time = std::clamp(realSeconds, 0., .1) * 2.2;
    return {-value.x * shaped * gain(c.lookX) * time * (c.invertX ? -1 : 1),
            -value.y * shaped * gain(c.lookY) * time * (c.invertY ? -1 : 1)};
}
inline Vec pointerDelta(Vec value, double realSeconds, double height, const Config &c, double &acceleration,
                        double slow = 1)
{
    const double length = value.length();
    if (length == 0 || !c.enabled)
    {
        acceleration = 0;
        return {};
    }
    const double dt = std::clamp(realSeconds, 0., .1);
    acceleration = std::min(acceleration + dt, 1.);
    const double k = height / 900. * gain(c.cursorSpeed);
    const double speed = (350 + 1100 * length * length) * (.6 + .4 * acceleration) * k * slow;
    const double scale = speed * dt * std::min(length, 1.) / length;
    return {value.x * scale, value.y * scale};
}
struct Rumble
{
    double weak = 0, strong = 0, seconds = 0;
};
inline Rumble rumble(double weak, double strong, double seconds, const Config &c, bool driving)
{
    if (!driving || !c.enabled || c.rumble <= 0)
        return {};
    const double scale = std::clamp(c.rumble, 0, 100) / 100.;
    return {std::clamp(weak * scale, 0., 1.), std::clamp(strong * scale, 0., 1.), std::max(0., seconds)};
}
inline Rumble damageRumble(double oldHp, double hp, double maxHp, const Config &c, bool driving)
{
    if (oldHp < 0 || hp >= oldHp - .5)
        return {};
    const double share = std::clamp((oldHp - hp) / std::max(maxHp, 1.) * 3., .2, 1.);
    return rumble(share * .5, share, .15, c, driving);
}
// PadField.AIM_ANGLES: an aimed part (head, body, left arm, right arm, left leg, right
// leg) in degrees clockwise from up: left limbs on the screen's left, right on its right.
inline const std::vector<double> &aimAngles()
{
    static const std::vector<double> Angles = {0, 180, 300, 60, 240, 120};
    return Angles;
}
// PadWheel._geom for the Alt wheel (content scale 0.5), in the window's pixels. Anchored at
// the pointer it stays clear of the edges, leaving room for the title and the help below.
struct AimWheelGeom
{
    double x = 0, y = 0, radius = 0, cell = 0, k = 1;
};
inline AimWheelGeom aimWheelGeom(double width, double height, bool anchored = false, double anchorX = 0, double anchorY = 0)
{
    constexpr double ContentScale = .5;
    AimWheelGeom g;
    const double side = std::fmax(std::fmin(width, height), 1.0);
    g.radius = side * .25 * ContentScale;
    g.cell = g.radius * .34;
    g.k = side / 600 * ContentScale;
    g.x = width * .5;
    g.y = height * .5 - height * .06;
    if (anchored)
    {
        const double outer = g.radius + g.cell * 1.35;
        const double halfWidth = std::fmax(outer + 4 * g.k, 300 * g.k);
        const double above = outer + 26 * g.k, below = outer + 120 * g.k;
        const auto clamp = [](double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; };
        g.x = clamp(anchorX, halfWidth, std::fmax(halfWidth, width - halfWidth));
        g.y = clamp(anchorY, above, std::fmax(above, height - below));
    }
    return g;
}
inline int wheelSector(Vec value, const std::vector<double> &angles, int selected = -1);
// PadWheel.hover with a centre entry: the whole inner ring is the centre (-1).
inline int aimWheelHover(const AimWheelGeom &g, double x, double y, int selected)
{
    const Vec offset{x - g.x, y - g.y};
    const double length = offset.length();
    if (length <= g.radius * .52)
        return -1;
    return wheelSector(Vec{offset.x / length, offset.y / length}, aimAngles(), selected);
}
inline int wheelSector(Vec value, const std::vector<double> &angles, int selected)
{
    if (value.length() < .5 || angles.empty())
        return selected;
    constexpr double Pi = 3.14159265358979323846;
    double angle = std::fmod(std::atan2(value.x, -value.y) * 180 / Pi + 360, 360), bestDelta = 1e30;
    int best = -1;
    const auto delta = [&](double a)
    {
        double d = std::fmod(angle - a + 540, 360) - 180;
        return std::abs(d);
    };
    for (size_t i = 0; i < angles.size(); ++i)
    {
        const double d = delta(angles[i]);
        if (d < bestDelta)
        {
            bestDelta = d;
            best = int(i);
        }
    }
    if (selected >= 0 && selected < int(angles.size()) && delta(angles[size_t(selected)]) <= bestDelta + 8)
        best = selected;
    return best;
}
inline const std::array<const char *, 14> &buttons()
{
    static const std::array<const char *, 14> value = {"A",  "B",  "X",  "Y",    "LB",   "RB",       "LT",
                                                       "RT", "L3", "R3", "VIEW", "MENU", "TOUCHPAD", "SHARE"};
    return value;
}
inline const std::array<const char *, 12> &actions()
{
    static const std::array<const char *, 12> value = {"interact", "cancel", "context", "pause",
                                                       "actions",  "items",  "mod",     "system",
                                                       "cursor",   "gait",   "view",    "menu"};
    return value;
}
using Bindings = std::map<std::string, std::string>;
inline Bindings defaults()
{
    return {{"A", "interact"}, {"B", "cancel"},  {"X", "context"},     {"Y", "pause"},   {"LB", "actions"},
            {"RB", "items"},   {"LT", "mod"},    {"RT", "system"},     {"L3", "gait"},   {"R3", "cursor"},
            {"VIEW", "view"},  {"MENU", "menu"}, {"TOUCHPAD", "view"}, {"SHARE", "view"}};
}
inline bool validButton(const std::string &b)
{
    return std::any_of(buttons().begin(), buttons().end(), [&](const char *x) { return b == x; });
}
inline bool validAction(const std::string &a)
{
    return std::any_of(actions().begin(), actions().end(), [&](const char *x) { return a == x; });
}
inline std::string buttonOf(const Bindings &map, const std::string &action)
{
    for (const char *name : buttons())
    {
        const auto i = map.find(name);
        if (i != map.end() && i->second == action)
            return name;
    }
    return {};
}
inline Bindings parse(const std::string &text)
{
    Bindings read;
    int version = 1;
    std::istringstream input(text);
    std::string line;
    while (std::getline(input, line))
    {
        std::istringstream row(line);
        std::string button, action;
        if (!(row >> button >> action))
            continue;
        if (button == "version")
        {
            try
            {
                version = std::stoi(action);
            }
            catch (...)
            {
                version = 1;
            }
            continue;
        }
        if (action == "recentre")
            action = "gait";
        if (validButton(button) && validAction(action))
            read[button] = action;
    }
    if (read.empty())
        return defaults();
    if (!buttonOf(read, "view").empty())
        for (const char *extra : {"TOUCHPAD", "SHARE"})
            if (!read.count(extra))
                read[extra] = "view";
    if (version < 2 && read.count("L3") && read.count("R3") && read.at("L3") == "cursor" &&
        read.at("R3") == "gait")
    {
        read["L3"] = "gait";
        read["R3"] = "cursor";
    }
    return read;
}
inline std::string serialize(const Bindings &map)
{
    std::string out = "version 2\r\n";
    for (const auto &row : map)
        if (validButton(row.first) && validAction(row.second))
            out += row.first + " " + row.second + "\r\n";
    return out;
}
inline bool rebind(Bindings &map, const std::string &action, const std::string &button)
{
    if (!validAction(action) || !validButton(button) || button == "MENU")
        return false;
    const auto i = map.find(button);
    const std::string previous = i == map.end() ? "" : i->second;
    const std::string old = buttonOf(map, action);
    if (old == button)
        return true;
    if (!old.empty())
        map.erase(old);
    map[button] = action;
    if (!old.empty() && !previous.empty() && previous != action)
        map[old] = previous;
    return true;
}
inline std::string lower(std::string text)
{
    for (char &c : text)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return text;
}
inline std::string family(int choice, int vendor, const std::string &name, bool steamDeck)
{
    constexpr const char *families[] = {"xbox", "xbox", "ps", "nintendo", "deck"};
    if (choice > 0 && choice < 5)
        return families[choice];
    const auto n = lower(name);
    const auto has = [&](const char *s) { return n.find(s) != std::string::npos; };
    if (vendor == 0x054c || has("054c") || has("dualsense") || has("dualshock") ||
        has("wireless controller") || has("playstation") || has("ps4") || has("ps5"))
        return "ps";
    if (vendor == 0x057e || has("057e") || has("nintendo") || has("switch") || has("joy-con"))
        return "nintendo";
    return steamDeck || has("steam deck") ? "deck" : "xbox";
}
// PadField._on_connection: the pad in use (or any, before one was used) dropped while the field plays with the pad:
// the message log says so, and a single-player game that is not paused pauses (Game.set_speed(0)).
inline bool disconnectNotice(bool connected, int dev, int device, bool padActive, bool world)
{
    return !connected && (dev == device || device == -1) && padActive && world;
}
// `wheelPause`: the only pause is an open radial menu's own, which its close lifts again; the game was running, so
// the disconnect pauses it as well (pad_field.gd keeps the wheel's pause apart from the clock; AUD-28a3b7b).
inline bool disconnectPauses(bool multiplayer, bool paused, bool wheelPause = false)
{
    return !multiplayer && (!paused || wheelPause);
}
// A pad read through Windows GameInput (hardware id "GameInput::<name>", Config/DefaultInput.ini) whose
// triggers are buttons only: the Switch Pro's ZL / ZR. Godot (SDL) reports them as a full trigger axis.
inline bool digitalTriggers(const std::string &hardware)
{
    const auto n = lower(hardware);
    return n.rfind("gameinput::", 0) == 0 && family(0, 0, n, false) == "nintendo";
}
inline std::string label(const std::string &button, const std::string &family)
{
    const Bindings ps = {{"A", "✕"},
                         {"B", "○"},
                         {"X", "□"},
                         {"Y", "△"},
                         {"LB", "L1"},
                         {"RB", "R1"},
                         {"LT", "L2"},
                         {"RT", "R2"},
                         {"VIEW", "Create"},
                         {"MENU", "Options"},
                         {"TOUCHPAD", "Touchpad"}};
    const Bindings nintendo = {{"A", "B"},  {"B", "A"},   {"X", "Y"},   {"Y", "X"},    {"LB", "L"},
                               {"RB", "R"}, {"LT", "ZL"}, {"RT", "ZR"}, {"VIEW", "−"}, {"MENU", "+"}};
    const Bindings deck = {{"LB", "L1"}, {"RB", "R1"}, {"LT", "L2"}, {"RT", "R2"}};
    const auto *map = family == "ps"         ? &ps
                      : family == "nintendo" ? &nintendo
                      : family == "deck"     ? &deck
                                             : nullptr;
    if (map)
    {
        const auto i = map->find(button);
        if (i != map->end())
            return i->second;
    }
    const Bindings common = {{"UP", "↑"},   {"DOWN", "↓"},      {"LEFT", "←"},     {"RIGHT", "→"},
                             {"DPAD", "✚"}, {"DPAD_LR", "←/→"}, {"DPAD_UD", "↑/↓"}};
    const auto shared = common.find(button);
    if (shared != common.end())
        return shared->second;
    if ((family == "xbox" || family == "deck") && button == "VIEW")
        return "View";
    if ((family == "xbox" || family == "deck") && button == "MENU")
        return "Menu";
    if (button == "L3")
        return family == "xbox" ? "LS" : "L3";
    if (button == "R3")
        return family == "xbox" ? "RS" : "R3";
    return button;
}
enum class FaceGlyph { None, Cross, Circle, Square, Triangle };
inline FaceGlyph faceGlyph(const std::string& Token) {
    if(Token=="✕")return FaceGlyph::Cross;
    if(Token=="○")return FaceGlyph::Circle;
    if(Token=="□")return FaceGlyph::Square;
    if(Token=="△")return FaceGlyph::Triangle;
    return FaceGlyph::None;
}
struct BindingPresentation {
    std::string primary,token;
    std::vector<std::string> secondary;
};
inline BindingPresentation bindingPresentation(const Bindings& Map,const std::string& Action,const std::string& Family) {
    BindingPresentation P;P.primary=buttonOf(Map,Action);
    if(P.primary.empty())return P;
    P.token=label(P.primary,Family);
    for(const char* Button:buttons()) {
        const auto I=Map.find(Button);
        if(Button!=P.primary && I!=Map.end() && I->second==Action)P.secondary.emplace_back(Button);
    }
    return P;
}

// PadInput._input: an actual initial key press takes ownership from a pad, including over a menu.
inline bool keyboardTakesOver(bool pressed, bool repeat, bool bridge)
{
    return pressed && !repeat && !bridge;
}

enum class Route
{
    Ui,
    Field,
    Wheel,
    Capture
};
enum class Phase
{
    Down,
    Up,
    Tap,
    Hold,
    Repeat
};
struct Event
{
    std::string action;
    Phase phase;
    Route route;
    uint64_t token = 0;
    bool cancelled = false, doubled = false;
};
struct Held
{
    double pressed = 0, repeat = RepeatDelay;
    bool hold = false;
    Route route = Route::Ui;
    uint64_t token = 0;
};
// An owned neutral sample or release is accepted but does not take control from the mouse.
struct InputResult {
    bool accepted = false, activated = false;
    operator bool() const { return accepted; }
};

inline bool significantAxis(int index, double value, const Config& config)
{
    return index >= 0 && index < 6 && std::isfinite(value) &&
           std::abs(value) >= std::max(deadzone(config.movementDeadzone), .3) &&
           (index < 4 || value >= TriggerOn);
}

class State
{
  public:
    Config config;
    Bindings bindings = defaults();
    int device = -1;
    bool driving = false;
    Vec axes[2];
    bool triggers[2] = {false, false};
    std::map<std::string, Held> held;
    std::map<std::string, double> lastTap;
    std::vector<Event> events;
    double mouseRun = 0, ignoreMouseUntil = 0;
    bool down(const std::string &action) const
    {
        return held.count(action) > 0;
    }
    void clear(bool cancelled = true)
    {
        const auto copy = held;
        held.clear();
        for (const auto &row : copy)
            events.push_back({row.first, Phase::Up, row.second.route, row.second.token, cancelled, false});
        axes[0] = axes[1] = {};
        triggers[0] = triggers[1] = false;
    }
    void deactivate()
    {
        clear(true);
        driving = false;
        mouseRun = 0;
    }
    // A different connected pad does not keep the owning device alive.
    // Simulation has no platform connection and must remain explicit.
    bool ownerConnection(bool OwnerConnected,bool Simulated)
    {
        if(device>=0 && !Simulated && !OwnerConnected){disconnect(device);return false;}
        return true;
    }
    void disconnect(int id)
    {
        if (id == device)
        {
            deactivate();
            device = -1;
        }
    }
    bool owns(int id, bool significant)
    {
        if (id == device)
            return true;
        if (!significant)
            return false;
        clear(true);
        device = id;
        return true;
    }
    InputResult active()
    {
        driving = true;
        mouseRun = 0;
        return {true, true};
    }
    void press(const std::string &action, double now, Route route, uint64_t token)
    {
        if (action.empty() || held.count(action))
            return;
        held[action] = {now, RepeatDelay, false, route, token};
        events.push_back({action, Phase::Down, route, token});
    }
    void release(const std::string &action, double now)
    {
        const auto i = held.find(action);
        if (i == held.end())
            return;
        const auto h = i->second;
        held.erase(i);
        events.push_back({action, Phase::Up, h.route, h.token});
        if (now - h.pressed < HoldSeconds && !h.hold)
        {
            const auto old = lastTap.find(action);
            const bool doubled = old != lastTap.end() && now - old->second < DoubleSeconds;
            lastTap[action] = doubled ? -100000 : now;
            events.push_back({action, Phase::Tap, h.route, h.token, false, doubled});
        }
    }
    InputResult button(int id, const std::string &button, bool pressed, double now, Route route, uint64_t token = 0)
    {
        if (!config.enabled)
        {
            deactivate();
            return {};
        }
        if (!owns(id, pressed))
            return {};
        const std::string action = button == "UP"           ? "up"
                                   : button == "DOWN"       ? "down"
                                   : button == "LEFT"       ? "left"
                                   : button == "RIGHT"      ? "right"
                                   : bindings.count(button) ? bindings[button]
                                                            : "";
        if (pressed)
            press(action, now, route, token);
        else
            release(action, now);
        return pressed ? active() : InputResult{true, false};
    }
    InputResult axis(int id, int index, double value, double now, Route route, uint64_t token = 0)
    {
        if (index < 0 || index > 5 || !std::isfinite(value) || !config.enabled)
        {
            if (!config.enabled)
                deactivate();
            return {};
        }
        const bool trigger = index >= 4;
        const bool significant = significantAxis(index, value, config);
        if (!owns(id, significant))
            return {};
        if (trigger)
        {
            const int t = index - 4;
            const double v = std::max(0., value);
            if (!triggers[t] && v >= TriggerOn)
            {
                triggers[t] = true;
                press(bindings.count(t ? "RT" : "LT") ? bindings[t ? "RT" : "LT"] : "", now, route, token);
                return active();
            }
            else if (triggers[t] && v <= TriggerOff)
            {
                triggers[t] = false;
                release(bindings.count(t ? "RT" : "LT") ? bindings[t ? "RT" : "LT"] : "", now);
            }
        }
        else
        {
            if (index == 0)
                axes[0].x = value;
            if (index == 1)
                axes[0].y = value;
            if (index == 2)
                axes[1].x = value;
            if (index == 3)
                axes[1].y = value;
            if (significant)
                return active();
        }
        return {true, false};
    }
    void tick(double now, double realSeconds)
    {
        if (!config.enabled)
        {
            deactivate();
            return;
        }
        for (auto &row : held)
        {
            auto &h = row.second;
            if (!h.hold && now - h.pressed >= HoldSeconds)
            {
                h.hold = true;
                events.push_back({row.first, Phase::Hold, h.route, h.token});
            }
            if (row.first == "up" || row.first == "down" || row.first == "left" || row.first == "right")
            {
                h.repeat -= realSeconds;
                if (h.repeat <= 0)
                {
                    h.repeat = RepeatSeconds;
                    events.push_back({row.first, Phase::Repeat, h.route, h.token});
                }
            }
        }
    }
    void mouse(double x, double y, double now)
    {
        if (driving && now >= ignoreMouseUntil)
        {
            mouseRun += std::hypot(x, y);
            if (mouseRun >= 40)
                deactivate();
        }
    }
    Vec movement() const
    {
        return stick(axes[0], axes[1], true, config);
    }
    Vec aiming() const
    {
        return stick(axes[0], axes[1], false, config, deadzone(config.aimDeadzone));
    }
    std::vector<Event> take()
    {
        auto out = std::move(events);
        events.clear();
        return out;
    }
};
// PadUI._snap: the next snap target. `dir` 0 none, 1 up, 2 down, 3 left, 4 right (screen y down). With no current
// target, or no direction, the target nearest `from` (the pointer, else the view centre); a direction searches
// within +-60 degrees of it, then +-89, the nearest by distance along it plus twice the sideways offset, from the
// current target's centre. Returns the index, the current one when nothing lies that way, -1 without targets.
struct SnapRect { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; };
inline int snap(const std::vector<SnapRect>& targets, int current, int dir, float fromX, float fromY) {
    if (targets.empty()) return -1;
    const auto cx = [&](int i) { return (targets[size_t(i)].x0 + targets[size_t(i)].x1) * 0.5f; };
    const auto cy = [&](int i) { return (targets[size_t(i)].y0 + targets[size_t(i)].y1) * 0.5f; };
    const bool have = current >= 0 && current < int(targets.size());
    if (!have || dir == 0) {
        if (have) return current;
        int best = -1;
        float bd = 1e30f;
        for (int i = 0; i < int(targets.size()); ++i) {
            const float d = std::hypot(cx(i) - fromX, cy(i) - fromY);
            if (d < bd) { bd = d; best = i; }
        }
        return best;
    }
    static const float DX[5] = {0, 0, 0, -1, 1}, DY[5] = {0, -1, 1, 0, 0};
    const float dx = DX[std::clamp(dir, 0, 4)], dy = DY[std::clamp(dir, 0, 4)];
    const float ox = cx(current), oy = cy(current);
    for (const float cone : {60.0f, 89.0f}) {
        int best = -1;
        float bs = 1e30f;
        for (int i = 0; i < int(targets.size()); ++i) {
            if (i == current) continue;
            const float offX = cx(i) - ox, offY = cy(i) - oy;
            const float len = std::hypot(offX, offY);
            if (len < 1.0f) continue;
            const float along = offX * dx + offY * dy;
            if (along <= 0.0f) continue;
            const float angle = std::acos(std::clamp(along / len, -1.0f, 1.0f)) * 57.29577951f;
            if (angle > cone) continue;
            const float score = along + 2.0f * std::fabs(offX * dy - offY * dx);
            if (score < bs) { bs = score; best = i; }
        }
        if (best >= 0) return best;
    }
    return current;
}
// PadField's soft target (game/pad_field.gd _candidates, _update_target). The pending order shapes who counts:
// nothing pending (A acts: attack an enemy, talk, loot, revive, use), Use/Steal, Follow, or a spell (offensive or
// friendly). Scores are metres, lower first; the stick's direction adds up to 8 m for a unit behind.
struct TargetContext {
    bool village = false;            // Session.shop_available: talking, no fights
    double radius = 4.0;             // 4 + pad_target_radius, 80 in a village
    bool pendNone = true, pendScience = false, pendFollow = false, offensive = false, friendly = false;
};
struct UnitCandidate {
    double dist = 0;
    bool hasDir = false;
    double dirDot = 1;               // the stick's ground direction . the direction to the unit
    bool dead = false, enemy = false, canTalk = false;
    bool otherPlayer = false;        // a living unit another player controls
    bool mine = false, selected = false;
    bool lootOrRevive = false;       // Session.lootable or Game.revive_target
    bool pendingTargetOk = false;    // Game.pending_target(o) is not empty
};
inline constexpr double NoCandidate = 1e30;
// The candidate's score, NoCandidate when it is no target; `anyEnemy` set when it is a living enemy.
inline double unitTargetScore(const TargetContext& c, const UnitCandidate& o, bool& anyEnemy) {
    if (o.dist > c.radius) return NoCandidate;
    double score = o.dist;
    const bool enemy = !o.dead && o.enemy;
    if (c.pendNone && !o.dead && !enemy && !o.canTalk) return NoCandidate;
    if (c.friendly && (enemy || !o.pendingTargetOk)) return NoCandidate;
    if (!o.dead && o.otherPlayer && !(c.friendly || c.pendFollow)) return NoCandidate;
    if (o.dead) {
        if (!c.pendNone || !o.lootOrRevive) return NoCandidate;
        score += 1.5;
    } else if (o.mine) {
        if (c.village && c.pendNone && o.canTalk) score -= 1.0;
        else if (c.pendScience || c.pendNone || (c.offensive && !c.pendFollow)) return NoCandidate;
        if (o.selected && c.pendFollow) return NoCandidate;
        if (c.friendly) score -= 2.0;
    } else if (enemy) {
        anyEnemy = true;
        score -= c.friendly ? -2.0 : 3.0;
    } else if (c.village && c.pendNone && o.canTalk) {
        score -= 3.0;
    }
    if (o.hasDir) score += (1.0 - o.dirDot) * 4.0;
    return score;
}
// The leader itself (pad_field.gd:373-375): first of all (-100) while a friendly spell or belt item is picked that may
// target it (Game.pending_target(u)); otherwise never a target (CL-439).
inline constexpr double LeaderFirst = -100.0;
inline double leaderTargetScore(const TargetContext& c, bool pendingTargetOk) {
    return c.friendly && !c.pendFollow && pendingTargetOk ? LeaderFirst : NoCandidate;
}
// A usable object (chest, lever) as a target: only with nothing pending or Use/Steal; after an enemy, 2 m later.
inline double leverTargetScore(const TargetContext& c, double dist, bool anyEnemy, bool hasDir, double dirDot) {
    if (!(c.pendNone || c.pendScience) || dist > c.radius) return NoCandidate;
    double score = dist + 0.5 + (anyEnemy ? 2.0 : 0.0);
    if (hasDir) score += (1.0 - dirDot) * 4.0;
    return score;
}
// _update_target: the best score, but the current target stays while the player chose it on the D-pad (4 s) or it
// is within 2 m of the best. -1 without candidates.
inline int chooseTarget(const std::vector<double>& scores, int current, bool manual) {
    int best = -1;
    for (int i = 0; i < int(scores.size()); ++i)
        if (scores[size_t(i)] < NoCandidate && (best < 0 || scores[size_t(i)] < scores[size_t(best)])) best = i;
    if (current >= 0 && current < int(scores.size()) && scores[size_t(current)] < NoCandidate
        && (manual || scores[size_t(current)] <= scores[size_t(best)] + 2.0))
        return current;
    return best;
}
// cycle_target: the next candidate by screen x (`order` the candidates sorted left to right).
inline int cycleTarget(int count, int currentInOrder, int step) {
    if (count <= 0) return -1;
    if (currentInOrder < 0) return step > 0 ? 0 : count - 1;
    return ((currentInOrder + step) % count + count) % count;
}
// PadField.cancel (B), one step per press on every co-op seat: a pending target choice or aim first, then
// an open examination, and only then the living selection stops.
enum class CancelStep { Target, Examine, Stop };
inline CancelStep cancelStep(bool pendingTarget, bool examining) {
    if (pendingTarget) return CancelStep::Target;
    return examining ? CancelStep::Examine : CancelStep::Stop;
}
// WorldLabels (L3 held, PadField.world_info): what lies within WorldLabelRange m of a party member is named.
inline constexpr float WorldLabelRange = 30.0f;
// A label's screen rectangle (top-left x, y, w, h) and its squared distance to the screen's middle.
struct LabelBox { float x = 0, y = 0, w = 0, h = 0, d2 = 0; int index = -1; };
// WorldLabels._draw: the nearest to the screen's middle first keep their place; one that would overlap a placed
// label (grown 1 px) rises just above it, up to six tries. Returns them in drawing order.
inline std::vector<LabelBox> placeLabels(std::vector<LabelBox> items)
{
    std::stable_sort(items.begin(), items.end(), [](const LabelBox &a, const LabelBox &b) { return a.d2 < b.d2; });
    std::vector<LabelBox> placed;
    for (LabelBox r : items)
    {
        for (int tries = 0; tries < 6; ++tries)
        {
            bool hit = false;
            for (const LabelBox &q : placed)
            {
                const bool overlap = r.x < q.x + q.w + 1.0f && r.x + r.w > q.x - 1.0f && r.y < q.y + q.h + 1.0f && r.y + r.h > q.y - 1.0f;
                if (overlap)
                {
                    r.y = q.y - r.h - 1.0f;
                    hit = true;
                }
            }
            if (!hit) break;
        }
        placed.push_back(r);
    }
    return placed;
}
// PadField._page (pad_field.gd:42): the page each wheel had when it closed, kept on the field; a new opening shows
// it again (:947, :956) and only a page turn changes it (:1227, :1256-1259). Other wheels open on page 0.
struct WheelPages { int actions = 0, items = 0, system = 0; };
inline int wheelPage(const WheelPages& p, const std::string& opener) {
	return opener == "actions" ? p.actions : opener == "items" ? p.items : opener == "system" ? p.system : 0;
}
inline void keepWheelPage(WheelPages& p, const std::string& opener, int page) {
	if (opener == "actions") p.actions = page;
	else if (opener == "items") p.items = page;
	else if (opener == "system") p.system = page;
}
// PadField._rumble_poll's level-up (pad_field.gd:1398-1401): a short weak pulse when the leader's level rises; -1 is
// no level seen yet. The port keeps the poll per leader (a new leader starts at its own level, as the damage poll).
struct Pulse { float weak = 0, strong = 0, seconds = 0; };
inline Pulse levelRumble(int lastLevel, int level) {
	return lastLevel >= 0 && level > lastLevel ? Pulse{0.4f, 0.0f, 0.1f} : Pulse{};
}
// PadField._wheel_action (pad_field.gd:1214-1246): what a button does while a pad wheel is open. `kind` is the open
// wheel's opener; `confirmUp` the opener's release after a flick with an entry chosen. The port reads cancel and
// interact on their tap (the field's own phases), Godot on the press.
enum class WheelButton { Ignore, Cycle, Turn, Reopen, Close, Confirm, CloseMenu };
// PadField._on_action's press- and hold-timed field buttons (pad_field.gd:622-628, 690-691): A held gives the forced
// attack with or without LT; B cancels on the press, LT + B only toggles the minimap; Menu opens on the press.
enum class FieldPress { None, Forced, Cancel, Minimap, Menu };
inline FieldPress fieldPress(const std::string& action, Phase phase, bool mod) {
	if (phase == Phase::Hold && action == "interact") return FieldPress::Forced;
	if (phase == Phase::Down && action == "cancel") return mod ? FieldPress::Minimap : FieldPress::Cancel;
	if (phase == Phase::Down && action == "menu") return FieldPress::Menu;
	return FieldPress::None;
}
inline WheelButton wheelButton(const std::string& kind, const std::string& action, Phase phase, bool confirmUp = false) {
	const bool down = phase == Phase::Down;
	if ((down || phase == Phase::Repeat) && (action == "up" || action == "down" || action == "left" || action == "right"))
		return WheelButton::Cycle;
	// A and B act on the press, as the field's B does (PAR-cb7b965: before, on a short release, so a long press did not).
	if (down && action == "interact") return WheelButton::Confirm;
	if (down && action == "cancel") return WheelButton::Close;
	if (down && (action == "actions" || action == "items"))
		// LB / RB: the action wheels' and the system wheel's pages; any other wheel gives way to that kind's wheel.
		return kind == "actions" || kind == "items" || kind == "system" ? WheelButton::Turn : WheelButton::Reopen;
	if (phase == Phase::Up && action == kind && confirmUp) return WheelButton::Confirm;
	if (phase == Phase::Tap && action == "gait" && kind == "gait") return WheelButton::Close;  // L3 again, no flick
	if (down && action == "system" && kind == "system") return WheelButton::Close;
	if (down && action == "menu") return WheelButton::CloseMenu;  // close_wheel(); hud.toggle_menu()
	return WheelButton::Ignore;
}

} // namespace ei::pad
