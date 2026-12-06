#include "../EIFormats_playerswap.h"
#include "ei_test.h"
using namespace ei::swap;

namespace {
struct World {
    std::map<int64_t, std::map<std::string, int>> bags;
    std::map<int64_t, int> money;
    std::vector<int64_t> here{1, 2, 3};
    bool shared = false;
    Purses purses() {
        Purses p;
        p.bag = [this](int64_t w) -> std::map<std::string, int>& { return bags[w]; };
        p.money = [this](int64_t w) { return money[w]; };
        p.setMoney = [this](int64_t w, int v) { money[w] = v; };
        p.separate = [this](int64_t a, int64_t b) { return a != b && !shared; };
        p.present = [this](int64_t w) { return std::find(here.begin(), here.end(), w) != here.end(); };
        return p;
    }
};
}

EI_TEST_CASE(testPlayerSwapPairing, "player_swap.gd: offers pair, notes and withdrawals") {
    World w;
    const Purses p = w.purses();
    Table t;
    Result r = request(t, p, 1, 2);
    CHECK(r.changed && r.notes.size() == 1 && r.notes[0].to == 2 && r.notes[0].key == "lmp_trade_requested" && r.notes[0].who == 1);
    CHECK(weOffer(t, 1, 2) && theyOffer(t, 2, 1) && partner(t, 1) == -1);
    r = request(t, p, 2, 1);  // pointing back pairs both, no note
    CHECK(r.notes.empty() && t[1].paired && t[2].paired && partner(t, 1) == 2 && partner(t, 2) == 1);
    // A paired offer withdrawn takes the partner's along; an unpaired one tells its target.
    r = withdraw(t, p, 2);
    CHECK(t.empty() && r.notes.empty());
    request(t, p, 1, 3);
    r = request(t, p, 1, 2);  // a new target replaces the old offer
    CHECK(t.size() == 1 && t[1].to == 2 && r.notes.size() == 2 && r.notes[0].key == "lmp_trade_canceled" && r.notes[0].to == 3);
    // Shared bags, absent players and oneself are refused.
    t.clear();
    w.shared = true;
    CHECK(!request(t, p, 1, 2).changed && t.empty());
    w.shared = false;
    CHECK(!request(t, p, 1, 9).changed && !request(t, p, 1, 1).changed);
}

EI_TEST_CASE(testPlayerSwapCommit, "player_swap.gd: escrow, revisions, agreement and commit") {
    World w;
    w.bags[1] = {{"sword", 2}, {"ring", 1}};
    w.bags[2] = {{"potion", 3}};
    w.money[1] = 100;
    w.money[2] = 50;
    const Purses p = w.purses();
    Table t;
    request(t, p, 1, 2);
    request(t, p, 2, 1);
    // Items move into the offer (escrow); unavailable items are refused.
    CHECK(set(t, p, 1, {"sword", "ring"}, 30).changed && w.bags[1]["sword"] == 1 && !w.bags[1].count("ring") && t[1].rev == 2);
    CHECK(set(t, p, 1, {"sword", "sword", "sword"}, 30).changed && t[1].items.size() == 2);  // refused, republished
    set(t, p, 2, {"potion"}, 0);
    // Agreement is to the partner's current revision; a change clears both.
    CHECK(!agree(t, p, 1, 1).changed);
    agree(t, p, 1, t[2].rev);
    CHECK(t[1].agreed);
    set(t, p, 2, {"potion", "potion"}, 0);
    CHECK(!t[1].agreed && t[2].rev == 3);
    agree(t, p, 1, t[2].rev);
    // Money over the purse cannot be agreed.
    set(t, p, 2, {"potion", "potion"}, 60);
    CHECK(!agree(t, p, 2, t[1].rev).changed && !t[2].agreed);
    set(t, p, 2, {"potion", "potion"}, 20);
    agree(t, p, 1, t[2].rev);
    const Result r = agree(t, p, 2, t[1].rev);
    CHECK(r.committed && t.empty());
    CHECK(w.bags[1]["potion"] == 2 && w.bags[1]["sword"] == 1 && w.bags[2]["sword"] == 1 && w.bags[2]["ring"] == 1 && w.bags[2]["potion"] == 1);
    CHECK(w.money[1] == 100 - 30 + 20 && w.money[2] == 50 - 20 + 30);
}

