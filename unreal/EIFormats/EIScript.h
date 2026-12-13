#pragma once
// The original level scripts (the decrypted SS_TEXT of each .mob): parser and
// interpreter, ported from game/src/game/script/script_parser.gd and vm.gd.
// The engine-independent part: values, the AST, the 55 ms thread scheduler
// (WorldScript, trigger instances that poll their `if (...) then (...)`
// blocks, body threads with Sleep / SleepUntil / SleepUntilIdle / For /
// KillScript), campaign variables, areas and the pure builtins. Everything
// that touches the world is asked of a Host.

#include "EIFormats_gstable.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <set>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ei::script {

// ---------------------------------------------------------------- AST ------
struct Node {
	enum Kind { Num, Str, Var, Call } kind = Num;
	float num = 0;
	std::string text;  // string, variable or builtin / script name
	std::vector<Node> args;
	// Source-AST identity only. Gameplay continues using num (float32).
	double astNumber = 0;
	bool hasAstNumber = false;
};
struct Stmt {
	enum Kind { Set, For, Call } kind = Call;
	std::string name;  // Set / For: the variable; Call: the callee
	Node expr;         // Set: the value; For: the group
	std::vector<Node> args;
	std::vector<Stmt> body;
};
struct Block {
	std::vector<Node> conds;
	std::vector<Stmt> body;
};
struct ScriptDef {
	std::vector<std::string> params;
	std::vector<Block> blocks;
};
struct Program {
	std::map<std::string, std::string> globals;  // name -> type ("group", "object", "float", ...)
	std::map<std::string, std::vector<std::string>> declares;
	std::map<std::string, ScriptDef> scripts;
	std::vector<Stmt> world;  // WorldScript
	std::vector<std::string> errors;
	bool gipatArrival = false;  // exact admitted arrival effect; no statement-index changes
	bool escapeParty = false;  // bz1h's slave-camp escape runs every guest hero too (CL-152)
	bool prisonGate = false;  // the verified zone19 registration and pursuit family
	// story_coop_traps.gd apply_astral_registration / apply_prison_damage (AUD-fba4bbd, CL-479): an admitted
	// native For(Heroes) trap registration, by its root. A watcher started after the For arms each later
	// participant once with the children the For gave the others, until the quest step (if any) reaches 2.
	struct TrapJoin { std::vector<std::string> children; std::string quest; };
	std::map<std::string, TrapJoin> trapJoins;
	// story_coop_traps.gd apply_family (CL-479): a verified pair of role threads, by root. Each extra participant
	// (not one of the first `slot` + 1 story roles) gets its own copy of the family, named name + "#RemakeParticipant",
	// with the root's role GetUnitOfPlayer(0, slot) read as RemakeTrapActor(key, slot + 1).
	struct TrapFamily { int slot = 0; };
	std::map<std::string, TrapFamily> trapFamilies;
	bool wormfaceRiddle = false;  // story_compat.gd _wormface_riddle: the verified gz4h lever contract
	// GH-305: admitCoopHeroChecks has run on this program; mergeScript runs it on every .mob merged into it too.
	bool coopHeroChecks = false;
	bool revengeTrigger = false;  // story_revenge.gd: the verified gz2h bridge and mansion watchers
	bool tombStart = false;  // story_compat.gd _recover_tomb_exit: the verified LiA gz11d1 Start and VCheck#0#5 (GH #16)
	struct OfficialPatch {
		bool recognized = false;
		unsigned revision = 0;
		std::string zone, source, canonical;
	} officialPatch;
	// WorldScripts merged from other .mob files (mergeScript), started after
	// this one: (source, body), e.g. ("q:z12q1", ...) for a side quest. A
	// deque: running threads keep pointers to the bodies while AddMob adds more.
	std::deque<std::pair<std::string, std::vector<Stmt>>> extraWorlds;
	// CL-730: the merged scripts' sources by name (a side quest's "q:<id>", an AddMob file's "m:<file>").
	std::map<std::string, std::string> scriptSources;
	// Only a zone's main .mob gets its campaign repairs; added worlds and
	// standalone snippets parse exactly as authored.
	static Program parse(const std::string& text, std::string_view zone = {}, bool officialAstral = false);
};
// story_compat.gd's whole-definition comparison (a changed radius, actor, price or reward differs).
bool sameScript(const ScriptDef& a, const ScriptDef& b);

