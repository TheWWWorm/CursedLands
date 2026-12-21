#pragma once
// A co-op guest's screens and rules, host authoritative: Session.apply_command's
// gates, Session._alone_exit_check, Session.hero_died / respawn, Revive,
// CoopProgress.with_purse / share_found / _credit_var / sanitize_hero. No engine.
#include "EIFormats_controls.h"
#include "EIFormats_field_input.h"
#include "EIFormats_progression.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ei::coopguest {
// A guest's self-cast tap waits this long for its cast clip to show before a refused order stops blocking
// the next tap (Game._self_cast_key_blocked's pending order, seen by a client).
constexpr double SelfCastOrderWait = 1.0;
// The host's running unit effects for a guest (unit.gd _buff_snapshot; UnitEffects): this world's epoch and
// baseline, a revision that moves on, one name per row (at most 64 bytes), its shown code, ticks and strength.
constexpr size_t MaxEffectRows = 256;
// CL-722: pages share one chunked visual document, one revision and one atomic commit.
// Single-page messages retain their original format. PackLimit also bounds serialized bytes.
constexpr size_t MaxEffectDocumentRows = 65536;
inline std::vector<int32_t> effectPages(size_t rows) {
    std::vector<int32_t> pages;
    if (rows > MaxEffectRows && rows <= MaxEffectDocumentRows)
        for (size_t i = 0; i < rows; i += MaxEffectRows)
            pages.push_back(int32_t(std::min(rows - i, MaxEffectRows)));
    return pages;
}
inline bool validEffectLedger(int64_t epoch, int64_t baseline, int64_t revision, int64_t wantEpoch, int64_t wantBaseline,
    int64_t lastRevision, size_t entities, size_t names, size_t shown, size_t ticks, size_t strengths,
    const int32_t* pages = nullptr, size_t count = 0) {
    if (entities > MaxEffectDocumentRows) return false;
    const auto expected = effectPages(entities);
    if (count != expected.size() || (count && (!pages || !std::equal(expected.begin(), expected.end(), pages)))) return false;
    return epoch == wantEpoch && baseline == wantBaseline && revision > lastRevision
        && names == entities && shown == entities && ticks == entities && strengths == entities;
}
// A ledger row's ticks word: the ticks left and whether the unit is named (magicfx "named", which a joiner's
// replay needs for the end warning as the host's RestoreBuffs has it: ONE-fx-ledger). Negative ticks read 0.
inline int32_t effectWord(int32_t ticks, bool named) {
    const int32_t t = ticks < 0 ? 0 : ticks > 0x3fffffff ? 0x3fffffff : ticks;
    return t * 2 + (named ? 1 : 0);
}
inline int32_t effectTicks(int32_t word) { return word < 0 ? 0 : word / 2; }
inline bool effectNamed(int32_t word) { return word > 0 && (word & 1) != 0; }

// One order a guest's screens send (Session.submit's dictionaries).
enum class Order : uint8_t {
    Press,        // CampView._press in the dressing screen: A item, B bag / worn / belt
    PressSpell,   // the skills screen's press: A item, Flag from the bag
    Trade,        // List1 buy, List2 sell
    Repair,       // List1
    RepairAll,
    Construct,    // A blueprint, B material, C spell
    Deconstruct,  // A item
    SpellConstr,  // the pile: A spell or keystone, B its origin, List1 runes, List2 their origins
    Train,        // A code, Flag perk
    Untrain,      // A code, Flag perk
    Refund,       // Flag full
    Click,        // Game.order_on over a unit: Entity, Flag double, Number 1 Shift held (add: no revive)
    Topic,        // Briefings.topic: A variable, Entity the partner
    DialogDone,   // "dialog_done": A variable
    DialogSkip,   // "dialog_skip"
    Belt,         // "use": A item
    Weapon,       // "select_weapon": A item
    Gait,         // "gait": Number 0 crawl, 1 kneel, 2 walk, 3 run
    Aggression,   // "aggression": Flag on
    Clock,        // "clock": Number the sector, 0 pause, 1 normal, 2 fast
    SideQuest,    // "side_quest": A the quest
    LeaveExit,    // "leave_exit" in LMP: Number the exit
    Swap,         // PlayerSwap.send: Number 0 request (Entity to), 1 withdraw, 2 set (List1 items, A money), 3 agree (Entity rev), 4 disagree
    Trading,      // NetStatus.set_trading: Flag the trader's screen is open
    MovieDone,    // "movie_done": Entity the movie's serial
    InspectPanel, // Entity or zero to stop, A epoch, B baseline, independent Sequence
    Lever,        // "use_lever": Entity the lever's NID, Flag run (double click)
    Steal,        // "steal": Entity the victim, Flag run
    Travel,       // Entity the open route offer, Number its option index (-1 stays)
    Count
};
// The camp's orders that act for its chosen character (FEICoopGuestOrder::Character: one of the player's own
// companions, Camp.party_units(player)); every other order is the hero's.
// AUD-1f8a004: training happens at a camp only. session.gd's train, untrain and refund handlers refuse elsewhere, and
// the host's own camp screen (UEICampSubsystem::TrainCharacter / RefundCharacter) checks CampAvailable; a guest's
// order is held to the same rule by the authority.
inline bool trainingOrder(Order o) { return o == Order::Train || o == Order::Untrain || o == Order::Refund; }
inline bool campOrderAllowed(Order o, bool campAvailable) { return campAvailable || !trainingOrder(o); }

