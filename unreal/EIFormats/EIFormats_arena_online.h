#pragma once
// Online autochess: the host's rules on top of ei::arena::Tournament
// (game/arena_online_game.gd, arena_online_session.gd, arena_online_view.gd,
// arena_online_tournament.gd). A single host simulates; each player sends intents
// and receives a locally oriented projection. Unreal cannot join Godot: the wire
// carries JSON text in length-prefixed frames, not Godot's var_to_bytes.
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "EIFormats_arena.h"
#include "EIFormats_netmenu.h"

namespace ei::arena::online {

constexpr int Port = 27016, Seats = 9, ViewBudget = 8, CommandBudget = 30;
constexpr int Protocol = 1016;  // a fighter's row carries its magic and the frame the host's clock, and the events its spell lights (CL-980, CL-983, CL-984). 1015: this engine's wire; Godot's is 5. 1014: 2.2.1 keeps the older stable release apart. 1013: 2.2.0 keeps the older stable release apart. 1012: a guest says it has entered the match (CL-579). 1011: the stable 2.0.0 keeps the previews apart. 1009: the fx event carries its whole recipe (CL-327). 1010: every round start auto-arranges (CL-491)
// ArenaOnlineSession.join: Session.parse_address(address, PORT). A typed port is kept, 27015 included; only a bare
// host takes the autochess port (AUD-c20e20c: every 27015 became 27016).
inline netmenu::Address joinAddress(const std::string& raw) { return netmenu::parseAddress(raw, Port); }
constexpr size_t MaxToClient = 1048576, MaxToHost = 4096;
constexpr double HelloTimeout = 15, SilenceTimeout = 15;
// CL-579: online autochess timed out while a seat loaded the match. A seat's silence clocks skip the time it could not
// run itself (a frame over StallGap, as a load holds the game thread), and until the other seat has spoken since this
// one entered the match (it may still be loading), the limit is LoadTimeout instead of SilenceTimeout.
constexpr double StallGap = 1.0, LoadTimeout = 120;
inline double silenceLimit(bool heardSinceEntering) { return heardSinceEntering ? SilenceTimeout : LoadTimeout; }
// The time this seat could not run since its last tick (0 for an ordinary frame); the clocks move on by it.
struct StallClock {
    double last = -1;
    double held(double now) {
        const double gap = last >= 0 && now - last > StallGap ? now - last : 0;
        last = now;
        return gap;
    }
};

struct Member { int seat = 0; std::string name, commander; bool ready = false; };

// ArenaOnlineSession._from_client: the first answer to a hello, "" admits.
struct Hello { int protocol = 0; std::string version, hash, name, commander, content, password; bool expansion = false; };
struct Room { std::string version, hash, content, password; bool expansion = false, started = false; int members = 0; };
inline std::string refusal(const Hello& h, const Room& r) {
    // AUD-f9f0b42: an empty fingerprint is a failed manifest, never a match (two empty ones compared equal).
    if (h.protocol != Protocol || h.version != r.version || h.hash.empty() || r.hash.empty() || h.hash != r.hash)
        return "Online autochess requires the same game version and original game data.";
    if (h.expansion != r.expansion || h.content != r.content)
        return "Choose the same autochess mode. LiA autochess requires matching Lost in Astral data on every player.";
    if (r.started) return "This online game has already started.";
    if (r.members >= Seats) return "This online game is full.";
    if (h.password != r.password.substr(0, 64)) return "Incorrect password.";
    return {};
}
// The lowest free seat.
inline int nextSeat(const std::vector<int>& taken) {
    int seat = 0;
    while (std::find(taken.begin(), taken.end(), seat) != taken.end()) ++seat;
    return seat;
}
// A per-second allowance (_budgets, _view_budgets).
struct Budget {
    double at = -1e30; int count = 0;
    bool take(double now, int limit) {
        if (now - at >= 1) { at = now; count = 0; }
        ++count;
        return count <= limit;
    }
};
// The two views a seat has: itself first, the others in seat order (ArenaOnlineView.seats).
inline std::vector<int> seatOrder(int seat) {
    std::vector<int> out{seat};
    for (int p = 0; p < Seats; ++p) if (p != seat) out.push_back(p);
    return out;
}
inline int localOf(int seat, int serverSeat) {
    const auto order = seatOrder(seat);
    return int(std::find(order.begin(), order.end(), serverSeat) - order.begin());
}
// A board's flying weapon missiles for a guest (presentation only), board-local metres; at most 16 (AUD-0b0bdbe).
constexpr int MaxMissiles = 16;
struct MissilePose { int64_t id = 0; bool direct = false; double x = 0, y = 0, z = 0, pitch = 0, yaw = 0, roll = 0; };
inline Value encodeMissiles(std::vector<MissilePose> poses) {
    std::sort(poses.begin(), poses.end(), [](const MissilePose& a, const MissilePose& b) { return a.id < b.id; });
    if (poses.size() > size_t(MaxMissiles)) poses.resize(MaxMissiles);
    Value::Array out;
    for (const auto& p : poses) out.push_back(Value::Array{p.id, p.direct, p.x, p.y, p.z, p.pitch, p.yaw, p.roll});
    return out;
}
// All or nothing, like EICoopProjectileVisuals::Decode: ascending ids, finite, on the board.
inline bool decodeMissiles(const Value& v, std::vector<MissilePose>& out) {
    out.clear();
    if (!v.isArray()) return v.empty();  // an older host, or no missiles
    if (v.array().size() > size_t(MaxMissiles)) return false;
    int64_t previous = 0;
    for (const Value& r : v.array()) {
        if (!r.isArray() || r.array().size() != 8 || !r.array()[1].isBool()) { out.clear(); return false; }
        const auto& a = r.array();
        for (size_t i = 2; i < 8; ++i) if (!a[i].isNumber()) { out.clear(); return false; }
        MissilePose p{a[0].integer(), a[1].boolean(), a[2].number(), a[3].number(), a[4].number(), a[5].number(), a[6].number(), a[7].number()};
        const bool ok = p.id > previous && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && p.x >= -8 && p.x <= 72 && p.y >= -8 && p.y <= 72
            && std::abs(p.z) <= 1e6 && std::abs(p.pitch) <= 360 && std::abs(p.yaw) <= 360 && std::abs(p.roll) <= 360;
        if (!ok) { out.clear(); return false; }
        out.push_back(p); previous = p.id;
    }
    return true;
}
// ArenaOnlineGame.events / ArenaPveMatch.apply_effects: everything the host's fight showed besides poses, captured
// where it is made (each particle effect and its later changes, each sound and spell loop, each bolt, each blood
// mark) and replayed on a guest through the same calls (AUD-0b0bdbe). x and y are board-local metres, z EI metres.
// A frame carries at most 512; a guest's own copies of these are off during an online fight.
constexpr int MaxFightEvents = 512;
constexpr int64_t SpawnKeyBase = 1000000;  // row keys of fighters spawned during the fight (echoes, summons)
struct FightEvent {
    std::string kind;   // num fx fxo snd loop loopo bolt bolto light lighto mark
    int64_t id = 0;     // the host's effect, loop or bolt
    int team = -1;      // the fighter it concerns (-1 none) and its row key
    int64_t key = 0;
    std::string text;   // a sound's sample
    std::vector<double> n;
};
// The numbers each kind carries, and which of them are board-local x, y pairs.
struct FightEventShape { const char* kind; size_t count; std::vector<size_t> points; };
inline const std::vector<FightEventShape>& fightEventShapes() {
    static const std::vector<FightEventShape> shapes{
        {"num", 2, {}},                // number, flags
        // mode (0 point, 1 carrier, 2 follows the fighter, 3 point the host moves), type, size, at xyz, ofs xyz,
        // wp xyz, k118, k11c, v130 xyz, bone, life ticks, persistent, rooted, flags (1 spell, 2 fit owner, 4 clear
        // shakes), prewarm: the whole FEIFxRecipe, built by the one SpawnRecipe on every seat (CL-327)
        {"fx", 23, {3, 9}},
        {"fxo", 6, {}},                // op (1 release 2 stop 3 remove 4 resize 5 move 6 place 7 attach), xyz, size, ticks
        {"snd", 6, {1}},               // kind (1 unit one-shot, 2 ranged), xyz, min, max
        {"loop", 3, {0}},              // xyz, optionally followed by a custom min/max pair
        {"loopo", 4, {}},              // op (1 stop, 2 move), xyz
        {"bolt", 9, {0, 3}},           // a xyz, b xyz, param, seconds, demon
        {"bolto", 1, {}},              // op (1 remove)
        // r g b, radius, at xyz, step xyz a tick, moves from tick, steps, life (UEISpellSubsystem::AddSpellLight, CL-980)
        {"light", 13, {4}},
        {"lighto", 4, {}},             // op (1 remove, 2 place, 3 step), xyz
        {"mark", 3, {}},               // kind (1 hit, 2 pool), part, loss
    };
    return shapes;
}
inline const FightEventShape* fightEventShape(const std::string& kind) {
    for (const auto& s : fightEventShapes()) if (kind == s.kind) return &s;
    return nullptr;
}
// The board-local points an op moves to (fx ofs without a carrier, fxo move/place, loopo move) are checked as points too.
inline bool fightEventPointsOnBoard(const FightEvent& e) {
    const auto on = [&](size_t i) { return e.n[i] >= -16 && e.n[i] <= 80 && e.n[i + 1] >= -16 && e.n[i + 1] <= 80; };
    const FightEventShape* s = fightEventShape(e.kind);
    if (!s) return false;
    for (size_t i : s->points) if (!on(i)) return false;
    if (e.kind == "fx" && (e.n[0] == 0 || e.n[0] == 3) && !on(6)) return false;
    if (e.kind == "fxo" && (e.n[0] == 5 || e.n[0] == 6) && !on(1)) return false;
    if (e.kind == "loopo" && e.n[0] == 2 && !on(1)) return false;
    if (e.kind == "lighto" && e.n[0] == 2 && !on(1)) return false;
    return true;
}
inline Value encodeFightEvents(const std::vector<FightEvent>& events) {
    Value::Array out;
    for (const auto& e : events) {
        if (out.size() >= size_t(MaxFightEvents)) break;
        Value::Array row{e.kind, e.id, e.team, e.key, e.text};
        for (double v : e.n) row.push_back(v);
        out.push_back(std::move(row));
    }
    return out;
}
// Each event stands alone: a malformed one is skipped, the rest still show.
inline std::vector<FightEvent> decodeFightEvents(const Value& v) {
    std::vector<FightEvent> out;
    if (!v.isArray()) return out;
    for (const Value& r : v.array()) {
        if (out.size() >= size_t(MaxFightEvents)) break;
        if (!r.isArray() || r.array().size() < 5) continue;
        const auto& a = r.array();
        if (!a[0].isString() || !a[1].isNumber() || !a[2].isNumber() || !a[3].isNumber() || !a[4].isString()) continue;
        FightEvent e;
        e.kind = a[0].text();
        const FightEventShape* shape = fightEventShape(e.kind);
        const bool rangedLoop = e.kind == "loop" && a.size() == 10;
        if (!shape || (!rangedLoop && a.size() != 5 + shape->count) || a[4].text().size() > 160) continue;
        e.id = a[1].integer(); e.team = int(a[2].integer()); e.key = a[3].integer(); e.text = a[4].text();
        if (e.id < 0 || e.team < -1 || e.team > 1) continue;
        bool ok = true;
        for (size_t i = 5; ok && i < a.size(); ++i) {
            ok = a[i].isNumber() && std::isfinite(a[i].number()) && std::abs(a[i].number()) <= 1e7;
            if (ok) e.n.push_back(a[i].number());
        }
        if (!ok || !fightEventPointsOnBoard(e)) continue;
        if ((e.kind == "snd" || e.kind == "loop") && e.text.empty()) continue;
        if (rangedLoop && (e.n[3] < 0 || e.n[4] < e.n[3])) continue;
        out.push_back(std::move(e));
    }
    return out;
}
// AUD-c948f00: what the host holds for one peer that the socket has not taken yet. Messages (the lobby, errors,
// rejections) keep their order on the wire. A snapshot (a seat's room state, a board's frame) waits as a value until
// the wire is empty and a newer one of the same key replaces it, so a slow peer holds at most one of each and a
// recovered one gets the newest state first instead of seconds of old ones (before: every frame was appended, without
// a limit). A replaced board frame of the same round hands its effects on to the newer one: an effect's end must
// still arrive. A peer whose wire takes nothing for SilenceTimeout, or whose messages pass MaxWire, is let go. Godot
// sends small board frames on an unreliable lane.
inline bool endsEffect(const std::string& kind) { return kind == "fxo" || kind == "loopo" || kind == "bolto" || kind == "lighto"; }
// Old effects first, then the new; past MaxFightEvents the oldest that end nothing go first.
inline Value mergeFightEvents(const Value& older, const Value& newer) {
    Value::Array out;
    if (older.isArray()) for (const Value& e : older.array()) out.push_back(e);
    if (newer.isArray()) for (const Value& e : newer.array()) out.push_back(e);
    const auto ends = [](const Value& e) { return e.isArray() && !e.array().empty() && e.array()[0].isString() && endsEffect(e.array()[0].text()); };
    for (size_t i = 0; out.size() > size_t(MaxFightEvents) && i < out.size();) {
        if (!ends(out[i])) out.erase(out.begin() + std::ptrdiff_t(i)); else ++i;
    }
    if (out.size() > size_t(MaxFightEvents)) out.erase(out.begin(), out.end() - MaxFightEvents);
    if (out.empty()) return Value();
    return out;
}
struct Outbox {
    static constexpr size_t MaxWire = MaxToClient * 4;
    std::vector<uint8_t> wire;                              // length-prefixed frames the socket is taking
    std::vector<std::pair<std::string, Value>> snapshots;   // the newest unsent one per key, in first-queued order
    double since = -1;                                      // the wire has waited without progress since then
    bool overflow = false;
    // A message keeps its place. An oversized one is skipped (as before); one past MaxWire marks the peer lost.
    void message(const std::string& utf8) {
        if (utf8.size() > MaxToClient) return;
        if (wire.size() + utf8.size() + 4 > MaxWire) { overflow = true; return; }
        const uint32_t n = uint32_t(utf8.size());
        const uint8_t head[4] = {uint8_t(n), uint8_t(n >> 8), uint8_t(n >> 16), uint8_t(n >> 24)};
        wire.insert(wire.end(), head, head + 4);
        wire.insert(wire.end(), utf8.begin(), utf8.end());
    }
    void snapshot(const std::string& key, Value v) {
        for (auto& [k, old] : snapshots) {
            if (k != key) continue;
            if (old.isObject() && v.isObject() && old.get("t").text() == "board" && old.get("round").integer() == v.get("round").integer())
                v["events"] = mergeFightEvents(old.get("events"), v.get("events"));
            old = std::move(v);
            return;
        }
        snapshots.emplace_back(key, std::move(v));
    }
    // The waiting snapshots go on once the wire is empty; encode turns a value into its UTF-8 text.
    template <class Encode> void refill(Encode&& encode) {
        if (!wire.empty() || snapshots.empty()) return;
        auto ready = std::move(snapshots);
        snapshots.clear();
        for (const auto& [k, v] : ready) message(encode(v));
    }
    // After a send: the socket took n bytes at now.
    void took(size_t n, double now) {
        n = std::min(n, wire.size());
        wire.erase(wire.begin(), wire.begin() + std::ptrdiff_t(n));
        if (wire.empty()) since = -1;
        else if (n > 0 || since < 0) since = now;
    }
    bool stalled(double now, double limit = SilenceTimeout) const { return overflow || (!wire.empty() && since >= 0 && now - since > limit); }
    // CL-579: the time this seat could not run does not count against the peer.
    void hold(double gap) { if (since >= 0) since += gap; }
    size_t pending() const { return wire.size() + snapshots.size(); }
};
// A fighter spawned during the fight: its placement rides on its own pose row, so a guest that switched to the
// board later still builds it (ArenaPveMatch.apply_board's full records).
// An echo also carries its health, so a guest builds it with the host's stats (echoLook, ONE-echo).
inline Value encodeSpawn(const Placement& p, bool echo, double maxHp = 0) {
    return Value::Array{p.id, p.item, p.family, p.rank, p.uid, echo, maxHp};
}
inline bool decodeSpawn(const Value& v, int team, Placement& p, bool& echo, double* maxHp = nullptr) {
    if (!v.isArray() || v.array().size() != 7) return false;
    const auto& a = v.array();
    if (!a[0].isString() || !a[1].isString() || !a[2].isNumber() || !a[3].isNumber() || !a[4].isNumber() || !a[5].isBool() || !a[6].isNumber()) return false;
    if (maxHp) *maxHp = a[6].number();
    if (a[0].text().empty() || a[0].text().size() > 64 || a[1].text().size() > 64 || (team != 0 && team != 1)) return false;
    p = Placement{};
    p.id = a[0].text(); p.item = a[1].text(); p.team = team;
    p.family = int(a[2].integer()); p.rank = int(a[3].integer()); p.uid = int(a[4].integer());
    echo = a[5].boolean();
    return p.family >= -1 && p.family < 1000 && p.rank >= 0 && p.rank < 16;
}
// Tournament's stage for one seat (ArenaOnlineView on every peer, the host included): out is "lost", the last one
// standing "won", otherwise the room's. The host's screen and each guest's projection use this one rule.
inline std::string seatStage(const std::string& room, bool out, int alive) {
    return out ? "lost" : alive == 1 ? "won" : room;
}
// ArenaOnlineView.can_undo (arena_online_view.gd:57, :113; PAR-2787960): a guest offers Undo from the host's "undo"
// flag, since its actions are intents and its projection keeps no undo stack; the host and an offline run ask their
// own run.
inline bool undoOffered(bool guest, bool hostUndo, bool localUndo) { return guest ? hostUndo : localUndo; }
// ArenaOnlineView.global_stage: an eliminated seat's own stage is "lost", but it keeps watching the
// room's rounds; its boards move while the room fights (AUD-afd10ae).
inline std::string combatStage(const std::string& local, const std::string& global) {
    return local == "lost" && (global == "prepare" || global == "fight" || global == "result") ? global : local;
}

// ArenaOnlineGame's room state beside the tournament.
class Game {
public:
    explicit Game(Tournament& league) : run(league) {}
    Tournament& run;
    std::vector<int> ready;
    int battleSpeed = 1;
    double resultLeft = 4;
    std::map<int, Member> members;   // by seat