// vm.gd _merge_script: another .mob's script (an active side quest's) added
// to `base`. Its script names that `base` already has get "_<q>" appended
// wherever they are followed by no [0-9A-Za-z_#]; its globals, unless shared,
// likewise where also not preceded by one. Its scripts join base's (a name
// base has keeps base's), its globals are declared, and its WorldScript is
// queued in base.extraWorlds as `source`. Returns the parse errors.
std::vector<std::string> mergeScript(Program& base, std::string text, const std::string& q, const std::string& source,
	bool sharedGlobals = false);

// GH-305 (co-op campaign): a story check on the host's hero (GetObjectByName("Hero"), GetUnitOfPlayer(0, 0)) is
// met by any player's main hero, the shared quest rule (a guest's hero counts as the host's). A block whose
// conditions read that hero only where it must be near something, in an area or blocked gets one condition,
// RemakeCoopAny(n, the n conditions, the n conditions with the hero read as Remake#CoopHero): the authored
// conditions first, then, when they fail, the same conditions for each of Host::coopHeroes(). A block that also
// reads it otherwise (a distance that must be greater, Not, an identity, its life) stays as authored, as do the
// actions. Without a co-op hero the block behaves as authored. Sets program.coopHeroChecks.
void admitCoopHeroChecks(Program& program);

// vm.gd _add_mob: the original AddMob (builtin 0xa0) loads a .mob once per
// zone; `file` is already in `added` when one matches it ignoring case.
bool mobAdded(const std::vector<std::string>& added, const std::string& file);

// side_quests.gd _lmp_bindings: a quest map was made for its zone's multiplayer map (<mob>-LMP.mob), whose
// script declares and binds names the quest uses (z7q1's OrcG, FBoard, BBoard). On the campaign zone they
// were undeclared: OrcG stayed empty, so "kill the orcs" was done on arrival (AUD-4006131). `quest` gets
// every LMP global it names that neither it nor `zone` declares, and the LMP WorldScript's lines binding
// those names (`Name = ...`, `AddObject( Name, ...)`) first in its WorldScript. `objects` are the ids those
// lines fetch (GetObject / GetObjectByID): the caller adds the ones only the LMP map has. Unchanged text
// and no ids when nothing is missing, as for a zone built from the LMP map itself.
struct LmpBindings {
	std::string text;
	std::vector<uint32_t> objects;
};
LmpBindings lmpBindings(const std::string& quest, const std::string& zone, const std::string& lmp);

// world.gd new_uid: the next runtime object id after `last` (the remake starts
// at 1 500 000 000). Scripts hold ids as float32, so an id is an exact float32
// value that is not taken and that no taken id rounds to.
int64_t distinctId(int64_t last, const std::vector<int64_t>& taken);

// story_compat.gd _wormface_riddle's levers, by their .mob ids.
inline constexpr int64_t WormfaceLevers[3] = {16426, 1047355, 1088298};
// story_compat.gd _recover_tomb_exit: the LiA tomb's water lever.
inline constexpr int64_t TombWaterLever = 4523;
struct LeverView {
	bool present = false, enabled = false;
	int state = 0;
};

// ---------------------------------------------------------------- values ---
// Objects are the host's ids (a unit's .mob NID); 0 is no object.
struct Value {
	enum Kind { Null, Num, Str, Obj, Group } kind = Null;
	float num = 0;
	std::string str;
	int64_t obj = 0;
	std::vector<int64_t> group;
	static Value number(float v) { Value x; x.kind = Num; x.num = v; return x; }
	static Value string(std::string s) { Value x; x.kind = Str; x.str = std::move(s); return x; }
	static Value object(int64_t id) { Value x; if (id) { x.kind = Obj; x.obj = id; } return x; }
	static Value groupOf(std::vector<int64_t> g) { Value x; x.kind = Group; x.group = std::move(g); return x; }
};