EI_TEST_CASE(testPlayerSwapRefusesQuestItems, "camp_view.gd bag_items: a quest item never enters a swap") {
    // Audit 2026-11-10 P1: a campaign quest item offered left the shared bag (HaveItem failed) and settled
    // into the partner's private bag.
    World w;
    w.bags[1] = {{"kel fragment", 1}, {"sword", 1}};
    Purses p = w.purses();
    p.questItem = [](const std::string& id) { return id == "kel fragment"; };
    Table t;
    request(t, p, 1, 2);
    request(t, p, 2, 1);
    CHECK(set(t, p, 1, {"kel fragment"}, 0).changed && t[1].items.empty() && w.bags[1]["kel fragment"] == 1);
    CHECK(set(t, p, 1, {"sword", "kel fragment"}, 0).changed && t[1].items.empty() && w.bags[1]["sword"] == 1);
    // An ordinary item still goes (the control).
    CHECK(set(t, p, 1, {"sword"}, 0).changed && t[1].items.size() == 1 && !w.bags[1].count("sword"));
    // Without the rule (the unfixed adapter) the fragment leaves the bag.
    Purses open = w.purses();
    Table u;
    request(u, open, 1, 3);
    request(u, open, 3, 1);
    CHECK(set(u, open, 1, {"kel fragment"}, 0).changed && !w.bags[1].count("kel fragment"));
}

EI_TEST_CASE(testPlayerSwapCancel, "player_swap.gd: withdrawals, departures and failed commits return the items") {
    World w;
    w.bags[1] = {{"axe", 1}};
    w.bags[2] = {{"bow", 1}};
    w.money[1] = 10;
    const Purses p = w.purses();
    Table t;
    request(t, p, 1, 2);
    request(t, p, 2, 1);
    set(t, p, 1, {"axe"}, 10);
    set(t, p, 2, {"bow"}, 0);
    CHECK(!w.bags[1].count("axe") && !w.bags[2].count("bow"));
    w.here = {1};
    dropAbsent(t, p);
    CHECK(t.empty() && w.bags[1]["axe"] == 1 && w.bags[2]["bow"] == 1);
    w.here = {1, 2};
    request(t, p, 1, 2);
    request(t, p, 2, 1);
    set(t, p, 1, {"axe"}, 10);
    agree(t, p, 1, t[2].rev);
    w.money[1] = 5;  // spent elsewhere before the partner agreed
    const Result r = agree(t, p, 2, t[1].rev);
    CHECK(!r.committed && t.empty() && r.notes.size() == 2 && r.notes[0].key == "The swap was cancelled." && w.bags[1]["axe"] == 1 && w.money[1] == 5);
    // The pile holds eight distinct stacks at most.
    CHECK(pileFits({"a", "b", "c", "d", "e", "f", "g", "h", "a"}) && !pileFits({"a", "b", "c", "d", "e", "f", "g", "h", "i"}));
    std::string field;
    for (char c : std::string("12a3456789012")) moneyKey(field, c);
    CHECK(field == "123456789" && moneyKey(field, '\b') && field == "12345678");
    request(t, p, 1, 2);
    CHECK(cancelAll(t, p).changed && t.empty());
}