inline bool characterOrder(Order o) {
    switch (o) {
    case Order::Press: case Order::PressSpell: case Order::Trade: case Order::Repair: case Order::RepairAll:
    case Order::Construct: case Order::Deconstruct: case Order::SpellConstr: case Order::Train: case Order::Untrain:
    case Order::Refund: case Order::Weapon: return true;
    default: return false;
    }
}

// Game.issue's ORDER_ACKS for a guest's field command (ei::coop::Action, as its byte): the code each ordered unit
// says on its player's machine (ei::acks MOVE 1, ATTACK 2, FOLLOW 7), -1 for none. Move and Swarm say MOVE, Attack
// ATTACK, Follow FOLLOW; a cast says its own when the AI takes it, Stop and the direct steering say nothing (a direct
// strike says ATTACK when it swings).
inline int orderAck(uint8_t action) {
    switch (action) {
    case 1: case 8: return 1;   // Move, Swarm
    case 3: return 2;           // Attack
    case 9: return 7;           // Follow
    default: return -1;         // Stop 2, Cast 4, DirectMove 5, DirectAttack 6, DirectRelease 7
    }
}

// Session zone state "levers" / "objs" / "add_mob" (session.gd): the host's mutable scenery, a whole snapshot
// per revision. Each section present in a message (revision >= 0) is newer than the last one taken.
inline constexpr std::size_t SceneryMaxLevers = 2048, SceneryMaxObjects = 8192, SceneryMaxFiles = 64;

// A camp pile on the wire: one entry per kind in first-seen order, "id" or "id*N" (a Shift-click's whole stack).
inline constexpr std::size_t MaxPileEntries = 64;
inline std::vector<std::string> packPile(const std::vector<std::string>& pile) {
    std::vector<std::string> ids;
    std::vector<std::size_t> counts;
    for (const auto& id : pile) {
        std::size_t i = 0;
        while (i < ids.size() && ids[i] != id) ++i;
        if (i == ids.size()) { ids.push_back(id); counts.push_back(0); }
        ++counts[i];
    }
    for (std::size_t i = 0; i < ids.size(); ++i)
        if (counts[i] > 1) ids[i] += "*" + std::to_string(counts[i]);
    return ids;
}
// The copies back; false (and nothing) for a malformed entry or more than `limit` copies in all.
inline bool unpackPile(const std::vector<std::string>& entries, std::size_t limit, std::vector<std::string>& out) {
    out.clear();
    if (entries.size() > MaxPileEntries) return false;
    for (const auto& e : entries) {
        std::string id = e;
        std::size_t n = 1;
        const auto star = e.rfind('*');
        if (star != std::string::npos) {
            const std::string digits = e.substr(star + 1);
            if (digits.empty() || digits.size() > 5 || digits.find_first_not_of("0123456789") != std::string::npos) { out.clear(); return false; }
            n = std::stoul(digits);
            id = e.substr(0, star);
            if (n < 2) { out.clear(); return false; }
        }
        if (id.empty() || id.size() > 128 || out.size() + n > limit) { out.clear(); return false; }
        out.insert(out.end(), n, id);
    }
    return true;
}

// order_path (unit.gd _send_motion_notice): the dots of one order, then its target; a whole notice or nothing.
inline constexpr std::size_t MaxOrderPathTicks = 512;
inline std::size_t orderPathTickIndex(std::size_t sentIndex, std::size_t routeTicks) {
    // Keep the first and last dots and distribute the packet budget along the route.
    return routeTicks > MaxOrderPathTicks
        ? sentIndex * (routeTicks - 1) / (MaxOrderPathTicks - 1)
        : sentIndex;
}
inline bool validOrderPath(int64_t epoch, int64_t activeEpoch, std::size_t entities, int dotsMode, std::size_t values) {
    return epoch > 0 && epoch == activeEpoch && entities == 1 && dotsMode >= 0 && dotsMode <= 3
        && values >= 3 && values % 3 == 0 && values / 3 - 1 <= MaxOrderPathTicks;
}
inline bool acceptScenery(int64_t epoch, int64_t baseline, int64_t activeEpoch, int64_t activeBaseline,
    int64_t leverRevision, int64_t objectRevision, int64_t lastLevers, int64_t lastObjects,
    std::size_t levers, std::size_t objects, std::size_t files) {
    if (epoch <= 0 || baseline <= 0 || epoch != activeEpoch || baseline != activeBaseline) return false;
    if (leverRevision < -1 || objectRevision < -1 || (leverRevision < 0 && objectRevision < 0)) return false;
    if ((leverRevision < 0 && (levers || files)) || (objectRevision < 0 && objects)) return false;
    if ((leverRevision >= 0 && leverRevision <= lastLevers) || (objectRevision >= 0 && objectRevision <= lastObjects)) return false;
    return levers <= SceneryMaxLevers && objects <= SceneryMaxObjects && files <= SceneryMaxFiles;
}