// The original's script name ids: h = toupper(c) + 5 h over the characters
// (32-bit), id = h mod 10^9 + 10^9 (vm.gd name_id).
int64_t nameId(const std::string& name);
// Random(n): n x a 32-bit word / 2^32, float32. Lost in Astral's own helper
// divides by 2^32 - 1 and adds its lower bound, 0, so its zero is never negative.
float randomValue(float maximum, uint32_t word, bool astral = false);
// NavGrid.round_even.
int roundEven(float v);

// GetFutureX / GetFutureY (builtins 0xbf / 0xc0, vm.gd): the absolute tick
// `now` plus `delay` as float32, rounded nearest-even (the native fistp),
// minus `now`; never below 0.
int futureTicks(int64_t now, float delay);
// unit.gd pos_ahead without a motion spline: the point `dist` metres along the
// polyline from (x, y) through `path` (its last point when it is shorter).
struct Point2 { float x = 0, y = 0; };
Point2 posAhead(Point2 from, const std::vector<Point2>& path, float dist);

// world.gd water_levels (SetWaterLevel, builtin 0xb8): per water material
// [ticks left, offset, step]. set() starts a move from the current offset to
// `level` over `ticks` (at least 1) 55 ms ticks; tick() moves every entry
// with ticks left by its step and drops a finished entry back at offset 0.
struct WaterLevels {
	struct Entry { int ticks = 0; float offset = 0, step = 0; };
	std::map<int, Entry> levels;
	void set(int material, float level, int ticks);
	// One 55 ms tick; true when an offset changed or an entry was dropped.
	bool tick();
	float offset(int material) const;
	bool moving(int material) const;
};

class Host {
public:
	virtual ~Host() = default;
	// A world builtin; `known` false when the host has no such builtin.
	virtual Value call(const std::string& name, const std::vector<Value>& args, bool& known) = 0;
	// The object still exists (a freed reference is false; a dead unit is true).
	virtual bool valid(int64_t obj) const = 0;
	// SleepUntilIdle: the unit is still carrying out a script order.
	virtual bool busy(int64_t obj) const { (void)obj; return false; }
	// scene_visibility.gd: a reconciled HideObject never touches a dead unit, a hero or a player's unit.
	virtual bool visibilityTarget(const Value& v) const { (void)v; return true; }
	// The object's position (metres, EI) for areas.
	virtual bool position(int64_t obj, float& x, float& y) const { (void)obj; x = y = 0; return false; }
	// The living, shown intruder(s) and what a guard can sense at this
	// instant. A deployed pet may have no script id. Keep its world
	// identity in the callback, used only during the current VM call.
	struct PatrolTarget {
		Point2 point;
		std::function<bool(int64_t)> sensedBy;
	};
	virtual bool livingGuard(int64_t) const { return false; }
	virtual std::vector<PatrolTarget> patrolTargets(int64_t /*intruder*/, bool /*wholeParty*/) const { return {}; }
	struct PrisonActor {
		int64_t id;
		std::string character;  // stable roster slot, mercenary number or .mob id
		int storySlot;          // -1 outside the current story roster
		bool active;            // living, shown and still controlled
	};
	virtual std::vector<PrisonActor> prisonActors() const { return {}; }
	// story_coop_effects.additional: living, shown hero/script-controlled
	// participants in registry order, excluding the first two story roles.
	// A host loading an unadapted LMP returns no additional participants.
	virtual std::vector<int64_t> additionalParty() const { return {}; }
	// GH-305: the other players' main heroes in this world (living, shown), for RemakeCoopAny.
	virtual std::vector<int64_t> coopHeroes() const { return {}; }
	// Original Kel effect was already dispatched by the VM, before this hook.
	// A host with no qualified guest-presentation capability adds nothing.
	virtual void gipatArrivalParticles() {}
	virtual std::string currentParty() const { return {}; }
	virtual bool leverEnabled(int64_t /*id*/, bool& /*enabled*/) const { return false; }
	virtual uint32_t random() { return 0; }
	// The campaign whose Random mapping applies (vm.gd random_value).
	virtual bool astralCampaign() const { return false; }
	// A campaign variable changed (the journal, mercenaries).
	virtual void varChanged(const std::string& key) { (void)key; }
	// The script instance whose call reaches call() (vm.gd inst.sname, "VCheck#0#5"); empty outside one.
	std::string callingScript;
	// Optional read-only development observer, including unchanged GSSetVar assignments.
	std::function<void(const std::string&, float)> variableAssigned;
	// GS var "gtime" (CampaignState.get_var / set_var): the campaign clock in
	// hours since day 1's 0:00; false when the host keeps none (a plain var then).
	virtual bool gameHours(float& out) const { (void)out; return false; }
	// A script's player operand reaches a player: 0 alone in a single-player world, a seated player in co-op.
	// GiveItem / GiveMoney and the GS variables of any other player do nothing (original-parity-quest-commands
	// absent_player_one; AUD-ae71632).
	virtual bool playerExists(int player) const { return player == 0; }
	virtual void setGameHours(float hours) { (void)hours; }
};