EI_TEST_CASE(testPlayerSwapSourcePurse, "player swap refunds the source purse across role changes") {
    const PurseId campaign{-1, "campaign"},
        otherParty{-1, "alternate"}, roleOne{2, "role_one"}, roleTwo{2, "role_two"}, personal{3, ""};
    for (int route = 0; route < 5; ++route) {
        std::map<PurseId, Bag> bags{
            {campaign, {{"copper", 2}}}, {roleOne, {{"iron", 1}}},
            {otherParty, {{"party item", 1}}}, {roleTwo, {{"role item", 1}}}, {personal, {{"private item", 1}}},
        };
        std::map<int64_t, PurseId> active{{1, campaign}, {2, roleOne}};
        const std::map<PurseId, int> startingMoney{{campaign, 90}, {roleOne, 70},
            {otherParty, 40}, {roleTwo, 80}, {personal, 30}};
        auto money = startingMoney;
        Purses p;
        p.identity = [&](int64_t who) { return active.at(who); };
        p.bagFor = [&](const PurseId& id) -> Bag* { return &bags.at(id); };
        p.bag = [&](int64_t who) -> Bag& { return *p.bagFor(p.identity(who)); };
        p.money = [&](int64_t who) { return money.at(p.identity(who)); };
        p.setMoney = [&](int64_t who, int value) { money.at(p.identity(who)) = value; };
        p.separate = [&](int64_t a, int64_t b) { return !(p.identity(a) == p.identity(b)); };
        p.present = [](int64_t) { return true; };

        Table t;
        request(t, p, 1, 2);
        request(t, p, 2, 1);
        set(t, p, 1, {"copper", "copper"}, 20);
        set(t, p, 2, {"iron"}, 30);
        CHECK(bags.at(campaign).empty() && bags.at(roleOne).empty() && money == startingMoney);
        agree(t, p, 1, t.at(2).rev);
        active.at(1) = route == 0 ? otherParty : personal;
        active.at(2) = roleTwo;
        Result result;
        switch (route) {
        case 0: result = withdraw(t, p, 1); break;
        case 1: result = cancelAll(t, p); break;
        case 2: result = agree(t, p, 2, t.at(1).rev); break;
        case 3: result = set(t, p, 2, {"role item"}, 5); break;
        case 4:
            p.present = [](int64_t who) { return who == 2; };
            result = dropAbsent(t, p);
            break;
        }
        CHECK(result.changed && !result.committed && t.empty());
        const Bag expectedCopper{{"copper", 2}}, expectedIron{{"iron", 1}};
        CHECK(bags.at(campaign) == expectedCopper);
        CHECK(bags.at(roleOne) == expectedIron);
        CHECK(bags.at(otherParty).size() == 1 && bags.at(roleTwo).size() == 1 && bags.at(personal).size() == 1);
        CHECK(money == startingMoney && !cancelAll(t, p).changed);
    }
}

EI_TEST_CASE(testPlayerSwapMissingSource, "player swap retains both offers while a refund source is missing") {
    World world;
    world.bags[1] = {{"copper", 1}};
    world.bags[2] = {{"iron", 1}};
    Purses p = world.purses();
    bool hasSource = true;
    p.identity = [](int64_t who) { return PurseId{who, ""}; };
    p.bagFor = [&](const PurseId& id) -> Bag* {
        return !hasSource && id.account == 2 ? nullptr : &world.bags.at(id.account);
    };
    Table t;
    request(t, p, 1, 2);
    request(t, p, 2, 1);
    set(t, p, 1, {"copper"}, 0);
    set(t, p, 2, {"iron"}, 0);
    const Table held = t;
    hasSource = false;
    const Result paired = withdraw(t, p, 1);
    CHECK(paired.refundBlocked && !paired.changed && t == held);
    const Result all = cancelAll(t, p);
    CHECK(all.refundBlocked && !all.changed && t == held);
    CHECK(world.bags[1].empty() && world.bags[2].empty());
    hasSource = true;
    CHECK(withdraw(t, p, 1).changed && t.empty());
    CHECK(world.bags[1]["copper"] == 1 && world.bags[2]["iron"] == 1);
    CHECK(!cancelAll(t, p).changed);
}

