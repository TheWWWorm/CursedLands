#pragma once
// Engine-neutral policy/state of ui/enemy_bars.gd. World distances use metres;
// screen geometry uses pixels. The adapter supplies actual visibility, input
// device, combat relationships and rendered head bounds without changing them.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace ei::enemybars {
constexpr double Range = 25.0, FadeSeconds = 0.25, HealthSeconds = 0.12;
constexpr std::size_t Maximum = 12;
enum Mode { Off, Auto, Always };
inline bool shows(int mode, bool pad, bool touch) { return mode == Always || (mode == Auto && (pad || touch)); }
// PadInput / TouchInput input ownership. Ignore bridge/compatibility events;
// touch keeps its independent enabled flag until a real mouse moves40px after
// the1s compatibility-event grace period (or a pad takes ownership).
struct InputUse {
    bool pad = false, touch = false, pinnedTouch = false;
    double padMouse = 0, touchMouse = 0, lastTouch = -100000, ignoreMouseUntil = 0;
    void gamepad() { pad = true; touch = false; padMouse = 0; }
    void touching(double now) { pad = false; touch = true; lastTouch = now; touchMouse = 0; }
    void key(bool pressed = true, bool repeat = false, bool bridge = false) { if (pressed && !repeat && !bridge) pad = false; }
    void mouse(double x, double y, double now, bool emulated = false) {
        if (emulated) return;
        const double length = std::hypot(x,y);
        if (pad && now >= ignoreMouseUntil) { padMouse += length; if (padMouse >= 40) pad = false; }
        if (touch && !pinnedTouch && now-lastTouch >= 1) {
            touchMouse += length;
            if (touchMouse >= 40) { touch = false; touchMouse = 0; }
        }
    }
};
struct Context {
    int mode = Always;
    bool pad = false, touch = false, direct = false;
    bool session = true, world = true, village = false, loading = false;
    bool remoteLoading = false, zoneHolding = false, movie = false;
};
inline bool active(const Context& c) {
    return c.session && c.world && (shows(c.mode, c.pad, c.touch) || c.direct)
        && !c.village && !c.loading && !c.remoteLoading && !c.zoneHolding && !c.movie;
}
struct Point { double x = 0, y = 0; };
inline double distanceSquared(Point a, Point b) { return (a.x-b.x)*(a.x-b.x)+(a.y-b.y)*(a.y-b.y); }
using Id = std::int64_t;
using Identity = std::uint64_t;  // a live-instance serial, not an authored unit ID
struct Unit {
    Id id = -1;
    Identity instance = 0;
    Point position;
    double hp = 1, maxHp = 1;
    int controller = -1;
    bool dead = false, hidden = false, visible = true, model = true;
    bool enemyToParty = false, partyEnemyTo = false, fighting = false, directLeader = false;
    // Its bar would land on the screen (the adapter's projection of its anchor; drawable's front and clip rule).
    bool inView = true;
};
struct View {
    bool party = true, direct = false, firstPerson = false;
    std::optional<Point> focus;
    std::vector<Point> selected;
};
struct Entry { Unit unit; double targetAlpha = 0, distance = 0; };
inline std::vector<Entry> entries(const View& v, const std::vector<Unit>& units) {
    std::vector<Entry> out;
    if (!v.party) return out;
    for (const Unit& u : units) {
        if (u.dead || u.hidden || !u.visible || !u.model || u.maxHp <= 0 || (!v.direct && u.controller >= 0)) continue;
        if (v.direct && v.firstPerson && u.directLeader) continue;
        if (!v.direct && !(u.enemyToParty || u.partyEnemyTo)) continue;
        bool close = v.focus && distanceSquared(*v.focus, u.position) < Range*Range;
        for (Point p : v.selected) close = close || distanceSquared(p, u.position) < Range*Range;
        if (!close) continue;
        out.push_back({u, (u.hp < u.maxHp-0.01 || u.fighting) ? 1.0 : 0.0,
            v.focus ? distanceSquared(u.position, *v.focus) : 0.0});
    }
    // Godot only specifies this pair of keys; stable input order breaks ties.
    std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        return a.targetAlpha != b.targetAlpha ? a.targetAlpha > b.targetAlpha : a.distance < b.distance;
    });
    if (!v.direct && out.size() > Maximum) {
        // AUD-5a5df2f: the twelve slots go to bars that can be drawn first (before: the nearest twelve, off screen or
        // not, so a crowd just past the screen's edge left a visible enemy without its bar). Order kept within each.
        std::stable_partition(out.begin(), out.end(), [](const Entry& e) { return e.unit.inView; });
        out.resize(Maximum);
    }
    return out;
}

