// CL-490: the Autochess screen's company actions are one flow on every seat (companyAction).
#include "../EIFormats_arena_actions.h"
#include "ei_test.h"
using namespace ei::arena;

namespace {
// What the screen asked the company, and the answer it is given.
struct FakeOps final : CompanyOps {
    std::vector<std::string> calls;
    std::string answer;
    std::string note(std::string call) { calls.push_back(std::move(call)); return answer; }
    std::string equipItem(int item, int unit) override { return note("equip " + std::to_string(item) + " " + std::to_string(unit)); }
    std::string bench(int uid, int slot) override { return note("bench " + std::to_string(uid) + " " + std::to_string(slot)); }
    std::string swapFromBench(int uid, int deployed) override { return note("swap " + std::to_string(uid) + " " + std::to_string(deployed)); }
    std::string buy(int index) override { return note("buy " + std::to_string(index)); }
    std::string refresh() override { return note("refresh"); }
    void lockOffer(int index) override { note("lock " + std::to_string(index)); }
    std::string train() override { return note("train"); }
    void arrange() override { note("arrange"); }
    std::string evolve(int uid) override { return note("evolve " + std::to_string(uid)); }
    std::string sell(int uid) override { return note("sell " + std::to_string(uid)); }
    void undo() override { note("undo"); }
    std::string chooseItem(int index) override { return note("chooseitem " + std::to_string(index)); }
};

Run ActionCompany() {
    Run r(Content{[](const std::string&) { Prototype p; p.exists = true; return p; }, false});
    Entry reserve; reserve.uid = 11; reserve.benchSlot = 0;
    Entry other; other.uid = 12; other.benchSlot = 1;
    Entry fighter; fighter.uid = 13; fighter.deployed = true;
    r.army = {reserve, other, fighter};
    return r;
}
}

EI_TEST_CASE(arenaActionsPickedItemEnds, "autochess: a picked item ends on its equip, refused or not, on every seat (CL-490)") {
    Run r = ActionCompany();
    FakeOps ops;
    ScreenPicks p;
    p.item = 7;
    ops.answer = "The item does not fit.";
    auto o = companyAction("select", 12, p, r, r, true, ops);
    CHECK(o.handled && !o.changed && o.error == "The item does not fit.");
    CHECK(ops.calls.size() == 1 && ops.calls[0] == "equip 7 12");
    CHECK(p.item == 0);  // before (the offline screen): a refused equip kept the item in hand
    CHECK(p.selected == 0);
    // The stash too.
    p.item = 8;
    o = companyAction("unequip", 0, p, r, r, true, ops);
    CHECK(ops.calls.back() == "equip 8 0" && p.item == 0 && !o.changed);
    // An online seat's intent answers "": the same flow, the item ends and the change is the host's to show.
    ops.answer.clear();
    p.item = 9;
    o = companyAction("select", 13, p, r, r, true, ops);
    CHECK(o.changed && p.item == 0 && ops.calls.back() == "equip 9 13");
}

EI_TEST_CASE(arenaActionsSelectMoves, "autochess: a click selects, returns a reserve creature to a slot or swaps a fighter (CL-490)") {
    Run r = ActionCompany();
    FakeOps ops;
    ScreenPicks p;
    auto o = companyAction("select", 11, p, r, r, true, ops);
    CHECK(o.handled && !o.changed && p.selected == 11 && ops.calls.empty());
    // A second reserve creature: the first takes its slot.
    o = companyAction("select", 12, p, r, r, true, ops);
    CHECK(ops.calls.size() == 1 && ops.calls[0] == "bench 11 1" && o.changed && p.selected == 0);
    // A deployed creature swaps with a reserve one only while preparing; a refusal keeps the selection.
    p.selected = 13;
    ops.answer = "No room.";
    o = companyAction("select", 12, p, r, r, true, ops);
    CHECK(ops.calls.back() == "swap 12 13" && !o.changed && p.selected == 13 && o.error == "No room.");
    ops.answer.clear();
    o = companyAction("select", 12, p, r, r, false, ops);
    CHECK(ops.calls.size() == 2 && p.selected == 12);
    // Another player's board: a click only selects there.
    p.watched = 2;
    p.item = 5;
    o = companyAction("select", 11, p, r, r, true, ops);
    CHECK(ops.calls.size() == 2 && p.selected == 11 && p.selectedPlayer == 2 && p.item == 5);
}

EI_TEST_CASE(arenaActionsShop, "autochess: the shop and army buttons ask the company on every seat (CL-490)") {
    Run r = ActionCompany();
    FakeOps ops;
    ScreenPicks p;
    p.selected = 11;
    CHECK(companyAction("sell", 0, p, r, r, true, ops).changed && ops.calls.back() == "sell 11" && p.selected == 0);
    CHECK(companyAction("buy", 2, p, r, r, true, ops).changed && ops.calls.back() == "buy 2");
    CHECK(companyAction("lock", 1, p, r, r, true, ops).changed && ops.calls.back() == "lock 1");
    CHECK(companyAction("reserve", 9, p, r, r, true, ops).error == "Choose a reserve slot.");
    CHECK(!companyAction("reserve", 1, p, r, r, true, ops).changed && p.selected == 12);
    CHECK(companyAction("reserve", 0, p, r, r, true, ops).changed && ops.calls.back() == "bench 12 0" && p.selected == 0);
    CHECK(!companyAction("start", 0, p, r, r, true, ops).handled);
    CHECK(!companyAction("menu", 0, p, r, r, true, ops).handled);
}

EI_TEST_CASE(testArenaResumableSnapshot,"arena landing: Continue only for a run still being played") {
    // AUD-a1bbddf: any nonempty save offered Continue, a finished run's too (its load restored the end).
    using namespace ei::arena;
    Run r(Content{[](const std::string&) { Prototype p; p.exists = true; return p; }, false});
    r.begin(7);
    Value saved = r.snapshot();
    CHECK(saved.get("stage").text() == "prepare");
    CHECK(resumableSnapshot(saved));
    for (const char* stage : {"fight", "result", "reward"}) { saved["stage"] = stage; CHECK(resumableSnapshot(saved)); }
    for (const char* stage : {"won", "lost", "", "void"}) { saved["stage"] = stage; CHECK(!resumableSnapshot(saved)); }
    saved["stage"] = 3;
    CHECK(!resumableSnapshot(saved));
    CHECK(!resumableSnapshot(Value::Array{}));
    CHECK(!resumableSnapshot(Value()));
}
