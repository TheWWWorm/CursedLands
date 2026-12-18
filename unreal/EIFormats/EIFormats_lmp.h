#pragma once
// The original's own multiplayer game ("LMP", game/lmp_mode.gd, the LMP half of
// game/side_quests.gd, game/mp_character.gd): one base and one quest at a time,
// on res/databaseLMP.res, with network characters kept by the client. Pure
// decisions only; the adapter (EILmp.cpp) applies them to the running game.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "EIFormats_controls.h"
#include "EIFormats_modjson.h"
#include "EIFormats_coopcharacter.h"

namespace ei::lmp {

constexpr const char* GameZone = "mpgame1";      // the pseudo-zone a base's exit names
constexpr const char* GameZoneVar = "z.MPGame1"; // the original's fixed spelling, case-sensitive
constexpr int AttrSum = 75, AttrMin = 15, AttrMax = 35, AttrStart = 25, NameMax = 10;
constexpr float HeightStart = 0.7f;

inline const std::array<const char*, 4>& bases() {
    static const std::array<const char*, 4> value{{"bz1mpg", "bz2mpg", "bz3mpg", "bz4mpg"}};
    return value;
}
inline std::string lowerOf(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
inline int baseIndex(const std::string& base) {
    const std::string low = lowerOf(base);
    for (size_t i = 0; i < bases().size(); ++i) if (low == bases()[i]) return int(i);
    return -1;
}
// LmpMode.TRADERS: the GS var opening the base's trader.
inline std::string traderVar(int base) {
    static const std::array<const char*, 4> value{{"b.smith.constr_1", "b.Shopper.constr_3", "b.kuzn.constr_4", "b.golem.constr_5"}};
    return base >= 0 && base < 4 ? value[size_t(base)] : "";
}
inline std::vector<std::string> networkBases(const daylight::Campaign& map) {
    std::vector<std::string> out;
    for (const auto& z : map.zones) {
        const auto id = lowerOf(z.id);
        if (z.type != "brief" || id.empty() || id.size() > 16 || std::find(out.begin(), out.end(), id) != out.end()) continue;
        for (const auto& exit : z.exits)
            if (lowerOf(exit.to) == GameZone) { out.push_back(id); break; }
    }
    return out;
}
struct BaseConfig {
    std::string title;
    std::vector<std::string> traders, intros;
    explicit BaseConfig(const std::string& base) {
        const int n = baseIndex(base);
        title = n < 0 ? "zone " + base : "string lmp_allod_name_" + std::to_string(n);
        if (n >= 0) {
            traders.push_back(traderVar(n));
            for (auto k : {"q", "k"}) intros.push_back("intro_" + std::to_string(n+1) + k);
        }
    }
    modjson::Value table() const {
        auto v = modjson::Value::makeObject();
        v.object = {{"title_key", modjson::Value::makeString(title)}, {"trader_vars", modjson::strings(traders)},
            {"intro_briefings", modjson::strings(intros)}};
        return v;
    }
    bool read(modjson::Value& v) {
        if (!v.isObject() || v.object.size() != 3 || !v.has("title_key") || !v.has("trader_vars") || !v.has("intro_briefings")) return false;
        const auto& key = *v.get("title_key");
        if (!key.isString() || key.string.empty() || key.string.size() > 128 || key.string.find('\0') != std::string::npos) return false;
        title = key.string;
        if (!modjson::stringList(v.object["trader_vars"], traders, 32) || !modjson::stringList(v.object["intro_briefings"], intros, 32)) return false;
        for (const auto& name : traders)
            if (name.rfind("b.", 0) != 0 || name.find(".constr_") == std::string::npos) return false;
        return true;
    }
};
// LmpMode.exit_var: what closes an exit to `target`.
inline std::string exitVar(const std::string& target) {
    const std::string low = lowerOf(target);
    return low == GameZone ? std::string(GameZoneVar) : "z." + target;
}
// Godot String.naturalnocasecmp_to, as z3q1 .. z9q1, z10q1 sort.
inline bool naturalLess(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const auto ca = static_cast<unsigned char>(a[i]), cb = static_cast<unsigned char>(b[j]);
        if (std::isdigit(ca) && std::isdigit(cb)) {
            size_t ie = i, je = j;
            while (ie < a.size() && std::isdigit(static_cast<unsigned char>(a[ie]))) ++ie;
            while (je < b.size() && std::isdigit(static_cast<unsigned char>(b[je]))) ++je;
            std::string na = a.substr(i, ie - i), nb = b.substr(j, je - j);
            na.erase(0, std::min(na.find_first_not_of('0'), na.size()));
            nb.erase(0, std::min(nb.find_first_not_of('0'), nb.size()));
            if (na.size() != nb.size()) return na.size() < nb.size();
            if (na != nb) return na < nb;
            i = ie; j = je;
            continue;
        }
        const int la = std::tolower(ca), lb = std::tolower(cb);
        if (la != lb) return la < lb;
        ++i; ++j;
    }
    return a.size() - i < b.size() - j;
}
// CampaignMap.load_lmp: map-LMP.txt, then every quest map's map.txt, as one text.
inline std::string mergedMap(const std::string& lmpMap, const std::vector<std::string>& questMaps) {
    std::string out = lmpMap;
    for (const std::string& q : questMaps) { if (!out.empty() && out.back() != '\n') out += '\n'; out += q; }
    return out;
}

struct QuestZone {
    std::string id, mpr;                 // the quest map and its zone's .mpr
    std::vector<std::string> exitsTo;    // lower case
    bool game = true;
};
// LmpMode.quests_of: every quest map of type game whose zone exits to `base`, natural order.
inline std::vector<std::string> questsOf(const std::vector<QuestZone>& all, const std::string& base) {
    std::vector<std::string> out;
    const std::string want = lowerOf(base);
    for (const QuestZone& z : all)
        if (z.game && std::find(z.exitsTo.begin(), z.exitsTo.end(), want) != z.exitsTo.end()) out.push_back(z.id);
    std::sort(out.begin(), out.end(), naturalLess);
    return out;
}
// LmpMode.offers: the base's quests grouped by .mpr (sorted), one per group by
// `pick(n)` (randi() % n), the last quest taken left out of a group that has others.
inline std::vector<std::string> offers(const std::vector<QuestZone>& all, const std::string& base, const std::string& last,
        const std::function<int(int)>& pick,
        const std::function<int(const std::string&, int)>& count = {}) {
    std::map<std::string, std::vector<std::string>> groups;
    for (const std::string& id : questsOf(all, base))
        for (const QuestZone& z : all) if (z.id == id) groups[z.mpr.empty() ? id : z.mpr].push_back(id);
    std::vector<std::string> out;
    const std::string previous = lowerOf(last);
    for (auto& [mpr, quests] : groups) {
        const int n = count ? count(mpr, int(quests.size())) : 1;
        if (n > 1 && n >= int(quests.size())) {
            out.insert(out.end(), quests.begin(), quests.end());
            continue;
        }
        if (quests.size() > 1) quests.erase(std::remove(quests.begin(), quests.end(), previous), quests.end());
        for (int i = 0; i < n && !quests.empty(); ++i) {
            auto chosen = quests.begin() + pick(int(quests.size()));
            out.push_back(*chosen);
            quests.erase(chosen);
        }
    }
    return out;
}
// LmpMode.speaker: the first "#show" actor other than Hero, spelled as written
// (the GS key is case-sensitive); "elder" when none.
inline std::string speaker(const std::string& text) {
    size_t at = 0;
    while (at <= text.size()) {
        const size_t end = text.find('\n', at);
        const std::string line = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
        std::vector<std::string> words;
        std::string word;
        for (char c : line) {
            if (c == ' ' || c == '\t' || c == '\r') { if (!word.empty()) words.push_back(word); word.clear(); }
            else word += c;
        }
        if (!word.empty()) words.push_back(word);
        if (words.size() > 1 && lowerOf(words[0]) == "#show" && lowerOf(words[1]) != "hero") return words[1];
        if (end == std::string::npos) break;
        at = end + 1;
    }
    return "elder";
}

// The server's quest cycle (SideQuests.take_lmp and its neighbours). Every change
// to the game is a variable write the adapter applies, in order.
struct VarOp { std::string key; float value = 0; bool erase = false; };
struct QuestScript { std::vector<std::string> receiveQuests; };
class Cycle {
public:
    std::string base, quest, last;
    std::vector<std::string> topics;
    std::function<std::string(const std::string&)> giverOf;   // "<q>" -> its offer's speaker
    std::function<std::vector<std::string>()> nextOffers;     // LmpMode.offers now
    void reset(const std::string& newBase) { base = lowerOf(newBase); quest.clear(); last.clear(); topics.clear(); }
    // LmpMode.base_vars: the trader, the intro conversations raised to at least 1, the exit closed.
    std::vector<VarOp> baseVars(const std::vector<std::string>& introKeys, const std::function<float(const std::string&)>& get,
            const BaseConfig* config = nullptr) const {
        std::vector<VarOp> ops;
        for (const auto& trader : (config ? *config : BaseConfig(base)).traders) ops.push_back({trader, 1});
        for (const std::string& key : introKeys) ops.push_back({key, std::max(get(key), 1.0f)});
        ops.push_back({GameZoneVar, 1});
        return ops;
    }
    // What a finished conversation does: 0 none (not a giver's topic), 1 take, 2 cancel, 3 complete.
    int action(const std::string& id) const {
        const std::string low = lowerOf(id);
        if (low.size() < 3 || low[low.size() - 2] != '_') return 0;
        const char n = low.back();
        if (n < '1' || n > '3') return 0;
        for (const std::string& key : topics) {
            const size_t dot = key.rfind('.');
            if (dot != std::string::npos && key.substr(dot + 1) == low) return n - '0';
        }
        return 0;
    }
    static std::string questOf(const std::string& id) { return lowerOf(id).substr(0, id.size() - 2); }
    std::vector<VarOp> setTopics(const std::vector<std::string>& names) {
        std::vector<VarOp> ops;
        for (const std::string& key : topics) ops.push_back({key, 0});
        topics.clear();
        for (const std::string& name : names) {
            const std::string key = "b." + (giverOf ? giverOf(name.substr(0, name.find('_'))) : std::string("elder")) + "." + name;
            ops.push_back({key, 1});
            topics.push_back(key);
        }
        return ops;
    }
    std::vector<VarOp> offer() {
        std::vector<std::string> names;
        if (nextOffers) for (const std::string& q : nextOffers()) names.push_back(q + "_1");
        return setTopics(names);
    }
    // SideQuests.take_lmp.
    std::vector<VarOp> take(const std::string& id, const QuestScript& script) {
        quest = lowerOf(id); last = quest;
        std::vector<VarOp> ops{{GameZoneVar, 0, true}};
        for (auto& op : setTopics({quest + "_2"})) ops.push_back(op);
        for (const std::string& v : script.receiveQuests) ops.push_back({v, 1});
        return ops;
    }
    // SideQuests._lmp_cancel.
    std::vector<VarOp> cancel(const QuestScript& script) {
        std::vector<VarOp> ops;
        for (const std::string& v : script.receiveQuests) ops.push_back({v, 0});
        quest.clear();
        ops.push_back({GameZoneVar, 1});
        for (auto& op : offer()) ops.push_back(op);
        return ops;
    }
    // SideQuests.finish: the objectives are met; only the reward conversation remains.
    std::vector<VarOp> finish(const std::string& id) {
        const std::string low = lowerOf(id);
        std::vector<VarOp> ops{{"q." + low + "." + low + ".1", 2}};
        if (low != quest) return ops;
        for (auto& op : setTopics({low + "_3"})) ops.push_back(op);
        ops.push_back({GameZoneVar, 1});
        return ops;
    }
    // SideQuests._lmp_complete; the adapter pays every player.
    std::vector<VarOp> complete(const std::string& id) {
        const std::string low = lowerOf(id);
        std::vector<VarOp> ops{{"q." + low + "." + low, 2}};
        quest.clear();
        ops.push_back({GameZoneVar, 1});
        for (auto& op : offer()) ops.push_back(op);
        return ops;
    }
    // LmpTravel.request's route: the pseudo-zone is the taken quest, nothing else
    // but the base and that quest is a destination. "" refuses.
    std::string route(const std::string& target) const {
        const std::string low = lowerOf(target);
        const std::string to = low == GameZone ? quest : low;
        return !to.empty() && (to == base || to == quest) ? to : std::string();
    }
    // A quest finished or given back still has its zone open only by its variable.
    bool exitOpen(const std::string& target, float exitVarValue) const {
        return lowerOf(target) != "none" && exitVarValue != 1.0f;
    }
};

// LmpTravel's separate worlds with one Unreal world a process. Godot's authority keeps the
// base and the quest apart and moves one player at a time; here the host's world is the one
// every connected player is in, so:
// - the host may not take its world from the quest to the base while guests play the quest
//   (LmpTravel.host_can_leave; Godot refuses with "no_way");
// - a guest leaving the quest for the base goes to a base of its own on its own machine
//   (away), and the host and the others play on;
// - from that base the way to the quest takes it back into the host's game;
// - a guest leaving the host's base for the quest goes alone (Independent): the host and the
//   others stay in the base and the guest's party plays the quest (AUD-039769e, Q-46);
// - every other departure moves the whole world, as before.
enum class Departure { Refuse, Everyone, AwayToBase, RejoinQuest, Independent };
struct DepartureCase {
    bool host = true;      // the host's own party (else a guest's)
    bool away = false;     // this process runs a guest's own base
    int guestsHere = 0;    // registered guest players in this world, fallen or not
    std::string here, to, base;   // the zone now, the route's destination, the base
};
inline Departure departure(const DepartureCase& c) {
    const std::string to = lowerOf(c.to), here = lowerOf(c.here), base = lowerOf(c.base);
    if (to.empty()) return Departure::Refuse;
    if (c.away) return to == base ? Departure::Everyone : Departure::RejoinQuest;
    const bool questToBase = here != base && to == base;
    if (c.host) return questToBase && c.guestsHere > 0 ? Departure::Refuse : Departure::Everyone;
    if (questToBase) return Departure::AwayToBase;
    return here == base && to != base ? Departure::Independent : Departure::Everyone;
}

// LmpTravel.owners: which zone each connected player's party is in, by which entrance, and the
// generation of that placement. A departure advances only its own player's generation, so orders
// and acknowledgements carrying an old (zone, generation) are dropped (accepts/loaded) while the
// others play on. Slot 0 is the host. A player leaves the table when it disconnects.
struct Owner {
    std::string zone;
    int entrance = 1;
    int generation = 1;
    bool loading = false;  // a remote view building the zone; its orders are held until loaded
};
class Owners {
public:
    std::string base, quest;  // LmpCycle's base and the taken quest ("" none)
    // LmpTravel.adopt: everyone where the session started; remote views load it first.
    void adopt(const std::string& zone, int entrance, const std::vector<long long>& players) {
        slots.clear();
        held.clear();
        const std::string z = lowerOf(zone);
        if (z != lowerOf(base)) held = z;
        for (long long p : players) slots[p] = Owner{z, std::max(1, entrance), 1, p != 0};
    }
    void join(long long player, const std::string& zone, int entrance) {
        slots[player] = Owner{lowerOf(zone), std::max(1, entrance), 1, player != 0};
    }
    void leave(long long player) { slots.erase(player); }
    bool has(long long player) const { return slots.count(player) != 0; }
    std::string zoneOf(long long player) const {
        const auto it = slots.find(player);
        return it == slots.end() ? std::string() : it->second.zone;
    }
    int generationOf(long long player) const {
        const auto it = slots.find(player);
        return it == slots.end() ? 0 : it->second.generation;
    }
    bool loading(long long player) const {
        const auto it = slots.find(player);
        return it == slots.end() || it->second.loading;
    }
    int entranceOf(long long player) const {
        const auto it = slots.find(player);
        return it == slots.end() ? 1 : it->second.entrance;
    }
    // GitHub #314 stage 2: the party is split while a placed player is in a zone other than the host's (a guest's
    // own trip to the base). Saving and the host's exits wait for it to come back.
    bool split() const {
        const std::string host = zoneOf(0);
        for (const auto& [p, o] : slots)
            if (p != 0 && !o.zone.empty() && o.zone != host) return true;
        return false;
    }
    // LmpTravel.registered: the players whose parties are in this zone.
    std::vector<long long> registered(const std::string& zone) const {
        std::vector<long long> out;
        const std::string z = lowerOf(zone);
        for (const auto& [p, o] : slots)
            if (o.zone == z) out.push_back(p);
        return out;
    }
    // The quest world held for its players ("" none).
    const std::string& questHeld() const { return held; }
    // LmpTravel.host_can_leave: only the quest world's other players hold the host there.
    bool hostCanLeave() const {
        const std::string z = zoneOf(0);
        return z == lowerOf(base) || registered(z).size() <= 1;
    }
    bool samePlace(long long a, long long b) const {
        return !zoneOf(a).empty() && zoneOf(a) == zoneOf(b) && !loading(a) && !loading(b);
    }
    // LmpTravel.accepts: an order is for the player's current zone and generation.
    bool accepts(long long player, const std::string& zone, int generation) const {
        const auto it = slots.find(player);
        return it != slots.end() && !it->second.loading && it->second.zone == lowerOf(zone) &&
            it->second.generation == generation;
    }
    // LmpTravel.request's checks: "" refuses, else the destination (the quest for the pseudo-zone).
    // The base and the taken quest are the only destinations; a different quest still held for its
    // players is never replaced; the host does not leave the quest from under its guests.
    std::string request(long long player, const std::string& target) const {
        if (!has(player) || loading(player)) return {};
        std::string to = lowerOf(target);
        if (to == GameZone) to = lowerOf(quest);
        if (to.empty() || (to != lowerOf(base) && to != lowerOf(quest))) return {};
        if (to == zoneOf(player)) return {};
        if (to != lowerOf(base) && !held.empty() && held != to && !registered(held).empty()) return {};
        if (player == 0 && to == lowerOf(base) && !hostCanLeave()) return {};
        return to;
    }
    // LmpTravel._perform: the party moves; its generation advances (the old one, as requested,
    // must still hold, else a newer departure won). Remote views load the destination first.
    // Returns the new generation, 0 when refused.
    int perform(long long player, const std::string& to, int entrance, int oldGeneration) {
        const auto it = slots.find(player);
        if (it == slots.end() || it->second.generation != oldGeneration) return 0;
        const std::string z = lowerOf(to);
        if (z != lowerOf(base)) held = z;
        it->second = Owner{z, std::max(1, entrance), oldGeneration + 1, player != 0};
        return it->second.generation;
    }
    // LmpTravel.loaded: the acknowledgement of the current placement releases its orders.
    bool loaded(long long player, const std::string& zone, int generation) {
        const auto it = slots.find(player);
        if (it == slots.end() || it->second.zone != lowerOf(zone) || it->second.generation != generation) return false;
        it->second.loading = false;
        return true;
    }
    // LmpTravel.quest_taken: an empty quest world is dropped when another is taken.
    bool dropEmptyQuest() {
        if (held.empty() || !registered(held).empty()) return false;
        held.clear();
        return true;
    }
private:
    std::map<long long, Owner> slots;
    std::string held;
};

// Session.lmp_toll_base: total experience less debt and the NPC row's start, floored.
inline float tollBase(float expTotal, float expDebt, bool hasNpc, float expToDistribute) {
    const float x = expTotal - expDebt;
    return hasNpc ? std::max(0.0f, x - expToDistribute) : x;
}
struct Toll { int moneyLost = 0; float debtAdded = 0; };
// Session.respawn: money x "Lost Money" (rounded), debt += "Lost XP" x the base.
// PAR-ab7abd7: 66f480 rounds the float product with FISTP, half to even (ei-rebuild lib::RoundEven): 10 gold at
// 0.05 loses 0, 50 gold loses 2 (before: half away from zero, 1 and 3). The product is a float, as the original's.
inline Toll toll(int money, float lostMoney, float lostXp, float base) {
    Toll out;
    const float lost = float(money) * lostMoney;
    const float down = std::floor(lost), part = lost - down;
    out.moneyLost = int(down) + (part > 0.5f || (part == 0.5f && std::fmod(down, 2.0f) != 0.0f) ? 1 : 0);
    out.debtAdded = lostXp * base;
    return out;
}

// ---------------------------------------------------------------- network characters
struct AttributeRules {
    int minimum = AttrMin, maximum = AttrMax, initial = AttrStart, total = AttrSum;
    modjson::Value table() const {
        using V = modjson::Value;
        V v = V::makeObject();
        v.object = {{"min", V::makeNumber(minimum)}, {"max", V::makeNumber(maximum)},
            {"default", V::makeNumber(initial)}, {"total", V::makeNumber(total)}};
        return v;
    }
    bool read(const modjson::Value& v) {
        if (!v.isObject() || v.object.size() != 4) return false;
        for (auto k : {"min", "max", "default", "total"})
            if (!v.has(k) || !v.get(k)->isWhole() || v.get(k)->number < 1 || v.get(k)->number > 300) return false;
        AttributeRules r{int(v.get("min")->number), int(v.get("max")->number),
            int(v.get("default")->number), int(v.get("total")->number)};
        if (r.minimum > r.initial || r.initial > r.maximum || r.maximum > 100
            || 3 * r.initial > r.total || r.total > 3 * r.maximum) return false;
        *this = r;
        return true;
    }
};
struct Character {
    std::string prototype, name, clan, voice;
    std::vector<std::string> armors, weapons, quick, spells, perks;
    // The bag, kept between sessions (GitHub #123; the remake and the original's file keep none): item id, count.
    std::vector<std::pair<std::string, int>> bag;
    std::array<int, play::SkillCount> skills{};
    std::vector<uint8_t> extraSkills;  // empty in old files, else three script-only levels
    int str = AttrStart, dex = AttrStart, intel = AttrStart, money = 0;
    float exp = 0, expTotal = 0, debt = 0, fat = 0.5f, muscle = 0.5f, height = HeightStart;
    AttributeRules attributes;  // creation only, never persisted in .mp
};
// MpCharacter.reshape: the build from Strength and Dexterity, height kept.
inline void reshape(Character& c) {
    const float a = std::clamp((float(c.str) - 15.0f) / 20.0f, 0.f, 1.f);
    const float b = 1.0f - std::clamp((float(c.dex) - 15.0f) / 20.0f, 0.f, 1.f);
    c.fat = (a * 0.2f + b * 0.8f) * 0.8f + 0.2f;
    c.muscle = a * 0.7f + b * 0.3f;
}
inline int pointsLeft(const Character& c) { return c.attributes.total - (c.str + c.dex + c.intel); }
inline bool validAttributes(const Character& c) {
    for (int n : {c.str, c.dex, c.intel})
        if (n < c.attributes.minimum || n > c.attributes.maximum) return false;
    return pointsLeft(c) == 0;
}
inline bool stepAttr(Character& c, int which, int delta) {
    int* value = which == 0 ? &c.str : which == 1 ? &c.dex : which == 2 ? &c.intel : nullptr;
    if (!value || (delta != -1 && delta != 1) || (delta < 0 && *value <= c.attributes.minimum)
        || (delta > 0 && (*value >= c.attributes.maximum || pointsLeft(c) < 1))) return false;
    *value += delta;
    reshape(c);
    return true;
}
// MpCharacter.create: the prototype's wears, the NPC row's whole kit, money and
// experience to spend; attributes 25, height .7.
inline bool create(const std::string& prototype, const DbRow* proto, const DbRow* npc, Character& out) {
    if (!proto || !npc || coopcharacter::text(*proto, "name") != prototype || coopcharacter::text(*npc, "name") != prototype) return false;
    Character c;
    c.prototype = prototype;
    const float xp = coopcharacter::number(*npc, "exp_to_distribute", 0);
    c.exp = xp;
    c.expTotal = coopcharacter::number(*npc, "experience", 0) + xp;
    c.money = int(coopcharacter::number(*npc, "money", 0));
    c.armors = coopcharacter::list(*proto, "wears");
    c.weapons = coopcharacter::list(*npc, "weapons");
    c.quick = coopcharacter::list(*npc, "quest_items");
    c.spells = coopcharacter::list(*npc, "spells");
    c.perks = coopcharacter::list(*npc, "perks");
    if (const auto* v = coopcharacter::field(*npc, "skills2")) {
        constexpr int slots[play::SkillCount] = {0, 1, -1, 3, 4, 5};
        for (int i = 0; i < play::SkillCount; ++i)
            if (slots[i] >= 0 && size_t(slots[i]) < v->bytes.size()) c.skills[size_t(i)] = v->bytes[size_t(slots[i])];
    }
    if (const auto* v = coopcharacter::field(*npc, "skills"); v && !v->bytes.empty()) c.skills[2] = v->bytes[0];
    reshape(c);
    out = std::move(c);
    return true;
}
// MpCharacter.finish: the kit cut to the chosen weapon, belt item and spell.
inline void finish(Character& c, const std::string& weapon, const std::string& belt, const std::string& spell) {
    const auto keep = [](std::vector<std::string>& list, const std::string& one) {
        const bool has = std::find(list.begin(), list.end(), one) != list.end();
        list.clear();
        if (has) list.push_back(one);
    };
    keep(c.weapons, weapon);
    keep(c.quick, belt);
    keep(c.spells, spell);
}
// Ready to leave the creation screen: the balance spent and a name typed.
inline bool complete(const Character& c) { return validAttributes(c) && !c.name.empty(); }
// MpCharacter.name_char_ok: digits, letters and the space (mask 3).
inline bool nameCharOk(char32_t c) {
    if (c == U' ') return true;
    if (c >= U'0' && c <= U'9') return true;
    if ((c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z')) return true;
    return c >= 0xC0 && c != 0xD7 && c != 0xF7 && c < 0x2000;
}
// MpCharacter.with_clan: "Name | Clan" unless the clan is empty.
inline std::string fullName(const std::string& name, const std::string& clan) {
    return clan.empty() ? name : name + " | " + clan;
}
// MpCharacter.next_file's number: the largest "<digits>.mp" + 1.
inline int nextFileNumber(const std::vector<std::string>& files) {
    int top = 0;
    for (const std::string& f : files) {
        const std::string low = lowerOf(f);
        if (low.size() < 4 || low.substr(low.size() - 3) != ".mp") continue;
        const std::string stem = low.substr(0, low.size() - 3);
        if (stem.find_first_not_of("0123456789") != std::string::npos || stem.size() > 9) continue;
        top = std::max(top, std::stoi(stem));
    }
    return top + 1;
}
// Session._ensure_lmp_hero / MpCharacter.accept: what a server takes from a client.
// A record's identity must be a real face of this database; the numbers stay in range.
struct Limits { float maxExp = 1.0e9f; int maxMoney = 99999999; int maxAttr = 500; };
inline bool accept(Character& c, const std::function<bool(const std::string&)>& isFace, const Limits& limits = {}) {
    if (c.prototype.size() > 64 || !isFace(c.prototype)) return false;
    const auto clampTo = [](float v, float top) { return std::isfinite(v) ? std::min(std::max(v, 0.0f), top) : 0.0f; };
    c.exp = clampTo(c.exp, limits.maxExp);
    c.expTotal = clampTo(c.expTotal, limits.maxExp);
    // CoopProgress.sanitize_hero clamps exp_debt with exp and exp_total (PAR-dcc24e4: a negative debt raised the
    // network experience weight sqrt(total - debt) without bound).
    c.debt = clampTo(c.debt, limits.maxExp);
    c.money = std::min(std::max(c.money, 0), limits.maxMoney);
    c.str = std::min(std::max(c.str, 1), limits.maxAttr);
    c.dex = std::min(std::max(c.dex, 1), limits.maxAttr);
    c.intel = std::min(std::max(c.intel, 1), limits.maxAttr);
    if (c.name.size() > 64) c.name.resize(64);
    return true;
}
// Session.lootable: an LMP hero's body is its owner's alone (no owner: any corpse).
inline bool bodyLootable(long long bodyOwner, long long player) { return bodyOwner < 0 || bodyOwner == player; }
// Session._lmp_respawn: what the body carries, "money[n]" and the whole bag as the taker's specs.
inline std::vector<std::string> bodyLoot(int lostMoney, const std::vector<std::pair<std::string, int>>& bag) {
    std::vector<std::string> out;
    if (lostMoney > 0) out.push_back("money[" + std::to_string(lostMoney) + "]");
    for (const auto& item : bag)
        if (item.second > 0) out.push_back(item.first + "[" + std::to_string(item.second) + "]");
    return out;
}
// LmpTravel.check_exits for one player: `exit` the open exit its heroes all stand in (-1 none),
// `automatic` the option auto_exit, `brief` a village-type zone, `busy` a conversation up.
struct PlayerExit { int autoExit = -2, armed = -1, pending = -1; };
// LmpTravel.check_exits' `automatic` for any player, the host too: the option, or in a village a hero the player
// steers (Session.walking_to_exit: direct control, a pad walk toward the exit), ONE-b2e11a9.
inline bool exitAutomatic(bool option, bool village, bool walking) { return option || (village && walking); }
enum class ExitStep { None, Leave, Box };
inline ExitStep exitStep(PlayerExit& o, int exit, bool automatic, bool brief, bool busy) {
    // A village: the campaign's own decision, by the first party record, without a box (a closed exit arrives
    // here as -1, CL-316).
    if (brief) return controls::villageExitLeaves(o.autoExit, o.armed, exit, automatic, busy || o.pending >= 0, false) ? ExitStep::Leave : ExitStep::None;
    if (o.autoExit == -2) {
        o.autoExit = exit;  // entering inside an exit does not automatically leave
        if (automatic) return ExitStep::None;
    }
    if (exit < 0) { o.autoExit = -1; return ExitStep::None; }
    if (busy || o.pending >= 0) return ExitStep::None;
    if (o.armed == exit || (automatic && exit != o.autoExit)) {
        o.armed = -1;
        o.autoExit = exit;
        o.pending = exit;
        return ExitStep::Box;
    }
    return ExitStep::None;
}
// Only the box offered to this player may be answered. Declining consumes it too.
inline bool answerExit(PlayerExit& player, int exit, bool accept) {
    if (exit < 0 || exit != player.pending) return false;
    player.pending = -1;
    return accept;
}
// LmpTravel.arm_exit: a move order into an open exit arms it; any other order clears it.
inline void armExit(PlayerExit& o, int exit, bool open, bool hasUnits) { o.armed = hasUnits && exit >= 0 && open ? exit : -1; }
// Session._construct_world on a guest: the overlay is the authority's quest (its last state message),
// never a cycle this process kept from hosting earlier (AUD-8420459).
inline std::string overlayQuest(bool guest, const std::string& cycleQuest, const std::string& knownQuest) {
    return guest ? knownQuest : (cycleQuest.empty() ? knownQuest : cycleQuest);
}
// SideQuests._lmp_complete: a hand-in pays every player in the game, each into its own purse (AUD-13463fe).
// A connected guest's hero and purse take it at once; a guest away at a base of its own holds no hero here,
// so the reward waits as a credit on the character it brings back. A disconnected guest (its hero kept only
// for a return) and a cached character no one plays now take nothing.
struct HandInPayees { std::vector<long long> live, atBase; };
inline HandInPayees handInPayees(const std::vector<long long>& cached, const std::vector<long long>& connected,
        const std::vector<long long>& atBase) {
    HandInPayees out;
    const auto has = [](const std::vector<long long>& v, long long x) { return std::find(v.begin(), v.end(), x) != v.end(); };
    for (long long owner : cached) {
        if (has(atBase, owner)) out.atBase.push_back(owner);
        else if (has(connected, owner)) out.live.push_back(owner);
    }
    for (long long owner : connected)
        if (!has(out.live, owner) && !has(atBase, owner)) out.live.push_back(owner);
    return out;
}
// PAR-94b7f79: game.exe's zone completion (CompleteZone 0x418ed0; ei-rebuild ServerSession::CompleteZone) gives
// every client its share of the "<zone>_3" briefing's reward, divided by the number of clients, at least 1: the
// gold is truncated, the experience kept whole. The players are the host and every payee (live or at a base).
struct HandInShare { int money = 0; float exp = 0; };
inline HandInShare handInShare(int money, float exp, size_t players) {
    const float n = float(players < 1 ? 1 : players);
    return {int(float(money) / n), exp / n};
}
// A held hand-in credit on the character a guest brings back from its base: money and experience to spend
// (the total too), within accept()'s limits.
struct HandInCredit { int money = 0; float exp = 0; };
inline void applyCredit(Character& c, const HandInCredit& credit, const Limits& limits = {}) {
    c.money = int(std::min<long long>((long long)c.money + credit.money, limits.maxMoney));
    c.exp = std::min(c.exp + credit.exp, limits.maxExp);
    c.expTotal = std::min(c.expTotal + credit.exp, limits.maxExp);
}
// GitHub #311: a player's network character is an original character (its prototype is that NPC's row), so the
// zone's own NPC of that prototype stood beside it with the same face. That NPC keeps its ids, script name, quests,
// dialogue, stats and gear, and wears the race's plain face (gear::PlainSkin) while a player's hero has its
// prototype. Kir, Zak and Kel keep theirs (owner, GitHub #311): Zak and Kir are the "Human Hero" prototype, Kel the
// script's merc2. heroPrototypes: the players' heroes' prototypes, lower case.
inline bool plainStoryFace(const std::string& prototype, const std::string& mobName, bool playerUnit,
                           const std::vector<std::string>& heroPrototypes) {
    const auto lower = [](std::string s) { for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; };
    const std::string proto = lower(prototype), mob = lower(mobName);
    if (playerUnit || proto.empty() || proto == "human hero" || mob == "merc2") return false;
    return std::find(heroPrototypes.begin(), heroPrototypes.end(), proto) != heroPrototypes.end();
}
} // namespace ei::lmp