// ---------------------------------------------------------------- VM -------
constexpr float Poll = 0.055f, SleepUnit = 0.055f;
constexpr int MaxSteps = 2000;

class VM {
public:
	struct Frame {
		const std::vector<Stmt>* body = nullptr;
		size_t i = 0;
		bool loop = false;
		std::string forVar;
		std::vector<int64_t> items;
		size_t k = 0;
	};
	struct Instance {
		std::string name;
		std::map<std::string, Value> locals;
		const std::vector<Block>* blocks = nullptr;
		bool killed = false;
		bool killCalled = false;  // this thread ran KillScript (a body's `killed` starts true)
		double poll = 0;
		std::vector<Frame> frames;
		double waitUntil = 0;
		const Node* sleepCond = nullptr;
		int sleepTicks = 0;
		const Node* waitCond = nullptr;
		int64_t waitUnit = 0;
		int blockIndex = -1;
		std::weak_ptr<Instance> owner;  // a body thread's trigger instance
	};

	explicit VM(Program program, Host* host);
	VM(const VM&) = delete;
	VM& operator=(const VM&) = delete;

	// WorldScript, once when the zone starts.
	void start();
	// game.exe's zone entry (EnterZone 0x57a060 -> ScriptResetZone 0x4beb00 / LoadZoneScripts 0x596350; ei-rebuild
	// ScriptLuaScheduler::ResetZone): every instance and run dropped, every declared global back to its empty value,
	// then every text's WorldScript started again, as start() does. The areas stay (the reset does not touch them).
	// A revisit runs it after the absence catch-up; an explicit load does not pass through it.
	void resetZone();
	// vm.gd _add_mob's script: another .mob's script merged into this running
	// zone's (mergeScript with shared globals: a global already declared keeps
	// its value, a new one starts empty) and its WorldScript started as
	// `source` ("m:<file>"). Before start() the body only waits for it.
	// Returns the parse errors.
	std::vector<std::string> addWorld(const std::string& text, const std::string& q, const std::string& source);
	// One pass: every body thread runs a slice (newest first), then every
	// trigger instance is polled; finished ones are dropped.
	void tick(float dt);
	// Nothing left to run: every thread has finished and no trigger can fire (a console snippet's WorldScript
	// once its statements and sleeps are done; AUD-1d80ea4).
	bool finished() const;
	// A user script call: a new trigger instance with the arguments as locals.
	void spawn(const std::string& name, const std::vector<Value>& args);
	// side_quests.gd _rearm_lever_checks: a running check waiting for lever `nid` to reach `state`
	// (zone19's VCheck#0#1: IsEqual(GetLeverState(TCP-A), 1)) goes back to the script that armed it once the
	// lever was below it (VCheck#0#447: IsLess(GetLeverState(TCP-A), 1)), so a side quest that turns the lever
	// on at its start does not fire the zone's check (AUD-94c3446). Returns the checks re-armed.
	// A waiting check with no such armer (zone19's VCheck#0#379/380, started by its WorldScript) is held instead:
	// it is not polled until the lever has been below that state once (Q-59, owner 2026-11-29: starting z19q3 leaves
	// q72h's teleport steps untouched). The hold is the global "~leverhold:<check>" (the lever) with
	// "~leverholdstate:<check>" (the state), so a save keeps it; a script name never starts with "~".
	int rearmLeverChecks(int64_t nid, int state);
	int leverChecksHeld = 0;  // checks held (no armer): by rearmLeverChecks or at their poll (holdQuestLever)
	// A side quest puts lever nid on at state when its script starts (Q-59). Until the lever has left that state once,
	// a check with no IsLess armer that waits for it (IsEqual(GetLeverState(g), state)) is held from its poll on,
	// so one the zone's WorldScript starts in the same tick (zone19's VCheck#0#379) is caught too. The global
	// "~questlever:<nid>" keeps it across a save.
	void holdQuestLever(int64_t nid, int state);
	bool leverArmed(const std::string& check, int64_t nid, int state) const;
	// An event handler (e.g. "#OnBriefingComplete") and its renamed copies.
	void fireEvent(const std::string& name, const std::vector<Value>& args);