// Replaceable documents carry both complete sections. Either section may be
// unchanged while the other advances; an unchanged refresh repairs packet loss.
// Validate the whole document before the caller skips already-applied sections.
inline bool acceptScenerySnapshot(int64_t epoch, int64_t baseline, int64_t activeEpoch, int64_t activeBaseline,
    int64_t leverRevision, int64_t objectRevision, int64_t lastLevers, int64_t lastObjects,
    std::size_t levers, std::size_t objects, std::size_t files) {
    return epoch > 0 && baseline > 0 && epoch == activeEpoch && baseline == activeBaseline
        && leverRevision >= 0 && objectRevision >= 0
        && leverRevision >= lastLevers && objectRevision >= lastObjects
        && levers <= SceneryMaxLevers && objects <= SceneryMaxObjects && files <= SceneryMaxFiles;
}

// LeverSystem.receive on a client: a new state replays the host's motion (or settles there); the same state
// takes only the permission and the lock. `fresh`: the first snapshot after a baseline, which also takes a
// motion the guest's copy does not show.
enum class LeverApply { Permission, Settle, Resume };
inline LeverApply leverApply(int localState, bool localMoving, int rowState, bool rowMoving, bool fresh) {
    if (rowState != localState || (fresh && rowMoving != localMoving)) return rowMoving ? LeverApply::Resume : LeverApply::Settle;
    return LeverApply::Permission;
}

// CL-517: LeverSystem._sound runs on every peer for the host's switch. The host's row carries how many switches it
// sounded; a guest sounds when that count moved past the one it has seen (not when a state merely differs: a host
// restore or settle that never switched is silent). The first snapshot after a baseline only takes the count.
inline bool leverSounds(int seenSounds, int hostSounds, bool fresh) { return !fresh && hostSounds > seenSounds; }

struct PanelRequest {
    int64_t epoch=0, baseline=0, sequence=0, entity=0;
    bool matches(int64_t currentEpoch, int64_t currentBaseline) const {
        return epoch>0 && baseline>0 && sequence>0 && epoch==currentEpoch && baseline==currentBaseline;
    }
};

inline bool parsePanelGeneration(std::string_view text, int64_t& generation) {
    if (text.empty() || text.size()>19 || text.front()<'1' || text.front()>'9') return false;
    int64_t value=0;
    const char* end=text.data()+text.size();
    const auto result=std::from_chars(text.data(),end,value);
    if (result.ec!=std::errc{} || result.ptr!=end) return false;
    generation=value;
    return true;
}

// Independent monotonic serial within the active baseline. A valid zero
// entity explicitly clears the subscription without changing gameplay acks.
inline bool acceptPanelRequest(PanelRequest& current, const PanelRequest& request, int64_t epoch, int64_t baseline) {
    if (!request.matches(epoch,baseline) || request.entity<0
        || (current.matches(epoch,baseline) && request.sequence<=current.sequence)) return false;
    current=request;
    return true;
}

inline constexpr std::size_t HitFeedbackMaxQueue=128, HitFeedbackMaxBatch=16;
inline constexpr float HitFeedbackMaxAge=1.0f;

struct HitFeedback {
    int64_t sequence=0, entity=0;
    int32_t number=0;
    uint8_t flags=0;  // backstab, head, electrical, XP
    int32_t bloodPart=-1, bloodType=0;
    float bloodLoss=0.0f, age=0.0f;
};

// A missed blow's row (unit.gd strike_miss): alone, no number and no blood (ONE-miss).
inline constexpr uint8_t HitMiss=16;
inline bool validHitFeedback(const HitFeedback& hit) {
    if (hit.sequence<=0 || hit.entity<=0 || hit.number<0 || hit.flags>31
        || (hit.flags&8 && hit.flags!=8) || (hit.flags&HitMiss && (hit.flags!=HitMiss || hit.number!=0)) || !std::isfinite(hit.age)
        || hit.age<0.0f || hit.age>HitFeedbackMaxAge) return false;
    if (hit.bloodPart==-1) return hit.bloodType==0 && hit.bloodLoss==0.0f;
    return hit.flags!=8 && hit.flags!=HitMiss && hit.bloodPart>=0 && hit.bloodPart<6
        && hit.bloodType>=1 && hit.bloodType<=8
        && std::isfinite(hit.bloodLoss) && hit.bloodLoss>0.0f && hit.bloodLoss<=1.0f;
}

// Gaps are normal when a subject is hidden or feedback expires under load.
inline bool acceptHitFeedbackBatch(int64_t epoch, int64_t baseline, int64_t activeEpoch, int64_t activeBaseline,
                                   const HitFeedback* rows, std::size_t count, int64_t& last) {
    if (epoch<=0 || baseline<=0 || epoch!=activeEpoch || baseline!=activeBaseline
        || !rows || !count || count>HitFeedbackMaxBatch) return false;
    int64_t through=last;
    for (std::size_t i=0; i<count; ++i) {
        if (!validHitFeedback(rows[i]) || rows[i].sequence<=through) return false;
        through=rows[i].sequence;
    }
    last=through;
    return true;
}

