#pragma once

// Engine-independent state shared by Expedition and Autochess. Combat, bot
// valuation/policy, original asset mounting, networking and UI remain adapters;
// no simplified battle simulation or computer purchasing policy lives here.
#include "EIFormats_shops.h"
#include <functional>
#include <optional>
#include <variant>

#include <set>

namespace ei::arena {

// JSON-compatible structured values. The engine adapter owns text JSON IO;
// validation deliberately distinguishes booleans, numbers, strings and arrays.
struct Value {
    using Array = std::vector<Value>;
    using Object = std::map<std::string, Value>;
    std::variant<std::monostate, bool, int64_t, double, std::string, Array, Object> data;
    Value() = default;
    Value(bool v) : data(v) {}
    Value(int v) : data(int64_t(v)) {}
    // int64_t is long on Android and long long on Windows: both widths take a whole number.
    Value(long v) : data(int64_t(v)) {}
    Value(long long v) : data(int64_t(v)) {}
    Value(double v) : data(v) {}
    Value(const char* v) : data(std::string(v)) {}
    Value(std::string v) : data(std::move(v)) {}
    Value(Array v) : data(std::move(v)) {}
    Value(Object v) : data(std::move(v)) {}
    bool isNumber() const;
    bool isObject() const { return std::holds_alternative<Object>(data); }
    bool isArray() const { return std::holds_alternative<Array>(data); }
    bool isString() const { return std::holds_alternative<std::string>(data); }
    bool isBool() const { return std::holds_alternative<bool>(data); }
    bool empty() const;
    double number(double fallback = 0) const;
    int64_t integer(int64_t fallback = 0) const;
    std::string text(const std::string& fallback = "") const;
    bool boolean(bool fallback = false) const;
    const Value& get(const std::string& key) const;
    bool has(const std::string& key) const;
    Value& operator[](const std::string& key);
    Array& array() { return std::get<Array>(data); }
    const Array& array() const { return std::get<Array>(data); }
    Object& object() { return std::get<Object>(data); }
    const Object& object() const { return std::get<Object>(data); }
    bool operator==(const Value& other) const;
    bool operator!=(const Value& other) const { return !(*this == other); }
};

constexpr int Version = 17, WaveCount = 30, MaxArmy = 9, OpeningGold = 10;
// A saved run's reserve (arena_run.gd restore): bench_slot 0..11, and at most 9 units off the board, 12 with the
// reserve boon. A company past it cannot be read back (AUD-ce9da59).
constexpr int ReserveSlotLimit = 12;
inline int savedReserveLimit(bool reserveBoon) { return reserveBoon ? ReserveSlotLimit : 9; }
constexpr int MaxTraining = 110, MaxSavedTraining = 126, PlayerCount = 9, MaxRounds = 100;
constexpr double PreparationSeconds = 60, BattleSeconds = 90, DeploySpacing = 2.5;
extern const std::array<int, 10> LevelXp;
extern const std::array<int, 5> PoolCopies;
struct Family {
    std::string name, role;
    int cost = 0, tier = 0;
    std::array<std::string, 3> forms;
    double health = 1, damage = 1, armor = 1;
    bool retired = false, expansion = false;
    std::array<int, 2> copies{{3,3}};
};
const std::vector<Family>& families();
const std::array<int, 5>& shopOdds(int level);
std::vector<int> activeFamilies(bool expansion = false);
std::vector<int> recruitPool(int level, bool expansion = false);
std::string prototype(int family, int rank);
int evolutionCopies(int family, int rank);
int rankCopies(int family, int rank);
int poolSize(int family);
int playerDamage(int family, int rank, bool echo = false);
int levelForXp(int xp);
double preparationSeconds(int challenge);
double starHealth(int family, int rank);
double starDamage(int family, int rank);
int savedFamilyCount(int version);
std::string savedPrototype(int version, int family, int rank);
struct Prototype {
    bool exists = false, hasSpells = false, bow = false;
    double attackRange = 0, baseLevel = 0;
    bool ranged() const { return attackRange > 0 || hasSpells; }
};
struct Content {
    std::function<Prototype(const std::string&)> lookup;
    bool expansionMounted = false;
};
Content databaseContent(const Database& db, bool expansionMounted = false);
int migratedFamily(const std::string& id, const Content& content, int fallback = 0);
std::string validCommander(const std::string& id, bool expansion = true);
// The mode the Trials screen opens with (game_data.gd arena_mode, AUD-728cf56): the one a caller asks for (an online
// session's; -1: none), else the player's last one. A remembered LiA Autochess (2) needs Lost in Astral installed,
// else Autochess (arena_online_panel.gd). Before, the main menu always opened Expedition and the commander was then
// checked against it, so a Lost in Astral commander was lost on every return.
inline int entryMode(int requested, int saved, bool expansionInstalled) {
    if (requested >= 0) return requested > 2 ? 2 : requested;
    const int mode = saved < 0 ? 0 : saved > 2 ? 2 : saved;
    return mode == 2 && !expansionInstalled ? 1 : mode;
}
std::vector<std::string> opponentCommanders(const std::string& chosen, bool expansion = false);
bool itemRewardRound(int completedRound);
int itemOfferTier(int completedRound);
std::vector<std::string> itemOffers(int64_t seed, int completedRound, int poolVersion = 2);
bool validItem(const std::string& kind);

struct Point {
    double x = 22, y = 32;
    double distance(const Point& other) const;
    bool finite() const;
};
bool deployContains(Point p);
struct Entry {
    int uid = 0, family = -1, rank = 0, investment = 1;
    std::string prototype, item;
    bool deployed = false;
    Point point;
    std::optional<int> benchSlot;
    Value::Object extra;
};
struct Offer {
    int family = -1, rank = 0;
    bool locked = false, hasRank = false;
    Value::Object extra;
};
struct Item { int uid = 0, unitUid = 0; std::string kind; Value::Object extra; };
struct Income {
    int base = 5, victory = 1, interest = 0, streak = 0;
    int total() const { return base + victory + interest + streak; }
    Value value() const;
};
struct Placement {
    std::string id, item;
    int team = 0, family = -1, rank = 0, uid = 0;
    Point point;
};
std::vector<Placement> enemies(int wave, int64_t seed, const Content& content, int challenge = 0);
// arena_pve_screen.gd offers Continue only for a run that loads into a stage still being played (AUD-a1bbddf:
// before, any nonempty file, a finished run's included, whose load then restored the end). The full
// Run::restore check needs the Arena's data and runs on the click.
inline bool resumableSnapshot(const Value& saved) {
    if (!saved.isObject() || !saved.get("stage").isString()) return false;
    const std::string& stage = saved.get("stage").text();
    return stage == "prepare" || stage == "fight" || stage == "result" || stage == "reward";
}
// CL-476: a fighter already on the board stays for the wanted placement only while it is the same creature at the
// same rank. Five families keep one prototype id for every rank (hyenaf6, ...), so a merge during preparation keeps
// the uid and the id but not the rank: the kept body had the old rank's stats, while the same unit as the other
// board's visitor spawned fresh at the new rank.
inline bool keepsFighter(const Placement& standing, const Placement& wanted) {
    return standing.id == wanted.id && standing.family == wanted.family && standing.rank == wanted.rank;
}
std::vector<Placement> formationFor(const std::vector<Entry>& army, int team);

class Tournament;
class Run;
// The Expedition profile after a finished round (best_wave; a won run's wins and challenge), counting each won run
// once: profile "settled" names the last counted completion (AUD-c7b6640: an interrupted save replayed the final
// wave and counted a second win; a failed profile write lost the win, and Continue retries it).
std::string completionKey(const Run& run);
Value settleProfile(Value profile, const Run& run);

class Run {
public:
    explicit Run(Content content);
    virtual ~Run() = default;
    Content content;
    std::string commander = "hero", stage = "prepare";
    bool expansion = false, preparingBattle = false, freeRefresh = false;
    int64_t runSeed = 1;
    int challenge = 0, starter = 0, wave = 1, waveLimit = WaveCount, gold = OpeningGold, lives = 3;
    int training = 0, battleSavings = 0, nextUid = 1;
    double preparationLeft = PreparationSeconds;
    std::vector<Entry> army;
    std::vector<Offer> shop;
    std::vector<std::string> boons;
    Value::Array rewards, history;
    Value lastResult = Value::Object{};
    std::vector<Item> items;
    std::vector<std::string> pendingItems;
    int nextItemUid = 1, itemRewardRound = 0, itemOfferVersion = 2;
    std::vector<int> lastEvolutions;
    shops::Pcg rng;
    std::function<bool(Point)> deploymentCheck;

