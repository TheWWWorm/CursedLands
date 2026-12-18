// Online autochess: the host's rules and what each player receives.
#include "../EIFormats_arena_online.h"
#include "ei_test.h"
using namespace ei::arena;
using namespace ei::arena::online;

namespace {
Content OnlineTestContent() {
    return {[](const std::string& id) {
        Prototype p; p.exists = id != "missing";
        for (int f = 0; f < int(families().size()); ++f) for (int rank = 0; rank < 3; ++rank) if (prototype(f, rank) == id) {
            p.hasSpells = families()[f].role == "Magic"; p.attackRange = families()[f].role == "Ranged" ? 10 : 0;
            p.bow = families()[f].role == "Ranged"; p.baseLevel = f * 3 + rank; return p;
        }
        return p;
    }, false};
}
Tournament* OnlineLeague() {
    auto* t = new Tournament(OnlineTestContent());
    t->liveBoards = true;
    t->begin(4242, 0, 0);
    t->botStep = [](Run&, int, int, int, BotPlan& plan) { plan.done = true; };
    return t;
}
Game OnlineRoom(Tournament& t) {
    Game g(t);
    const auto others = opponentCommanders("hero", false);
    g.seat({{0, "Host", "hero"}, {4, "Ann", others[2]}}, others);
    return g;
}
void Buy(Game& g, int seat, int family) {
    g.run.company(seat).shop[0] = {family, 0, false, true, {}};
    CHECK(g.command(seat, "buy", {0}).empty());
}
}

EI_TEST_CASE(arenaOnlineJoinPort, "autochess join keeps a typed port (AUD-c20e20c)") {
    CHECK(joinAddress("192.168.1.5").valid && joinAddress("192.168.1.5").port == Port);
    // Before: an explicit 27015 was rewritten to the autochess port.
    CHECK(joinAddress("192.168.1.5:27015").port == 27015);
    CHECK(joinAddress("host.lan:4000").port == 4000 && joinAddress("[::1]").port == Port);
    CHECK(!joinAddress("ws://x").valid);
}

EI_TEST_CASE(arenaOnlineRefusal, "autochess online hello answers like the host's session") {
    Hello h; h.protocol = Protocol; h.version = "1"; h.hash = "x"; h.password = "pw";
    Room r; r.version = "1"; r.hash = "x"; r.password = "pw";
    CHECK(refusal(h, r).empty());
    Hello wrong = h; wrong.protocol = 5;  // Godot's wire is another protocol
    CHECK(refusal(wrong, r) == "Online autochess requires the same game version and original game data.");
    wrong = h; wrong.hash = "y";
    CHECK(refusal(wrong, r) == "Online autochess requires the same game version and original game data.");
    // AUD-fc8ee5e: the versions are the builds' own (2.0.0-experimental.10 against .9 is refused).
    Room built = r; built.version = "2.0.0-experimental.10"; wrong = h; wrong.version = "2.0.0-experimental.9";
    CHECK(refusal(wrong, built) == "Online autochess requires the same game version and original game data.");
    wrong.version = built.version; CHECK(refusal(wrong, built).empty());
    // AUD-f9f0b42: both manifests failed: before, "" == "" admitted the pair.
    Room blank = r; blank.hash.clear(); wrong = h; wrong.hash.clear();
    CHECK(refusal(wrong, blank) == "Online autochess requires the same game version and original game data.");
    CHECK(refusal(h, blank) == "Online autochess requires the same game version and original game data.");
    wrong = h; wrong.expansion = true;
    CHECK(refusal(wrong, r).rfind("Choose the same autochess mode", 0) == 0);
    Room started = r; started.started = true;
    CHECK(refusal(h, started) == "This online game has already started.");
    Room full = r; full.members = 9;
    CHECK(refusal(h, full) == "This online game is full.");
    wrong = h; wrong.password = "no";
    CHECK(refusal(wrong, r) == "Incorrect password.");
}

EI_TEST_CASE(arenaOnlineSeats, "autochess online gives the lowest free seat and orients each player") {
    CHECK(nextSeat({}) == 0 && nextSeat({0, 1, 3}) == 2);
    const auto order = seatOrder(4);
    CHECK(order.size() == 9 && order[0] == 4 && order[1] == 0 && order[4] == 3 && order[5] == 5 && order[8] == 8);
    CHECK(localOf(4, 4) == 0 && localOf(4, 0) == 1 && localOf(4, 5) == 5);
    Budget b;
    for (int i = 0; i < 30; ++i) CHECK(b.take(10.0, CommandBudget));
    CHECK(!b.take(10.5, CommandBudget));
    CHECK(b.take(11.1, CommandBudget));
}