// Character management is a village's or the map camp's (Session.camp_available);
// the belt and the weapon choice work in the field too (Session._item_command).
inline bool needsCamp(Order o) {
    switch (o) {
    case Order::Press: case Order::PressSpell: case Order::Trade: case Order::Repair: case Order::RepairAll:
    case Order::Construct: case Order::Deconstruct: case Order::SpellConstr: case Order::Train: case Order::Untrain: case Order::Refund:
    case Order::Swap:
        return true;
    default: return false;
    }
}
// Trades, repair and the constructors need a trader's record open in a village (Session.shop_id).
inline bool needsShop(Order o) {
    return o == Order::Trade || o == Order::Repair || o == Order::RepairAll || o == Order::Construct
        || o == Order::Deconstruct || o == Order::SpellConstr;
}
using ei::progression::campAvailable;
// A guest's order as the command the village rule judges (Session.command_allowed): a belt use is a cast, a lever
// a use, and the dial's gait and aggression their own.
inline controls::Command orderCommand(Order o) {
    switch (o) {
        case Order::Belt: return controls::Command::Cast;
        case Order::Aggression: return controls::Command::Aggression;
        case Order::Gait: return controls::Command::Gait;
        case Order::Lever: return controls::Command::Use;
        case Order::Steal: return controls::Command::Steal;
        default: return controls::Command::Other;
    }
}
// Session.apply_command's gate for a guest's order. `unitDead`: the hero lies
// dead, which leaves conversations already running to be closed and nothing else.
inline bool orderAllowed(Order o, bool village, bool mapOpen, bool unitDead, bool shopKnown, int gait = 2) {
    if (o >= Order::Count || o == Order::InspectPanel) return false;  // handled as an independent read request
    if (o == Order::Travel) return mapOpen;
    if (o == Order::Gait && (gait < 0 || gait > 3)) return false;
    // A pending LMP exit confirmation can arrive after the hero falls. Its
    // owner, exit number and current open state are checked in the world.
    if (o == Order::DialogDone || o == Order::DialogSkip || o == Order::LeaveExit) return true;
    // Session.command_allowed, the host's own list (controls::commandAllowed): a village takes no belt item, no
    // aggression, no switch and no theft, and of the gaits only walking and running (ONE-village).
    if (!controls::commandAllowed(village, orderCommand(o), gait)) return false;
    // The clock and a village's offers are the player's, not its hero's.
    if (o == Order::Clock || o == Order::SideQuest || o == Order::Trading || o == Order::MovieDone) return true;
    // A withdrawal always goes through (Esc, Exit, a closing screen).
    if (o == Order::Swap && gait == 1) return true;
    if (unitDead) return false;
    if (needsCamp(o) && !campAvailable(village, mapOpen)) return false;
    if (needsShop(o) && !(village && shopKnown)) return false;
    return true;
}

// The authority owns all destination, entrance, time and island-return data.
// Even if the same map opens again, a reply to the old offer has expired.
constexpr bool leadsCampaign(int64_t owner, int64_t leader) {
    return owner > 0 && owner == leader;
}
inline bool canPickRoute(int64_t owner, int64_t leader, int64_t sent, int64_t current, int index, int count) {
    return leadsCampaign(owner, leader) && sent > 0 && sent == current && index >= -1 && index < count;
}

// Game.pending_target's belt modes (3 and 4) and Session "use" with a target.
struct BeltItem {
    bool wand = false, potion = false, point = false;
    float charge = 0.0f, mana = 0.0f;
    bool cannotCast = false;
};
enum class BeltAim { None, Unit, Point };
// `living`: the click found a living unit; `holder`: that unit holds the item;
// `ground`: the click found a place that is not the (0, 0) sentinel.
inline BeltAim beltAim(const BeltItem& b, bool living, bool holder, bool ground) {
    if (!b.wand && !b.potion) return BeltAim::None;
    if (b.wand && (b.charge < b.mana || b.cannotCast)) return BeltAim::None;
    if (!b.point) return living && (b.wand || holder) ? BeltAim::Unit : BeltAim::None;
    return living || ground ? BeltAim::Point : BeltAim::None;
}
// AEIPlayerController::CastOn's belt branch on every seat (the host's own pick and a guest's aimed use):
// the item's gate (beltAim), then Game.pending_in_range and the spell's target kind, as for a spell.
inline controls::CastTarget beltCastTarget(const BeltItem& b, bool unitFlag, bool living, bool holder, bool ground,
                                           bool inPlace, double distance, double range) {
    if (beltAim(b, living, holder, ground) == BeltAim::None) return controls::CastTarget::None;
    return controls::castTarget(unitFlag, b.point, living, ground, inPlace, distance, range);
}
// BeltStrip.use without the modifier: only a wand (5) or a potion (8) with a
// spell waits for a target; the same item again ends the choice.
inline bool beltArms(int kind, bool hasSpell) { return (kind == 5 || kind == 8) && hasSpell; }