	Value eval(const Node& e, Instance& inst);
	// An observation of e (a checkpoint's read-only query, AUD-dfe71c1): it runs on a scratch instance whose Any,
	// Every and Sum iterators are its own locals, starting from the globals of the same name, so the expression sees
	// its iterator as the language sets it and no global changes (before: an iterator without a local wrote the
	// live global, a sleeping For loop's counter for one).
	Value probe(const Node& e);
	static bool truthy(const Value& v, const Host* host);
	static float num(const Value& v);
	static std::string text(const Value& v);

	const Program& program() const { return prog; }
	std::map<std::string, Value> globals;
	std::map<std::string, float> vars;  // GSGetVar / GSSetVar (campaign variables)
	// Another machine's campaign variables used in place of `vars` (a
	// development snippet beside the zone's script); null for its own.
	std::map<std::string, float>* sharedVars = nullptr;
	std::map<std::string, float>& campaign() { return sharedVars ? *sharedVars : vars; }
	// CampaignState.gs_keys: the non-zero variables whose names start with `prefix`
	// in the native table's order; `filteredCopy` as the UI lists read them (460ee0).
	// Writes that went straight to `vars` (a load, the host) join it here.
	GsTable gsTable;
	std::vector<std::pair<std::string, float>> gsVarList(const std::string& prefix, bool filteredCopy);
	// Areas (AddRectToArea / AddRoundToArea): rectangles keep both authored
	// corners a b - c d (edges included); circles are centre a b, radius c
	// (strictly inside).
	struct Shape { bool round = false; float a = 0, b = 0, c = 0, d = 0; };
	std::map<int, std::vector<Shape>> areas;
	std::map<std::string, int> unknownCalls;
	std::map<std::string, int> fired;  // bodies started per script
	double time = 0;
	int threadsRun = 0, triggersFired = 0, spawned = 0;
	// Side-quest objectives (QStart / QObj* / QFinish; vm.gd qobjs), as the
	// original's recording buffer (AUD-001c8ea): QStart begins a recording of
	// the quest (a repeated QStart before QFinish clears it), each QObj* adds
	// an objective (no cap), each QFinish compiles a chain of what was
	// recorded. QObj* after a QFinish add to a copy of that recording, which
	// the next QFinish compiles as another chain of the same quest. A chain
	// equal to one already registered (a loaded save's script registering its
	// quest again) is not added twice, so the saved progress stays. QFinish's
	// chain Su0..SuN is checked once a tick between the thread pass and the
	// trigger pass: the current objective's condition (the original's text,
	// objectiveCondition) met marks it done, sets q.<id>.<id>.<i+1> = 2 and
	// (but for the last) q.<id>.<id>.<i+2> = 1; all done: the host's
	// QuestComplete(0, id) and q.<id>.<id> = 2. In order, one a tick.
	struct QuestObjective {
		std::string kind, arg;
		float arg2 = 0;
		bool done = false;
	};
	struct RecordedQuest {
		std::string id;
		std::vector<QuestObjective> objs;
		bool defined = false, finished = false;
		int cur = 0;
	};
	std::vector<RecordedQuest> quests;  // in QStart order
	std::string questRecording;
	// After a QFinish: its quest id and the objectives added since, which the next QFinish compiles (AUD-001c8ea).
	std::string questRetained;
	std::vector<QuestObjective> questAfter;
	int questObjectivesMet = 0, questsFinished = 0;
	// The condition QFinish writes for an objective (vm.gd _objective_met's
	// strings); empty for an unknown kind (met at once).
	static std::string objectiveCondition(const QuestObjective& o);
	void checkQuestObjectives();
	const std::vector<std::shared_ptr<Instance>>& instancesNow() const { return instances; }
	// False leaves the QFinish chains unchecked (a tool driving only the threads).
	bool questChecks = true;
	// A read-only record of the scheduler (tools/eiparity.cpp); null when unused.
	struct Observer {
		virtual ~Observer() = default;
		virtual void condition(const Instance& inst, size_t block, size_t index) = 0;
		virtual void fired(const Instance& inst, size_t block) = 0;
		virtual void thread(const Instance& inst) = 0;
	};
	Observer* observer = nullptr;
	// story_compat.gd wormface_riddle: the recognized contract's levers come back
	// for an unanswered riddle whose first-visit scripts are gone (see below).
	bool wormfaceReleases(const LeverView levers[3]);
	// story_revenge.gd recover: with Revenge (q.gz2h.q14h) under way, a native
	// trigger area an earlier checkpoint lost comes back when its objective is
	// still open and its watcher waits idle. Returns the areas restored.
	int recoverRevenge();
	// story_compat.gd _recover_tomb_exit (GH #16): island travel reveals the Rift again (z.gz11g = 1), which also
	// closes the LiA tomb's return exit after the needle (q.gz11d1.q16ag = 2) opened it. The tomb's Start reopens
	// it when its water lever (4523) is already down, but a revisit resumes the saved VM, where Start has run.
	// With the recognized script, that lever at 1 and no Start or WorldScript left, Start runs again. True if so.
	bool recoverTombExit(int waterLever);
	// scene_visibility.gd refresh: a saved VM lacks the startup's finished
	// show / hide decisions; once WorldScript is done, each declarative rule
	// family (only flag reads, every choice ending at once with KillScript,
	// HideObject 0 / 1 and calls of such families) runs again unless one of
	// its scripts still runs. Returns the families run.
	int refreshSceneVisibility();
	struct VisibilityRule { const Stmt* call = nullptr; std::set<std::string> names; };
	static std::vector<VisibilityRule> visibilityRules(const Program& program);