EI_TEST_CASE(arenaOnlineHumansNotBots, "autochess online computers never act for a person's seat") {
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    int botSteps4 = 0, botSteps1 = 0;
    t->botStep = [&](Run&, int player, int, int, BotPlan& plan) { botSteps4 += player == 4; botSteps1 += player == 1; plan.done = true; };
    t->advanceBots(100);
    t->finishPreparation();
    CHECK(botSteps4 == 0);
    CHECK(botSteps1 == 1);
    std::set<std::string> commanders;
    for (int p = 0; p < Seats; ++p) commanders.insert(t->company(p).commander);
    CHECK(commanders.size() == size_t(Seats));  // every seat its own character
    delete t;
}

EI_TEST_CASE(arenaBotsReportChangedBoards, "autochess bots report a board only when their step changed what it shows (AUD-5ccc10a)") {
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    if (t->company(2).army.empty()) t->company(2).recruit(0, 0, 1);  // a fighter to move
    // Seat 1 steps without changing anything; seat 2 moves a fighter; seat 3 equips nothing but gains a boon.
    t->botStep = [&](Run& company, int player, int, int, BotPlan& plan) {
        if (player == 2 && !company.army.empty()) company.army[0].point.x += 1.0;
        if (player == 3) company.boons.push_back("reserve");
        plan.wait = 0; };
    const auto changed = t->advanceBots(100);
    CHECK(std::find(changed.begin(), changed.end(), 1) == changed.end());  // before: every stepped seat
    CHECK(!t->company(2).army.empty());
    CHECK(std::find(changed.begin(), changed.end(), 2) != changed.end());
    CHECK(std::find(changed.begin(), changed.end(), 3) != changed.end());
    CHECK(std::find(changed.begin(), changed.end(), 4) == changed.end());  // a person's seat never steps
    delete t;
}

EI_TEST_CASE(arenaOnlineCommands, "autochess online commands act on the player's own company only") {
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    const int goldBefore = t->company(4).gold;
    Buy(g, 4, 0);
    CHECK(t->company(4).army.size() == 1 && t->company(4).gold < goldBefore);
    CHECK(t->army.empty());  // the host's company is another
    CHECK(g.command(1, "buy", {0}) == "Invalid online action.");  // a computer's seat
    CHECK(g.command(4, "speed", {2}) == "Invalid online action.");  // the host's alone
    CHECK(g.command(0, "speed", {2}).empty() && g.battleSpeed == 2);
    CHECK(g.command(4, "buy", {9}) == "Invalid online action.");
    CHECK(g.command(4, "buy", {true}) == "Invalid online action.");
    CHECK(g.command(4, "dance", {}) == "Invalid online action.");
    const int uid = t->company(4).army[0].uid;
    const int value = t->company(4).saleValue(t->company(4).army[0]);
    CHECK(g.command(4, "sell", {uid, value + 1}) == "The sale value changed. Select the creature again.");
    CHECK(g.command(4, "sell", {uid, value}).empty());
    CHECK(t->company(4).army.empty());
    delete t;
}

EI_TEST_CASE(arenaOnlineReady, "autochess online starts when every living human is ready and a change cancels ready") {
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    CHECK(g.command(0, "ready", {}) == "Deploy at least one creature before starting.");
    Buy(g, 0, 0);
    Buy(g, 4, 0);
    t->arrange();
    t->company(4).arrange();
    bool start = false;
    CHECK(g.command(0, "ready", {}, &start).empty() && !start);
    CHECK(g.isReady(0) && !g.everyoneReady());
    CHECK(g.command(0, "train", {}).empty());
    CHECK(!g.isReady(0));  // changing the army cancels ready
    CHECK(g.command(0, "ready", {}, &start).empty() && !start);
    CHECK(g.command(4, "ready", {}, &start).empty() && start);
    t->stage = "fight";
    // CL-191: the shop stays open during the fight (ArenaOnlineGame.command, Run.can_shop); formation, evolution and
    // equipment wait. The guest's company keeps stage "prepare" and answers under the round's stage.
    Run& ann = t->company(4);
    CHECK(ann.stage == "prepare");
    ann.gold = 100;
    ann.shop[0] = {0, 0, false, true, {}};
    CHECK(g.command(4, "lock", {0}).empty() && ann.shop[0].locked);
    CHECK(g.command(4, "lock", {0}).empty() && !ann.shop[0].locked);
    const size_t before = ann.army.size();
    CHECK(g.command(4, "buy", {0}).empty() && ann.army.size() == before + 1);
    CHECK(g.command(4, "refresh", {}).empty());
    const int fighter = ann.army[0].deployed ? ann.army[0].uid : 0;
    CHECK(fighter > 0);
    CHECK(g.command(4, "bench", {fighter}) == "Arrange your army between battles.");
    CHECK(g.command(4, "sell", {fighter}) == "Only reserves can be sold during battle.");
    CHECK(g.command(4, "arrange", {}) == "Finish the current encounter first.");
    CHECK(g.command(4, "deploy", {fighter, 10.0, 10.0}) == "Finish the current encounter first.");
    CHECK(g.command(4, "evolve", {fighter}) == "Finish the current encounter first.");
    CHECK(g.command(4, "equip_item", {1, 1}) == "Change equipment between battles.");
    CHECK(ann.stage == "prepare" && ann.army[0].deployed);
    t->preparingBattle = true;
    t->stage = "prepare";
    CHECK(g.command(4, "buy", {1}) == "Finish the current encounter first.");
    t->preparingBattle = false;
    g.disconnect(0);
    g.prepared();
    CHECK(!g.everyoneReady());
    g.disconnect(4);
    CHECK(g.everyoneReady());  // none left: the computers' round starts at once
    delete t;
}