// Game.set_speed's messages: a guest needs the permission of the sector it presses.
// Permission bits as ei::netmenu::Permission (pause 1, speed 2).
inline bool clockPermitted(int sector, int mask) { return (mask & (sector == 0 ? 1 : 2)) != 0; }
// Session.coop_clock_enabled (AUD-93ee3bd): solo play always has its clock; a co-op session only with the shared
// clock option on. Both seats' dials, the host's keys and the pause admission ask it. The network game (LMP) follows
// the same option (GitHub #281, owner decision Q-15 2026-11-24, restoring GitHub #126): Godot's rule kept LMP at
// normal speed always.
// A co-op village has no clock either (CL-166, owner decision 2026-11-21): the original's village screen ignores the
// pause and speed actions and builds no clock dial (CBriefingScreen::OnKeyDown 0x6034a0, CHudClock::SetupVanilla
// 0x6484e0 only from CBattleScreen::CreateScreen 0x635210), so the shared world runs for every player there.
inline bool sharedClock(bool coopSession, bool optionOn, bool village = false) {
	return !coopSession || (optionOn && !village);
}
// Session.set_coop_clock: a speed permission alone never resumes a paused game.
inline bool clockKeepsPause(int sector, bool paused, int mask) { return sector != 0 && paused && (mask & 1) == 0; }
// Session.can_quick_save_load on every seat (the host holds every permission); bits save 4, load 8; LMP keeps no saves.
// GitHub #314 stage 2 (owner Q-143): no save either while the party is split (a guest away at the base), an interim limit
// the player is told about. A load is free then: it brings the guest back with the party (owner Q-154).
// PAR-7727972: the reason, in that order (LMP keeps no saves, a split party, the host's permission), so a refusal says
// why; before, every one said the host had not allowed it, and no guest knew the party was split.
enum class QuickRefusal { None, Lmp, Split, Host };
inline QuickRefusal quickRefusal(bool save, int mask, bool lmp, bool split) {
    if (lmp) return QuickRefusal::Lmp;
    if (save && split) return QuickRefusal::Split;
    return (mask & (save ? 4 : 8)) != 0 ? QuickRefusal::None : QuickRefusal::Host;
}

// GitHub #314 stage 2 (owner Q-86, Q-93): a guest's own round trip from the host's zone to the allod's base village
// and back, the host staying. ToBase: a guest outside LMP, alive, in the host's zone, at an open exit that leads
// straight to the base, which has a saved campaign state to rebuild from (a base never visited is refused, Q-97).
// BackToHost: any exit of the base while the guest is there and the host is not, whatever the base's story lock says,
// so the guest is never stranded. Everything else is the party's ordinary travel (None).
enum class SoloTrip { None, ToBase, BackToHost };
struct SoloTripCase {
    bool guest = false, lmp = false, heroAlive = false, exitOpen = false, baseStored = false;
    std::string playerZone, hostZone, exitTarget, base;
};
inline SoloTrip soloTrip(const SoloTripCase& c) {
    const auto low = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
        return s;
    };
    const std::string player = low(c.playerZone), host = low(c.hostZone), target = low(c.exitTarget), base = low(c.base);
    if (!c.guest || c.lmp || base.empty() || player.empty() || host.empty()) return SoloTrip::None;
    if (player == base && host != base) return SoloTrip::BackToHost;
    if (player == host && host != base && target == base && c.exitOpen && c.heroAlive && c.baseStored)
        return SoloTrip::ToBase;
    return SoloTrip::None;
}

// CoopGuestRoles: a guest's counterpart of the story's temporary parties.
inline bool temporaryParty(bool astral, const std::string& party) {
    return astral ? party == "Shaina" : party == "HeroAlone" || party == "Pretty" || party == "JunParty";
}
// seed_role: the role's protagonist and what comes over from the player's own hero and bag.
struct Role { std::string prototype, unit; bool copyStats = false, copyItems = false, moveBag = false; };
inline Role seedRole(const std::string& party) {
    if (party == "Shaina") return {"merc8", "merc8"};
    if (party == "HeroAlone") return {"Human Hero Hadagan", "Hero", true};
    if (party == "Pretty") return {"Human Hadagan Pretty", "Nalo"};
    if (party == "JunParty") return {"Jun Male Hero", "JunBoy", true, true, true};
    return {};
}
// CoopGuestRoles.operation: leaving a role, a class-only guest's findings return once to the host's
// bag; a guest with its own purse keeps the role's bag with the role.
inline bool roleFindsGoToHost(bool sharedGuest, bool leavingToNormal) { return sharedGuest && leavingToNormal; }

// Session "travel" and "leave_exit": the party leader (player 0) decides while
// present; anyone else's map only shows the routes.
inline bool mayPickTravel(int player, bool hostPresent) { return player == 0 || !hostPresent; }
inline bool mayLeaveZone(int player) { return player == 0; }

// Session._party_exit and LmpTravel._party_exit. Include one result per living hero.
// An empty party, anyone outside and any disagreement all mean no common exit.
struct PartyExits {
    int index = -1;
    bool same = true;
    void include(int n) {
        same = same && n >= 0 && (index < 0 || n == index);
        index = n;
    }
    int shared() const { return same ? index : -1; }
};

// Session._alone_exit_check consumes the same open party exit as the leave check.
// Only the notice and its once-per-stay memory belong here.
inline int aloneExit(int n, int leaderExit, int& told) {
    if (n < 0 || n == leaderExit) { told = -1; return -1; }
    if (told == n) return -1;
    told = n;
    return n;
}

// Session.hero_died in co-op: the game ends when every player's hero is dead;
// otherwise with the revive option on the body waits for a companion or the
// next zone, off it rises by itself after RESPAWN_DELAY.
enum class Death : uint8_t { GameOver, WaitForHelp, Respawn };
constexpr float RespawnDelay = 5.0f;
inline Death onHeroDied(int livingHeroes, bool reviveOption) {
    if (livingHeroes <= 0) return Death::GameOver;
    return reviveOption ? Death::WaitForHelp : Death::Respawn;
}
struct Toll { int money = 0; float debt = 0; };
// Session.respawn in co-op: the purse pays "Lost Money", the debt grows by "Lost XP" x the total.
inline Toll respawnToll(int money, float totalExperience, float lostMoney, float lostXp) {
    return {int(std::lround(double(money) * lostMoney)), lostXp * totalExperience};
}
// Revive.can_help / revivable, seen from any player's hero (not only the body's own party).