#include "../EIFormats_netstatus.h"
EI_TEST_CASE(testPlayerSwapLargeStacks, "AUD-b558b52: a pile of up to 4096 copies in eight stacks travels as its stacks") {
    // Session.MAX_TRADE_ITEMS: a 65-copy stack fits (it was refused at 64), 4096 copies fit, 4097 do not.
    const std::vector<std::string> sixtyFive(65, "iron ore");
    CHECK(pileFits(sixtyFive));
    std::vector<std::string> full(4090, "iron ore");
    for (const char* other : {"a", "b", "c", "d", "e", "f"}) full.push_back(other);
    CHECK(full.size() == 4096 && pileFits(full));
    full.push_back("a");
    CHECK(!pileFits(full));
    // On the wire: its stacks in first-seen order, and the same copies back.
    const std::vector<std::string> pile{"iron ore", "bow@0~2", "iron ore", "a|b", "iron ore"};
    const std::vector<std::string> stacks = packPile(pile);
    CHECK(stacks == std::vector<std::string>({"3|iron ore", "1|bow@0~2", "1|a|b"}));
    std::vector<std::string> back;
    CHECK(unpackPile(stacks, back));
    std::vector<std::string> sorted = pile, again = back;
    std::sort(sorted.begin(), sorted.end());
    std::sort(again.begin(), again.end());
    CHECK(sorted == again);
    CHECK(packPile(sixtyFive).size() == 1 && unpackPile(packPile(sixtyFive), back) && back == sixtyFive);
    CHECK(unpackPile({}, back) && back.empty());
    // Refused: no count, a zero or non-numeric count, an empty item, more than MaxItems copies.
    for (const std::vector<std::string>& bad : std::vector<std::vector<std::string>>{
             {"iron ore"}, {"0|iron ore"}, {"x|iron ore"}, {"3|"}, {"4097|iron ore"}, {"4000|a", "97|b"}, {"99999|a"}})
        CHECK(!unpackPile(bad, back));
}

EI_TEST_CASE(testNetStatusStates, "net_status.gd: zone, base, trading, entering and lag states") {
    using namespace ei::netstatus;
    CHECK(state(true, true, true, true, 0, false) == State::Base && state(true, false, true, true, 0, false) == State::Zone);
    CHECK(state(true, true, true, true, 0, true) == State::Camp && state(true, false, true, true, 0, true) == State::Zone);
    CHECK(state(true, true, false, true, 0, false) == State::Connect);
    CHECK(state(false, true, true, false, 0, false) == State::Connect && state(false, true, false, true, 0, false) == State::Connect);
    CHECK(state(false, true, true, true, 1001, true) == State::Lag && state(false, true, true, true, 1000, true) == State::Camp);
    CHECK(std::string(key(State::Camp)) == "lmp_status_camp" && std::string(fallback(State::Connect)) == "Enters" && std::string(key(State::Lag)).empty());
    // AUD-d2fbbfb: a guest's rows carry the host's round trips, none while connecting.
    CHECK(shownPing(State::Connect, 50) == -1 && shownPing(State::Zone, 50) == 50 && shownPing(State::Zone, -1) == -1);
    CHECK(shownPing(State::Lag, 120000) == 9999);
}

#include "../EIFormats_gyro.h"
EI_TEST_CASE(testPadGyroCalibrationAndDelta, "pad_gyro.gd: still calibration, bias, noise and pointer gain") {
    using namespace ei::gyro;
    State s;
    for (int i = 0; i < 16; ++i) update(s, {0.01f, 0.02f, 0.0f}, 0.1f, true);  // 1.6 s still
    CHECK(s.calibrated && s.calibrationOk && !s.calibrating && std::fabs(s.bias.y - 0.02f) < 1e-4f);
    update(s, {0.01f, 0.025f, 0.0f}, 0.016f, true);
    CHECK(s.rate.x == 0.0f && s.rate.y == 0.0f);  // under the noise rate after the bias
    update(s, {0.01f, 1.02f, 0.0f}, 0.016f, true);
    const Delta d = delta(s, 0.016f, 1080.0f, 50.0f);
    CHECK(std::fabs(d.x + 1.0f * 1080.0f * 0.016f) < 0.01f && std::fabs(d.y) < 0.01f);
    CHECK(std::fabs(delta(s, 1.0f, 1080.0f, 75.0f).x + 1.0f * 1080.0f * 2.0f * 0.1f) < 0.01f);  // dt capped at 0.1 s
    update(s, {0.0f, 1.0f, 0.0f}, 0.016f, false);
    CHECK(s.rate.y == 0.0f);
    State moving;
    for (int i = 0; i < 16; ++i) update(moving, {0.5f, 0.5f, 0.0f}, 0.1f, true);
    CHECK(!moving.calibrated && !moving.calibrationOk);  // moved the whole time: calibrates again
}