EI_TEST_CASE(arenaOnlineProjection, "autochess online projection restores with this seat on top and hides the rest") {
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    Buy(g, 4, 0);
    t->company(4).arrange();
    Value p = g.project(4);
    Tournament view(OnlineTestContent());
    CHECK(view.restore(p));
    CHECK(view.gold == t->company(4).gold && view.army.size() == 1);
    CHECK(view.shop.size() == t->company(4).shop.size());
    CHECK(view.commander == t->company(4).commander);
    CHECK(view.rng.state == 1);  // the random generator stays on the host
    CHECK(view.rivals[0].shop[0].family == view.rivals[0].shop[1].family);  // masked
    CHECK(view.company(1).commander == t->commander);
    CHECK(view.wave == t->wave);
    CHECK(view.pairings.size() == t->pairings.size());
    // Host's own view is the same shape.
    Tournament own(OnlineTestContent());
    CHECK(own.restore(g.project(0)));
    CHECK(own.gold == t->gold);
    CHECK(own.company(4).army.size() == 1);
    const Value room = g.room(4);
    CHECK(room.get("seat").integer() == 4 && room.get("seats").array()[1].integer() == 0);
    CHECK(room.get("names").array()[0].text() == "Ann" && room.get("names").array()[1].text() == "Host");
    delete t;
}

EI_TEST_CASE(arenaOnlineRoundResults, "autochess online shows a finished board's result and the health it left on every seat") {
    // CL-982: a seat had no results and the health from before the round until the last board ended.
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    for (int s : {0, 4}) { Buy(g, s, 0); t->company(s).arrange(); }
    t->wave = 4;
    t->prepareRound();
    CHECK(t->startBattle(true).empty());
    const int before = t->health(4);
    t->recordBoard(4, 1, {0, 9});
    t->voidBoard(2);
    CHECK(t->stage == "fight" && t->health(4) < before);
    Tournament view(OnlineTestContent());
    const Value p = g.project(4);
    CHECK(view.restore(p) && view.lives == before);
    view.showRound(p);
    for (int server = 0; server < PlayerCount; ++server) CHECK(view.health(localOf(4, server)) == t->health(server));
    CHECK(view.boardResults.size() == 2 && view.boardResults.at(0).winner == 1 && !view.boardResults.at(0).voided);
    CHECK(view.boardResults.at(localOf(4, 2)).voided);
    CHECK(t->snapshot().get("rival_health").array()[3].integer() == before);  // a save still rolls the round back
    delete t;
}

EI_TEST_CASE(arenaOnlineEquipmentReward, "autochess online restores a guest's own equipment offers") {
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    t->wave = 4;
    t->prepareRound();
    auto& guest = t->company(4);
    guest.offerItemsAfter(3);
    const auto expected = guest.pendingItems;
    CHECK(expected.size() == 3);
    CHECK(expected != itemOffers(t->runSeed, 3));
    Tournament view(OnlineTestContent());
    CHECK(view.restore(g.project(4)));
    CHECK(view.pendingItems == expected);
    CHECK(g.room(4).get("seed").integer() == t->runSeed);
    CHECK(g.command(4, "choose_item", {1}).empty());
    CHECK(view.restore(g.project(4)));
    CHECK(view.pendingItems.empty());
    CHECK(view.items.size() == 1 && view.items[0].kind == expected[1]);
    delete t;
}