// ---------------------------------------------------------------- shared loot
// A purse: "campaign" (the host and class heroes) or a guest's own ("p<slot>").
struct Purse { int player = 0; std::string key; };
inline std::string purseKey(int player, bool ownPurse) { return ownPurse && player > 0 ? "p" + std::to_string(player) : "campaign"; }
// AUD-987927e: foundItems from the bag's own counts (id, count, in the bag's order), without a string per copy: the
// same items in the same order (each id's copies past its count before, grouped where the bag lists it).
inline std::vector<std::string> foundCounts(const std::map<std::string, int>& before, const std::vector<std::pair<std::string, int>>& after) {
    std::vector<std::string> got;
    for (const auto& [id, count] : after) {
        const auto it = before.find(id);
        for (int i = it == before.end() ? 0 : it->second; i < count; ++i) got.push_back(id);
    }
    return got;
}
// CoopProgress._found: what came into the purse since `before`, as a multiset.
inline std::vector<std::string> foundItems(const std::vector<std::string>& before, const std::vector<std::string>& after) {
    std::map<std::string, int> left;
    for (const auto& x : before) ++left[x];
    std::vector<std::string> got;
    for (const auto& x : after) {
        auto it = left.find(x);
        if (it != left.end() && it->second > 0) --it->second;
        else got.push_back(x);
    }
    return got;
}
// CoopProgress._give_copies: the purses that get a copy of what `finder` found
// in `foundIn` and the players told about it. Players sharing a bag get one copy
// between them, none when it is the finder's own.
struct Copies { std::vector<std::string> purses; std::vector<int> told; };
inline Copies copiesFor(int finder, const std::string& foundIn, const std::vector<Purse>& players) {
    Copies out;
    std::vector<std::string> given{foundIn};
    for (const Purse& p : players) {
        if (p.player == finder || p.key == foundIn) continue;
        if (std::find(given.begin(), given.end(), p.key) == given.end()) {
            given.push_back(p.key);
            out.purses.push_back(p.key);
        }
        out.told.push_back(p.player);
    }
    return out;
}
// CoopProgress.sharing: the host's option, more than one player.
inline bool sharing(int option, int players) { return option != 0 && players > 1; }

// ---------------------------------------------------------------- a brought hero
constexpr int MoneyMax = 99999999, BagMax = 2000, BeltMax = 4, WeaponMax = 4;
inline float clampExperience(float v) { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0e9f) : 0.0f; }
inline int clampMoney(int v) { return std::clamp(v, 0, MoneyMax); }
// CampaignState.cap_belt: the belt's four; the extras go to the bag.
inline std::vector<std::string> capBelt(std::vector<std::string>& belt) {
    std::vector<std::string> extras;
    if (int(belt.size()) > BeltMax) {
        extras.assign(belt.begin() + BeltMax, belt.end());
        belt.resize(BeltMax);
    }
    return extras;
}
// The save's protagonist: LiA's temporary Shaina stands in for FSusel (CoopProgress.main_party).
inline std::string mainParty(bool astral, const std::string& currentParty, bool hasSusel) {
    if (!astral) return "";
    return currentParty == "Shaina" && hasSusel ? "FSusel" : currentParty;
}