EI_TEST_CASE(testPadGyroSourceChanges, "pad_gyro.gd: only the owning pad's fresh samples move the pointer; a takeover stops it") {
    using namespace ei::gyro;
    State s;
    Sample in;
    select(s, 3);
    for (int i = 0; i < 16; ++i) { sample(in, 3, {0.0f, 0.02f, 0.0f}, i * 0.1); update(s, reading(in, 3, i * 0.1), 0.1f, true); }
    CHECK(s.calibrated && s.source == 3 && std::fabs(s.bias.y - 0.02f) < 1e-4f);
    sample(in, 3, {0.0f, 1.02f, 0.0f}, 2.0);
    update(s, reading(in, 3, 2.0), 0.016f, true);
    CHECK(std::fabs(s.rate.y - 1.0f) < 1e-4f);
    // The stream stops: the last turning sample no longer turns the pointer.
    update(s, reading(in, 3, 2.3), 0.016f, true);
    CHECK(s.rate.y == 0.0f);
    // Another device's motion is not the owning pad's.
    sample(in, 7, {0.0f, 2.0f, 0.0f}, 2.4);
    update(s, reading(in, 3, 2.4), 0.016f, true);
    CHECK(s.rate.y == 0.0f);
    // A takeover by pad 7: the old rate is gone, 7 calibrates for itself, and pad 3 keeps its bias for later.
    sample(in, 3, {0.0f, 1.02f, 0.0f}, 2.5);
    update(s, reading(in, 3, 2.5), 0.016f, true);
    CHECK(s.rate.y != 0.0f);
    select(s, 7);
    CHECK(s.rate.y == 0.0f && s.source == 7 && !s.calibrated && !s.calibrating);
    update(s, reading(in, 7, 2.5), 0.016f, true);
    CHECK(s.calibrating && s.rate.y == 0.0f);
    select(s, 3);
    CHECK(s.calibrated && std::fabs(s.bias.y - 0.02f) < 1e-4f);
    // Focus loss stops the gyro; the calibration is kept.
    stop(s);
    CHECK(s.source == -1 && s.rate.y == 0.0f && s.biases.count(3) == 1);
    select(s, 3);
    CHECK(s.calibrated);
}

EI_TEST_CASE(testPadGyroCalibrateAgain, "pad_gyro.gd calibrate: a calibrated gyro measures its bias again") {
    using namespace ei::gyro;
    State s;
    for (int i = 0; i < 16; ++i) update(s, {0.0f, 0.02f, 0.0f}, 0.1f, true);
    CHECK(s.calibrated && std::fabs(s.bias.y - 0.02f) < 1e-4f);
    calibrate(s);
    CHECK(!s.calibrated && s.calibrating && !s.calibrationOk && s.remaining == CalibrationSec && s.still == 0.0f);
    // The option may be off: the page's row still runs the calibration to its end.
    for (int i = 0; i < 16; ++i) update(s, {0.0f, 0.05f, 0.0f}, 0.1f, false);
    CHECK(s.calibrated && s.calibrationOk && !s.calibrating && std::fabs(s.bias.y - 0.05f) < 1e-4f);
}