    virtual void begin(int64_t seed, int chosenStarter = 0, int difficulty = 0);
    int experience() const;
    int capacity() const;
    int levelProgress() const;
    int levelNeeded() const;
    std::string train();
    int winStreak() const;
    Income incomePreview(int savings = -1, bool won = true) const;
    int benchLimit() const;
    int deployedCount() const;
    int benchCount() const;
    std::vector<int> reserveSlots(); // unit UIDs, zero for an empty slot
    Entry* unit(int uid);
    const Entry* unit(int uid) const;
    int recruit(int family, int rank, int investment, const std::string& special = "");
    bool shopCompletesUpgrade(int index) const;
    int refreshCost() const;
    std::string spendingError(int cost) const;
    std::string purchaseError(int index) const;
    std::string buy(int index);
    std::optional<Point> recruitPoint(int family) const;
    void autoDeploy(int uid);
    void combineReady();
    std::string refresh();
    void lockOffer(int index);
    void rollShop(bool keepLock);
    int draw(int tier, const std::map<int, int>& left);
    bool sharesPool() const { return poolOwner != nullptr; }
    std::map<int, int> poolLeft() const;
    int offerCost(const Offer& offer) const;
    std::string spacingError(int uid, Point point) const;
    std::string deploy(int uid, Point point);
    std::string bench(int uid, int slot = -1);
    std::string swapFromBench(int uid, int deployedUid);
    std::string sell(int uid);
    int saleValue(const Entry& entry) const;
    std::vector<int> copies(int uid) const;
    std::string evolutionError(int uid) const;
    std::string evolve(int uid);
    void merge(int uid);
    bool elapsePreparation(double seconds);
    // arena_online_game.gd advance_clock's countdowns (elapse_preparation; result_left -= dt) on every seat (CL-347):
    // the preparation's or the result's, never below 0; true when the stage's clock ran out (the host acts on it, a
    // guest's next snapshot brings the next stage).
    bool elapseStage(double seconds, float& resultLeft);
    virtual std::string startBattle(bool timedOut = false);
    void arrange();
    // CL-491 (owner, Q-70: arrange on every start, in both modes): a company with recruits and none deployed is
    // arranged when its round starts (ArenaOnlineGame.start_round; arena_pve_match.gd expire_preparation). The
    // offline and online starts both call this one rule; Start and Ready still need a deployed creature, so it
    // acts when the preparation timer starts the round.
    void arrangeForStart();
    int64_t battleSeed() const;
    virtual void resolve(int winner, double seconds, std::array<double, 2> damage, std::array<int, 2> survivors = {});
    virtual void advance();
    // Q-49 (owner 2026-11-29, decided here): the round could not be set up (its board did not load after a
    // rebuild, or a fighter could not be made). It does not count: no damage, no win and no life lost, the result
    // says "void", and Expedition plays the same wave again.
    virtual void voidRound();
    void nextWave();
    void makeRewards();
    std::string chooseReward(int index);
    void checkpoint();
    void undo();
    bool canUndo() const;
    void discardUndo() { undoStates.clear(); }
    bool canShop() const;
    std::string itemFor(int uid) const;
    std::string equipItem(int itemUid, int unitUid);
    std::string chooseItem(int index);
    void offerItemsAfter(int completedRound);
    void settleItemChoice();
    void syncItems();
    virtual Value snapshot() const;
    virtual bool restore(const Value& saved);
    virtual int roundLimit() const { return WaveCount; }
    virtual int lifeLimit() const { return 3; }
    virtual bool validTerminal(const Value& saved, int limit) const;
    static bool validResult(const Value& result, int limit = WaveCount);
protected:
    const Tournament* poolOwner = nullptr;
    std::vector<Value> undoStates;
    void claimItem(int index);
    void returnItem(int uid);
    void touch();
    void adopt(Run&& other);
    friend class Tournament;
};

struct Pairing { int a = 0, b = -1; bool ghost = false; };
struct BoardResult { int winner = -1; std::array<int, 2> survivors{}; bool voided = false; };  // voided: Q-49
struct BotPlan { int actions = 0, rerolls = 0; double wait = 0; bool done = false; };
class Tournament : public Run {
public:
    explicit Tournament(Content content);
    Tournament(const Tournament&) = delete;
    Tournament& operator=(const Tournament&) = delete;
    std::vector<Run> rivals;
    std::vector<int> rivalHealth, placements;
    std::vector<Pairing> pairings;
    std::vector<BotPlan> botPlans;
    std::map<int, BoardResult> results, boardResults;
    int previousOpponent = -1;
    bool liveBoards = false;
    // Online autochess: the seats people play. Empty for every local mode.
    std::set<int> humans;
    // The actual ArenaBotPlanner is a separate port; no replacement AI policy.
    std::function<void(Run&, int, int, int, BotPlan&)> botStep;
    void begin(int64_t seed, int chosenStarter = 0, int difficulty = 0) override;
    int roundLimit() const override { return MaxRounds; }
    int lifeLimit() const override { return 100; }
    bool isCreepRound() const;
    int health(int player) const;
    Run& company(int player);
    const Run& company(int player) const;
    std::vector<int> alivePlayers() const;
    // ArenaTournamentBattles.synchronize / _first_watchable: a watched company that has fallen gives way to the
    // player's own board if it lives, else the first living company (AUD-063119e).
    int watchable(int viewed) const;
    // A company's board seed for the current round. ArenaTournamentBattles gives a rival's duel run the tournament's
    // own round; a rival's wave stops at the Expedition's 30, so rounds past it reused one seed (AUD-754298f). Rounds
    // up to 30, and the player's own board, keep battleSeed() exactly.
    int64_t boardSeed(int player) const;
    int humanPair() const;
    int opponentFor(int player) const;
    // ArenaPveScreen._standing_result: the winner of the player's result this round or the last (-2: none to show).
    // The result's "round" is the tournament's round: a rival's own wave stops at the Expedition limit (30), and its
    // results carried that wave, so past round 30 the standings lost a rival's colour (AUD-759a24b).
    int standingResult(int player, bool staging) const;
    static int resultRound(const Value& result);
    std::vector<const Run*> poolHolders() const;
    void sharePool();
    // CL-583: a seat's view of an online room (Game::project) masks the other companies' shops, so the pool it would
    // count from them is wrong; the host's own count travels in the view ("pool_left") and Run::poolLeft reads it.
    // Empty for the host's own tournament and a save.
    std::map<int, int> shownPool;
    void prepareRound();
    void choosePairings();
    std::vector<int> advanceBots(double dt);
    void finishPreparation();
    std::string startBattle(bool timedOut = false) override;
    void recordBoard(int player, int winner, std::array<int, 2> survivors);
    void voidBoard(int player);  // Q-49: this player's board is out of the round, at no cost to anyone
    void voidRound() override;
    void recordDuel(int index, int winner, std::array<int, 2> survivors);
    int drawDamage() const;
    int defeatDamage(int survivingDamage) const;
    void rollbackRoundHealth();
    // CL-982: a seat's view of the host's round (Game::project): the finished boards' results and the health they left,
    // which a save rolls back. The screens then read boardResults and health() on every seat.
    void showRound(const Value& project);
    void resolve(int winner, double seconds, std::array<double, 2> damage, std::array<int, 2> survivors = {}) override;
    void settleRound();
    void advance() override;
    Value snapshot() const override;
    bool restore(const Value& saved) override;
    bool validTerminal(const Value& saved, int limit) const override;
private:
    Value humanResult = Value::Object{};
    std::vector<int> roundHealth;
    void rememberRoundHealth();
    std::vector<int> roundPlayers() const;
    void applyRoundLoss(int player, int loss);
};
// arena_pve_screen.gd: the 5 s autosave runs only while the run prepares; the fight's start, its settlement and every
// shop action save at once, so a fight or a finished run is not saved again on a timer (AUD-5888554). `wait` is the
// time since the last timed save; true when one is due now.
inline bool autosaveDue(const std::string& stage, float& wait, float dt) {
    if (stage != "prepare") return false;
    wait += dt;
    if (wait < 5.0f) return false;
    wait = 0;
    return true;
}
} // namespace ei::arena