EI_TEST_CASE(arenaOnlineEliminatedHostPlaysOn, "autochess online room goes on after seat zero is out") {
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    for (int s : {0, 4}) { Buy(g, s, 0); t->company(s).arrange(); }
    t->wave = 6;
    t->lives = 0;
    t->placements[0] = 9;
    t->choosePairings();
    t->stage = "fight";
    for (int p : t->alivePlayers()) t->recordBoard(p, p == 4 ? 0 : 1, {1, 1});
    CHECK(t->stage == "result");
    CHECK(t->health(4) > 0);
    CHECK(g.command(0, "buy", {0}) == "You have been eliminated. You can keep watching.");
    Tournament view(OnlineTestContent());
    Value own = g.project(0);
    CHECK(own.get("stage").text() == "lost");
    CHECK(view.restore(own));
    delete t;
}

EI_TEST_CASE(arenaOnlineRoundsPastThirty, "autochess online guests restore the host's league past round thirty") {
    // AUD-23b7f15: the host's company was embedded as a rival at its real wave, which a rival record refuses past 30.
    for (int wave : {31, 47}) {
        auto* t = OnlineLeague();
        Game g = OnlineRoom(*t);
        for (int s : {0, 4}) { Buy(g, s, 0); t->company(s).arrange(); }
        t->wave = wave;
        t->history.clear();
        for (int w = 1; w <= wave; ++w)
            t->history.push_back(Value::Object{{"wave", w}, {"winner", 0}, {"seconds", 30.0}, {"damage", Value::Array{0.0, 0.0}}, {"gold", 5}});
        t->lastResult = t->history.back();
        // The rounds 31 .. wave-1 a real league would have paid in the guest's training.
        t->company(4).training += wave - 31;
        t->prepareRound();
        Tournament view(OnlineTestContent());
        CHECK(view.restore(g.project(4)));
        CHECK(view.wave == wave);
        CHECK(view.company(1).experience() == t->experience());
        CHECK(view.experience() == t->company(4).experience());
        Tournament own(OnlineTestContent());
        CHECK(own.restore(g.project(0)));
        delete t;
    }
}