// ---------------------------------------------------------------- progress credit
// CoopProgress.zone_entered: the zone left is credited as it was left to a joiner that was there,
// in step and clean the whole time (not after a load, and not on the session's first zone).
inline bool creditZoneState(bool first, bool loading, bool inSync, bool clean, bool present) {
    return !first && !loading && inSync && clean && present;
}
// CoopProgress._settle: a side quest's change (was -> now) goes to a joiner in step whose own copy stood
// as the host's did; any other joiner's story has diverged (no longer clean).
enum class SideCredit { None, Give, Dirty };
inline SideCredit creditSideQuest(bool inSync, const std::string& mine, const std::string& was, const std::string& now) {
    if (was == now) return SideCredit::None;
    return inSync && mine == was ? SideCredit::Give : SideCredit::Dirty;
}
// CoopProgress._acknowledged_source: the save a returning player brings was made from every package of
// its tally up to the host's entry (its applied sequence for that tally is at least the entry's).
inline bool acknowledgedSource(int64_t entrySequence, bool broughtKnowsTally, int64_t broughtSequence) {
    return entrySequence > 0 && broughtKnowsTally && broughtSequence >= entrySequence;
}
// CoopProgress.excluded.
inline bool excludedVar(const std::string& key) {
    auto starts = [&key](const char* p) { return key.rfind(p, 0) == 0; };
    return key == "gtime" || key == "constr.current" || starts("zs.") || starts("zt.") || starts("apartyn") || starts("adeadn")
        || starts("z.mpgame") || starts("z.MPGame")
        // CampaignState.is_player_var: a player's own mercenary talks (amerc_*, b.merc<N>.n*), per player.
        || starts("amerc_") || (starts("b.merc") && key.find(".n") != std::string::npos);
}
struct Joiner { bool inSync = false, clean = false, present = false, active = true; };
// CoopProgress._on_peer_gone: an absent player is credited nothing until it is back (AUD-bf4c5be).
inline void detach(Joiner& j) { j.active = false; j.present = false; j.clean = false; }
// CoopProgress.on_hello for a joiner already in this session (a reconnect).
inline void reattach(Joiner& j, bool matching, bool reachedHere) {
    j.active = true; j.present = matching; j.clean = matching; j.inSync = matching || reachedHere;
}
// CoopProgress._settle: a change of the campaign's quest item (had -> has) is this joiner's when it is still in the
// session (e.active; PAR-e9ba709: a disconnected joiner was still credited, AUD-bf4c5be's guard had missed this
// rule), shares the host's story there (e.in_sync) and its own copy stood as the host's did before the change.
inline bool creditQuestItem(const Joiner& j, bool joinerHas, bool had, bool has) {
    return had != has && j.active && j.inSync && joinerHas == had;
}
// GiveWithQuest: Give, and the objective's parent quest q.<zone>.<quest> at the host's value too (PAR-48a629c).
enum class Credit : uint8_t { Skip, Give, Dirty, GiveWithQuest };
inline bool sameFloat(float a, float b) { return std::fabs(a - b) <= 1e-4f * std::max(1.0f, std::max(std::fabs(a), std::fabs(b))); }
// CoopProgress._credit_var: `mine` the joiner's value, `questMine` its value of
// the quest the variable belongs to, `reachedQuestZone` _reached for its zone, `hostQuest` the host's value of that quest.
inline Credit creditVar(const std::string& key, float oldValue, float newValue, float mine, float questMine,
    const Joiner& j, bool reachedQuestZone, float hostQuest = 0.0f) {
    if (!j.active || excludedVar(key) || sameFloat(mine, newValue)) return Credit::Skip;
    if (j.inSync && j.clean && j.present && sameFloat(mine, oldValue)) return Credit::Give;
    const bool quest = key.rfind("q.", 0) == 0 && std::count(key.begin(), key.end(), '.') >= 2;
    if (quest) {
        if (questMine >= 2.0f || !(j.inSync || reachedQuestZone) || !(newValue > mine || sameFloat(mine, oldValue))) return Credit::Dirty;
        // The host had the quest already: the joiner gets it now too (an objective's, not the quest's own change).
        const bool objective = std::count(key.begin(), key.end(), '.') >= 3;
        return objective && hostQuest > questMine && hostQuest < 2.0f ? Credit::GiveWithQuest : Credit::Give;
    }
    return j.inSync && sameFloat(mine, oldValue) ? Credit::Give : Credit::Dirty;
}
// CoopProgress._reached: visited, or opened on the travel map.
inline bool reachedZone(bool visited, float zoneVar) { return visited || zoneVar >= 1.0f; }

// CoopProgress._admit_new_origin: a pristine new hero (the menu's New hero, nothing earned) joining a host
// that still stands at the original campaign's untouched opening (gz1g, its lead the lone Human Hero, no
// quests, quest items, side quests or other zones, only the opening's own variables at 1) shares that
// story from its start: it joins in step, clean and present, and takes the opening variables as credits.
// Returns false (no admission) otherwise; `opening` then stays empty.
inline const char* const OpeningVars[] = {"Said1", "ZT1", "b.bz2g.z0", "z.gz1g_gz2g", "z.gz2g_gz3g", "AnimPray"};
struct OriginHost {
    bool loading = false;
    bool originalCampaign = false;
    std::string zone;                       // the host's current zone
    std::vector<std::string> zones;         // zones visited or stored by the host's campaign
    bool sideQuests = false, questItems = false, quests = false, followers = false;
    int leadHeroes = 0;                     // the host's lead heroes (Party heroes, not mercenaries)
    std::string leadPrototype;
    std::vector<std::pair<std::string, float>> vars;
};
inline bool admitNewOrigin(bool pristineGuest, const OriginHost& h, std::vector<std::pair<std::string, float>>& opening) {
    opening.clear();
    if (!pristineGuest || h.loading || !h.originalCampaign || h.zone != "gz1g" || h.sideQuests || h.questItems || h.quests
        || h.followers || h.leadHeroes != 1 || h.leadPrototype != "Human Hero")
        return false;
    for (const std::string& z : h.zones)
        if (z != "gz1g") return false;
    std::vector<std::pair<std::string, float>> found;
    for (const auto& v : h.vars) {
        if (excludedVar(v.first)) continue;
        bool known = false;
        for (const char* o : OpeningVars) known = known || v.first == o;
        if (!known || !sameFloat(v.second, 1.0f)) return false;
        found.push_back(v);
    }
    opening = std::move(found);
    return true;
}