// GameUnit.combat_target_id: an issued order, committed hit, or paid cast has
// a relationship; a stale target/alert flag does not. Remote snapshots own theirs.
struct Target { Id id = -1; bool valid = false, unit = true, dead = false; };
enum class OrderKind { Other, Attack, Cast };
struct Order { bool present = false; OrderKind kind = OrderKind::Other; Target target; };
struct Relationship {
    bool world = true, authority = true, dead = false;
    Id remote = -1;
    Target pendingHit, paidCast;
    Order current;
    std::vector<Order> queued;
    double time = 0, castUntil = 0;
};
inline Id combatTarget(const Relationship& r) {
    if (r.world && !r.authority) return r.remote;
    if (r.dead) return -1;
    Target victim = r.pendingHit;
    if (!victim.valid) {
        const Order& order = r.current.present || r.queued.empty() ? r.current : r.queued.front();
        victim = order.kind == OrderKind::Attack || order.kind == OrderKind::Cast ? order.target : Target{};
    }
    if (!victim.valid && r.paidCast.valid && r.world && r.time < r.castUntil) victim = r.paidCast;
    return victim.valid && victim.unit && !victim.dead ? victim.id : -1;
}
struct Aim {
    bool direct = false, usable = false, pointerReleased = false, actor = true;
    bool fire = false, attackAction = false, castAction = false;
};
inline bool wantsAimedTarget(const Aim& a) {
    return a.direct && a.usable && !a.pointerReleased && a.actor && (a.fire || a.attackAction || a.castAction);
}
struct PartyLink {
    Id id = -1, target = -1;
    bool enemyToUnit = false, unitEnemyTo = false;
};
inline bool engaged(Id unit, Id unitTarget, const std::vector<PartyLink>& party, Id aimed = -1) {
    if (unit < 0) return false;
    for (const PartyLink& ally : party)
        if ((ally.enemyToUnit || ally.unitEnemyTo) && (unit == aimed || ally.target == unit || (unitTarget >= 0 && unitTarget == ally.id))) return true;
    return false;
}
// enemy_bars.gd fighting: some own unit is the unit's enemy, or the unit its (w.is_enemy either way).
inline bool hostileToParty(const std::vector<PartyLink>& party) {
    for (const PartyLink& ally : party)
        if (ally.enemyToUnit || ally.unitEnemyTo) return true;
    return false;
}
// enemy_bars.gd fighting on every peer (CL-651): fighting one of the player's units (engaged without an aim), or the
// unit the seat's direct leader aims at while it fires, attacks or casts, when the party is hostile to it either way.
// engaged(unit, target, party, aimed) == fighting(engaged(unit, target, party), unit == aimed, hostileToParty(party)).
inline bool fighting(bool engagedUnaimed, bool aimed, bool partyHostile) { return engagedUnaimed || (aimed && partyHostile); }
inline double fraction(const Unit& u) { return std::clamp(u.hp / std::max(u.maxHp, 0.01), 0.0, 1.0); }
inline bool approximately(double a, double b) { return std::abs(a-b) < std::max(0.00001, std::abs(a)*0.00001); }
struct Health { Identity instance = 0; double value = 0, from = 0, target = 0, elapsed = HealthSeconds; };
struct State {
    Identity world = 0;
    std::map<Id, double> alpha;
    std::vector<Id> alphaOrder;  // Godot Dictionary's insertion order is also its paint order.
    std::map<Id, Health> health;
    std::map<Id, Entry> units;
    void eraseAlpha(Id id) { alpha.erase(id); alphaOrder.erase(std::remove(alphaOrder.begin(),alphaOrder.end(),id),alphaOrder.end()); }
    void clear() { alpha.clear(); alphaOrder.clear(); health.clear(); units.clear(); }
    void setWorld(Identity identity) { if (world != identity) { world = identity; clear(); } }
    void step(const std::vector<Entry>& wanted, double dt, bool on = true) {
        if (!on) { clear(); return; }
        std::map<Id, Entry> want;
        std::vector<Id> order;
        for (const Entry& e : wanted) {
            if (!want.count(e.unit.id)) order.push_back(e.unit.id);
            want[e.unit.id] = e;
        }
        const double rate = std::max(0.0, dt)/FadeSeconds;
        for (auto it = alpha.begin(); it != alpha.end();) {
            if (!want.count(it->first)) {
                it->second -= rate;
                if (it->second <= 0) {
                    const Id id = it->first;
                    health.erase(id); it = alpha.erase(it);
                    alphaOrder.erase(std::remove(alphaOrder.begin(),alphaOrder.end(),id),alphaOrder.end());
                    continue;
                }
            }
            ++it;
        }
        // A unit that left the candidates with no bar fading takes its health row with it, as a faded bar does
        // (AUD-7161977: a candidate whose bar never showed kept its row, so a return eased from the old health).
        for (auto h = health.begin(); h != health.end();)
            h = !want.count(h->first) && !alpha.count(h->first) ? health.erase(h) : std::next(h);
        for (Id id : order) {
            const Entry& e = want.at(id);
            const double f = fraction(e.unit);
            auto h = health.find(id);
            if (h == health.end() || h->second.instance != e.unit.instance) {
                health[id] = {e.unit.instance, f, f, f, HealthSeconds};
                eraseAlpha(id);
            }
            Health& value = health[id];
            if (!approximately(value.target, f)) { value.from = value.value; value.target = f; value.elapsed = 0; }
            value.elapsed = std::min(HealthSeconds, value.elapsed + std::max(0.0, dt));
            value.value = value.from + (value.target-value.from)*(value.elapsed/HealthSeconds);
            const double a = alpha.count(id) ? alpha.at(id) : 0, target = e.targetAlpha;
            const double next = a < target ? std::min(a+rate, target) : std::max(a-rate, target);
            if (next > 0) {
                if (!alpha.count(id)) alphaOrder.push_back(id);
                alpha[id] = next;
            } else eraseAlpha(id);
        }
        units = std::move(want);
    }
    double healthFraction(const Unit& u) const {
        const auto it = health.find(u.id);
        return it != health.end() && it->second.instance == u.instance ? it->second.value : fraction(u);
    }
};

