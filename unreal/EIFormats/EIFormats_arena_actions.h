#pragma once
// CL-490: ArenaPveScreen's actions on its company (arena_pve_screen.gd _select, _equip_item, the shop and army
// buttons), one flow on every seat. The screen asks its run, and an online seat's run is ArenaOnlineView, whose
// calls send the intent to the host and return its own refusal only (arena_online_view.gd _intent: "" or the lost
// connection). Here the screen's flow is companyAction, the local run is RunOps and an online seat gives its
// intents through its own CompanyOps. Before, the offline AEIArenaGameMode::Action and the online OnlineAction each
// decided what a click does, and the offline one kept a picked item after a refused equip (Godot ends it first,
// _cancel_item(false)).
#include "EIFormats_arena.h"
#include <string>
#include <utility>
#include <vector>

namespace ei::arena {

// The company the screen acts on: the local run itself or the host's (through the seat's intents).
struct CompanyOps {
    virtual ~CompanyOps() = default;
    virtual std::string equipItem(int itemUid, int unitUid) = 0;
    virtual std::string bench(int uid, int slot) = 0;
    virtual std::string swapFromBench(int uid, int deployedUid) = 0;
    virtual std::string buy(int index) = 0;
    virtual std::string refresh() = 0;
    virtual void lockOffer(int index) = 0;
    virtual std::string train() = 0;
    virtual void arrange() = 0;
    virtual std::string evolve(int uid) = 0;
    virtual std::string sell(int uid) = 0;
    virtual void undo() = 0;
    virtual std::string chooseItem(int index) = 0;
};

// The local run (ArenaRun's own calls).
struct RunOps final : CompanyOps {
    Run& run;
    explicit RunOps(Run& r) : run(r) {}
    std::string equipItem(int itemUid, int unitUid) override { return run.equipItem(itemUid, unitUid); }
    std::string bench(int uid, int slot) override { return run.bench(uid, slot); }
    std::string swapFromBench(int uid, int deployedUid) override { return run.swapFromBench(uid, deployedUid); }
    std::string buy(int index) override { return run.buy(index); }
    std::string refresh() override { return run.refresh(); }
    void lockOffer(int index) override { run.lockOffer(index); }
    std::string train() override { return run.train(); }
    void arrange() override { run.arrange(); }
    std::string evolve(int uid) override { return run.evolve(uid); }
    std::string sell(int uid) override { return run.sell(uid); }
    void undo() override { run.undo(); }
    std::string chooseItem(int index) override { return run.chooseItem(index); }
};

// The screen's picks: the item in hand (_item_uid), the selected creature and whose board it is on, the board shown.
struct ScreenPicks {
    int item = 0, selected = 0, selectedPlayer = 0, watched = 0;
};

struct ActionOutcome {
    bool handled = false;  // a company action (false: the mode's own key, or none)
    bool changed = false;  // the company accepted it
    std::string error;
};

// own: the seat's company (its reserve slots and its selected creature); watched: the board shown, whose units a
// click picks; prepare: the preparation stage (a deployed creature swaps with a reserve one only then).
inline ActionOutcome companyAction(const std::string& key, int id, ScreenPicks& p, Run& own, const Run& watched, bool prepare, CompanyOps& ops) {
    ActionOutcome o;
    o.handled = true;
    const auto clearOnSuccess = [&](int& pick) { o.changed = o.error.empty(); if (o.changed) pick = 0; };
    if (key == "select") {
        const Entry* clicked = watched.unit(id);
        if (!clicked) return o;
        const Entry* chosen = p.watched == 0 && p.selectedPlayer == 0 ? own.unit(p.selected) : nullptr;
        if (p.item && p.watched == 0) {
            // _equip_item: the picked item ends before the company answers (_cancel_item(false)).
            o.error = ops.equipItem(std::exchange(p.item, 0), id);
            o.changed = o.error.empty();
        } else if (chosen && chosen->uid != id && !clicked->deployed && (!chosen->deployed || prepare)) {
            // _select: a reserve creature takes the clicked one's slot; a deployed one swaps with it while preparing.
            o.error = !chosen->deployed ? ops.bench(chosen->uid, clicked->benchSlot.value_or(-1)) : ops.swapFromBench(id, chosen->uid);
            clearOnSuccess(p.selected);
        } else {
            p.selected = id;
            p.selectedPlayer = p.watched;
        }
    } else if (key == "reserve") {
        const std::vector<int> slots = own.reserveSlots();
        if (id < 0 || id >= int(slots.size())) o.error = "Choose a reserve slot.";
        else if (p.selectedPlayer == 0 && own.unit(p.selected)) { o.error = ops.bench(p.selected, id); clearOnSuccess(p.selected); }
        else if (slots[size_t(id)] > 0) { p.selected = slots[size_t(id)]; p.selectedPlayer = 0; }
    }
    else if (key == "buy") { o.error = ops.buy(id); o.changed = o.error.empty(); }
    else if (key == "refresh") { o.error = ops.refresh(); o.changed = o.error.empty(); }
    else if (key == "lock") { ops.lockOffer(id); o.changed = true; }
    else if (key == "train") { o.error = ops.train(); o.changed = o.error.empty(); }
    else if (key == "arrange") { ops.arrange(); o.changed = true; }
    else if (key == "bench") { o.error = ops.bench(p.selected, -1); clearOnSuccess(p.selected); }
    else if (key == "evolve") { o.error = ops.evolve(p.selected); o.changed = o.error.empty(); }
    else if (key == "sell") { o.error = ops.sell(p.selected); clearOnSuccess(p.selected); }
    else if (key == "undo") { ops.undo(); o.changed = true; }
    else if (key == "item") { p.item = id; p.selected = 0; p.selectedPlayer = 0; }
    // The stash: _equip_item(_item_uid, 0), the item ending first.
    else if (key == "unequip") { o.error = ops.equipItem(std::exchange(p.item, 0), 0); o.changed = o.error.empty(); }
    else if (key == "chooseitem") { o.error = ops.chooseItem(id); o.changed = o.error.empty(); }
    else o.handled = false;
    return o;
}

}  // namespace ei::arena