// coop_checkpoint.gd: provenance for a complete shared story checkpoint. `storyText` is the canonical text
// a signature hashes (Checkpoint.signature): the story's non-zero variables that are not excluded, the zones
// reached, the side quests, the quest items, the zone and the lead hero's prototype. Personal training and
// inventory are left out. This is a consistency checksum, not client authentication.
struct Story {
    std::map<std::string, float> vars;
    std::vector<std::string> visited;
    std::map<std::string, std::string> sideQuests;
    std::map<std::string, int> questItems;
    std::string zone;
    std::string leadPrototype;
};
inline std::string lowerAscii(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}
inline std::string storyText(const Story& s) {
    std::string out = "vars{";
    char number[32];
    for (const auto& v : s.vars) {
        if (v.second == 0.0f || excludedVar(v.first)) continue;
        std::snprintf(number, sizeof(number), "%.9g", double(v.second));
        out += v.first + "=" + number + ";";
    }
    std::vector<std::string> visited;
    for (const std::string& z : s.visited) if (!z.empty()) visited.push_back(lowerAscii(z));
    std::sort(visited.begin(), visited.end());
    visited.erase(std::unique(visited.begin(), visited.end()), visited.end());
    out += "}visited{";
    for (const std::string& z : visited) out += z + ";";
    out += "}sides{";
    for (const auto& q : s.sideQuests) out += q.first + "=" + q.second + ";";
    out += "}items{";
    for (const auto& q : s.questItems) if (q.second > 0) out += q.first + "=" + std::to_string(q.second) + ";";
    out += "}zone{" + lowerAscii(s.zone) + "}lead{" + s.leadPrototype + "}";
    return out;
}
// Checkpoint.eligible: a returning player resumes at the host's checkpoint (shared, clean) only when its
// brought save carries this tally's receipt, the receipt is the brought story's own signature (unchanged
// since that package), the host's story and world are what they were when the package was made, and the
// lead hero is the same kind.
struct Eligibility {
    std::string receipt, broughtSignature;
    std::string checkpointHost, hostSignature;
    std::string checkpointWorld, worldSignature;
    std::string savedLead, broughtLead;
};
inline bool checkpointEligible(const Eligibility& e) {
    return !e.receipt.empty() && e.receipt == e.broughtSignature
        && !e.checkpointHost.empty() && e.checkpointHost == e.hostSignature
        && !e.checkpointWorld.empty() && e.checkpointWorld == e.worldSignature
        && !e.savedLead.empty() && e.savedLead == e.broughtLead;
}
// Checkpoint.clear_story: a package replacing the save's checkpoint first clears its story variables.
inline bool clearedByCheckpoint(const std::string& key) { return !excludedVar(key); }

// GH-316 (owner, Q-89): a guest joining a game loaded from a save chooses its hero from the heroes the save holds
// for guests, instead of being matched by its player name: continue one of them (Continue), make a new hero (New: the
// class hero or the fresh campaign hero it chose before joining) or bring the hero of one of its own saves (Import).
// Before, a guest bringing a save's hero while the host's save held its class hero deployed that save's main hero
// (Zak) and left its own row unclaimed. The host decides; every seat reads the same offers.
enum class HeroClaim : uint8_t { None = 0, Continue = 1, New = 2, Import = 3 };
// How long the host holds a guest's first deployment for its answer before going on as before (by player name).
constexpr double HeroClaimWait = 90.0;
struct SavedHero {
    std::string key, name, prototype;
    float experience = 0;
    std::vector<std::string> gear;  // worn and held items' prototypes
    bool classHero = false;         // a class hero on the campaign purse (CL-234), not the player's own save
    bool occupied = false;          // in the offers: another player is that hero now
};
// Holders: the saved row's key -> the player holding it (the one it was restored to, or whose claim took it).
inline std::vector<SavedHero> heroOffers(const std::vector<SavedHero>& rows, const std::map<std::string, int64_t>& holders, int64_t self) {
    std::vector<SavedHero> out;
    for (const SavedHero& row : rows) {
        if (row.key.empty()) continue;
        SavedHero offer = row;
        const auto it = holders.find(row.key);
        offer.occupied = it != holders.end() && it->second != self;
        out.push_back(std::move(offer));
    }
    return out;
}
inline bool claimAllowed(const std::vector<SavedHero>& rows, const std::map<std::string, int64_t>& holders, int64_t self,
    HeroClaim claim, const std::string& key) {
    if (claim == HeroClaim::New || claim == HeroClaim::Import) return true;
    if (claim != HeroClaim::Continue) return false;
    for (const SavedHero& offer : heroOffers(rows, holders, self))
        if (offer.key == key) return !offer.occupied;
    return false;
}
// The saved row a player's first deployment reads: the one it continues, none when it makes or brings another hero,
// and without an answer the row of its player name (the behaviour before GH-316).
inline std::string claimedRowKey(HeroClaim claim, const std::string& claimedKey, const std::string& nameKey) {
    if (claim == HeroClaim::Continue) return claimedKey;
    if (claim == HeroClaim::New || claim == HeroClaim::Import) return std::string();
    return nameKey;
}
// Whether the hero brought from the guest's own save is used. Continuing a class hero of the host's save never takes
// the brought save's hero (it was Zak); continuing a player's own-purse row keeps its brought co-op save, which
// resumes that row's tally (CoopProgress.on_hello). A new hero is the class one, not a brought one.
inline bool useBrought(HeroClaim claim, bool rowClassHero) {
    if (claim == HeroClaim::Continue) return !rowClassHero;
    return claim != HeroClaim::New;
}
// The host waits for an offered guest's answer, for at most HeroClaimWait.
inline bool awaitClaim(bool offered, HeroClaim claim, double now, double offeredAt) {
    return offered && claim == HeroClaim::None && now - offeredAt < HeroClaimWait;
}

} // namespace ei::coopguest