struct Rect { double x = 0, y = 0, w = 0, h = 0; };
constexpr Rect FrameUv{59,119,60,5}, FillUv{64,154,100,5};
inline double scale(double width, double height) { return std::max(0.8,0.7*std::min(width/800,height/600)); }
inline double stackPixels(double width, double height) { return 18*scale(width,height); }
// pad_prompts.gd _draw: the pad target's cursor, a 26 k square 4 k above the head point (k = height / 600), the
// head of a unit lifted over its HP bar first (head.y -= stack_px) so the two share the head anchor and never
// overlap (AUD-f04611e). nameY: the name's line, 32 k above the same point.
struct PadMarkRect { double x = 0, y = 0, w = 0, h = 0, nameY = 0; };
inline PadMarkRect padCursorRect(Point head, bool unit, double width, double height) {
    const double k = height/600, y = head.y - (unit ? stackPixels(width,height) : 0), s = 26*k;
    return {head.x - s*0.5, y - s - 4*k, s, s, y - 32*k};
}
struct Geometry { Rect frame, fill, source; };
inline Geometry geometry(Point top, double hpFraction, double width, double height) {
    const double k = scale(width,height), f = std::clamp(hpFraction,0.0,1.0);
    const Rect frame{top.x-30*k,top.y-15*k,60*k,5*k};
    return {frame,{frame.x+5*k,frame.y,50*f*k,5*k},{FillUv.x,FillUv.y,100*f,FillUv.h}};
}
inline bool onScreen(const Rect& r, double width, double height) {
    return !(r.x+r.w < 0 || r.x > width || r.y+r.h < 0 || r.y > height);
}
inline bool drawable(const Unit& u, double alpha, bool inFront, const Rect& r, double width, double height) {
    return alpha > 0 && !u.dead && !u.hidden && u.visible && u.model && inFront && onScreen(r,width,height);
}
// Supply the top of every visible rendered mesh under the head (including
// welded source geometry); inspect the full figure only when no head exists.
inline bool headDescendant(const std::vector<int>& parents, int part, int head) {
    if (head < 0 || head >= int(parents.size())) return false;
    for (std::size_t steps = 0; part >= 0 && part < int(parents.size()) && steps < parents.size(); ++steps) {
        if (part == head) return true;
        part = parents[std::size_t(part)];
    }
    return false;
}
inline double headTop(double unitHeight, double halfHeight, bool hasHead,
        const std::vector<double>& headMeshTops, const std::vector<double>& figureMeshTops) {
    const auto& tops = hasHead ? headMeshTops : figureMeshTops;
    return tops.empty() ? halfHeight*2 : *std::max_element(tops.begin(),tops.end())-unitHeight;
}
struct HeadTopCache {
    struct Sample { Identity frame = 0, model = 0; double height = 0; };
    std::map<Identity, Sample> samples;
    template<class Measure> double get(Identity instance, Identity frame, Identity model, Measure measure) {
        const auto it = samples.find(instance);
        if (it != samples.end() && it->second.frame == frame && it->second.model == model) return it->second.height;
        const double height = measure();
        if (samples.size() > 512) samples.clear();
        samples[instance] = {frame,model,height};
        return height;
    }
};
}  // namespace ei::enemybars