	// The running script in a save (vm.gd save_state / _restore): the globals,
	// the areas and every instance: a trigger's script, locals and poll time;
	// a thread's script and block (a WorldScript: its body's source, "" the
	// zone's, else an extraWorlds source), its frames by statement index (a
	// loop frame's body is the For statement before it in the frame below,
	// with its variable, group and position), its wait (times left), Sleep /
	// SleepUntil condition (argument 0 of the statement it stopped at) and
	// SleepUntilIdle unit, and its trigger (the owner's index).
	struct SavedFrame {
		size_t i = 0;
		bool loop = false;
		std::string forVar;
		std::vector<int64_t> items;
		size_t k = 0;
		// AUD-f673bac: a fingerprint of the statement the frame last ran (i - 1); 0 in an older save. A load whose
		// script changed resumes after the same statement, found once in the new body, or drops the thread.
		uint64_t at = 0;
	};
	static uint64_t statementPrint(const Stmt& st);
	struct SavedInstance {
		std::string name, source;
		std::map<std::string, Value> locals;
		bool killed = false, sleeping = false, waiting = false;
		int blockIndex = -1, sleepTicks = 0, owner = -1;
		double waitLeft = 0, pollLeft = 0;
		int64_t waitUnit = 0;
		std::vector<SavedFrame> frames;
		bool sourcePresent = true;
		std::optional<size_t> legacyIndex;
	};
	struct SavedState {
		std::map<std::string, Value> globals;
		std::map<int, std::vector<Shape>> areas;
		std::vector<SavedInstance> instances;
		std::string questSource;  // the merged side quest's "q:<id>" when saved (vm.gd "quest")
		bool hasLiaPatch = false;
		unsigned liaRevision = 0;
		std::string liaScript;
	};
	SavedState saveState() const;
	// In place of start(): the saved instances on this program. One whose
	// script, block or body is not found is dropped; returns how many were.
	// A side quest's merged WorldScript (a "q:" source) other than the saved
	// one starts as start() would start it (a quest taken since).
	int restoreState(const SavedState& s);
	int relocatedFrames = 0;  // frames a changed script moved to their statement's new place (AUD-f673bac)
	bool inArea(int id, float x, float y) const;

private:
	Program prog;
	Host* host;
	std::vector<std::shared_ptr<Instance>> instances;
	bool started = false;
	void poll(const std::shared_ptr<Instance>& inst);
	void resume(Instance& inst);
	bool stmtCall(const Stmt& st, Instance& inst);
	Value call(const std::string& name, const std::vector<Node>& a, Instance& inst);
	Value get(const std::string& name, const Instance& inst) const;
	void set(const std::string& name, const Value& v, Instance& inst);
	std::vector<int64_t> group(const Value& v) const;
	void kill(Instance& inst);
	std::map<std::string, Node> objectiveNodes;  // parsed conditions by text
	void setQuestVar(const std::string& key, float v);
	void gsNote(const std::string& key, float v);
	void gsReconcile();
};