EI_TEST_CASE(arenaOnlineMirroredDraw, "autochess online a guest's drawn board is a draw with the round's loss") {
    // AUD-2e8f602: a guest whose board won into a joint draw was told it was defeated and lost nothing.
    for (int guestWinner : {0, -1}) {
        auto* t = OnlineLeague();
        Game g = OnlineRoom(*t);
        for (int s : {0, 4}) { Buy(g, s, 0); t->company(s).arrange(); }
        int partner = -1;
        for (int wave = 6; wave < 30 && partner < 0; ++wave) {  // a wave where seat 4 meets a real board
            t->wave = wave;
            if (t->isCreepRound()) continue;
            t->choosePairings();
            for (const auto& p : t->pairings) {
                if (p.ghost || p.b < 0) continue;
                if (p.a == 4) partner = p.b;
                if (p.b == 4) partner = p.a;
            }
        }
        CHECK(partner >= 0);
        if (partner < 0) { delete t; continue; }
        const int before = t->health(4);
        t->stage = "fight";
        const int partnerWinner = guestWinner == 0 ? -1 : 0;
        for (int p : t->alivePlayers()) {
            const int w = p == 4 ? guestWinner : p == partner ? partnerWinner : 1;
            if (p == 0) t->resolve(w, 10, {1, 1}, {1, 1});  // seat zero settles through its own result
            else t->recordBoard(p, w, {1, 1});
        }
        CHECK(t->stage == "result");
        CHECK(t->company(4).lastResult.get("winner").integer() == -1);
        CHECK(t->company(4).lastResult.get("health_lost").integer() == before - t->health(4));
        CHECK(before - t->health(4) > 0);
        CHECK(t->company(4).history.back().get("winner").integer() == -1);
        Tournament view(OnlineTestContent());
        CHECK(view.restore(g.project(4)));
        CHECK(view.lastResult.get("winner").integer() == -1);
        delete t;
    }
}
EI_TEST_CASE(arenaOnlineEliminatedGuestWatches, "autochess online an eliminated guest keeps watching the room's fight") {
    // AUD-afd10ae: the guest's own stage is "lost"; its boards follow the room's.
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    for (int s : {0, 4}) { Buy(g, s, 0); t->company(s).arrange(); }
    t->wave = 6;
    t->rivalHealth[3] = 0;
    t->placements[4] = 9;
    t->choosePairings();
    t->stage = "fight";
    Tournament view(OnlineTestContent());
    CHECK(view.restore(g.project(4)));
    const Value room = g.room(4);
    CHECK(room.get("global_stage").text() == "fight");
    CHECK(combatStage(g.project(4).get("stage").text(), room.get("global_stage").text()) == "fight");
    CHECK(combatStage("lost", "won") == "lost");
    CHECK(combatStage("prepare", "fight") == "prepare");
    CHECK(combatStage("fight", "fight") == "fight");
    // PAR-2787960: the guest's projection has no undo stack; its Undo follows the host's flag (before: never offered).
    CHECK(!view.canUndo() && undoOffered(true, true, view.canUndo()) && !undoOffered(true, false, true));
    CHECK(undoOffered(false, false, true) && !undoOffered(false, true, false));
    delete t;
}
EI_TEST_CASE(arenaOnlineSpectatorAtElimination, "autochess guest can receive the round in which it was eliminated") {
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    t->wave = 4;
    t->rivalHealth[3] = 1;
    t->choosePairings();
    t->stage = "fight";
    for (int player : t->alivePlayers()) {
        const int winner = player == 4 ? 1 : 0;
        if (player == 0) t->resolve(winner, 10, {10, 10}, {2, 2});
        else t->recordBoard(player, winner, {2, 2});
    }
    CHECK(t->stage == "result");
    CHECK(t->health(4) == 0);
    Tournament view(OnlineTestContent());
    CHECK(view.restore(g.project(4)));
    CHECK(view.stage == "lost");
    CHECK(!view.placements.empty() && view.placements[0] > 1);
    delete t;
}
EI_TEST_CASE(arenaOnlineMissileCodec, "autochess online weapon missiles reach a guest as checked poses") {
    // AUD-0b0bdbe: a guest's board showed no arrows in flight.
    std::vector<MissilePose> in{{5, false, 30, 31, 120, -5, 90, 0}, {2, true, 10, 12, 80, 0, 45, 0}, {9, false, 40, 40, 100, 3, 180, 0}};
    std::vector<MissilePose> out;
    CHECK(decodeMissiles(encodeMissiles(in), out));
    CHECK(out.size() == 3 && out[0].id == 2 && out[1].id == 5 && out[2].id == 9 && out[0].direct);
    std::vector<MissilePose> many;
    for (int i = 1; i <= 20; ++i) many.push_back({i, false, 1, 1, 1, 0, 0, 0});
    CHECK(decodeMissiles(encodeMissiles(many), out) && out.size() == size_t(MaxMissiles));
    CHECK(decodeMissiles(Value(), out) && out.empty());  // an older host
    Value down = Value::Array{Value::Array{5, false, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0}, Value::Array{3, false, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0}};
    CHECK(!decodeMissiles(down, out) && out.empty());
    Value off = Value::Array{Value::Array{1, false, 200.0, 1.0, 1.0, 0.0, 0.0, 0.0}};
    CHECK(!decodeMissiles(off, out));
    Value nan = Value::Array{Value::Array{1, false, std::nan(""), 1.0, 1.0, 0.0, 0.0, 0.0}};
    CHECK(!decodeMissiles(nan, out));
    Value notBool = Value::Array{Value::Array{1, 1, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0}};
    CHECK(!decodeMissiles(notBool, out));
}

