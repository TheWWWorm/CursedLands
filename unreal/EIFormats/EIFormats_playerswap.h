#pragma once
// game/player_swap.gd PlayerSwap: two players exchange bag items and money.
// The host keeps every offer; a player has at most one, to one other player.
// Two offers pointing at each other are paired (both swap screens open). A
// change to an offer bumps its revision and clears both agreements; the swap
// commits when both agreed, each to the other's current revision. Items move
// from the bag into the offer as the pile changes (escrow) and come back when
// the offer is withdrawn. Players are the session's owner ids.
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <tuple>
#include <string>
#include <vector>

namespace ei::swap {

constexpr int Pile = 8;                 // distinct exact-item stacks per pile
constexpr int MoneyDigits = 9;
constexpr int MoneyMax = 999999999;
constexpr int MaxItems = 4096;          // Session.MAX_TRADE_ITEMS (AUD-b558b52: was 64, so a 65-copy stack was refused)

// Host-only identity. A numeric owner can play multiple parties, and several
// owners may share the campaign's current party.
struct PurseId {
    int64_t account = -1;
    std::string party;
    bool operator==(const PurseId& o) const { return account == o.account && party == o.party; }
    bool operator<(const PurseId& o) const { return std::tie(account, party) < std::tie(o.account, o.party); }
};
using Bag = std::map<std::string, int>;

struct Offer {
    int64_t to = -1;
    std::vector<std::string> items;
    int money = 0;
    bool agreed = false;
    int rev = 1, ack = 0;
    bool paired = false;
    std::optional<PurseId> source;
    bool operator==(const Offer& o) const {
        return to == o.to && items == o.items && money == o.money && agreed == o.agreed && rev == o.rev && ack == o.ack && paired == o.paired && source == o.source;
    }
};
using Table = std::map<int64_t, Offer>;

// The host's purse access: a player's bag (a multiset of exact item strings as
// counts) and money; `separate` tells whether two players keep different bags.
struct Purses {
    std::function<std::map<std::string, int>&(int64_t)> bag;
    std::function<int(int64_t)> money;
    std::function<void(int64_t, int)> setMoney;
    std::function<bool(int64_t, int64_t)> separate;
    std::function<bool(int64_t)> present;   // in the session, in a place where swaps work
    // camp_view.gd bag_items: the campaign's quest items stay out of a swap (the story's HaveItem
    // reads the shared bag). Unset: no item is one.
    std::function<bool(const std::string&)> questItem;
    std::function<PurseId(int64_t)> identity;
    std::function<Bag*(const PurseId&)> bagFor;
};

// What the host must tell players: textslmp lmp_trade_requested / lmp_trade_canceled
// (with the other player's id) and "The swap was cancelled." (who = -1).
struct Note {
    int64_t to = -1;
    std::string key;
    int64_t who = -1;
};
struct Result {
    bool changed = false;     // publish the table
    bool committed = false;
    bool refundBlocked = false;
    std::vector<Note> notes;
};

inline const Offer* find(const Table& t, int64_t p) {
    const auto it = t.find(p);
    return it == t.end() ? nullptr : &it->second;
}
// partner(): both offers point at each other and are paired.
inline int64_t partner(const Table& t, int64_t me) {
    const Offer* m = find(t, me);
    if (!m || !m->paired) return -1;
    const Offer* o = find(t, m->to);
    return o && o->to == me ? m->to : -1;
}
inline bool weOffer(const Table& t, int64_t me, int64_t idx) {
    const Offer* m = find(t, me);
    return m && m->to == idx;
}
inline bool theyOffer(const Table& t, int64_t me, int64_t idx) {
    const Offer* o = find(t, idx);
    return o && o->to == me;
}
// _has_items: every item of `items` lies in `bag` (multiset).
inline bool hasItems(std::map<std::string, int> bag, const std::vector<std::string>& items) {
    for (const std::string& it : items) {
        auto f = bag.find(it);
        if (f == bag.end() || f->second <= 0) return false;
        --f->second;
    }
    return true;
}
// Eight distinct stacks at most, MaxItems copies at most.
inline bool pileFits(const std::vector<std::string>& items) {
    if (int(items.size()) > MaxItems) return false;
    std::vector<std::string> d = items;
    std::sort(d.begin(), d.end());
    return int(std::unique(d.begin(), d.end()) - d.begin()) <= Pile;
}

// AUD-b558b52: a pile on the wire, a guest's set command and the offers the host publishes, as its stacks
// ("<count>|<item>", in the order the copies first appear) instead of one string per copy, so the at most eight stacks
// of up to MaxItems copies fit the guest order's 64-entry lists. unpackPile gives the copies back; false for a
// malformed stack or more than MaxItems copies.
inline std::vector<std::string> packPile(const std::vector<std::string>& items) {
    std::vector<std::pair<std::string, int>> stacks;
    for (const std::string& it : items) {
        auto f = std::find_if(stacks.begin(), stacks.end(), [&it](const auto& s) { return s.first == it; });
        if (f == stacks.end()) stacks.push_back({it, 1});
        else ++f->second;
    }
    std::vector<std::string> out;
    for (const auto& [it, n] : stacks) out.push_back(std::to_string(n) + "|" + it);
    return out;
}
inline bool unpackPile(const std::vector<std::string>& stacks, std::vector<std::string>& out) {
    out.clear();
    for (const std::string& s : stacks) {
        const size_t bar = s.find('|');
        if (bar == std::string::npos || bar == 0 || bar > 4 || bar + 1 >= s.size()) return false;
        int n = 0;
        for (size_t i = 0; i < bar; ++i) {
            if (s[i] < '0' || s[i] > '9') return false;
            n = n * 10 + (s[i] - '0');
        }
        if (n <= 0 || int(out.size()) + n > MaxItems) return false;
        out.insert(out.end(), size_t(n), s.substr(bar + 1));
    }
    return true;
}

inline bool currentPurse(const Purses& p, int64_t player, const Offer& o) {
    return !o.source || (p.identity && *o.source == p.identity(player));
}

inline Bag* refundBag(const Purses& p, int64_t player, const Offer& o) {
    if (o.items.empty()) return nullptr;
    return o.source ? (p.bagFor ? p.bagFor(*o.source) : nullptr) : &p.bag(player);
}

inline void refundItems(Bag* bag, const Offer& o) {
    if (bag)
        for (const std::string& it : o.items) ++(*bag)[it];
}

// _remove: an offer goes. Never paired: its target hears lmp_trade_canceled;
// paired: the partner's offer goes too.
inline void remove(Table& t, const Purses& p, int64_t player, Result& r) {
    const auto it = t.find(player);
    if (it == t.end()) return;
    const Offer& o = it->second;
    const auto back = o.paired && o.to != player ? t.find(o.to) : t.end();
    const bool paired = back != t.end() && back->second.to == player;
    Bag* bag = refundBag(p, player, o);
    Bag* partnerBag = paired ? refundBag(p, o.to, back->second) : nullptr;
    if ((!bag && !o.items.empty()) || (paired && !partnerBag && !back->second.items.empty())) {
        r.refundBlocked = true;
        return;
    }
    refundItems(bag, o);
    if (paired) {
        refundItems(partnerBag, back->second);
        t.erase(back);
    }
    if (!o.paired && p.present(o.to) && p.present(player))
        r.notes.push_back({o.to, "lmp_trade_canceled", player});
    t.erase(it);
    r.changed = true;
}

// _request: a new offer to `to` (an older one to someone else withdrawn).
inline Result request(Table& t, const Purses& p, int64_t player, int64_t to) {
    Result r;
    if (to == player || !p.present(to) || !p.present(player) || !p.separate(player, to)) return r;
    if (const Offer* old = find(t, player)) {
        if (old->to == to) return r;
        remove(t, p, player, r);
        if (r.refundBlocked) return r;
    }
    Offer o;
    o.to = to;
    if (p.identity) o.source = p.identity(player);
    t[player] = std::move(o);
    auto back = t.find(to);
    if (back != t.end() && back->second.to == player) {
        t[player].paired = true;
        back->second.paired = true;
    } else {
        r.notes.push_back({to, "lmp_trade_requested", player});
    }
    r.changed = true;
    return r;
}

inline Result withdraw(Table& t, const Purses& p, int64_t player) {
    Result r;
    remove(t, p, player, r);
    return r;
}

// _set_offer: the offer's items and money; a refused edit republishes (the
// client's piles follow the table again).
inline Result set(Table& t, const Purses& p, int64_t player, const std::vector<std::string>& items, int64_t moneyIn) {
    Result r;
    auto it = t.find(player);
    if (it == t.end() || !it->second.paired) return r;
    Offer& o = it->second;
    const Offer* otherOffer = find(t, o.to);
    if (!currentPurse(p, player, o) || (otherOffer && !currentPurse(p, o.to, *otherOffer))) {
        remove(t, p, player, r);
        return r;
    }
    if (!pileFits(items)) {r.changed = true; return r;}
    if (p.questItem)
        for (const std::string& s : items)
            if (p.questItem(s)) {r.changed = true; return r;}
    const int money = int(std::clamp<int64_t>(moneyIn, 0, MoneyMax));
    auto& bag = p.bag(player);
    std::map<std::string, int> available = bag;
    for (const std::string& s : o.items) ++available[s];
    if (!hasItems(available, items)) {r.changed = true; return r;}
    if (items == o.items && money == o.money) return r;
    if (items != o.items) {
        for (const std::string& s : o.items) ++bag[s];
        for (const std::string& s : items) {
            auto f = bag.find(s);
            if (--f->second <= 0) bag.erase(f);
        }
    }
    o.items = items;
    o.money = money;
    ++o.rev;
    o.agreed = false;
    auto other = t.find(o.to);
    if (other != t.end()) other->second.agreed = false;
    r.changed = true;
    return r;
}

// _commit: both sides at once; a purse that no longer covers its money (or a
// shared bag) cancels, returning both offers.
inline Result commit(Table& t, const Purses& p, int64_t a, int64_t b) {
    Result r;
    const Offer oa = t.at(a), ob = t.at(b);
    const bool ok = currentPurse(p, a, oa) && currentPurse(p, b, ob)
        && oa.money <= p.money(a) && ob.money <= p.money(b) && p.separate(a, b);
    if (!ok) {
        remove(t, p, a, r);
        if (r.changed) {
            r.notes.push_back({a, "The swap was cancelled.", -1});
            r.notes.push_back({b, "The swap was cancelled.", -1});
        }
        return r;
    }
    t.erase(a);
    t.erase(b);
    r.changed = true;
    auto& bagA = p.bag(a);
    for (const std::string& s : ob.items) ++bagA[s];
    auto& bagB = p.bag(b);
    for (const std::string& s : oa.items) ++bagB[s];
    const int ma = p.money(a), mb = p.money(b);
    p.setMoney(a, ma - oa.money + ob.money);
    p.setMoney(b, mb - ob.money + oa.money);
    r.committed = true;
    return r;
}

// _agree: agree to the partner's revision `rev` when the money offered is covered.
inline Result agree(Table& t, const Purses& p, int64_t player, int rev) {
    Result r;
    auto it = t.find(player);
    if (it == t.end() || it->second.agreed || !it->second.paired) return r;
    Offer& o = it->second;
    auto other = t.find(o.to);
    if (other == t.end() || other->second.to != player || rev != other->second.rev) return r;
    if (!currentPurse(p, player, o) || !currentPurse(p, o.to, other->second))
        return commit(t, p, player, o.to);
    if (o.money > p.money(player)) return r;
    o.agreed = true;
    o.ack = rev;
    const Offer& ot = other->second;
    if (ot.agreed && ot.ack == o.rev && o.ack == ot.rev) return commit(t, p, player, o.to);
    r.changed = true;
    return r;
}

// "disagree": only the flag; the revision stays.
inline Result disagree(Table& t, int64_t player) {
    Result r;
    auto it = t.find(player);
    if (it != t.end() && it->second.agreed) {
        it->second.agreed = false;
        r.changed = true;
    }
    return r;
}

// cancel_all (a zone change, save or load) / players who left: offers go back.
inline Result cancelAll(Table& t, const Purses& p) {
    Result r;
    std::vector<std::pair<Bag*, const Offer*>> refunds;
    for (const auto& [who, o] : t) {
        Bag* bag = refundBag(p, who, o);
        if (!bag && !o.items.empty()) {
            r.refundBlocked = true;
            return r;
        }
        refunds.emplace_back(bag, &o);
    }
    for (const auto& [bag, o] : refunds) refundItems(bag, *o);
    r.changed = !t.empty();
    t.clear();
    return r;
}
inline Result dropAbsent(Table& t, const Purses& p) {
    Result r;
    std::vector<int64_t> gone;
    for (const auto& [who, o] : t)
        if (!p.present(who) || !p.present(o.to)) gone.push_back(who);
    for (int64_t g : gone) remove(t, p, g, r);
    return r;
}

// The money field: digits only, nine at most.
inline bool moneyKey(std::string& field, char c) {
    if (c == '\b') {
        if (field.empty()) return false;
        field.pop_back();
        return true;
    }
    if (c < '0' || c > '9') return false;
    if (int(field.size()) < MoneyDigits) field.push_back(c);
    return true;
}

} // namespace ei::swap