// ---------------------------------------------------------------- story ----
// Session._enter_zone: the native zone handoff sets the hour from the party's
// elapsed clock, even on a saved-zone revisit, so a scripted FixWorldTime does
// not follow the party out. Saves from before the clock was kept: their hour.
// No campaign clock (a save from before it was kept): NoGameHours. A scripted GSSetVar("gtime") may make the
// clock negative, and the original passes that value on (port audit AUD-36bfd34).
constexpr double NoGameHours = -1.0e30;
inline bool hasGameHours(double h) { return h > -1.0e29; }
float arrivalHour(double gameHours, float sceneHour);
// Session._simulate_absence: 100 object steps per campaign hour since the
// revisited zone was left, at most 1000 (no record of leaving: none).
int absenceSteps(double nowHours, double leftHours);
// World.simulate_absence wakes the objects in the sectors within this reach of the
// entrance's deploy centre on every step (the original's 16 m sectors, ACC-53f4846).
constexpr float AbsenceWakeMetres = 70.0f;
// object_activity_absence.gd: farther than this from the centre nothing reaches a
// unit that is not always active. Godot's bound for its 32 m cells (r / 32 + 1, and
// a chase out of them); the 16 m sectors stay well inside it.
bool absenceReaches(float x, float y, float centreX, float centreY);
// Session._start_pose: Zak wakes on the ruins' floor when a deployment on map
// zone1 is within sqrt(300) m of (54, 138).
bool wakesUp(const std::string& mpr, float deployX, float deployY);

// authored_village_talk.gd original_stage's story half: the one verified topic
// and display position of a conversation that crosses disconnected scenery, or
// no name when this click is not it. `var` reads the campaign variables.
struct AuthoredTalk {
	std::string name, topic;
	float x = 0, y = 0, tolerance = 0.02f;
	bool captive = false;
};
AuthoredTalk authoredTalk(bool astral, const std::string& zone, const std::string& currentParty, bool cage,
	const std::string& target, const std::map<std::string, float>& vars);

}  // namespace ei::script