    // ArenaOnlineGame.begin + ArenaOnlineSession.start_game: humans, unique characters.
    void seat(const std::vector<Member>& humans, const std::vector<std::string>& companions) {
        run.humans.clear();
        members.clear();
        for (const Member& m : humans) { run.humans.insert(m.seat); members[m.seat] = m; }
        std::set<std::string> chosen;
        // ArenaCommanders.character: a skin ("hero:jun") keeps its character off the computer seats (PAR-708d5bb).
        for (const Member& m : humans) { run.company(m.seat).commander = m.commander; chosen.insert(m.commander.substr(0, m.commander.find(':'))); }
        size_t next = 0;
        for (int p = 0; p < Seats; ++p) {
            if (run.humans.count(p)) continue;
            while (next < companions.size() && chosen.count(companions[next])) ++next;
            if (next < companions.size()) run.company(p).commander = companions[next++];
        }
    }
    // Every living human is ready; with none left the computers' rounds start at once.
    bool everyoneReady() const {
        for (int p : run.humans) if (run.health(p) > 0 && std::find(ready.begin(), ready.end(), p) == ready.end()) return false;
        return true;
    }
    bool isReady(int player) const { return std::find(ready.begin(), ready.end(), player) != ready.end(); }
    void prepared() { ready.clear(); resultLeft = 4; }
    void disconnect(int player) {
        run.humans.erase(player);
        members.erase(player);
        ready.erase(std::remove(ready.begin(), ready.end(), player), ready.end());
        if (player > 0 && player - 1 < int(run.botPlans.size())) run.botPlans[size_t(player - 1)].done = false;
    }
    // ArenaOnlineGame.command, all but the board's own placement check. `deployCheck`
    // answers for a "deploy"; an empty string is a success. Rule errors stay English
    // keys on the wire, translated on the receiving computer.
    std::string command(int player, const std::string& action, const Value::Array& args, bool* startNow = nullptr,
            const std::function<std::string(int, Point)>& deployCheck = {}) {
        if (player < 0 || player >= Seats || !run.humans.count(player)) return "Invalid online action.";
        const auto integer = [&](size_t i, int low, int high) { return i < args.size() && !args[i].isBool() && args[i].isNumber() && args[i].integer() >= low && args[i].integer() <= high && args[i].number() == double(args[i].integer()); };
        if (action == "speed") {
            if (player != 0 || args.size() != 1 || !integer(0, 1, 2)) return "Invalid online action.";
            battleSpeed = int(args[0].integer());
            return {};
        }
        if (run.health(player) <= 0 || run.stage == "won") return "You have been eliminated. You can keep watching.";
        Run& company = run.company(player);
        const bool preparing = run.stage == "prepare" && !run.preparingBattle;
        std::string error;
        if (action == "ready") {
            if (run.stage != "prepare") return "Finish the current encounter first.";
            if (isReady(player)) ready.erase(std::remove(ready.begin(), ready.end(), player), ready.end());
            else if (company.deployedCount() == 0) return "Deploy at least one creature before starting.";
            else ready.push_back(player);
            if (startNow) *startNow = everyoneReady();
            return {};
        }
        // ArenaOnlineGame.command: the shop stays open through the round (Run.can_shop: prepare, fight, result), so a
        // seat can buy, lock, refresh, train and sell or move reserves during a fight (CL-191). Formation, evolution
        // and equipment wait for preparation. A rival company keeps stage "prepare" through the round, so its shop
        // answers under the round's stage, as the host's own company does: deployed fighters stay where they are.
        const bool shopAction = action == "buy" || action == "lock" || action == "refresh" || action == "train"
            || action == "sell" || action == "bench";
        if (!preparing && (!shopAction || run.preparingBattle))
            return action == "equip_item" ? "Change equipment between battles." : action == "choose_item" ? "Choose equipment between battles." : "Finish the current encounter first.";
        struct StageScope {
            Run& company; std::string kept;
            StageScope(Run& c, const std::string& round, bool apply) : company(c), kept(c.stage) { if (apply) company.stage = round; }
            ~StageScope() { company.stage = kept; }
        } roundStage(company, run.stage, !preparing && &company != static_cast<Run*>(&run));
        if (action == "buy" || action == "lock") {
            if (args.size() != 1 || !integer(0, 0, 5)) return "Invalid online action.";
            if (action == "buy") error = company.buy(int(args[0].integer()));
            else if (company.canShop()) company.lockOffer(int(args[0].integer()));
            else error = "Finish the current encounter first.";
        }
        else if (action == "refresh" && args.empty()) error = company.refresh();
        else if (action == "train" && args.empty()) error = company.train();
        else if (action == "equip_item") {
            if (args.size() != 2 || !integer(0, 1, 100000) || !integer(1, 0, 100000)) return "Invalid online action.";
            error = company.equipItem(int(args[0].integer()), int(args[1].integer()));
        }
        else if (action == "choose_item") {
            if (args.size() != 1 || !integer(0, 0, 2)) return "Invalid online action.";
            error = company.chooseItem(int(args[0].integer()));
        }
        else if (action == "sell") {
            if (args.empty() || args.size() > 2 || !integer(0, 1, 1000000)) return "Invalid online action.";
            const Entry* entry = company.unit(int(args[0].integer()));
            if (args.size() == 2) {
                if (!integer(1, 0, 10000)) return "Invalid online action.";
                if (!entry || company.saleValue(*entry) != int(args[1].integer())) return "The sale value changed. Select the creature again.";
            }
            error = company.sell(int(args[0].integer()));
        }
        else if (action == "bench") {
            if (args.empty() || args.size() > 2 || !integer(0, 1, 1000000)) return "Invalid online action.";
            if (args.size() == 2 && !integer(1, -1, company.benchLimit() - 1)) return "Invalid online action.";
            error = company.bench(int(args[0].integer()), args.size() == 2 ? int(args[1].integer()) : -1);
        }
        else if (action == "evolve") {
            if (args.size() != 1 || !integer(0, 1, 1000000)) return "Invalid online action.";
            error = company.evolve(int(args[0].integer()));
        }
        else if (action == "swap") {
            if (args.size() != 2 || !integer(0, 1, 1000000) || !integer(1, 1, 1000000)) return "Invalid online action.";
            error = company.swapFromBench(int(args[0].integer()), int(args[1].integer()));
        }
        else if (action == "deploy") {
            if (args.size() != 3 || !integer(0, 1, 1000000) || !args[1].isNumber() || !args[2].isNumber()) return "Invalid online action.";
            const Point at{args[1].number(), args[2].number()};
            if (!at.finite()) return "Invalid online action.";
            if (deployCheck) error = deployCheck(int(args[0].integer()), at);
            if (error.empty()) error = company.deploy(int(args[0].integer()), at);
        }
        else if (action == "arrange" && args.empty()) company.arrange();
        else if (action == "undo" && args.empty()) company.undo();
        else return "Invalid online action.";
        if (error.empty()) ready.erase(std::remove(ready.begin(), ready.end(), player), ready.end());
        return error;
    }
    // ArenaOnlineGame.start_round's care of the human companies.
    void settleCompanies() {
        if (run.stage == "prepare") run.finishPreparation();  // the plans first (AUD-1f93c3f)
        for (int player : run.alivePlayers()) {
            Run& company = run.company(player);
            company.settleItemChoice();
            if (run.humans.count(player)) company.arrangeForStart();  // the offline start's rule too (CL-491)
            company.battleSavings = company.gold;
        }
    }
    // ArenaOnlineGame.state_for: this seat's tournament as Tournament::restore takes it,
    // this seat at the top, the others behind in seat order. Other players' shops and
    // every random generator stay on the host.
    Value project(int player) const;
    // Everything a guest shows beside the projected tournament.
    Value room(int player) const;
};

// A company record as a rival takes it: Tournament keeps every rival at most at round WaveCount,
// paying the later rounds in training (Tournament::prepareRound), and keeps 36 results (AUD-23b7f15).
inline Value rivalRecord(Value c, int wave) {
    const int shown = std::min(wave, WaveCount);
    c["wave"] = shown;
    c["wave_limit"] = WaveCount;
    c["training"] = std::min<int64_t>(MaxSavedTraining, c.get("training").integer() + (wave - shown));
    if (c.get("history").isArray()) {
        Value::Array& h = c["history"].array();
        if (h.size() > 36) h.erase(h.begin(), h.end() - 36);
        for (Value& r : h) if (r.isObject() && r.get("wave").integer() > shown) r["wave"] = shown;
    }
    if (c.get("last_result").isObject() && c.get("last_result").get("wave").integer() > shown) c["last_result"]["wave"] = shown;
    return c;
}

inline Value Game::project(int player) const {
    const Value whole = run.snapshot();
    const auto order = seatOrder(player);
    const auto companyOf = [&](int p) { return p == 0 ? whole : whole.get("rivals").array()[size_t(p - 1)]; };
    const auto healthOf = [&](int p) { return p == 0 ? whole.get("lives").integer() : whole.get("rival_health").array()[size_t(p - 1)].integer(); };
    Value out = companyOf(player);
    const int64_t recordWave = out.get("wave").integer();
    if (player != 0) { for (const auto& key : {"rivals", "rival_health", "placements", "pairings", "bot_plans", "previous_opponent"}) out.object().erase(key); }
    out["mode"] = "autochess";
    out["wave"] = whole.get("wave");
    // A rival record paid the rounds past WaveCount in training; the view counts them in its wave again.
    if (player != 0) out["training"] = std::max<int64_t>(0, out.get("training").integer() - (whole.get("wave").integer() - recordWave));
    out["wave_limit"] = whole.get("wave_limit");
    out["preparation_left"] = whole.get("preparation_left");
    // Keep the company's seed for restore, which validates its own reward offers.
    out["rng"] = "1";
    out["lives"] = healthOf(player);
    out["previous_opponent"] = -1;
    out["bot_plans"] = Value::Array{};
    Value::Array rivals, health, placements, pairs;
    for (size_t i = 1; i < order.size(); ++i) {
        Value c = companyOf(order[i]);
        if (order[i] == 0) {
            for (const auto& key : {"rivals", "rival_health", "placements", "pairings", "bot_plans", "previous_opponent", "mode"}) c.object().erase(key);
            c = rivalRecord(std::move(c), int(whole.get("wave").integer()));
        }
        // Their offers stay on the host: the same count of one plain offer, which restore accepts.
        Value::Array masked;
        for (size_t n = 0; n < c.get("shop").array().size(); ++n) masked.push_back(Value::Object{{"family", activeFamilies(whole.get("expansion").boolean())[0]}, {"rank", 0}, {"locked", false}});
        c["shop"] = masked;
        c["rng"] = "1";
        c["stage"] = "prepare";
        c["lives"] = 3;  // a company record keeps its health in rival_health
        c["wave_limit"] = WaveCount;
        rivals.push_back(std::move(c));
        health.push_back(healthOf(order[i]));
    }
    for (int server : order) placements.push_back(whole.get("placements").array()[size_t(server)]);
    bool ownPairing = false;
    for (const Value& pair : whole.get("pairings").array()) {
        int a = localOf(player, int(pair.get("a").integer()));
        const int rawB = int(pair.get("b").integer());
        int b = rawB < 0 ? -1 : localOf(player, rawB);
        if (b == 0 && !pair.get("ghost").boolean()) std::swap(a, b);
        if (a == 0) ownPairing = true;
        pairs.push_back(Value::Object{{"a", a}, {"b", b}, {"ghost", pair.get("ghost")}});
    }
    // On the elimination round the seat still has its original pairing. Later rounds
    // omit that seat, so give the spectator a pairing then for restore.
    if (healthOf(player) <= 0 && !ownPairing) {
        const bool creep = run.isCreepRound();
        int donor = -1;
        for (size_t i = 1; i < order.size() && donor < 0; ++i) if (healthOf(order[i]) > 0) donor = int(i);
        pairs.push_back(Value::Object{{"a", 0}, {"b", creep ? -1 : donor}, {"ghost", !creep}});
    }
    // CL-583: the shared pool as the host counts it; the masked shops above would count it wrong on the seat.
    Value::Array pool;
    for (const auto& [family, left] : run.poolLeft()) pool.push_back(Value::Object{{"family", family}, {"left", left}});
    out["pool_left"] = pool;
    // CL-982: the round as it stands, for Tournament::showRound; the records above are the save's, from before it.
    if (!run.boardResults.empty()) {
        Value::Array results, now;
        for (const auto& [p, r] : run.boardResults) results.push_back(Value::Array{localOf(player, p), r.winner, r.voided});
        for (int server : order) now.push_back(run.health(server));
        out["round_results"] = results;
        out["round_health"] = now;
    }
    out["rivals"] = rivals;
    out["rival_health"] = health;
    out["placements"] = placements;
    out["pairings"] = pairs;
    // Tournament's rules for the one reading it: the room may still play on after this
    // seat is out, and a seat is only "won" when it placed first.
    int alive = 0;
    for (int p = 0; p < Seats; ++p) if (healthOf(p) > 0) ++alive;
    out["stage"] = seatStage(whole.get("stage").text(), healthOf(player) <= 0, alive);
    if (out["stage"].text() != "prepare" && out["stage"].text() != "fight" && out.get("last_result").empty())
        out["last_result"] = Value::Object{{"wave", out.get("wave")}, {"winner", -1}, {"seconds", 0.0}, {"damage", Value::Array{0.0, 0.0}}, {"gold", 0}};
    return out;
}
inline Value Game::room(int player) const {
    Value::Array names, readySeats, order;
    const auto seats = seatOrder(player);
    for (int server : seats) {
        const auto it = members.find(server);
        names.push_back(it == members.end() ? std::string() : it->second.name);
        order.push_back(server);
    }
    for (int p : ready) readySeats.push_back(p);
    Value::Array quotes;
    const Run& own = run.company(player);
    for (const Entry& e : own.army) quotes.push_back(Value::Array{e.uid, own.saleValue(e)});
    return Value::Object{{"t", "state"}, {"seat", player}, {"seed", run.runSeed}, {"seats", order}, {"names", names}, {"ready", readySeats},
        {"own_ready", isReady(player)}, {"global_stage", run.stage}, {"speed", battleSpeed}, {"left", run.preparationLeft}, {"result_left", resultLeft},
        {"undo", own.canUndo()}, {"staging", run.preparingBattle}, {"sale_quotes", quotes}};
}
} // namespace ei::arena::online