EI_TEST_CASE(arenaOnlineFightEvents, "autochess online guests receive every effect, sound, bolt and mark the host's fight made") {
    // AUD-0b0bdbe: a guest saw health drop with no spell visuals, numbers, blood, sparks, buffs or sounds between.
    const auto make = [](const char* kind, int64_t id, int team, int64_t key, std::string text, std::vector<double> n) {
        FightEvent e; e.kind = kind; e.id = id; e.team = team; e.key = key; e.text = std::move(text); e.n = std::move(n); return e;
    };
    std::vector<FightEvent> in{
        make("num", 0, 1, 3, "", {-42, 2}),
        make("fx", 17, -1, 0, "", {0, 0x2002, 1.5, 30, 31, 2, 30, 31, 2, 30, 31, 2, 0.8, 0.4, 0, 0, 0, 0, 20, 0, 0, 1, 0}),
        make("fx", 18, 0, SpawnKeyBase + 2, "", {1, 0x2043, 1, 30, 31, 2, 0, 0, 0.1, 30, 31, 2, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0}),
        // CL-327: a prewarmed effect on a fighter, its shakes dropped (SpawnOnOwn): the recipe's flags and prewarm.
        make("fx", 19, 1, 3, "", {1, 0x2006, 1, 30, 31, 2, 0, 0, 0, 30, 31, 2, 1, 1, 0, 0, 0, -1, 60, 0, 0, 4, 3}),
        make("fxo", 17, -1, 0, "", {6, 33, 34, 2.5, 0, 0}),
        make("snd", 0, -1, 0, "magic\\fireball\\start.wav", {2, 30, 31, 2, 10, 50}),
        make("loop", 4, -1, 0, "magic\\fireball\\circle.wav", {30, 31, 2}),
        make("loop", 5, -1, 0, "magic\\lightning\\start.wav", {30, 31, 2, 0, 30}),
        make("loopo", 4, -1, 0, "", {1, 0, 0, 0}),
        make("bolt", 9, -1, 0, "", {30, 31, 2, 35, 36, 0, -7, 0.5, 0}),
        make("bolto", 9, -1, 0, "", {1}),
        make("mark", 0, 1, 4, "", {2, -1, 0}),
    };
    auto out = decodeFightEvents(encodeFightEvents(in));
    CHECK(out.size() == in.size());
    for (size_t i = 0; i < out.size() && i < in.size(); ++i)
        CHECK(out[i].kind == in[i].kind && out[i].id == in[i].id && out[i].team == in[i].team && out[i].key == in[i].key
            && out[i].text == in[i].text && out[i].n == in[i].n);
    // A bad event is dropped alone; the others still show.
    Value mixed = Value::Array{
        Value::Array{"fx", 1, -1, 0, "", 0, 0x2002, 1, 200.0, 31, 2, 30, 31, 2, 30, 31, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},  // off the board
        // CL-327: the recipe before its flags and prewarm (21 numbers) is not a whole effect.
        Value::Array{"fx", 1, -1, 0, "", 0, 0x2002, 1, 30, 31, 2, 30, 31, 2, 30, 31, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        Value::Array{"fxo", 1, -1, 0, "", 6, 300.0, 1, 1, 0, 0},     // a place off the board
        Value::Array{"snd", 0, -1, 0, "", 1, 1, 1, 1, 0, 0},         // no sample
        Value::Array{"num", 0, 2, 1, "", 5, 0},                      // no such team
        Value::Array{"num", 0, 0, 7, "", 5},                         // too few numbers
        Value::Array{"num", 0, 0, 7, "", 5, std::nan("")},
        Value::Array{"what", 0, 0, 7, "", 5, 0}, Value("junk"),
        Value::Array{"loop", 5, -1, 0, "a.wav", 30, 31, 2, 0}, // missing maximum
        Value::Array{"loop", 5, -1, 0, "a.wav", 30, 31, 2, 20, 10}, // reversed
        Value::Array{"num", 0, 0, 7, "", 5, 0}};
    out = decodeFightEvents(mixed);
    CHECK(out.size() == 1 && out[0].kind == "num" && out[0].key == 7);
    CHECK(decodeFightEvents(Value()).empty());  // nothing this frame
    std::vector<FightEvent> many(600, in[0]);
    CHECK(decodeFightEvents(encodeFightEvents(many)).size() == size_t(MaxFightEvents));
}

EI_TEST_CASE(arenaOnlineSpawnRecord, "autochess online fighters spawned in a fight carry their placement to guests") {
    // A spirit echo or summoned fighter had no actor on a guest: its pose rows matched nothing.
    Placement p; p.id = "willowispm1"; p.item = "ring"; p.family = -1; p.rank = 0; p.uid = 100123; p.team = 1;
    Placement back; bool echo = false;
    double maxHp = 0;
    CHECK(decodeSpawn(encodeSpawn(p, true, 42.5), 1, back, echo, &maxHp));
    CHECK(back.id == "willowispm1" && back.item == "ring" && back.team == 1 && back.family == -1 && back.uid == 100123 && echo);
    // ONE-echo: the echo's health rides along, so the guest's echoLook gives the host's stats.
    CHECK(maxHp == 42.5);
    CHECK(!decodeSpawn(encodeSpawn(p, false), 2, back, echo));
    CHECK(!decodeSpawn(Value::Array{"", "", -1, 0, 1, false}, 0, back, echo));
    CHECK(!decodeSpawn(Value::Array{"a", "", -1, 99, 1, false}, 0, back, echo));
    CHECK(!decodeSpawn(Value(), 0, back, echo));
}
EI_TEST_CASE(arenaOnlineSeatStageIsOneRule, "autochess online every seat reads its own stage through one rule") {
    // ONE-3b9fe37: the host's screen read the room's "won" when another seat won after the host was out.
    CHECK(seatStage("won", true, 1) == "lost");
    CHECK(seatStage("won", false, 1) == "won");
    CHECK(seatStage("result", false, 3) == "result");
    CHECK(seatStage("fight", true, 3) == "lost");
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    t->stage = "won";
    for (int p = 1; p < ei::arena::PlayerCount; ++p) if (p != 4) t->rivalHealth[p - 1] = 0;
    t->lives = 0;
    CHECK(g.project(0).get("stage").text() == seatStage(t->stage, t->health(0) <= 0, int(t->alivePlayers().size())));
    CHECK(g.project(0).get("stage").text() == "lost");
    CHECK(g.project(4).get("stage").text() == "won");
    delete t;
}

namespace {
std::string OutboxText(const Value& v) { return v.get("t").text() + ":" + std::to_string(v.get("n").integer()) + ":" + std::to_string(v.get("events").isArray() ? v.get("events").array().size() : 0); }
// The frames on the wire, as text.
std::vector<std::string> OutboxFrames(const std::vector<uint8_t>& wire) {
    std::vector<std::string> out;
    for (size_t i = 0; i + 4 <= wire.size();) {
        const size_t n = size_t(wire[i]) | size_t(wire[i + 1]) << 8 | size_t(wire[i + 2]) << 16 | size_t(wire[i + 3]) << 24;
        out.emplace_back(reinterpret_cast<const char*>(wire.data() + i + 4), n);
        i += 4 + n;
    }
    return out;
}
Value OutboxBoard(int n, int round, Value::Array events) {
    return Value::Object{{"t", "board"}, {"n", n}, {"round", round}, {"events", events.empty() ? Value() : Value(events)}};
}
Value OutboxEvent(const char* kind) { return Value(Value::Array{kind, 1, 0, 0, ""}); }
}

EI_TEST_CASE(testArenaOnlineOutbox, "arena online: a slow peer keeps the newest snapshots, every message and every effect") {
    // AUD-c948f00: before, every state and board frame was appended to the peer's buffer without a limit.
    Outbox box;
    box.message("{\"t\":\"lobby\"}");
    // The socket takes nothing for a while: ten seconds of state twice a second and boards ten times a second.
    for (int i = 0; i < 20; ++i) box.snapshot("state", Value::Object{{"t", "state"}, {"n", i}});
    for (int i = 0; i < 100; ++i) box.snapshot("board:3", OutboxBoard(i, 2, i % 10 == 0 ? Value::Array{OutboxEvent("snd")} : Value::Array{}));
    box.snapshot("board:3", OutboxBoard(100, 2, {OutboxEvent("fxo")}));
    box.took(0, 1.0);
    CHECK(box.snapshots.size() == 2);       // one state and one board frame wait (before: 121 frames)
    box.refill(OutboxText);
    CHECK(OutboxFrames(box.wire).size() == 1);  // nothing joins a wire still busy
    CHECK(!box.stalled(10.0));
    // The wire drains: the message first, then the newest state and the newest board, carrying all eleven effects.
    box.took(box.wire.size(), 12.0);
    CHECK(box.wire.empty());
    box.refill(OutboxText);
    const auto frames = OutboxFrames(box.wire);
    CHECK(frames.size() == 2);
    CHECK(frames.size() == 2 && frames[0] == "state:19:0" && frames[1] == "board:100:11");
    CHECK(box.snapshots.empty());
    // A new round's frame does not inherit the old round's effects.
    box.took(box.wire.size(), 13.0);
    box.snapshot("board:3", OutboxBoard(1, 2, {OutboxEvent("snd")}));
    box.snapshot("board:3", OutboxBoard(2, 3, {}));
    box.refill(OutboxText);
    CHECK(OutboxFrames(box.wire) == std::vector<std::string>{"board:2:0"});
    // Too many effects: the ends of effects stay, the oldest others go.
    {
        Value::Array older, newer;
        older.push_back(OutboxEvent("loopo"));
        for (int i = 0; i < MaxFightEvents; ++i) older.push_back(OutboxEvent("snd"));
        newer.push_back(OutboxEvent("bolto"));
        const Value merged = mergeFightEvents(older, newer);
        CHECK(merged.array().size() == size_t(MaxFightEvents));
        CHECK(merged.array().front().array()[0].text() == "loopo");
        CHECK(merged.array().back().array()[0].text() == "bolto");
        // CL-980: a spell light's removal outlives the rush too; without it the light hung there.
        older[0] = OutboxEvent("lighto");
        CHECK(mergeFightEvents(older, newer).array().front().array()[0].text() == "lighto");
    }
    // CL-980: a spell's light and what happens to it, checked as the other effects are.
    {
        FightEvent light;
        light.kind = "light"; light.id = 7; light.n = {1, .5, .1, 4, 20, 30, 1, .1, 0, 0, 1, -1, 103};
        FightEvent placed;
        placed.kind = "lighto"; placed.id = 7; placed.n = {2, 21, 30, 1};
        FightEvent gone = placed;
        gone.n = {1, 0, 0, 0};
        const auto back = decodeFightEvents(encodeFightEvents({light, placed, gone}));
        CHECK(back.size() == 3 && back[0].n == light.n && back[1].n == placed.n && back[2].id == 7);
        light.n[4] = 500; placed.n[1] = -90;  // off the board
        CHECK(decodeFightEvents(encodeFightEvents({light, placed})).empty());
    }
    // A peer that takes nothing for the silence timeout is let go; progress keeps it.
    Outbox slow;
    slow.message("x");
    slow.took(0, 100.0);
    CHECK(!slow.stalled(100.0 + SilenceTimeout - 1));
    CHECK(slow.stalled(100.0 + SilenceTimeout + 1));
    slow.message("y");
    slow.took(1, 120.0);
    CHECK(!slow.stalled(121.0));
    // Messages past the limit mark the peer lost instead of growing without end.
    Outbox full;
    const std::string big(MaxToClient, 'a');
    for (int i = 0; i < 8; ++i) full.message(big);
    CHECK(full.overflow && full.stalled(0.0));
    CHECK(full.wire.size() <= Outbox::MaxWire);
}

EI_TEST_CASE(arenaOnlineLoadIsNotSilence, "autochess online: a seat loading the match is not taken for lost (CL-579)") {
    // A frame held longer than StallGap (a load) is time the seat could not run: the clocks move on by it.
    StallClock clock;
    CHECK(clock.held(10.0) == 0);
    CHECK(clock.held(10.016) == 0);
    CHECK(clock.held(35.016) == 25);  // before: these 25 s counted as the other seat's silence
    CHECK(clock.held(35.032) == 0);
    // The host's send to a guest that read nothing while the host itself was held.
    Outbox box;
    box.message("x");
    box.took(0, 100.0);
    CHECK(box.stalled(100.0 + SilenceTimeout + 10));  // before: let go once the host ran again
    box.hold(25);
    CHECK(!box.stalled(100.0 + SilenceTimeout + 10));
    CHECK(box.stalled(125.0 + SilenceTimeout + 1));
    // A guest still loading reads nothing: until it says it entered, the limit is the load's.
    CHECK(silenceLimit(false) == LoadTimeout && LoadTimeout > 60);
    CHECK(silenceLimit(true) == SilenceTimeout);
    CHECK(!box.stalled(100.0 + SilenceTimeout + 30, silenceLimit(false)));
    CHECK(box.stalled(100.0 + LoadTimeout + 30, silenceLimit(false)));
    // An empty wire is never stalled, however long.
    Outbox idle;
    CHECK(!idle.stalled(1e6, SilenceTimeout));
}

EI_TEST_CASE(arenaOnlineSharedPoolCount, "autochess online: every seat shows the host's shared pool count (CL-583)") {
    auto* t = OnlineLeague();
    Game g = OnlineRoom(*t);
    Buy(g, 4, 0);
    const auto host = t->poolLeft();
    CHECK(!host.empty());
    // The masked shops are all of the first family: counted on the seat, that family ran out (the guest's 0).
    const int masked = activeFamilies(t->expansion)[0];
    for (const int seat : {4, 0}) {
        Tournament view(OnlineTestContent());
        CHECK(view.restore(g.project(seat)));
        CHECK(view.sharesPool());
        CHECK(view.poolLeft() == host);  // before: the masked offers subtracted from the first family
        CHECK(view.company(1).poolLeft() == host);
        CHECK(view.poolLeft().at(masked) == host.at(masked));
    }
    // A save of the host's own tournament carries no count and counts its own shops.
    Tournament saved(OnlineTestContent());
    CHECK(saved.restore(t->snapshot()));
    CHECK(saved.shownPool.empty());
    CHECK(saved.poolLeft() == host);
    // A purchase changes the count on the next view.
    Buy(g, 4, 0);
    Tournament next(OnlineTestContent());
    CHECK(next.restore(g.project(4)));
    CHECK(next.poolLeft() == t->poolLeft());
    delete t;
}

EI_TEST_CASE(arenaOnlineSkinCharacter, "autochess online: a person's skin keeps its character off the computer seats (PAR-708d5bb)") {
    auto* t = OnlineLeague();
    Game g(*t);
    const auto others = opponentCommanders("hero", false);
    // The host plays another character; Ann plays the hero's jun skin.
    g.seat({{0, "Host", others[0]}, {4, "Ann", "hero:jun"}}, opponentCommanders(others[0], false));
    bool heroOnComputer = false, allSeated = true;
    for (int p = 0; p < Seats; ++p) {
        if (p == 0 || p == 4) continue;
        heroOnComputer |= g.run.company(p).commander == "hero";
        allSeated &= !g.run.company(p).commander.empty();
    }
    CHECK(!heroOnComputer);  // before: a computer seat was the hero too
    CHECK(allSeated);
    CHECK(g.run.company(4).commander == "hero:jun");
    delete t;
}
