// See EIScript.h. Mirrors game/src/game/script/script_parser.gd and the core
// of vm.gd; keep behavioural changes in sync with those files.
#include "EIScript.h"
#include "EIFormats_transitions.h"  // shared SHA-256
#include "EIFormats_astralscript.h"
#include "EIFormats_gipatarrival.h"
#include "EIFormats_training.h"

#include <functional>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

namespace ei::script {

namespace {
// A builtin whose first operand names a player, resolved through the player list (0x594180): with no such player
// (a co-op seat nobody holds, or every player during a revisit's catch-up, when the party's record is out of the
// world; 0x5957e0 empties the list before 0x57a060) the statement does nothing and the query answers its kind's
// nothing. game.exe 0x4b6760 / 0x4b41e0 / 0x4b56c0 / 0x4b5b00 (ACC-53f4846).
enum class PlayerOperand { None, Statement, Number, Object, Group };
PlayerOperand playerOperand(const std::string& builtin) {
	static const std::map<std::string, PlayerOperand> table = {
		// statements skipped by 0x4b6760 when 0x594180 finds no player
		{"QuestComplete", PlayerOperand::Statement}, {"GiveItem", PlayerOperand::Statement},
		{"GiveQuestItem", PlayerOperand::Statement}, {"GiveMoney", PlayerOperand::Statement},
		{"EraseQuestItem", PlayerOperand::Statement}, {"PlayMusic", PlayerOperand::Statement},
		{"LeaveToZone", PlayerOperand::Statement}, {"RedeployParty", PlayerOperand::Statement},
		{"AddUnitToParty", PlayerOperand::Statement}, {"RemoveUnitFromParty", PlayerOperand::Statement},
		{"CopyItems", PlayerOperand::Statement}, {"CopyStats", PlayerOperand::Statement},
		{"CreateParty", PlayerOperand::Statement}, {"SetCurrentParty", PlayerOperand::Statement},
		{"CopyLoot", PlayerOperand::Statement}, {"AddLoot", PlayerOperand::Statement},
		// queries: 0, null, an empty group
		{"GetMoney", PlayerOperand::Number}, {"HaveItem", PlayerOperand::Number},
		{"IsPlayerInDanger", PlayerOperand::Number}, {"GetMercsNumber", PlayerOperand::Number},
		{"GetLootItemsCount", PlayerOperand::Number},
		{"GetUnitOfPlayer", PlayerOperand::Object}, {"GetLeader", PlayerOperand::Object},
		{"PlayerSee", PlayerOperand::Group},
	};
	const auto it = table.find(builtin);
	return it == table.end() ? PlayerOperand::None : it->second;
}
}  // namespace

// ================================================================ parser

namespace {

bool validFloat(const std::string& t) {
	// String.is_valid_float: an optional sign, digits with at most one dot,
	// an optional exponent.
	size_t i = 0, n = t.size();
	if (i < n && (t[i] == '+' || t[i] == '-'))
		++i;
	bool digits = false, dot = false;
	for (; i < n; ++i) {
		if (std::isdigit(static_cast<unsigned char>(t[i])))
			digits = true;
		else if (t[i] == '.' && !dot)
			dot = true;
		else
			break;
	}
	if (!digits)
		return false;
	if (i < n && (t[i] == 'e' || t[i] == 'E')) {
		++i;
		if (i < n && (t[i] == '+' || t[i] == '-'))
			++i;
		bool exp = false;
		for (; i < n && std::isdigit(static_cast<unsigned char>(t[i])); ++i)
			exp = true;
		if (!exp)
			return false;
	}
	return i == n;
}

struct Parser {
	std::vector<std::string> t;  // tokens; strings keep their leading quote
	size_t i = 0;
	Program& p;
	explicit Parser(Program& out) : p(out) {}

	void tokenize(const std::string& s) {
		const size_t n = s.size();
		size_t k = 0;
		auto special = [](char c) { return std::strchr("(),=:", c) != nullptr; };
		while (k < n) {
			const char c = s[k];
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
				++k;
			else if (c == '/' && k + 1 < n && s[k + 1] == '/') {
				while (k < n && s[k] != '\n')
					++k;
			} else if (special(c)) {
				t.emplace_back(1, c);
				++k;
			} else if (c == '"') {
				size_t j = s.find('"', k + 1);
				if (j == std::string::npos)
					j = n;
				t.push_back("\"" + s.substr(k + 1, j - k - 1));
				k = j + 1;
			} else {
				size_t j = k;
				while (j < n && !std::strchr(" \t\r\n(),=:\"", s[j]))
					++j;
				t.push_back(s.substr(k, j - k));
				k = j;
			}
		}
	}

	const std::string& peek(size_t o = 0) const {
		static const std::string none;
		return i + o < t.size() ? t[i + o] : none;
	}
	std::string next() {
		++i;
		return i - 1 < t.size() ? t[i - 1] : std::string();
	}
	bool expect(const char* tok) {
		if (peek() == tok) {
			++i;
			return true;
		}
		p.errors.push_back("expected '" + std::string(tok) + "' near token " + std::to_string(i) + " ('" + peek() + "')");
		return false;
	}

	void program(std::map<std::string, std::string>* family = nullptr) {
		while (i < t.size()) {
			const std::string kw = next();
			if (kw == "GlobalVars") {
				for (auto& d : decls())
					p.globals[d.first] = d.second;
			} else if (kw == "DeclareScript") {
				const std::string name = next();
				std::vector<std::string> params;
				for (auto& d : decls())
					params.push_back(d.first);
				p.declares[name] = params;
			} else if (kw == "Script") {
				const std::string name = next();
				const size_t begin = i;
				// Custom (hand written) scripts may repeat the parameter list.
				if (peek() == "(" && peek(1) == ")")
					i += 2;
				ScriptDef def;
				auto d = p.declares.find(name);
				if (d != p.declares.end())
					def.params = d->second;
				def.blocks = scriptBody();
				if (family) {
					auto watched = family->find(name);
					if (watched != family->end()) {
						// Keep token boundaries and parameter bindings. Comments,
						// whitespace, line endings and unrelated scripts may differ.
						auto& signature = watched->second;
						signature = name + '\0';
						for (const auto& param : def.params) signature += param + '\0';
						signature += std::string(":") + '\0';
						for (size_t k = begin; k < i && k < t.size(); ++k) signature += t[k] + '\0';
					}
				}
				p.scripts[name] = std::move(def);
			} else if (kw == "WorldScript") {
				p.world = block();
			} else {
				p.errors.push_back("unexpected '" + kw + "'");
				return;
			}
		}
	}

	// `( name : type, ... )`
	std::vector<std::pair<std::string, std::string>> decls() {
		std::vector<std::pair<std::string, std::string>> out;
		if (!expect("("))
			return out;
		while (peek() != ")" && !peek().empty()) {
			std::string name = next(), type = "object";
			if (peek() == ":") {
				++i;
				type = next();
			}
			out.emplace_back(name, type);
			if (peek() == ",")
				++i;
		}
		++i;
		return out;
	}

	std::vector<Block> scriptBody() {
		std::vector<Block> blocks;
		if (!expect("("))
			return blocks;
		while (peek() == "if") {
			++i;
			Block b;
			b.conds = blockExprs();
			if (peek() == "then")
				++i;
			b.body = block();
			blocks.push_back(std::move(b));
		}
		expect(")");
		return blocks;
	}

	std::vector<Node> blockExprs() {
		std::vector<Node> out;
		if (!expect("("))
			return out;
		while (peek() != ")" && !peek().empty())
			out.push_back(expr());
		++i;
		return out;
	}

	std::vector<Stmt> block() {
		std::vector<Stmt> out;
		if (!expect("("))
			return out;
		while (peek() != ")" && !peek().empty()) {
			Stmt st;
			if (!stmt(st))
				break;
			out.push_back(std::move(st));
		}
		++i;
		return out;
	}

	bool stmt(Stmt& st) {
		const std::string name = next();
		if (name.empty())
			return false;
		if (peek() == "=") {
			++i;
			st.kind = Stmt::Set;
			st.name = name;
			st.expr = expr();
			return true;
		}
		if (name == "For") {
			std::vector<Node> a = args();
			st.kind = Stmt::For;
			st.name = !a.empty() ? a[0].text : std::string();
			if (a.size() > 1)
				st.expr = a[1];
			st.body = block();
			return true;
		}
		st.kind = Stmt::Call;
		if (peek() == "(") {
			st.name = name;
			st.args = args();
			return true;
		}
		p.errors.push_back("bad statement '" + name + "'");
		st.name = "Nop";
		return true;
	}

	std::vector<Node> args() {
		std::vector<Node> out;
		expect("(");
		while (peek() != ")" && !peek().empty()) {
			out.push_back(expr());
			if (peek() == ",")
				++i;
		}
		++i;
		return out;
	}

	Node expr() {
		const std::string tok = next();
		Node e;
		if (!tok.empty() && tok[0] == '"') {
			e.kind = Node::Str;
			e.text = tok.substr(1);
		} else if (validFloat(tok)) {
			e.kind = Node::Num;
			e.num = std::strtof(tok.c_str(), nullptr);
			e.astNumber=astralscript::parseNumber(tok);e.hasAstNumber=true;
		} else if (peek() == "(") {
			e.kind = Node::Call;
			e.text = tok;
			e.args = args();
		} else {
			e.kind = Node::Var;
			e.text = tok;
		}
		return e;
	}
};

// story_coop_traps.gd apply_prison admits the entire registration, alarm
// and pursuit family. Include the objective check and its completion too.
constexpr const char* GateRegister = "VTriger#0#416";
constexpr const char* GateWait = "VCheck#0#417";
constexpr const char* GateWatch = "VTriger#0#416#RemakeParticipants";
constexpr const char* PrisonChain[] = {
	GateWait, "VTriger#0#48", "VCheck#0#227",
	"VCheck#0#229", "VCheck#0#230", "VCheck#0#393", "VCheck#0#398", "VCheck#0#403",
	"VTriger#0#233", "VTriger#0#234", "VTriger#0#235", "VTriger#0#219", "VTriger#0#241",
	"VTriger#0#242", "VTriger#0#408", "VCheck#0#410", "VTriger#0#413", "VCheck#0#422",
	"VTriger#0#425"
};

void applyPrisonPatrol(Program& program, const std::map<std::string, std::string>& family) {
	const bool registered = std::any_of(program.world.begin(), program.world.end(), [](const Stmt& s) {
		return s.kind == Stmt::Call && s.name == "VTriger#0#416" && s.args.size() == 1
			&& s.args[0].kind == Node::Var && s.args[0].text == "NULL";
	});
	if (!registered || !program.errors.empty()) return;
	std::string signature;
	for (const auto& entry : family) {
		if (entry.second.empty()) return;
		signature += entry.second;
	}
	// English GOG maps/zone19.mob, tokenized definitions in name order.
	constexpr std::array<uint8_t, 32> stock = {
		0x37, 0x6d, 0x5a, 0xad, 0xd2, 0xe4, 0x8b, 0x43, 0x4c, 0xa4, 0xd5, 0x56, 0x49, 0x4c, 0x86, 0x11,
		0xda, 0xe0, 0x6f, 0x05, 0xf6, 0xb9, 0x65, 0x93, 0x47, 0x4c, 0xe4, 0xa9, 0x0d, 0xb9, 0x0b, 0x11
	};
	if (transitions::sha256(reinterpret_cast<const uint8_t*>(signature.data()), signature.size()) != stock) return;
	const Node guards{Node::Var, 0, "a1", {}};
	const Node intruder{Node::Var, 0, "Try1", {}};
	for (const char* name : {"VCheck#0#393", "VCheck#0#398", "VCheck#0#403"}) {
		program.scripts.at(name).blocks[0].conds.push_back({Node::Call, 0, "RemakeGuardContact", {guards, intruder}});
	}
	program.scripts.at("VCheck#0#439").blocks[0].conds = {{Node::Call, 0, "RemakeGuardsEscaped", {guards}}};
	if (program.scripts.count(GateWatch) || program.declares.count(GateWatch)) return;
	program.prisonGate = true;
	// Share the third role's original priority and Sleep(20) with an extra
	// intruder. Keep every sleeping frame's statement and block indices.
	const Node target{Node::Call, 0, "RemakeCaptivityTarget", {intruder}};
	program.scripts.at("VCheck#0#230").blocks[0].conds[0].args[0].args[0] = target;
	Stmt& sentry = program.scripts.at("VTriger#0#235").blocks[0].body[2].body[0];
	sentry.name = "RemakeSentryTarget";
	sentry.args = {{Node::Var, 0, "i", {}}, target};

	// The native For(Heroes) arms the initial group itself. Its final new
	// statement starts one persistent watcher seeded with that same group.
	Block watch;
	watch.body.push_back({Stmt::Call, "RemakeTrapJoin", {}, {{Node::Str, 0, GateRegister, {}}}, {}});
	program.scripts.emplace(GateWatch, ScriptDef{{"initial"}, {std::move(watch)}});
	program.scripts.at(GateRegister).blocks[0].body.push_back({Stmt::Call, GateWatch, {}, {{Node::Var, 0, "Heroes", {}}}, {}});
}

// story_coop_traps.gd apply_astral_registration (AUD-fba4bbd): zone13's Path to the Healer traps. Each
// root waits for any hero in its area, kills itself and starts its child once per member of Heroes, so a
// participant who arrives later is never armed. Admit only the shipped form: one block whose second
// condition is the quest step's guard and whose body is KillScript() then For(VSS#i#val, Heroes) calling
// the child. The root's final new statement starts a watcher seeded with that same group; it arms each
// later participant once with the child (RemakeTrapJoin) until the quest step is 2.
constexpr const char* TrapWatch = "#RemakeParticipants";
bool mentions(const Node& n, const std::string& text) {
	if (n.kind == Node::Str && n.text == text) return true;
	return std::any_of(n.args.begin(), n.args.end(), [&](const Node& a) { return mentions(a, text); });
}
// Admit `root` when its one block is exactly KillScript() then For(v, Heroes) calling each of `children` with v,
// under no condition (quest empty) or under a second condition naming the quest step.
void admitTrapJoin(Program& program, const std::string& root, const std::vector<std::string>& children,
	const std::string& quest) {
	const std::string watch = root + TrapWatch;
	const auto r = program.scripts.find(root);
	if (r == program.scripts.end() || program.scripts.count(watch) || program.declares.count(watch)) return;
	if (std::any_of(children.begin(), children.end(), [&](const std::string& c) { return !program.scripts.count(c); })) return;
	if (r->second.blocks.size() != 1) return;
	const Block& b = r->second.blocks[0];
	if (quest.empty() ? !b.conds.empty() : (b.conds.size() != 2 || !mentions(b.conds[1], quest))) return;
	if (b.body.size() != 2) return;
	const Stmt& killStmt = b.body[0];
	const Stmt& loop = b.body[1];
	if (killStmt.kind != Stmt::Call || killStmt.name != "KillScript" || !killStmt.args.empty()) return;
	if (loop.kind != Stmt::For || loop.expr.kind != Node::Var || loop.expr.text != "Heroes" || loop.body.size() != children.size())
		return;
	for (size_t i = 0; i < children.size(); ++i) {
		const Stmt& arm = loop.body[i];
		if (arm.kind != Stmt::Call || arm.name != children[i] || arm.args.size() != 1 || arm.args[0].kind != Node::Var
			|| arm.args[0].text != loop.name)
			return;
	}
	Block watcher;
	watcher.body.push_back({Stmt::Call, "RemakeTrapJoin", {}, {{Node::Str, 0, root, {}}}, {}});
	program.scripts.emplace(watch, ScriptDef{{"initial"}, {std::move(watcher)}});
	program.scripts.at(root).blocks[0].body.push_back({Stmt::Call, watch, {}, {{Node::Var, 0, "Heroes", {}}}, {}});
	program.trapJoins[root] = {children, quest};
}
void applyAstralTrapJoins(Program& program) {
	for (int i : {0, 1}) {
		const std::string root = "Trap#" + std::to_string(i) + "#1";
		if (!program.scripts.count("Trap#" + std::to_string(i) + "#3")) continue;
		admitTrapJoin(program, root, {"Trap#" + std::to_string(i) + "#2"}, i == 0 ? "q.gz13g.q17g.2" : "q.gz13g.q17g.4");
	}
}
// story_coop_traps.gd apply_prison_damage (CL-479): zone19's eleven individual prison traps are four children per
// member of Heroes, armed once by VTriger#0#76 from WorldScript; a participant who arrives later was never armed.
void applyPrisonDamageJoins(Program& program) {
	admitTrapJoin(program, "VTriger#0#76", {"VCheck#0#86", "VCheck#0#87", "VCheck#0#88", "VTriger#0#113"}, "");
}
// GH-305: zone1's ruins give each member of Heroes its own checks 6 s after the start (VTriger#0#205 -> VTriger#0#13:
// the peasants' flight at the dragon, VCheck#0#1, and the quest steps VCheck#0#10 / #299); a guest who joined later
// had none, so its hero at the dragon set nothing off. The same watcher arms each later participant once.
void applyRuinsHeroJoins(Program& program) {
	admitTrapJoin(program, "VTriger#0#13", {"VCheck#0#1", "VCheck#0#10", "VCheck#0#299"}, "");
}

// story_compat.gd compares the whole parsed definition: a changed radius, actor
// or reward leaves a custom or modded script exactly as authored.
bool sameNode(const Node& a, const Node& b) {
	if (a.kind != b.kind || a.text != b.text || a.args.size() != b.args.size() || (a.kind == Node::Num && a.num != b.num))
		return false;
	for (size_t i = 0; i < a.args.size(); ++i)
		if (!sameNode(a.args[i], b.args[i])) return false;
	return true;
}
bool sameNodes(const std::vector<Node>& a, const std::vector<Node>& b) {
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); ++i)
		if (!sameNode(a[i], b[i])) return false;
	return true;
}
bool sameStmt(const Stmt& a, const Stmt& b) {
	if (a.kind != b.kind || a.name != b.name || !sameNode(a.expr, b.expr) || !sameNodes(a.args, b.args) || a.body.size() != b.body.size())
		return false;
	for (size_t i = 0; i < a.body.size(); ++i)
		if (!sameStmt(a.body[i], b.body[i])) return false;
	return true;
}
bool sameDef(const ScriptDef& a, const ScriptDef& b) {
	if (a.params != b.params || a.blocks.size() != b.blocks.size()) return false;
	for (size_t k = 0; k < a.blocks.size(); ++k) {
		if (!sameNodes(a.blocks[k].conds, b.blocks[k].conds) || a.blocks[k].body.size() != b.blocks[k].body.size()) return false;
		for (size_t i = 0; i < a.blocks[k].body.size(); ++i)
			if (!sameStmt(a.blocks[k].body[i], b.blocks[k].body[i])) return false;
	}
	return true;
}

// story_compat.gd _shelter_escape_watch: after the first Shelter briefing
// removes Kel from the prison, her missing actor is no longer a death during
// the escape. Only a condition is added: old suspended saves' indexes hold.
void repairShelterWatch(Program& program) {
	const auto watch = program.scripts.find("HellManAlive");
	if (watch == program.scripts.end()) return;
	const Program expected = Program::parse(R"(DeclareScript HellManAlive (this : object)
Script HellManAlive (
 if (Not(IsAlive(GetObjectByName("merc2")))) then (
  KillScript()
  KillUnit(GetUnitOfPlayer(0, 0))
 )
)
)");
	if (!sameDef(watch->second, expected.scripts.at("HellManAlive"))) return;
	const Node var{Node::Call, 0, "GSGetVar", {Node{Node::Num, 0}, Node{Node::Str, 0, "b.bz2h.brief_6"}}};
	Node limit{Node::Num, 2};
	watch->second.blocks[0].conds.insert(watch->second.blocks[0].conds.begin(), Node{Node::Call, 0, "IsLess", {var, limit}});
	// CL-562 (owner, Q-121): in co-op Kel's fall kills Kir only when the party cannot recover (no player hero stands
	// to revive her); solo it is the original's game over at once.
	watch->second.blocks[0].conds.push_back(Node{Node::Call, 0, "RemakeStoryFailureDue", {}});
}

// CL-564 (Q-95, owner 2026-12-02: failing must not break the playthrough): in Lost in Astral's 'Secret refuge' (q1h)
// a guard who sees a hero fails objective 2 ("avoid the soldiers", .2 = 3), and both ways on from there (the guards
// reaching their post, VCheck#1#11, or the timeout, #11a) required .2 != 3, so objective 3 never opened, #13 never
// completed the quest and the Ukryvatel's door (z.bz2h) stayed shut. A remake rule: the failed objective stays failed
// (GSSetVarMax keeps the 3) and the quest goes on as after a success. Only the condition is removed, from the exact
// authored pair: statement indexes hold for suspended saves, and a modded refuge keeps its own rules.
void repairShelterFailure(Program& program) {
	const auto guards = program.scripts.find("VCheck#1#11");
	const auto timeout = program.scripts.find("VCheck#1#11a");
	if (guards == program.scripts.end() || timeout == program.scripts.end()) return;
	const Program expected = Program::parse(R"(DeclareScript VCheck#1#11 ( this : object )
DeclareScript VCheck#1#11a ( this : object )
Script VCheck#1#11
(
  if
  (
    Every( i, CityGuard, IsInArea( 4, GetX( i ) , GetY( i )  )  )
    Not( IsEqual( GSGetVar( 0, "q.gz1h.q1h.2" ) , 3 ) )
    Not( IsEqual( GSGetVar( 0, "q.gz1h.q1h.2" ) , 2 ) )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz1h.q1h.2", 2 )
    GSSetVarMax( 0, "q.gz1h.q1h.3", 1 )
    DeleteArea( 4 )
    VCheck#1#13( this )
  )
)

Script VCheck#1#11a
(
  if
  (
    Not( IsEqual( GSGetVar( 0, "q.gz1h.q1h.2" ) , 3 ) )
    Not( IsEqual( GSGetVar( 0, "q.gz1h.q1h.2" ) , 2 ) )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz1h.q1h.2", 2 )
    GSSetVarMax( 0, "q.gz1h.q1h.3", 1 )
    DeleteArea( 4 )
    VCheck#1#13( this )
  )
)
)");
	if (!sameDef(guards->second, expected.scripts.at("VCheck#1#11")) || !sameDef(timeout->second, expected.scripts.at("VCheck#1#11a"))) return;
	const Node failed = expected.scripts.at("VCheck#1#11a").blocks[0].conds[0];  // Not(IsEqual(GSGetVar(.2), 3))
	for (ScriptDef* def : {&guards->second, &timeout->second}) {
		auto& conds = def->blocks[0].conds;
		conds.erase(std::remove_if(conds.begin(), conds.end(), [&](const Node& n) { return sameNode(n, failed); }), conds.end());
	}
}

// story_revenge.gd: the discarded bridge route keeps a native watcher after
// its quest; Revenge reuses area 2, so that watcher could fail an old
// objective and erase the mansion trigger. Only stage guards are added, to the
// complete inspected definitions; bodies and statement indexes stay.
// story_compat.gd _escape_party: the slave-camp escape predates co-op. Only Kir and Kel receive its running
// order and only their arrival starts the Terror's attack, so a guest's hero stayed in the pen under the
// fireballs (CL-152). The authored hero order becomes RemakeEscapeMove (the same move, then every guest hero
// runs on past the gate) and the arrival waits for the guests too. Only a name and a condition change: old
// suspended saves' statement indexes hold. A modded camp keeps its own rules.
void repairEscapeParty(Program& program) {
	const auto move = program.scripts.find("VCheck#1#1");
	const auto arrive = program.scripts.find("VCheck#1#1a");
	if (move == program.scripts.end() || arrive == program.scripts.end()) return;
	const Program expected = Program::parse(R"(DeclareScript VCheck#1#1 ( this : object )
DeclareScript VCheck#1#1a ( this : object )
Script VCheck#1#1
(
  if
  (
    Not( IsAlive( GetObject( 1001009 ) ) )
  )
  then
  (
    KillScript(  )
    RemoveUnitFromServer( GetObject( 1001009 ) )
    Sleep( 10 )
    VCheck#1#1a( this )
    MoveToPoint( GetObjectByName( "merc2" ) , 407 , 82 )
    MoveToPoint( GetUnitOfPlayer( 0 , 0 ) , 407 , 82 )
  )
)
Script VCheck#1#1a
(
  if
  (
    IsLess( GetY( GetObjectByName( "merc2" ) ) , 84 )
    IsLess( GetY( GetUnitOfPlayer( 0 , 0 ) ) , 84 )
  )
  then
  (
    KillScript(  )
    KillUnit( GetObject( 1002004 ) )
    KillUnit( GetObject( 1002005 ) )
    AddMob( "zone1evil.mob" )
    VTriger#1#1( this )
  )
)
)");
	if (!sameDef(move->second, expected.scripts.at("VCheck#1#1")) || !sameDef(arrive->second, expected.scripts.at("VCheck#1#1a"))) return;
	move->second.blocks[0].body[5].name = "RemakeEscapeMove";
	arrive->second.blocks[0].conds.push_back(Node{Node::Call, 0, "RemakeEscapeReady", {}});
	program.escapeParty = true;
}

// story_compat.gd _recover_tomb_exit (GH #16): only the original LiA tomb's startup and needle completion,
// with WorldScript's Start(NULL), may be run again on a revisit.
void recognizeTombStart(Program& program) {
	if (!program.errors.empty()) return;
	static const char* Original = R"(
DeclareScript Start (this : object)
DeclareScript VCheck#0#5 (this : object)
Script Start (
 if (IsEqual(GSGetVar(0, "start_zone11dun1"), 0)) then (
  KillScript()
  GSSetVarMax(0, "start_zone11dun1", 1)
  AddRectToArea(1, 84, 44, 98, 50)
  CreateParticleSource(10, 85.5, 36.2, 6.2, 0.7, "campfire")
  Sleep(30)
  PlayMusic(0, "dungeon")
  CreateFX(GetX(GetUnitOfPlayer(0, 0)), GetY(GetUnitOfPlayer(0, 0)), GetZ(GetUnitOfPlayer(0, 0)), 15, 50, "Acks\Scenario\11.wav")
 )
 if (IsEqual(GetLeverState(GetObject(4523)), 1)) then (
  KillScript()
  CreateParticleSource(10, 85.5, 36.2, 6.2, 0.7, "campfire")
  Sleep(20)
  SetWaterLevel(0, 0.7, 1)
  GSSetVar(0, "z.gz11g", 0)
 )
)
Script VCheck#0#5 (
 if (IsEqual(GetLeverState(GetObject(2002355)), 1)) then (
  KillScript()
  GSSetVarMax(0, "q.gz11d1.q16ag.5", 2)
  GSSetVarMax(0, "q.gz11d1.q16ag", 2)
  QuestComplete(0, "q16g")
  GiveQuestItem(0, "Awl")
  GSSetVar(0, "z.gz11g", 0)
 )
)
)";
	const Program expected = Program::parse(Original);
	if (!expected.errors.empty()) return;
	for (const auto& [name, def] : expected.scripts) {
		const auto found = program.scripts.find(name);
		if (found == program.scripts.end() || !sameDef(found->second, def)) return;
	}
	program.tombStart = std::any_of(program.world.begin(), program.world.end(), [](const Stmt& s) {
		return s.kind == Stmt::Call && s.name == "Start" && s.args.size() == 1 && s.args[0].kind == Node::Var && s.args[0].text == "NULL";
	});
}

void repairRevenge(Program& program) {
	static const char* const Original = R"(
DeclareScript VCheck#1#3 ( this : object )
DeclareScript VCheck#1#4 ( this : object )
DeclareScript VCheck#4#1 ( this : object )
DeclareScript VCheck#4#2 ( this : object )
DeclareScript VCheck#4#3 ( this : object )
Script VCheck#1#3
(
  if
  (
    Any( i, Heroes, IsInArea( 2, GetX( i ) , GetY( i )  )  )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q7h.2", 2 )
    GSSetVarMax( 0, "q.gz2h.q7h.3", 3 )
    GSSetVarMax( 0, "q.gz2h.q7h.4", 1 )
    DeleteArea( 2 )
    DeleteArea( 3 )
    VCheck#1#5( this )
  )
)

Script VCheck#1#4
(
  if
  (
    Any( i, Heroes, IsInArea( 3, GetX( i ) , GetY( i )  )  )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q7h.3", 2 )
    GSSetVarMax( 0, "q.gz2h.q7h.2", 3 )
    GSSetVarMax( 0, "q.gz2h.q7h.4", 1 )
    DeleteArea( 2 )
    DeleteArea( 3 )
    VCheck#1#5( this )
  )
)

Script VCheck#4#1
(
  if
  (
    IsEqual( GSGetVar( 0, "q.gz2h.q14h" ) , 1 )
  )
  then
  (
    KillScript(  )
    AddMob("zone2mest.mob")
    SwitchLeverState( GetObject( 150158 ) , 1 )
    AddRoundToArea( 1, 115, 317 , 10 )
    AddRoundToArea( 2, 117, 354 , 10 )
    Sleep( 20 )
//     SetDiplomacy ( 10 , 16 , -1 )  
//     SetDiplomacy ( 16 , 10 , -1 )
    GSSetVarMax( 0, "q.gz2h.q14h.1", 1 )
    GSSetVarMax( 0, "q.gz2h.q14h.5", 1 )
    VCheck#4#2( this )
    VCheck#4#6( this )
  )
)

Script VCheck#4#2
(
  if
  (
    Any( i, Heroes, IsInArea( 1, GetX( i ) , GetY( i )  )  )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q14h.1", 2 )
    GSSetVarMax( 0, "q.gz2h.q14h.2", 1 )
    UMSentry( GetObject( 1014001 ) , 117 , 354 )
    UMSentry( GetObject( 1014002 ) , 117 , 354 )
    UMSentry( GetObject( 1014003 ) , 117 , 354 )
    DeleteArea( 1 )
  )
)

Script VCheck#4#3
(
  if
  (
    Any( i, Heroes, IsInArea( 2, GetX( i ) , GetY( i )  )  )
    IsEqual( GSGetVar( 0, "q.gz2h.q14h" ) , 1 )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q14h.2", 2 )
    GSSetVarMax( 0, "q.gz2h.q14h.3", 1 )
    UMSentry( GetObject( 1014002 ) , 104 , 358 )
    UMSentry( GetObject( 1014003 ) , 105 , 348 )
    DeleteArea( 2 )
    VCheck#4#4( this )
  )
)
)";
	const Program expected = Program::parse(Original);
	for (const auto& [name, def] : expected.scripts) {
		const auto found = program.scripts.find(name);
		if (found == program.scripts.end() || !sameDef(found->second, def)) return;
	}
	for (const char* name : {"VCheck#1#3", "VCheck#1#4"}) {
		const std::string stage = std::string(name) == "VCheck#1#3" ? "2" : "3";
		auto& conds = program.scripts.at(name).blocks[0].conds;
		for (const std::string& key : {std::string("q.gz2h.q7h"), "q.gz2h.q7h." + stage}) {
			const Node var{Node::Call, 0, "GSGetVar", {Node{Node::Num, 0}, Node{Node::Str, 0, key}}};
			conds.insert(conds.begin(), Node{Node::Call, 0, "IsEqual", {var, Node{Node::Num, 1}}});
		}
	}
	program.revengeTrigger = true;
}

// story_compat.gd _wormface_riddle: WorldScript starts Start first and the
// trigger walk polls the newer instance first, so a fortune bought before the
// first cave visit leaves the levers disabled once both one-shot checks are gone.
void recognizeWormfaceRiddle(Program& program) {
	const Program expected = Program::parse(R"(DeclareScript Start (this : object)
DeclareScript VLever1#0#0 (this : object)
DeclareScript VLever1#0#1 (this : object)
DeclareScript VLever2#0#1 (this : object)
DeclareScript VLever3#0#1 (this : object)
Script Start (
 if (IsEqual(GSGetVar(0, "q.gz4h.q19h.1"), 0)) then (
  KillScript()
  GSSetVar(0, "CaveLever", 0)
  EnableLever(Lever1, 0)
  EnableLever(Lever2, 0)
  EnableLever(Lever3, 0)
 )
)
Script VLever1#0#0 (
 if (IsEqual(GSGetVar(0, "b.skelet.fq6"), 2) IsEqual(GSGetVar(0, "q.gz4h.fq6"), 0)) then (
  KillScript()
  EnableLever(Lever1, 1)
  EnableLever(Lever2, 1)
  EnableLever(Lever3, 1)
  SwitchLeverState(Lever1, 0)
  SwitchLeverState(Lever2, 0)
  SwitchLeverState(Lever3, 0)
  GSSetVar(0, "CaveLever", 0)
 )
)
Script VLever1#0#1 (
 if (IsEqual(GetLeverState(Lever1), 1)) then (
  KillScript()
  GSSetVar(0, "CaveLever", Add(GSGetVar(0, "CaveLever"), 1))
  GSSetVar(0, "CaveLever", Mul(GSGetVar(0, "CaveLever"), 10))
 )
)
Script VLever2#0#1 (
 if (IsEqual(GetLeverState(Lever2), 1)) then (
  KillScript()
  GSSetVar(0, "CaveLever", Add(GSGetVar(0, "CaveLever"), 2))
  GSSetVar(0, "CaveLever", Mul(GSGetVar(0, "CaveLever"), 10))
 )
)
Script VLever3#0#1 (
 if (IsEqual(GetLeverState(Lever3), 1)) then (
  KillScript()
  GSSetVar(0, "CaveLever", Add(GSGetVar(0, "CaveLever"), 3))
  GSSetVar(0, "CaveLever", Mul(GSGetVar(0, "CaveLever"), 10))
 )
)
)");
	for (const auto& [name, def] : expected.scripts) {
		const auto found = program.scripts.find(name);
		if (found == program.scripts.end() || !sameDef(found->second, def)) return;
	}
	const auto inWorld = [&program](const Stmt& wanted) {
		return std::any_of(program.world.begin(), program.world.end(), [&wanted](const Stmt& s) { return sameStmt(s, wanted); });
	};
	for (int i = 0; i < 3; ++i) {
		Stmt bind;
		bind.kind = Stmt::Set;
		bind.name = "Lever" + std::to_string(i + 1);
		bind.expr = Node{Node::Call, 0, "GetObjectByID", {Node{Node::Str, 0, std::to_string(WormfaceLevers[i])}}};
		if (!inWorld(bind)) return;
	}
	for (const char* name : {"Start", "VLever1#0#0", "VLever1#0#1", "VLever2#0#1", "VLever3#0#1"}) {
		Stmt call;
		call.name = name;
		call.args = {Node{Node::Var, 0, "NULL"}};
		if (!inWorld(call)) return;
	}
	program.wormfaceRiddle = true;
}

// story_coop_traps.gd apply_family (CL-479). The official script gives each story role its own copy of a
// trap or follow thread, bound to GetUnitOfPlayer(0, role); a participant beyond those roles has none (a guest's
// hero walks over the gz1h lift unharmed). Admit the family only when the root, made from its peer by moving
// the role down one and renaming the paired calls, is the peer exactly. Then add copies that read the
// participant by its roster key, and a watcher, started by the original caller right after the root, that
// starts one copy per extra participant, once each (RemakeTrapJoin).
constexpr const char* FamilyCopy = "#RemakeParticipant";
constexpr const char* FamilyKey = "Remake#TrapCharacter";
Node roleNode(int index) {
	return {Node::Call, 0, "GetUnitOfPlayer", {Node{Node::Num, 0.f}, Node{Node::Num, float(index)}}};
}
void replaceNode(Node& n, const Node& from, const Node& to) {
	if (sameNode(n, from)) { n = to; return; }
	for (Node& a : n.args) replaceNode(a, from, to);
}
void replaceIn(std::vector<Stmt>& body, const Node& from, const Node& to) {
	for (Stmt& s : body) {
		replaceNode(s.expr, from, to);
		for (Node& a : s.args) replaceNode(a, from, to);
		replaceIn(s.body, from, to);
	}
}
void renameCalls(std::vector<Stmt>& body, const std::map<std::string, std::string>& names, bool withKey) {
	for (Stmt& s : body) {
		const auto to = names.find(s.name);
		if (s.kind == Stmt::Call && to != names.end() && s.args.size() == 1 && s.args[0].kind == Node::Var && s.args[0].text == "this") {
			s.name = to->second;
			if (withKey) s.args.push_back({Node::Var, 0, FamilyKey, {}});
		}
		renameCalls(s.body, names, withKey);
	}
}
// Insert the watcher after the caller's own call of the root (root(this) or root(NULL)).
bool armAfterRoot(std::vector<Stmt>& body, const std::string& root, const std::string& watch) {
	for (size_t i = 0; i < body.size(); ++i) {
		if (body[i].kind == Stmt::Call && body[i].name == root) {
			body.insert(body.begin() + i + 1, Stmt{Stmt::Call, watch, {}, body[i].args, {}});
			return true;
		}
		if (armAfterRoot(body[i].body, root, watch)) return true;
	}
	return false;
}
void applyTrapFamily(Program& program, const std::string& root, const std::string& peer, int slot, const std::string& caller,
	const std::map<std::string, std::string>& chain) {
	const std::string watch = root + TrapWatch;
	if (program.scripts.count(watch) || program.declares.count(watch) || slot < 1) return;
	std::map<std::string, std::string> pairs{{root, peer}};
	pairs.insert(chain.begin(), chain.end());
	for (const auto& [name, other] : pairs) {
		const auto def = program.scripts.find(name), twin = program.scripts.find(other);
		if (def == program.scripts.end() || twin == program.scripts.end() || def->second.blocks.size() != 1) return;
		ScriptDef expected = def->second;
		Block& b = expected.blocks[0];
		for (Node& c : b.conds) replaceNode(c, roleNode(slot), roleNode(slot - 1));
		replaceIn(b.body, roleNode(slot), roleNode(slot - 1));
		renameCalls(b.body, pairs, false);
		if (!sameDef(expected, twin->second)) return;
	}
	std::map<std::string, std::string> copies;
	for (const auto& entry : pairs) copies.emplace(entry.first, entry.first + FamilyCopy);
	// The caller: WorldScript, or the one named script, with exactly one call of the root.
	std::vector<Stmt>* callerBody = nullptr;
	if (caller == "WorldScript") callerBody = &program.world;
	else if (auto c = program.scripts.find(caller); c != program.scripts.end() && c->second.blocks.size() == 1)
		callerBody = &c->second.blocks[0].body;
	if (!callerBody) return;
	std::vector<Stmt> probe = *callerBody;
	if (!armAfterRoot(probe, root, watch)) return;
	for (const auto& [name, copy] : copies) {
		ScriptDef def = program.scripts.at(name);
		def.params.push_back(FamilyKey);
		const Node actor{Node::Call, 0, "RemakeTrapActor", {Node{Node::Var, 0, FamilyKey, {}}, Node{Node::Num, float(slot + 1)}}};
		for (Block& b : def.blocks) {
			for (Node& c : b.conds) replaceNode(c, roleNode(slot), actor);
			replaceIn(b.body, roleNode(slot), actor);
			if (name == root) b.conds.insert(b.conds.begin(), Node{Node::Call, 0, "IsAlive", {actor}});
			renameCalls(b.body, copies, true);
		}
		program.scripts.emplace(copy, std::move(def));
	}
	Block watcher;
	Stmt join{Stmt::Call, "RemakeTrapJoin", {}, {{Node::Str, 0, root, {}}}, {}};
	for (const std::string& param : program.scripts.at(root).params) join.args.push_back({Node::Var, 0, param, {}});
	watcher.body.push_back(std::move(join));
	program.scripts.emplace(watch, ScriptDef{program.scripts.at(root).params, {std::move(watcher)}});
	*callerBody = std::move(probe);
	program.trapFamilies[root] = {slot};
}
void applyTrapFamilies(Program& program, std::string_view zone, bool officialAstral) {
	if (!program.errors.empty()) return;
	if (!officialAstral && zone == "gz6g")  // the amulet dragon's three follow/return cycles
		applyTrapFamily(program, "VCheck#0#404", "VCheck#0#393", 2, "WorldScript",
			{{"VTriger#0#401", "VTriger#0#394"}, {"VCheck#0#402", "VCheck#0#396"}, {"VTriger#0#406", "VTriger#0#398"}});
	if (!officialAstral) return;
	if (zone == "gz36j") applyTrapFamily(program, "Trap#0#4", "Trap#0#3", 1, "WorldScript", {});
	if (zone == "gz1h") applyTrapFamily(program, "Lift#66", "Lift#65", 2, "Lift#63", {});
	if (zone == "gz9g") applyTrapFamily(program, "VCheck#4#8", "VCheck#4#7", 1, "VCheck#4#5", {{"VCheck#4#8a", "VCheck#4#7a"}});
}
}  // namespace

bool sameScript(const ScriptDef& a, const ScriptDef& b) { return sameDef(a, b); }

namespace {
constexpr const char* CoopHero = "Remake#CoopHero";
bool mainHero(const Node& n) {
	if (n.kind != Node::Call) return false;
	if (n.text == "GetUnitOfPlayer")
		return n.args.size() == 2 && n.args[0].kind == Node::Num && n.args[0].num == 0 && n.args[1].kind == Node::Num
			&& n.args[1].num == 0;
	if (n.text != "GetObjectByName" || n.args.size() != 1 || n.args[0].kind != Node::Str) return false;
	std::string name = n.args[0].text;
	for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
	return name == "hero";
}
// 0: no read of the main hero; 1: only reads where another player's hero may stand in; -1: another read.
int heroReads(const Node& n);
int heroReadsOf(const std::vector<Node>& args, size_t from = 0) {
	int out = 0;
	for (size_t i = from; i < args.size(); ++i) {
		const int r = heroReads(args[i]);
		if (r < 0) return -1;
		out = std::max(out, r);
	}
	return out;
}
// The hero as a direct argument of `n` (a position read), the other arguments without it.
bool heroArgument(const Node& n) {
	bool hero = false;
	for (const Node& a : n.args) {
		if (mainHero(a)) hero = true;
		else if (heroReads(a) != 0) return false;
	}
	return hero;
}
int heroReads(const Node& n) {
	if (mainHero(n)) return -1;  // a bare read: an identity, an action's subject
	if (n.kind != Node::Call) return 0;
	const bool distance = n.args.size() == 2 && n.args[0].kind == Node::Call
		&& (n.args[0].text == "DistanceUnitPoint" || n.args[0].text == "DistanceUnitUnit");
	const bool coordinate = n.args.size() == 2 && n.args[0].kind == Node::Call && (n.args[0].text == "GetX" || n.args[0].text == "GetY");
	// Near something (a smaller distance), inside bounds (either side of a coordinate), in an area or blocked.
	if (n.text == "IsLess" && (distance || coordinate) && heroArgument(n.args[0]))
		return heroReads(n.args[1]) == 0 ? 1 : -1;
	if (n.text == "IsGreater" && coordinate && heroArgument(n.args[0])) return heroReads(n.args[1]) == 0 ? 1 : -1;
	if (n.text == "IsInArea" && n.args.size() == 3 && n.args[1].kind == Node::Call && n.args[1].text == "GetX"
		&& n.args[2].kind == Node::Call && n.args[2].text == "GetY" && heroArgument(n.args[1]) && heroArgument(n.args[2]))
		return heroReads(n.args[0]) == 0 ? 1 : -1;
	if ((n.text == "UnitInSquare" || n.text == "IsUnitBlocked") && !n.args.empty() && mainHero(n.args[0]))
		return heroReadsOf(n.args, 1) == 0 ? 1 : -1;
	if (n.text == "Not") return heroReadsOf(n.args) == 0 ? 0 : -1;  // "not near" holds for whoever is away
	return heroReadsOf(n.args);  // Any(i, G, near(i, hero)), And-like nesting
}
Node withCoopHero(Node n) {
	if (mainHero(n)) return {Node::Var, 0, CoopHero, {}};
	for (Node& a : n.args) a = withCoopHero(std::move(a));
	return n;
}
}  // namespace

void admitCoopHeroChecks(Program& program) {
	program.coopHeroChecks = true;
	for (auto& [name, def] : program.scripts)
		for (Block& b : def.blocks) {
			if (b.conds.empty() || (b.conds[0].kind == Node::Call && b.conds[0].text == "RemakeCoopAny")) continue;
			if (heroReadsOf(b.conds) != 1) continue;
			Node any{Node::Call, 0, "RemakeCoopAny", {Node{Node::Num, float(b.conds.size())}}};
			for (const Node& c : b.conds) any.args.push_back(c);
			for (const Node& c : b.conds) any.args.push_back(withCoopHero(c));
			b.conds = {std::move(any)};
		}
}

Program Program::parse(const std::string& text, std::string_view zone, bool officialAstral) {
	Program out;
	Parser ps(out);
	ps.tokenize(text);
	if (zone == "gz19h") {
		std::map<std::string, std::string> family;
		for (const char* name : PrisonChain) family.emplace(name, "");
		for (const char* name : {"VTriger#0#415", GateRegister, "VCheck#0#180", "VTriger#0#181", "VCheck#0#439", "VTriger#0#438"})
			family.emplace(name, "");
		ps.program(&family);
		applyPrisonPatrol(out, family);
		if (out.errors.empty()) applyPrisonDamageJoins(out);
	} else {
		ps.program();
	}
	if (officialAstral) astralscript::apply(out,std::string(zone));
	if (officialAstral && zone == "gz13g" && out.errors.empty()) applyAstralTrapJoins(out);
	applyTrapFamilies(out, zone, officialAstral);
	if (!officialAstral && zone == "gz1g" && out.errors.empty()) applyRuinsHeroJoins(out);
	gipatarrival::apply(out,zone,officialAstral);
	if (officialAstral && zone == "gz1h") repairShelterWatch(out);
	if (officialAstral && zone == "gz1h") repairShelterFailure(out);
	if (officialAstral && zone == "bz1h") repairEscapeParty(out);
	if (officialAstral && zone == "gz4h") recognizeWormfaceRiddle(out);
	if (officialAstral && zone == "gz2h") repairRevenge(out);
	if (officialAstral && zone == "gz11d1") recognizeTombStart(out);
	return out;
}

// ================================================================ helpers

int64_t nameId(const std::string& name) {
	uint32_t h = 0;
	for (unsigned char c : name)
		h = uint32_t(std::toupper(c)) + h * 5u;
	return int64_t(h % 1000000000u) + 1000000000;
}

float randomValue(float maximum, uint32_t word, bool astral) {
	const double value = double(maximum) * double(word) * (astral ? 1.0 / 4294967295.0 : 1.0 / 4294967296.0);
	return float(astral ? value + 0.0 : value);
}

int roundEven(float v) {
	// Script numbers can be finite and still outside the signed handle range.
	if (!(v >= -0x1p31f && v < 0x1p31f)) return INT32_MIN;
	const double lo = std::floor(double(v));
	const double part = double(v) - lo;
	const int l = int(lo);
	return part > 0.5 || (part == 0.5 && (l & 1) != 0) ? l + 1 : l;
}

int futureTicks(int64_t now, float delay) {
	const float at = float(float(now) + delay);
	const int64_t ahead = int64_t(roundEven(at)) - now;
	return ahead > 0 ? int(ahead) : 0;
}

Point2 posAhead(Point2 from, const std::vector<Point2>& path, float dist) {
	Point2 p = from;
	for (const Point2& q : path) {
		const float dx = q.x - p.x, dy = q.y - p.y;
		const float l = std::sqrt(dx * dx + dy * dy);
		if (l >= dist)
			return l > 0 ? Point2{p.x + dx / l * dist, p.y + dy / l * dist} : p;
		dist -= l;
		p = q;
	}
	return p;
}

void WaterLevels::set(int material, float level, int ticks) {
	ticks = ticks < 1 ? 1 : ticks;
	const auto it = levels.find(material);
	const float cur = it != levels.end() ? it->second.offset : 0.0f;
	levels[material] = Entry{ticks, cur, (level - cur) / float(ticks)};
}

bool WaterLevels::tick() {
	bool changed = false;
	for (auto it = levels.begin(); it != levels.end();) {
		Entry& e = it->second;
		if (e.ticks >= 1) {
			changed = true;
			--e.ticks;
			e.offset += e.step;
			++it;
		} else if (e.offset == 0.0f) {
			it = levels.erase(it);
			changed = true;
		} else {
			++it;
		}
	}
	return changed;
}

float WaterLevels::offset(int material) const {
	const auto it = levels.find(material);
	return it != levels.end() ? it->second.offset : 0.0f;
}

bool WaterLevels::moving(int material) const {
	const auto it = levels.find(material);
	return it != levels.end() && it->second.ticks >= 1;
}

// ================================================================ VM

namespace {
bool wordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '#'; }

// RegEx.sub(all) of `name` followed by no word character (and, with
// `before`, preceded by none) with `to`.
std::string renameWord(const std::string& text, const std::string& name, const std::string& to, bool before) {
	std::string out;
	size_t i = 0;
	while (i < text.size()) {
		const size_t at = text.find(name, i);
		if (at == std::string::npos) break;
		const size_t end = at + name.size();
		const bool okAfter = end >= text.size() || !wordChar(text[end]);
		const bool okBefore = !before || at == 0 || !wordChar(text[at - 1]);
		if (okAfter && okBefore) {
			out.append(text, i, at - i);
			out += to;
			i = end;
		} else {
			out.append(text, i, at + 1 - i);
			i = at + 1;
		}
	}
	out.append(text, i, std::string::npos);
	return out;
}
}  // namespace

std::vector<std::string> mergeScript(Program& base, std::string text, const std::string& q, const std::string& source, bool sharedGlobals) {
	const Program first = Program::parse(text);
	for (const auto& s : first.scripts)
		if (base.scripts.count(s.first))
			text = renameWord(text, s.first, s.first + "_" + q, false);
	for (const auto& g : first.globals)
		if (!sharedGlobals && base.globals.count(g.first))
			text = renameWord(text, g.first, g.first + "_" + q, true);
	Program extra = Program::parse(text);
	if (base.coopHeroChecks) admitCoopHeroChecks(extra);  // GH-305: a side quest's or AddMob's checks too
	for (auto& s : extra.scripts) {
		base.scriptSources.emplace(s.first, source);
		base.scripts.emplace(s.first, std::move(s.second));
	}
	for (const auto& g : extra.globals)
		base.globals[g.first] = g.second;
	for (auto& d : extra.declares)
		base.declares.emplace(d.first, std::move(d.second));
	base.extraWorlds.emplace_back(source, std::move(extra.world));
	return extra.errors;
}

VM::VM(Program program, Host* h) : prog(std::move(program)), host(h) {
	for (auto& g : prog.globals)
		globals[g.first] = g.second == "group" ? Value::groupOf({}) : Value();
}

LmpBindings lmpBindings(const std::string& quest, const std::string& zone, const std::string& lmp) {
	LmpBindings out{quest, {}};
	const Program lmpProg = Program::parse(lmp), questProg = Program::parse(quest), zoneProg = Program::parse(zone);
	const size_t worldAt = lmp.find("WorldScript");
	const std::string world = lmp.substr(worldAt == std::string::npos ? 0 : worldAt);
	const auto mentions = [](const std::string& text, const std::string& name) {
		for (size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
			const size_t end = at + name.size();
			if ((at == 0 || !wordChar(text[at - 1])) && (end >= text.size() || !wordChar(text[end]))) return true;
		}
		return false;
	};
	const auto blank = [](char c) { return c == ' ' || c == '\t'; };
	std::vector<std::string> decl, lines;
	std::set<uint32_t> ids;
	for (const auto& [name, type] : lmpProg.globals) {
		if (questProg.globals.count(name) || zoneProg.globals.count(name) || !mentions(quest, name)) continue;
		decl.push_back("  " + name + " : " + type);
		for (size_t from = 0; from < world.size();) {
			size_t end = world.find('\n', from);
			if (end == std::string::npos) end = world.size();
			const std::string line = world.substr(from, end - from);
			from = end + 1;
			size_t i = 0;
			while (i < line.size() && blank(line[i])) ++i;
			bool bind = false;
			if (line.compare(i, name.size(), name) == 0) {
				size_t j = i + name.size();
				while (j < line.size() && blank(line[j])) ++j;
				bind = j < line.size() && line[j] == '=';
			} else if (line.compare(i, 10, "AddObject(") == 0) {
				size_t j = i + 10;
				while (j < line.size() && blank(line[j])) ++j;
				if (line.compare(j, name.size(), name) == 0) {
					j += name.size();
					while (j < line.size() && blank(line[j])) ++j;
					bind = j < line.size() && line[j] == ',';
				}
			}
			if (!bind) continue;
			lines.push_back(line);
			for (size_t at = line.find("GetObject"); at != std::string::npos; at = line.find("GetObject", at + 1)) {
				size_t j = at + 9;
				if (line.compare(j, 4, "ByID") == 0) j += 4;
				if (j >= line.size() || line[j] != '(') continue;
				++j;
				while (j < line.size() && blank(line[j])) ++j;
				if (j < line.size() && line[j] == '"') ++j;
				const size_t digits = j;
				while (j < line.size() && std::isdigit(static_cast<unsigned char>(line[j]))) ++j;
				if (j > digits) ids.insert(uint32_t(std::strtoul(line.substr(digits, j - digits).c_str(), nullptr, 10)));
			}
		}
	}
	if (decl.empty()) return out;
	const size_t globalsAt = quest.find("GlobalVars"), worldsAt = quest.find("WorldScript");
	const size_t g0 = globalsAt == std::string::npos ? std::string::npos : quest.find('(', globalsAt);
	const size_t w0 = worldsAt == std::string::npos ? std::string::npos : quest.find('(', worldsAt);
	if (g0 == std::string::npos || w0 == std::string::npos || w0 < g0) return out;
	std::string joinedDecl, joinedLines;
	for (const std::string& d : decl) joinedDecl += (joinedDecl.empty() ? "" : ",\n") + d;
	for (const std::string& l : lines) joinedLines += (joinedLines.empty() ? "" : "\n") + l;
	out.text = quest.substr(0, g0 + 1) + "\n" + joinedDecl + "," + quest.substr(g0 + 1, w0 - g0) + "\n" + joinedLines
		+ quest.substr(w0 + 1);
	out.objects.assign(ids.begin(), ids.end());
	return out;
}

bool mobAdded(const std::vector<std::string>& added, const std::string& file) {
	auto lower = [](std::string s) {
		for (char& c : s)
			c = char(std::tolower(static_cast<unsigned char>(c)));
		return s;
	};
	const std::string want = lower(file);
	for (const auto& f : added)
		if (lower(f) == want)
			return true;
	return false;
}

int64_t distinctId(int64_t last, const std::vector<int64_t>& taken) {
	for (int64_t id = last + 1;; ++id) {
		const float f = static_cast<float>(id);
		if (static_cast<double>(f) != static_cast<double>(id))
			continue;
		bool clash = false;
		for (int64_t other : taken)
			clash = clash || other == id || static_cast<float>(other) == f;
		if (!clash)
			return id;
	}
}

std::vector<std::string> VM::addWorld(const std::string& text, const std::string& q, const std::string& source) {
	const size_t before = prog.extraWorlds.size();
	std::vector<std::string> errors = mergeScript(prog, text, q, source, true);
	for (const auto& g : prog.globals)
		if (!globals.count(g.first))
			globals[g.first] = g.second == "group" ? Value::groupOf({}) : Value();
	for (size_t k = before; started && k < prog.extraWorlds.size(); ++k) {
		auto inst = std::make_shared<Instance>();
		inst->name = "WorldScript";
		inst->killed = true;
		inst->frames.push_back(Frame{&prog.extraWorlds[k].second});
		instances.push_back(inst);
	}
	return errors;
}

void VM::start() {
	astralscript::prepare(*this,host);
	started = true;
	auto inst = std::make_shared<Instance>();
	inst->name = "WorldScript";
	inst->killed = true;
	inst->frames.push_back(Frame{&prog.world});
	instances.push_back(inst);
	// SideQuests / AddMob: each merged .mob's WorldScript after the zone's.
	for (const auto& w : prog.extraWorlds) {
		auto extra = std::make_shared<Instance>();
		extra->name = "WorldScript";
		extra->killed = true;
		extra->frames.push_back(Frame{&w.second});
		instances.push_back(extra);
	}
}

void VM::resetZone() {
	instances.clear();
	for (auto& g : prog.globals)
		globals[g.first] = g.second == "group" ? Value::groupOf({}) : Value();
	start();
}

namespace {
void printNode(uint64_t& h, const Node& n) {
	auto mix = [&h](const void* p, size_t size) {
		const auto* b = static_cast<const unsigned char*>(p);
		for (size_t k = 0; k < size; ++k) h = (h ^ b[k]) * 1099511628211ull;
	};
	const int kind = int(n.kind);
	mix(&kind, sizeof kind);
	mix(&n.num, sizeof n.num);
	mix(n.text.data(), n.text.size());
	const size_t count = n.args.size();
	mix(&count, sizeof count);
	for (const Node& a : n.args) printNode(h, a);
}
}  // namespace

uint64_t VM::statementPrint(const Stmt& st) {
	// FNV-1a over the statement itself (kind, name, value, arguments), not a For's body: each loop frame checks its own.
	uint64_t h = 1469598103934665603ull;
	Node head;
	head.kind = Node::Call;
	head.num = float(int(st.kind));
	head.text = st.name;
	head.args = st.args;
	head.args.push_back(st.expr);
	printNode(h, head);
	return h ? h : 1;
}

VM::SavedState VM::saveState() const {
	SavedState s;
	if(prog.officialPatch.recognized){s.hasLiaPatch=true;s.liaRevision=prog.officialPatch.revision;s.liaScript=prog.officialPatch.canonical;}
	s.globals = globals;
	s.areas = areas;
	for (const auto& w : prog.extraWorlds)
		if (w.first.rfind("q:", 0) == 0)
			s.questSource = w.first;
	for (const auto& inst : instances) {
		if (inst->killed && inst->frames.empty())
			continue;  // finished: the next tick drops it
		SavedInstance d;
		d.name = inst->name;
		if (inst->name == "WorldScript" && !inst->frames.empty() && inst->frames[0].body != &prog.world)
			for (const auto& w : prog.extraWorlds)
				if (&w.second == inst->frames[0].body)
					d.source = w.first;
		d.locals = inst->locals;
		d.killed = inst->killed;
		d.blockIndex = inst->blockIndex;
		d.sleeping = inst->sleepCond != nullptr;
		d.sleepTicks = inst->sleepTicks;
		d.waiting = inst->waitCond != nullptr;
		d.waitUnit = inst->waitUnit;
		d.waitLeft = std::max(0.0, inst->waitUntil - time);
		d.pollLeft = std::max(0.0, inst->poll - time);
		if (auto o = inst->owner.lock())
			for (size_t k = 0; k < instances.size(); ++k)
				if (instances[k] == o)
					d.owner = int(k);
		for (const Frame& f : inst->frames)
			d.frames.push_back({f.i, f.loop, f.forVar, f.items, f.k,
				f.i >= 1 && f.i <= f.body->size() ? statementPrint((*f.body)[f.i - 1]) : 0});
		s.instances.push_back(std::move(d));
	}
	return s;
}

int VM::restoreState(const SavedState& original) {
	const auto migrated=astralscript::migrate(prog,original);
	const SavedState& s=migrated?*migrated:original;
	started = true;
	instances.clear();
	for (const auto& [k, v] : s.globals)
		globals[k] = v;
	areas = s.areas;
	int dropped = 0;
	std::vector<std::shared_ptr<Instance>> made;  // by saved index (null: dropped)
	int legacyWorlds=0;
	// CL-730: a save made while another side quest played here (finished since, the zone's next quest taken) holds
	// that quest's threads. Quest maps share generated names (VCheck#1#19), so such a thread would resume in this
	// quest's script of the same name: it is dropped, as one whose script is gone.
	std::string questNow;
	for (const auto& w : prog.extraWorlds)
		if (w.first.rfind("q:", 0) == 0) questNow = w.first;
	const bool otherQuest = s.questSource.size() > 2 && s.questSource != questNow;
	for (const SavedInstance& d : s.instances) {
		if (otherQuest && d.name != "WorldScript") {
			const auto src = prog.scriptSources.find(d.name);
			if (src != prog.scriptSources.end() && src->second.rfind("q:", 0) == 0) {
				++dropped;
				made.push_back(nullptr);
				continue;
			}
		}
		std::vector<SavedFrame> legacyFrames;
		const bool legacy=prog.officialPatch.recognized && d.legacyIndex.has_value() && d.frames.empty() && !d.killed;
		if(legacy){SavedFrame frame;frame.i=*d.legacyIndex;legacyFrames.push_back(frame);}
		const auto& frames=legacy?legacyFrames:d.frames;
		auto inst = std::make_shared<Instance>();
		inst->name = d.name;
		bool ok = true;
		const std::vector<Stmt>* body = nullptr;
		if (d.name == "WorldScript") {
			// vm.gd: a row without a source is the zone's own only when it is the first such row (AUD-088fad8).
			const std::string source=!d.sourcePresent ? (legacyWorlds++==0?"":"?"):d.source;
			if (source.empty())
				body = &prog.world;
			for (const auto& w : prog.extraWorlds)
				if (!source.empty() && w.first == source)
					body = &w.second;
			ok = body != nullptr;
		} else {
			auto def = prog.scripts.find(d.name);
			ok = def != prog.scripts.end();
			if (ok) {
				inst->blocks = &def->second.blocks;
				if (!frames.empty()) {
					ok = d.blockIndex >= 0 && size_t(d.blockIndex) < def->second.blocks.size();
					if (ok)
						body = &def->second.blocks[size_t(d.blockIndex)].body;
				}
			}
		}
		for (size_t n = 0; ok && n < frames.size(); ++n) {
			const SavedFrame& sf = frames[n];
			if (n > 0) {
				// A loop frame: the For statement the frame below last ran.
				const Frame& below = inst->frames.back();
				ok = below.i >= 1 && below.i <= below.body->size() && (*below.body)[below.i - 1].kind == Stmt::For;
				if (ok)
					body = &(*below.body)[below.i - 1].body;
			}
			size_t at = sf.i;
			if (ok && sf.at != 0 && !migrated) {
				// AUD-f673bac: the script changed under the save if the statement there is not the one it ran.
				const bool same = at >= 1 && at <= body->size() && statementPrint((*body)[at - 1]) == sf.at;
				if (!same) {
					size_t found = 0, matches = 0;
					for (size_t j = 0; j < body->size(); ++j)
						if (statementPrint((*body)[j]) == sf.at) { found = j + 1; ++matches; }
					ok = matches == 1;
					at = found;
					if (ok) ++relocatedFrames;
				}
			}
			ok = ok && at <= body->size() && (!sf.loop || sf.k < sf.items.size());
			if (ok) {
				Frame f{body};
				f.i = at;
				f.loop = sf.loop;
				f.forVar = sf.forVar;
				f.items = sf.items;
				f.k = sf.k;
				inst->frames.push_back(std::move(f));
			}
		}
		if (ok && (d.sleeping || d.waiting) && !(prog.officialPatch.recognized && d.killed && frames.empty())) {
			// Sleep / SleepUntil: argument 0 of the statement the thread stopped at.
			const Frame* top = inst->frames.empty() ? nullptr : &inst->frames.back();
			const Stmt* st = top && top->i >= 1 && top->i <= top->body->size() ? &(*top->body)[top->i - 1] : nullptr;
			ok = st && st->kind == Stmt::Call && !st->args.empty() && st->name == (d.sleeping ? "Sleep" : "SleepUntil");
			if (ok) {
				(d.sleeping ? inst->sleepCond : inst->waitCond) = &st->args[0];
			}
		}
		if (!ok) {
			++dropped;
			made.push_back(nullptr);
			continue;
		}
		inst->locals = d.locals;
		inst->killed = d.killed;
		inst->blockIndex = d.blockIndex;
		inst->sleepTicks = d.sleepTicks;
		inst->waitUnit = d.waitUnit;
		inst->waitUntil = time + d.waitLeft;
		inst->poll = time + d.pollLeft;
		made.push_back(inst);
	}
	for (size_t k = 0; k < made.size(); ++k) {
		const int o = s.instances[k].owner;
		if (made[k] && o >= 0 && size_t(o) < made.size() && made[size_t(o)])
			made[k]->owner = made[size_t(o)];
	}
	for (auto& inst : made)
		if (inst)
			instances.push_back(inst);
	if (prog.prisonGate) {
		// A pre-watcher save can prove the registration already ran through
		// its surviving wait/dispatch threads. A pending native registrar
		// still owns its For and will start the watcher itself.
		bool pending = false, armed = false;
		std::vector<int64_t> initial;
		for (const auto& inst : instances) {
			if (inst->killed && inst->frames.empty()) continue;
			if (inst->name == GateWatch || inst->name == GateRegister) pending = true;
			if (std::find(std::begin(PrisonChain), std::end(PrisonChain), inst->name) == std::end(PrisonChain)) continue;
			armed = true;
			auto who = inst->locals.find("this");
			if (who != inst->locals.end() && who->second.kind == Value::Obj) initial.push_back(who->second.obj);
		}
		if (armed && !pending) spawn(GateWatch, {Value::groupOf(std::move(initial))});
	}
	// CL-480 (story_coop_traps.gd recover): a save made before the trap watchers has the registration's or the
	// family's native threads but no watcher. Start one when those threads are still live. A registration's
	// watcher counts their actors as already armed; a family's starts with the root's own arguments.
	const auto live = [](const Instance& i) { return !i.killed || !i.frames.empty(); };
	for (const auto& [root, join] : prog.trapJoins) {
		const std::string watch = root + TrapWatch;
		if (std::any_of(instances.begin(), instances.end(), [&](const auto& i) { return i->name == watch; })) continue;
		// A root still waiting runs the new body, watcher included, when it fires.
		bool armed = false, waiting = false;
		std::vector<int64_t> initial;
		for (const auto& inst : instances) {
			if (!live(*inst)) continue;
			if (inst->name == root) waiting = true;
			if (std::find(join.children.begin(), join.children.end(), inst->name) == join.children.end()) continue;
			armed = true;
			auto who = inst->locals.find("this");
			if (who != inst->locals.end() && who->second.kind == Value::Obj) initial.push_back(who->second.obj);
		}
		if (armed && !waiting) spawn(watch, {Value::groupOf(std::move(initial))});
	}
	for (const auto& entry : prog.trapFamilies) {
		const std::string& root = entry.first;
		const std::string watch = root + TrapWatch;
		if (std::any_of(instances.begin(), instances.end(), [&](const auto& i) { return i->name == watch; })) continue;
		const auto anchor = std::find_if(instances.begin(), instances.end(), [&](const auto& i) {
			return i->name == root && live(*i);
		});
		if (anchor == instances.end()) continue;
		std::vector<Value> args;
		for (const std::string& param : prog.scripts.at(root).params) {
			auto v = (*anchor)->locals.find(param);
			args.push_back(v != (*anchor)->locals.end() ? v->second : Value());
		}
		spawn(watch, args);
	}
	// vm.gd: a side quest's WorldScript starts when the save was made without
	// that quest (taken since); one the save knows runs on from its state.
	for (const auto& w : prog.extraWorlds)
		if (w.first.rfind("q:", 0) == 0 && w.first != s.questSource) {
			auto extra = std::make_shared<Instance>();
			extra->name = "WorldScript";
			extra->killed = true;
			extra->frames.push_back(Frame{&w.second});
			instances.push_back(extra);
		}
	astralscript::recover(*this,host,s);
	return dropped;
}

namespace {
const char* const LeverHoldKey = "~leverhold:";
const char* const LeverHoldStateKey = "~leverholdstate:";
const char* const QuestLeverKey = "~questlever:";
// IsEqual / IsLess (fn) of GetLeverState(<global holding nid>) against state.
bool LeverTest(const std::map<std::string, Value>& globals, const Node& c, const char* fn, int64_t nid, int state) {
	if (c.kind != Node::Call || c.text != fn || c.args.size() != 2) return false;
	const Node& a = c.args[0];
	const Node& b = c.args[1];
	if (a.kind != Node::Call || a.text != "GetLeverState" || a.args.size() != 1 || a.args[0].kind != Node::Var) return false;
	const auto g = globals.find(a.args[0].text);
	return g != globals.end() && g->second.kind == Value::Obj && g->second.obj == nid && b.kind == Node::Num
		&& std::fabs(b.num - float(state)) < 1e-4f;
}
}  // namespace

void VM::holdQuestLever(int64_t nid, int state) {
	if (state > 0) globals[QuestLeverKey + std::to_string(nid)] = Value::number(float(state));
}

bool VM::leverArmed(const std::string& check, int64_t nid, int state) const {
	for (const auto& [pname, armer] : prog.scripts)
		for (const Block& blk : armer.blocks) {
			bool below = false;
			for (const Node& c : blk.conds) below = below || LeverTest(globals, c, "IsLess", nid, state);
			for (const Stmt& st : blk.body)
				if (below && st.kind == Stmt::Call && st.name == check) return true;
		}
	return false;
}

void VM::tick(float dt) {
	time += dt;
	// One pass: every queued body thread runs a slice, then every trigger
	// instance is polled, both newest first. A script a running thread
	// starts is polled in this pass; one a first slice starts, in the next.
	std::vector<std::shared_ptr<Instance>> threads, triggers;
	for (size_t k = instances.size(); k-- > 0;)
		if (!instances[k]->frames.empty())
			threads.push_back(instances[k]);
	for (auto& inst : threads) {
		++threadsRun;
		if (observer) observer->thread(*inst);
		resume(*inst);
	}
	// QFinish's Su0..SuN are trigger instances polled after the thread walk.
	if (questChecks && !quests.empty())
		checkQuestObjectives();
	for (size_t k = instances.size(); k-- > 0;)
		if (instances[k]->frames.empty() && !instances[k]->killed)
			triggers.push_back(instances[k]);
	for (auto& inst : triggers)
		poll(inst);
	instances.erase(std::remove_if(instances.begin(), instances.end(),
		[](const std::shared_ptr<Instance>& x) { return x->killed && x->frames.empty(); }), instances.end());
}

bool VM::finished() const {
	return started && std::all_of(instances.begin(), instances.end(), [](const std::shared_ptr<Instance>& i) {
		return i->frames.empty() && (i->killed || !i->blocks || i->blocks->empty());
	});
}

void VM::poll(const std::shared_ptr<Instance>& inst) {
	if (inst->killed || time < inst->poll)
		return;
	inst->poll = time + Poll;
	if (!inst->blocks)
		return;
	// A check rearmLeverChecks held waits until its lever has been below the held state once (Q-59).
	if (const auto hold = globals.find(LeverHoldKey + inst->name); hold != globals.end()) {
		const auto held = globals.find(LeverHoldStateKey + inst->name);
		bool known = true;
		const Value now = host ? host->call("GetLeverState", {hold->second}, known) : Value();
		if (held == globals.end() || !known || now.num < held->second.num) {
			globals.erase(LeverHoldKey + inst->name);
			globals.erase(LeverHoldStateKey + inst->name);
		} else {
			return;
		}
	}
	// A lever a side quest put on (holdQuestLever) holds an unarmed check waiting for that state (Q-59).
	for (auto q = globals.lower_bound(QuestLeverKey); q != globals.end() && q->first.rfind(QuestLeverKey, 0) == 0;) {
		Value lever;
		lever.kind = Value::Obj;
		lever.obj = std::stoll(q->first.substr(std::strlen(QuestLeverKey)));
		const int state = int(q->second.num);
		bool known = true;
		const Value now = host ? host->call("GetLeverState", {lever}, known) : Value();
		if (!known || now.num < float(state)) {
			q = globals.erase(q);  // the lever left the quest's state: the campaign's checks count from here
			continue;
		}
		bool waits = false;
		for (const Block& blk : *inst->blocks)
			for (const Node& c : blk.conds) waits = waits || LeverTest(globals, c, "IsEqual", lever.obj, state);
		if (waits && !leverArmed(inst->name, lever.obj, state)) {
			globals[LeverHoldKey + inst->name] = lever;
			globals[LeverHoldStateKey + inst->name] = Value::number(float(state));
			++leverChecksHeld;
			return;
		}
		++q;
	}
	for (size_t bi = 0; bi < inst->blocks->size(); ++bi) {
		const Block& b = (*inst->blocks)[bi];
		bool ok = true;
		for (size_t ci = 0; ci < b.conds.size(); ++ci) {
			if (observer) observer->condition(*inst, bi, ci);
			if (!truthy(eval(b.conds[ci], *inst), host)) {
				ok = false;
				break;
			}
		}
		if (!ok)
			continue;
		if (observer) observer->fired(*inst, bi);
		++triggersFired;
		++fired[inst->name];
		inst->blockIndex = int(bi);
		// Each block whose conditions hold starts a body thread on a copy of
		// the instance's locals and runs its first slice at once.
		auto thread = std::make_shared<Instance>();
		thread->name = inst->name;
		thread->blocks = inst->blocks;
		thread->killed = true;
		thread->owner = inst;
		thread->blockIndex = int(bi);
		thread->locals = inst->locals;
		thread->frames.push_back(Frame{&b.body});
		resume(*thread);
		if (!thread->frames.empty())
			instances.push_back(thread);
		if (inst->killed)
			return;  // a KillScript in that slice skips the remaining blocks
	}
}

void VM::resume(Instance& inst) {
	if (inst.sleepCond) {
		// Sleep's counter advances once per thread run; its argument is
		// re-evaluated each time.
		++inst.sleepTicks;
		const int duration = roundEven(num(eval(*inst.sleepCond, inst)));
		if (inst.sleepTicks < duration) {
			inst.waitUntil = time + (duration - inst.sleepTicks) * double(SleepUnit);
			return;
		}
		inst.sleepCond = nullptr;
		inst.waitUntil = 0;
	}
	if (time < inst.waitUntil)
		return;
	if (inst.waitCond) {
		if (!truthy(eval(*inst.waitCond, inst), host))
			return;
		inst.waitCond = nullptr;
	}
	if (inst.waitUnit) {
		if (host && host->valid(inst.waitUnit) && host->busy(inst.waitUnit))
			return;
		inst.waitUnit = 0;
	}
	int steps = 0;
	while (!inst.frames.empty() && steps < MaxSteps) {
		++steps;
		Frame& f = inst.frames.back();
		if (f.i >= f.body->size()) {
			if (f.loop && f.k + 1 < f.items.size()) {
				++f.k;
				set(f.forVar, Value::object(f.items[f.k]), inst);
				f.i = 0;
				continue;
			}
			inst.frames.pop_back();
			continue;
		}
		const Stmt& st = (*f.body)[f.i];
		++f.i;
		switch (st.kind) {
		case Stmt::Set:
			set(st.name, eval(st.expr, inst), inst);
			break;
		case Stmt::For: {
			std::vector<int64_t> items = group(eval(st.expr, inst));
			if (!items.empty()) {
				set(st.name, Value::object(items[0]), inst);
				Frame loop{&st.body};
				loop.loop = true;
				loop.forVar = st.name;
				loop.items = std::move(items);
				inst.frames.push_back(std::move(loop));  // invalidates f
			}
			break;
		}
		case Stmt::Call:
			if (stmtCall(st, inst)) {
				// AUD-bb75836: the original runs each member's body as a nested call (0x4b6760) and restores the
				// thread when it returns, so a wait inside a For body ends that member's body: the rest of it never
				// runs and the loop, then the statements after it, go on in this slice.
				Frame& here = inst.frames.back();
				if (here.loop) {
					inst.sleepCond = nullptr;
					inst.waitCond = nullptr;
					inst.waitUnit = 0;
					inst.waitUntil = 0;
					here.i = here.body->size();
					break;
				}
				return;  // the thread sleeps
			}
			break;
		}
	}
}

void VM::kill(Instance& inst) {
	inst.killCalled = true;
	if (auto o = inst.owner.lock())
		o->killed = true;
	else
		inst.killed = true;
}

// Returns true when the thread must pause.
bool VM::stmtCall(const Stmt& st, Instance& inst) {
	const std::string& name = st.name;
	const auto& a = st.args;
	if (name == "Sleep") {
		if (a.empty())
			return false;
		const int duration = roundEven(num(eval(a[0], inst)));
		if (duration <= 0)
			return false;
		inst.sleepCond = &a[0];
		inst.sleepTicks = 0;
		inst.waitUntil = time + duration * double(SleepUnit);
		return true;
	}
	if (name == "SleepUntil") {
		if (a.empty() || truthy(eval(a[0], inst), host))
			return false;
		inst.waitCond = &a[0];
		return true;
	}
	if (name == "SleepUntilIdle") {
		if (a.empty())
			return false;
		const Value u = eval(a[0], inst);
		if (u.kind == Value::Obj && host && host->valid(u.obj) && host->busy(u.obj)) {
			inst.waitUnit = u.obj;
			inst.waitUntil = time + 0.05;
			return true;
		}
		return false;
	}
	if (name == "KillScript") {
		kill(inst);
		return false;
	}
	if (prog.scripts.count(name)) {
		std::vector<Value> v;
		for (const Node& x : a)
			v.push_back(eval(x, inst));
		spawn(name, v);
		return false;
	}
	call(name, a, inst);
	return false;
}

int VM::rearmLeverChecks(int64_t nid, int state) {
	const auto cond = [this, nid, state](const Node& c, const char* fn) { return LeverTest(globals, c, fn, nid, state); };
	int rearmed = 0;
	for (const std::shared_ptr<Instance>& inst : std::vector<std::shared_ptr<Instance>>(instances)) {
		if (inst->killed || !inst->blocks || inst->blocks->empty() || !prog.scripts.count(inst->name)) continue;
		bool waits = false;
		for (const Block& blk : *inst->blocks)
			for (const Node& c : blk.conds) waits = waits || cond(c, "IsEqual");
		if (!waits) continue;
		for (const auto& [pname, armer] : prog.scripts) {
			bool found = false;
			for (const Block& blk : armer.blocks) {
				bool below = false;
				for (const Node& c : blk.conds) below = below || cond(c, "IsLess");
				for (const Stmt& st : blk.body) found = found || (below && st.kind == Stmt::Call && st.name == inst->name);
			}
			if (!found) continue;
			std::vector<Value> args;
			for (const std::string& p : armer.params) {
				const auto l = inst->locals.find(p);
				args.push_back(l == inst->locals.end() ? Value() : l->second);
			}
			instances.erase(std::find(instances.begin(), instances.end(), inst));
			spawn(pname, args);
			++rearmed;
			found = true;
			break;
		}
		if (leverArmed(inst->name, nid, state)) continue;
		// No armer: hold the check until the lever has been below the state once (Q-59).
		Value lever;
		lever.kind = Value::Obj;
		lever.obj = nid;
		globals[LeverHoldKey + inst->name] = lever;
		globals[LeverHoldStateKey + inst->name] = Value::number(float(state));
		++leverChecksHeld;
	}
	return rearmed;
}

void VM::spawn(const std::string& name, const std::vector<Value>& args) {
	if (prog.prisonGate && name == GateWatch && std::any_of(instances.begin(), instances.end(),
		[](const auto& i) { return i->name == GateWatch && !i->killed; })) return;
	auto s = prog.scripts.find(name);
	if (s == prog.scripts.end())
		return;
	auto inst = std::make_shared<Instance>();
	inst->name = name;
	inst->blocks = &s->second.blocks;
	const auto& params = s->second.params;
	for (size_t k = 0; k < std::min(params.size(), args.size()); ++k)
		inst->locals[params[k]] = args[k];
	instances.push_back(inst);
	++spawned;
}

namespace {
// A mercenary conversation changes the party immediately. In the village its
// handler also confirms that change after a walk and turn. If the player has
// since made another choice, only that old confirmation is obsolete. Keep
// the handler's other work and keep the marker in its saved locals (GH-359).
constexpr const char* SupersededPartyVar = "~supersededPartyVar";
int mercChoice(const std::string& topic) {
	const auto [slot, choice] = training::mercTopic(topic);
	return choice == 1 || choice == 2 || choice == 3 || choice == 10 ? slot : 0;
}
}

void VM::fireEvent(const std::string& name, const std::vector<Value>& args) {
	// A merged script's handler of the same event is renamed "<name>_<mob>".
	std::vector<std::string> names;
	for (auto& s : prog.scripts)
		if (s.first == name || s.first.rfind(name + "_", 0) == 0)
			names.push_back(s.first);
	const int slot = name == "#OnBriefingComplete" && args.size() > 1 ? mercChoice(text(args[1])) : 0;
	for (const auto& n : names) {
		const auto& params = prog.scripts.at(n).params;
		if (slot > 0 && params.size() > 1) {
			for (const auto& old : instances) {
				if (old->name != n) continue;
				const auto topic = old->locals.find(params[1]);
				if (topic != old->locals.end() && mercChoice(text(topic->second)) == slot)
					old->locals[SupersededPartyVar] = Value::string("apartyn" + std::to_string(slot));
			}
		}
		spawn(n, args);
	}
}

// ---------------------------------------------------------------- values

bool VM::truthy(const Value& v, const Host* host) {
	switch (v.kind) {
	case Value::Obj: return host ? host->valid(v.obj) : v.obj != 0;
	case Value::Num: return v.num != 0;
	case Value::Str: return !v.str.empty();
	case Value::Group: return !v.group.empty();
	default: return false;
	}
}

float VM::num(const Value& v) {
	if (v.kind == Value::Num)
		return v.num;
	if (v.kind == Value::Str)
		return std::strtof(v.str.c_str(), nullptr);
	return 0;
}

std::string VM::text(const Value& v) {
	if (v.kind == Value::Str)
		return v.str;
	if (v.kind == Value::Num) {
		// Godot's str(float): integral values keep ".0".
		char buf[64];
		if (std::floor(v.num) == v.num && std::fabs(v.num) < 1e15f)
			std::snprintf(buf, sizeof buf, "%.1f", double(v.num));
		else
			std::snprintf(buf, sizeof buf, "%.7g", double(v.num));
		return buf;
	}
	if (v.kind == Value::Null)
		return "<null>";
	return std::string();
}

Value VM::get(const std::string& name, const Instance& inst) const {
	auto l = inst.locals.find(name);
	if (l != inst.locals.end())
		return l->second;
	if (name == "NULL")
		return Value();
	auto g = globals.find(name);
	return g != globals.end() ? g->second : Value();
}

void VM::set(const std::string& name, const Value& v, Instance& inst) {
	auto l = inst.locals.find(name);
	if (l != inst.locals.end())
		l->second = v;
	else
		globals[name] = v;
}

std::vector<int64_t> VM::group(const Value& v) const {
	std::vector<int64_t> out;
	if (v.kind == Value::Group) {
		for (int64_t x : v.group)
			if (x && (!host || host->valid(x)))
				out.push_back(x);
	} else if (v.kind == Value::Obj && (!host || host->valid(v.obj)))
		out.push_back(v.obj);
	return out;
}

bool VM::inArea(int id, float x, float y) const {
	auto it = areas.find(id);
	if (it == areas.end())
		return false;
	for (const Shape& s : it->second) {
		if (!s.round) {
			if (s.a <= x && x <= s.c && s.b <= y && y <= s.d)
				return true;
		} else {
			// ScriptArea compares two float32 squares, strictly inside.
			const float dx = x - s.a, dy = y - s.b;
			const float r2 = s.c * s.c;
			if (dx * dx + dy * dy < r2)
				return true;
		}
	}
	return false;
}

std::string VM::objectiveCondition(const QuestObjective& o) {
	char n[64];
	std::snprintf(n, sizeof n, "%f", double(o.kind == "QObjUse" ? o.arg2 : std::strtof(o.arg.c_str(), nullptr)));
	if (o.kind == "QObjArea") return "Any( i, Heroes, IsInArea( " + std::string(n) + ", GetX(i), GetY(i) ) )";
	if (o.kind == "QObjSeeObject") return "Any( i, Heroes, IsLess( DistanceUnitUnit( i, " + o.arg + " ), 7 ) )";
	if (o.kind == "QObjSeeUnit") return "IsUnitVisible( " + o.arg + " )";
	if (o.kind == "QObjKillUnit") return "Not( IsAlive( " + o.arg + " ) )";
	if (o.kind == "QObjKillGroup") return "Not( Any( i, " + o.arg + ", IsAlive(i) ) )";
	if (o.kind == "QObjUse") return "IsEqual( GetLeverState(" + o.arg + "), " + std::string(n) + " )";
	if (o.kind == "QObjGetItem") return "HaveItem( 0, " + std::string(n) + " )";
	return std::string();
}

void VM::gsNote(const std::string& key, float v) {
	if (v == 0.f) gsTable.erase(key);
	else gsTable.put(key);
}

void VM::gsReconcile() {
	const std::map<std::string, float>& store = campaign();
	for (const auto& [key, value] : store)
		if (value != 0.f && !gsTable.has(key)) gsTable.put(key);
	for (const std::string& key : gsTable.keys()) {
		const auto it = store.find(key);
		if (it == store.end() || it->second == 0.f) gsTable.erase(key);
	}
}

std::vector<std::pair<std::string, float>> VM::gsVarList(const std::string& prefix, bool filteredCopy) {
	gsReconcile();
	const GsTable copy = filteredCopy ? gsTable.filtered(prefix) : GsTable{};
	std::vector<std::pair<std::string, float>> out;
	for (const std::string& key : (filteredCopy ? copy : gsTable).keys())
		if (key.rfind(prefix, 0) == 0) out.emplace_back(key, campaign()[key]);
	return out;
}

void VM::setQuestVar(const std::string& key, float v) {
	auto it = campaign().find(key);
	if (it != campaign().end() && it->second == v)
		return;
	campaign()[key] = v;
	gsNote(key, v);
	if (host)
		host->varChanged(key);
}

void VM::checkQuestObjectives() {
	for (size_t k = 0; k < quests.size(); ++k) {
		RecordedQuest& q = quests[k];
		if (q.finished || (!q.defined && q.id == questRecording))
			continue;  // finished, or still being recorded
		// QFinish must have closed an empty registration.
		if (q.objs.empty() && !q.defined)
			continue;
		q.defined = true;
		int cur = q.cur;
		while (cur < int(q.objs.size()) && q.objs[size_t(cur)].done)
			++cur;
		if (cur < int(q.objs.size())) {
			const std::string cond = objectiveCondition(q.objs[size_t(cur)]);
			bool met = cond.empty();
			if (!met) {
				auto it = objectiveNodes.find(cond);
				if (it == objectiveNodes.end()) {
					Program p = Program::parse("WorldScript\n(\n\tqobj = " + cond + "\n)\n");
					it = objectiveNodes.emplace(cond, p.world.empty() ? Node{} : p.world.front().expr).first;
				}
				Instance scratch;
				scratch.name = "Su" + std::to_string(cur);
				met = truthy(eval(it->second, scratch), host);
			}
			if (!met)
				continue;
			q.objs[size_t(cur)].done = true;
			q.cur = cur + 1;
			++questObjectivesMet;
			const std::string base = "q." + q.id + "." + q.id;
			setQuestVar(base + "." + std::to_string(cur + 1), 2.f);
			if (cur + 1 < int(q.objs.size()))
				setQuestVar(base + "." + std::to_string(cur + 2), 1.f);
		} else {
			const std::string id = q.id;
			q.finished = true;
			++questsFinished;
			if (host && host->playerExists(0)) {  // 0x4b6760 case 0x9f needs the player (ACC-53f4846)
				bool known = true;
				host->call("QuestComplete", {Value::number(0), Value::string(id)}, known);
			}
			// The host may have changed the list; look the quest up again.
			setQuestVar("q." + id + "." + id, 2.f);
		}
	}
}

Value VM::probe(const Node& e) {
	Instance inst;
	std::function<void(const Node&)> bind = [&](const Node& n) {
		if (n.kind == Node::Call && (n.text == "Any" || n.text == "Every" || n.text == "Sum") && !n.args.empty() &&
		    !inst.locals.count(n.args[0].text)) {
			const auto g = globals.find(n.args[0].text);
			inst.locals[n.args[0].text] = g != globals.end() ? g->second : Value();
		}
		for (const Node& a : n.args) bind(a);
	};
	bind(e);
	return eval(e, inst);
}

Value VM::eval(const Node& e, Instance& inst) {
	switch (e.kind) {
	case Node::Num: return Value::number(e.num);
	case Node::Str: return Value::string(e.text);
	case Node::Var: return get(e.text, inst);
	case Node::Call: return call(e.text, e.args, inst);
	}
	return Value();
}

// ---------------------------------------------------------------- builtins

Value VM::call(const std::string& name, const std::vector<Node>& a, Instance& inst) {
	// The original second arrival source executes first in every context,
	// exactly as the Godot wrapper. Only admitted authored caller adds guests.
	if (name == "RemakeGipatArrivalParticles") {
		call("CreateParticleSource",a,inst);
		if (prog.gipatArrival && inst.name == "VCheck#0#1" && host) host->gipatArrivalParticles();
		return {};
	}
	// Special forms with lazily evaluated arguments.
	if (name == "RemakeCoopAny") {
		// admitCoopHeroChecks: the authored conditions, then the same with each other player's hero as the host's.
		const size_t n = a.empty() ? 0 : size_t(std::max(0.f, a[0].num));
		if (a.size() != 1 + 2 * n) return Value::number(0.f);
		const auto all = [&](size_t from) {
			for (size_t k = from; k < from + n; ++k)
				if (!truthy(eval(a[k], inst), host)) return false;
			return true;
		};
		if (all(1)) return Value::number(1.f);
		const std::vector<int64_t> others = host ? host->coopHeroes() : std::vector<int64_t>{};
		if (others.empty()) return Value::number(0.f);
		const auto previous = inst.locals.find("Remake#CoopHero");
		const bool had = previous != inst.locals.end();
		const Value saved = had ? previous->second : Value();
		bool matched = false;
		for (int64_t id : others) {
			inst.locals["Remake#CoopHero"] = Value::object(id);
			if ((matched = all(1 + n))) break;
		}
		inst.locals.erase("Remake#CoopHero");
		if (had) inst.locals["Remake#CoopHero"] = saved;
		return Value::number(matched ? 1.f : 0.f);
	}
	constexpr const char* EffectTarget = "Remake#EffectTarget";
	if (name == "RemakeMatchExtra" || name == "RemakePartyAny") {
		const bool any = name == "RemakePartyAny";
		if (any && (a.size() < 2 || truthy(eval(a[0], inst), host)))
			return Value::number(a.size() >= 2 ? 1.f : 0.f);
		const auto previous = inst.locals.find(EffectTarget);
		const bool had = previous != inst.locals.end();
		const Value saved = had ? previous->second : Value();
		bool matched = false;
		for (int64_t id : host ? host->additionalParty() : std::vector<int64_t>{}) {
			inst.locals[EffectTarget] = Value::object(id);
			matched = true;
			for (size_t k = any ? 1 : 0; k < a.size(); ++k) {
				if (!truthy(eval(a[k], inst), host)) { matched = false; break; }
			}
			if (matched) break;
		}
		// MatchExtra intentionally leaves a matched target for the branch body;
		// PartyAny is a predicate and restores a caller's binding in every case.
		if (!matched || any) inst.locals.erase(EffectTarget);
		if (any && had) inst.locals[EffectTarget] = saved;
		return Value::number(matched ? 1.f : 0.f);
	}
	if (name == "RemakeNearestParty") {
		const Value origin = a.empty() ? Value() : eval(a[0], inst);
		Value result = a.size() < 2 ? Value() : eval(a[1], inst);
		float x = 0, y = 0;
		if (!host || origin.kind != Value::Obj || !host->position(origin.obj, x, y)) return result;
		auto distance = [&](int64_t id) {
			float px = 0, py = 0;
			return host->position(id, px, py) ? (double(px)-x)*(double(px)-x) + (double(py)-y)*(double(py)-y) : HUGE_VAL;
		};
		double best = result.kind == Value::Obj ? distance(result.obj) : HUGE_VAL;
		for (int64_t id : host->additionalParty()) {
			const double d = distance(id);
			if (d < best) { best = d; result = Value::object(id); }
		}
		return result;
	}
	if (name == "RemakePartyCast") {
		if (a.empty() || a[0].kind != Node::Str || (a[0].text != "CastSpellUnit" && a[0].text != "CastSpellPoint")) return {};
		std::vector<Node> original(a.begin()+1, a.end());
		call(a[0].text, original, inst);  // authored companion's cast first
		std::function<Node(Node)> replace = [&](Node e) -> Node {
			if (e.kind == Node::Call && e.text == "GetUnitOfPlayer" && e.args.size() == 2
				&& e.args[0].kind == Node::Num && e.args[0].num == 0
				&& e.args[1].kind == Node::Num && e.args[1].num == 1)
				return {Node::Var, 0, EffectTarget, {}};
			for (Node& child : e.args) child = replace(child);
			return e;
		};
		std::vector<Node> extra;
		for (const Node& e : original) extra.push_back(replace(e));
		for (int64_t id : host ? host->additionalParty() : std::vector<int64_t>{}) {
			inst.locals[EffectTarget] = Value::object(id);
			call(a[0].text, extra, inst);
		}
		inst.locals.erase(EffectTarget);
		return {};
	}
	if (name == "Sum" && a.size() >= 3) {
		// 0x4b41e0 0x6a (AUD-a38f097): the nested expression for every member, dead ones too, added from 0; the
		// iterator keeps the last member. A literal or numeric variable counts once per member.
		const std::string var = a[0].text;
		const std::vector<int64_t> members = group(eval(a[1], inst));
		float total = 0.f;
		for (int64_t x : members) {
			set(var, Value::object(x), inst);
			total += num(eval(a[2], inst));
		}
		return Value::number(total);
	}
	if (name == "Any" || name == "Every") {
		const bool all = name == "Every";
		if (a.size() < 3)
			return Value::number(all ? 1.f : 0.f);
		const std::string var = a[0].text;
		// A literal or numeric variable is returned directly (Any converts
		// it to bool), even for an empty group; the iterator stays as it was.
		if (a[2].kind != Node::Call) {
			const Value v = eval(a[2], inst);
			return Value::number(all ? num(v) : (truthy(v, host) ? 1.f : 0.f));
		}
		for (int64_t x : group(eval(a[1], inst))) {
			set(var, Value::object(x), inst);
			const bool ok = truthy(eval(a[2], inst), host);
			if (all && !ok)
				return Value::number(0);
			if (!all && ok)
				return Value::number(1);
		}
		return Value::number(all ? 1.f : 0.f);
	}
	if (name == "KillScript") {
		kill(inst);
		return Value();
	}
	std::vector<Value> v;
	v.reserve(a.size());
	for (const Node& x : a)
		v.push_back(eval(x, inst));
	auto arg = [&](size_t k) -> const Value& {
		static const Value none;
		return k < v.size() ? v[k] : none;
	};
	auto b = [](bool x) { return Value::number(x ? 1.f : 0.f); };
	// ---- logic and arithmetic
	if (name == "Not") return b(!truthy(arg(0), host));
	if (name == "IsEqual") {
		if (arg(0).kind == Value::Obj || arg(1).kind == Value::Obj)
			return b(arg(0).kind == arg(1).kind && arg(0).obj == arg(1).obj);
		return b(num(arg(0)) == num(arg(1)));
	}
	if (name == "IsLess") return b(num(arg(0)) < num(arg(1)));
	if (name == "IsGreater") return b(num(arg(0)) > num(arg(1)));
	if (name == "IsEqualString") return b(text(arg(0)) == text(arg(1)));
	// Rebirth uses variadic arguments and rounds each intermediate result to float.
	if (name == "Add" || name == "Mul" || name == "Max" || name == "Min") {
		float result = num(arg(0));
		for (size_t i = 1; i < v.size(); ++i) {
			const float x = num(v[i]);
			if (name == "Add") result += x;
			else if (name == "Mul") result *= x;
			else if (name == "Max" ? !(x < result) : !(x > result)) result = x;
		}
		return Value::number(result);
	}
	if (name == "And" || name == "Or") {
		const bool all = name == "And";
		for (const Value& x : v)
			if ((std::trunc(num(x)) != 0.f) != all) return b(!all);
		return b(all);
	}
	if (name == "Abs") return Value::number(num(arg(0)) < 0.f ? -num(arg(0)) : num(arg(0)));
	if (name == "Round") {
		const float x = num(arg(0));
		return Value::number(x < 0.f ? std::ceil(x - .5f) : std::floor(x + .5f));
	}
	if (name == "Ceil") return Value::number(std::ceil(num(arg(0))));
	if (name == "Floor") return Value::number(std::floor(num(arg(0))));
	if (name == "Sin") return Value::number(std::sin(num(arg(0))));
	if (name == "Cos") return Value::number(std::cos(num(arg(0))));
	if (name == "Pow") return Value::number(std::pow(num(arg(0)), num(arg(1))));
	if (name == "Sub") return Value::number(num(arg(0)) - num(arg(1)));
	if (name == "Div") return Value::number(num(arg(0)) / num(arg(1)));
	if (name == "RandObj") {
		const auto& group = arg(0).group;
		return group.empty() ? Value() : Value::object(group[(host ? host->random() : 0u) % group.size()]);
	}
	if (name == "RandStr" && !v.empty()) return v[(host ? host->random() : 0u) % v.size()];
	if (name == "Random" && v.size() > 1) {
		const float lo = num(v[0]), hi = num(v[1]);
		return Value::number(hi > lo ? lo + randomValue(hi - lo, host ? host->random() : 0u, false) : lo);
	}
	if (name == "Random") return Value::number(randomValue(num(arg(0)), host ? host->random() : 0u, host && host->astralCampaign()));
	// ---- campaign variables
	// AUD-ae71632: the store is the campaign's, shared by every seated player; a missing player's command is a no-op
	// and its read 0, as the original's absent player record (GSSetVar(1, ...) in single player).
	const auto gsPlayer = [&]() {
		const float player = num(arg(0));
		if (!(player > -1.f && player < 2147483648.f)) return false;
		const int p = int(player);
		return host ? host->playerExists(p) : p == 0;
	};
	if ((name == "GSGetVar" || name == "GSSetVar" || name == "GSSetVarMax" || name == "GsSetVarMax" || name == "GSDelVar")
		&& !gsPlayer())
		return name == "GSGetVar" ? Value::number(0.f) : Value();
	if (name == "GSGetVar") {
		float hours = 0.f;
		if (text(arg(1)) == "gtime" && host && host->gameHours(hours))
			return Value::number(hours);
		auto it = campaign().find(text(arg(1)));
		return Value::number(it != campaign().end() ? it->second : 0.f);
	}
	if (name == "GSSetVar") {
		const std::string key = text(arg(1));
		if (const auto old = inst.locals.find(SupersededPartyVar); old != inst.locals.end() && text(old->second) == key)
			return Value();
		// The x87 compare with 0 is unordered for NaN (Div(0, 0)) and takes the "== 0" branch: the write is a zero
		// (original-parity-quest-commands set_nan_then_max; AUD-a9f766c: before, NaN was stored and won every maximum).
		const float value = std::isnan(num(arg(2))) ? 0.f : num(arg(2));
		if (key == "gtime" && host)
			host->setGameHours(value);  // the clock; the scene hour stays
		auto it = campaign().find(key);
		const bool changed = it == campaign().end() || std::fabs(it->second - value) > 1e-5f * std::max(1.f, std::fabs(it->second));
		// Native GSSetVar(.., 0) removes the entry: a later read is +0, whatever the sign written.
		campaign()[key] = value == 0.f ? 0.f : value;
		gsNote(key, value);
		if (host && host->variableAssigned)
		{
			const auto Observer = host->variableAssigned;  // safe if it unsubscribes during this notification
			Observer(key, campaign()[key]);
		}
		// Scripts re-set the same value every few ticks; only a change counts.
		if (changed && host)
			host->varChanged(key);
		return Value();
	}
	if (name == "GSSetVarMax" || name == "GsSetVarMax") {
		const std::string key = text(arg(1));
		auto it = campaign().find(key);
		// The campaign clock is compared and raised as GSGetVar reads it (original captures: a maximum of 45 over
		// 6 sets the clock to 45 and the next zone's hour to 21). Port audit AUD-4174ec4: only the table moved.
		float clock = 0.f;
		const bool bClock = key == "gtime" && host && host->gameHours(clock);
		if (num(arg(2)) > (bClock ? clock : it != campaign().end() ? it->second : 0.f)) {
			if (bClock)
				host->setGameHours(num(arg(2)));
			campaign()[key] = num(arg(2));
			gsNote(key, num(arg(2)));
			if (host)
				host->varChanged(key);
		}
		return Value();
	}
	if (name == "GSDelVar") {
		// Deleting the clock reads 0 after it and the next zone starts at hour 0 (original captures).
		if (text(arg(1)) == "gtime" && host)
			host->setGameHours(0.f);
		campaign().erase(text(arg(1)));
		gsTable.erase(text(arg(1)));
		return Value();
	}
	// ---- groups
	if (name == "AddObject") {
		// The group is shared by reference: add to the variable it came from.
		if (!a.empty() && a[0].kind == Node::Var && arg(0).kind == Value::Group && arg(1).kind == Value::Obj) {
			Value g = arg(0);
			if (std::find(g.group.begin(), g.group.end(), arg(1).obj) == g.group.end()) {
				g.group.push_back(arg(1).obj);
				set(a[0].text, g, inst);
			}
		}
		return Value();
	}
	if (name == "GroupSize") return Value::number(float(group(arg(0)).size()));
	if (name == "GroupHas") {
		const auto g = group(arg(0));
		return b(arg(1).kind == Value::Obj && std::find(g.begin(), g.end(), arg(1).obj) != g.end());
	}
	if (name == "GroupCross") {
		const auto x = group(arg(0)), y = group(arg(1));
		std::vector<int64_t> out;
		for (int64_t o : x)
			if (std::find(y.begin(), y.end(), o) != y.end())
				out.push_back(o);
		return Value::groupOf(out);
	}
	// AUD-c81f056: the original's RemoveObject (0x4b6760 unlinks a member, leaves an absent one alone) and its
	// sorted-set union GroupAdd (0x4b2620) and difference GroupSub (0x4b2920); the port keeps insertion order.
	if (name == "RemoveObject") {
		if (!a.empty() && a[0].kind == Node::Var && arg(0).kind == Value::Group && arg(1).kind == Value::Obj) {
			Value g = arg(0);
			const auto it = std::find(g.group.begin(), g.group.end(), arg(1).obj);
			if (it != g.group.end()) {
				g.group.erase(it);
				set(a[0].text, g, inst);
			}
		}
		return Value();
	}
	if (name == "GroupAdd" || name == "GroupSub") {
		const auto x = group(arg(0)), y = group(arg(1));
		const bool add = name == "GroupAdd";
		std::vector<int64_t> out;
		const auto keep = [&out](int64_t o) {
			if (std::find(out.begin(), out.end(), o) == out.end()) out.push_back(o);
		};
		for (int64_t o : x)
			if (add || std::find(y.begin(), y.end(), o) == y.end()) keep(o);
		if (add)
			for (int64_t o : y) keep(o);
		return Value::groupOf(out);
	}
	// The same rounded key must reach direct calls and the generated
	// QObjArea predicate (004ba010, 004b41e0 case 0xc5).
	if (name == "AddRectToArea") {
		areas[roundEven(num(arg(0)))].push_back(Shape{false, num(arg(1)), num(arg(2)), num(arg(3)), num(arg(4))});
		return Value();
	}
	if (name == "AddRoundToArea") {
		areas[roundEven(num(arg(0)))].push_back(Shape{true, num(arg(1)), num(arg(2)), num(arg(3)), 0});
		return Value();
	}
	if (name == "DeleteArea") {
		areas.erase(roundEven(num(arg(0))));
		return Value();
	}
	if (name == "IsInArea") return b(inArea(roundEven(num(arg(0))), num(arg(1)), num(arg(2))));
	if (name == "RemakeTrapJoin" && prog.prisonGate && inst.name == GateWatch && text(arg(0)) == GateRegister) {
		// A trigger's body runs on a copy. Its owner retains the seen roster
		// across polls and saves, even while a member is absent.
		auto watcher = inst.owner.lock();
		if (!watcher || !host) return {};
		auto initial = watcher->locals.find("initial");
		for (const auto& u : host->prisonActors()) {
			const bool registered = initial != watcher->locals.end()
				&& std::find(initial->second.group.begin(), initial->second.group.end(), u.id) != initial->second.group.end();
			if ((registered || u.active) && watcher->locals.emplace("seen:" + u.character, Value::number(1)).second && !registered)
				spawn(GateWait, {Value::object(u.id)});
		}
		watcher->locals.erase("initial");
		return {};
	}
	if (name == "RemakeTrapJoin" && prog.trapFamilies.count(text(arg(0)))) {
		// CL-479: a role family's watcher (applyTrapFamily) starts one copy per extra participant, once each.
		const std::string root = text(arg(0));
		auto watcher = inst.owner.lock();
		if (inst.name != root + TrapWatch || !watcher || !host) return {};
		const int covered = prog.trapFamilies.at(root).slot + 1;
		for (const auto& u : host->prisonActors()) {
			if (!u.active || (u.storySlot >= 0 && u.storySlot < covered)) continue;
			if (!watcher->locals.emplace("seen:" + u.character, Value::number(1)).second) continue;
			std::vector<Value> args(v.begin() + 1, v.end());
			args.push_back(Value::string(u.character));
			spawn(root + FamilyCopy, args);
		}
		return {};
	}
	if (name == "RemakeTrapActor") {
		// The participant a family copy belongs to, while it is living, shown and not one of the covered roles.
		if (!host) return {};
		const std::string key = text(arg(0));
		const int covered = int(num(arg(1)));
		for (const auto& u : host->prisonActors())
			if (u.character == key) return u.active && (u.storySlot < 0 || u.storySlot >= covered) ? Value::object(u.id) : Value();
		return {};
	}
	if (name == "RemakeTrapJoin") {
		// AUD-fba4bbd: an admitted For(Heroes) registration's watcher (applyAstralTrapJoins).
		const auto join = prog.trapJoins.find(text(arg(0)));
		auto watcher = inst.owner.lock();
		if (join == prog.trapJoins.end() || inst.name != join->first + TrapWatch || !watcher || !host) return {};
		const auto quest = join->second.quest.empty() ? campaign().end() : campaign().find(join->second.quest);
		if (quest != campaign().end() && quest->second == 2.f) {
			kill(inst);  // the step is done: nobody arriving later is armed (_join_registration)
			return {};
		}
		auto initial = watcher->locals.find("initial");
		if (initial != watcher->locals.end()) {
			// A reactivated root started a fresh watcher with its own For: it replaces the older one.
			for (const auto& other : instances)
				if (other != watcher && other->name == inst.name) other->killed = true;
		}
		for (const auto& u : host->prisonActors()) {
			const bool registered = initial != watcher->locals.end()
				&& std::find(initial->second.group.begin(), initial->second.group.end(), u.id) != initial->second.group.end();
			if ((registered || u.active) && watcher->locals.emplace("seen:" + u.character, Value::number(1)).second && !registered)
				for (const auto& child : join->second.children) spawn(child, {Value::object(u.id)});
		}
		if (initial != watcher->locals.end()) watcher->locals.erase(initial);
		return {};
	}
	if (name == "RemakeCaptivityTarget") {
		const int64_t intruder = arg(0).kind == Value::Obj ? arg(0).obj : 0;
		const auto actors = host ? host->prisonActors() : std::vector<Host::PrisonActor>{};
		const auto who = std::find_if(actors.begin(), actors.end(), [intruder](const auto& u) { return u.id == intruder; });
		if (intruder != 0 && (who == actors.end() || who->storySlot < 0 || who->storySlot >= 3))
			return who != actors.end() && who->active ? Value::object(intruder) : Value();
		const auto third = std::find_if(actors.begin(), actors.end(), [](const auto& u) { return u.storySlot == 2; });
		return third == actors.end() ? Value() : Value::object(third->id);
	}
	if (name == "RemakeSentryTarget") {
		float x = 0, y = 0;
		if (host && arg(1).kind == Value::Obj && host->position(arg(1).obj, x, y)) {
			bool known = true;
			host->call("UMSentry", {arg(0), Value::number(x), Value::number(y)}, known);
		}
		return {};
	}
	if (name == "RemakeGuardContact" || name == "RemakeGuardsEscaped") {
		if (!host) return b(false);
		const auto guards = group(arg(0));
		const bool escaping = name == "RemakeGuardsEscaped";
		const auto livingGuard = [&](int64_t id) { return host->livingGuard(id); };
		if (escaping) {
			if (guards.empty()) return b(false);
			if (std::none_of(guards.begin(), guards.end(), livingGuard)) return b(true);
		} else if (arg(1).kind != Value::Obj) {
			return b(false);
		}
		const auto targets = host->patrolTargets(arg(1).obj, escaping);
		for (const auto& target : targets) {
			if (inArea(1, target.point.x, target.point.y)) return b(!escaping);
			for (int64_t guard : guards) {
				if (livingGuard(guard) && target.sensedBy(guard)) return b(!escaping);
			}
		}
		return b(escaping && !targets.empty());
	}
	// ---- side-quest objectives
	// AUD-001c8ea: the original's recording buffer. The quest being recorded is the record of questRecording's id not
	// yet defined (at most one).
	const auto recordingNow = [this]() -> RecordedQuest* {
		for (auto it = quests.rbegin(); it != quests.rend(); ++it)
			if (!questRecording.empty() && it->id == questRecording && !it->defined)
				return &*it;
		return nullptr;
	};
	if (name == "QStart") {
		// The original has one builder. Discard its unfinished objectives before
		// changing names, or the next poll can activate them without QFinish.
		if (RecordedQuest* q = recordingNow())
			quests.erase(quests.begin() + std::ptrdiff_t(q - quests.data()));
		questRecording = text(arg(0));
		std::transform(questRecording.begin(), questRecording.end(), questRecording.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		questRetained.clear();
		questAfter.clear();
		quests.push_back(RecordedQuest{questRecording});
		return Value();
	}
	if (name == "QFinish") {
		const auto same = [](const RecordedQuest& a, const RecordedQuest& b) {
			if (a.id != b.id || a.objs.size() != b.objs.size()) return false;
			for (size_t i = 0; i < a.objs.size(); ++i)
				if (a.objs[i].kind != b.objs[i].kind || a.objs[i].arg != b.objs[i].arg || a.objs[i].arg2 != b.objs[i].arg2) return false;
			return true;
		};
		// A chain equal to a registered one (a reload's script registering its quest again) keeps the saved one.
		const auto registered = [&](const RecordedQuest& chain, const RecordedQuest* self) {
			return std::any_of(quests.begin(), quests.end(), [&](const RecordedQuest& r) { return &r != self && r.defined && same(r, chain); });
		};
		if (RecordedQuest* q = recordingNow()) {
			q->defined = true;
			const std::string id = q->id;
			if (registered(*q, q))
				quests.erase(quests.begin() + std::ptrdiff_t(q - quests.data()));
			questRetained = id;
		} else if (!questRetained.empty() && !questAfter.empty()) {
			// The retained buffer: the last chain's objectives and those added after it, a new chain of that quest.
			RecordedQuest next{questRetained};
			for (auto it = quests.rbegin(); it != quests.rend(); ++it)
				if (it->id == questRetained && it->defined) {
					for (const QuestObjective& o : it->objs) next.objs.push_back({o.kind, o.arg, o.arg2, false});
					break;
				}
			next.objs.insert(next.objs.end(), questAfter.begin(), questAfter.end());
			next.defined = true;
			if (!registered(next, nullptr))
				quests.push_back(std::move(next));
		}
		questAfter.clear();
		questRecording.clear();
		return Value();
	}
	if (name == "QObjArea" || name == "QObjSeeUnit" || name == "QObjSeeObject" || name == "QObjKillUnit" || name == "QObjKillGroup"
		|| name == "QObjGetItem" || name == "QObjUse") {
		if (questRecording.empty() && questRetained.empty())
			return Value();  // the original compiles such objectives under an empty quest id; the remake ignores them
		const QuestObjective o{name, v.empty() ? std::string() : text(arg(0)), v.size() > 1 ? num(arg(1)) : 0.f};
		if (RecordedQuest* q = recordingNow())
			q->objs.push_back(o);
		else if (!questRetained.empty())
			questAfter.push_back(o);  // after a QFinish: for the next one
		return Value();
	}
	// ---- a player's records: nothing for a player who is not in the world (ACC-53f4846)
	if (const PlayerOperand operand = playerOperand(name); operand != PlayerOperand::None && !gsPlayer()) {
		if (operand == PlayerOperand::Number) return Value::number(0.f);
		if (operand == PlayerOperand::Group) return Value::groupOf({});
		return Value();
	}
	// Recognized in both mission languages, with no delay (EI-Rebuild script_lua_api.inc).
	if (name == "WaitEndAnimation" || name == "SetSunLight" || name == "StartAnimation" ||
	    name == "SetSpellAggression" || name == "SetDirectionToObject" || name == "PlayFX" ||
	    name == "SetCameraOrientation" || name == "SetCameraPosition" || name == "ShowCredits" ||
	    name == "ShowBitmap") return Value();
	// ---- the world
	if (host) {
		bool known = true;
		const std::string was = host->callingScript;
		host->callingScript = inst.name;
		Value r = host->call(name, v, known);
		host->callingScript = was;
		if (known)
			return r;
	}
	if (prog.scripts.count(name)) {
		spawn(name, v);
		return Value();
	}
	++unknownCalls[name];
	return Value();
}

// ================================================================ story

bool VM::wormfaceReleases(const LeverView levers[3]) {
	if (!prog.wormfaceRiddle) return false;
	const auto var = [this](const char* key) {
		const auto found = campaign().find(key);
		return found == campaign().end() ? 0.0f : found->second;
	};
	if (var("b.skelet.fq6") != 2.0f || var("q.gz4h.fq6") != 0.0f || var("CaveLever") != 0.0f) return false;
	for (int i = 0; i < 3; ++i)
		if (!levers[i].present || levers[i].enabled || levers[i].state != 0) return false;
	std::set<std::string> waiting;
	for (const auto& inst : instances) {
		if (inst->killed && inst->frames.empty()) continue;
		if (inst->name == "Start" || inst->name == "VLever1#0#0"
			|| (inst->name == "WorldScript" && !inst->frames.empty() && inst->frames[0].body == &prog.world))
			return false;
		if (!inst->killed && (inst->name == "VLever1#0#1" || inst->name == "VLever2#0#1" || inst->name == "VLever3#0#1"))
			waiting.insert(inst->name);
	}
	return waiting.size() == 3;
}

int VM::recoverRevenge() {
	if (!prog.revengeTrigger) return 0;
	const auto var = [this](const std::string& key) {
		const auto found = campaign().find(key);
		return found == campaign().end() ? 0.0f : found->second;
	};
	if (var("q.gz2h.q14h") != 1.0f) return 0;
	struct Row { int area; const char* script; float x, y, r; };
	int restored = 0;
	for (const Row& row : {Row{1, "VCheck#4#2", 115, 317, 10}, Row{2, "VCheck#4#3", 117, 354, 10}}) {
		if (areas.count(row.area) || var("q.gz2h.q14h." + std::to_string(row.area)) != 1.0f) continue;
		const bool idle = std::any_of(instances.begin(), instances.end(), [&](const std::shared_ptr<Instance>& i) {
			return i->name == row.script && !i->killed && i->frames.empty();
		});
		if (!idle) continue;
		Shape s;
		s.round = true;
		s.a = row.x;
		s.b = row.y;
		s.c = row.r;
		areas[row.area] = {s};
		++restored;
	}
	return restored;
}

bool VM::recoverTombExit(int waterLever) {
	if (!prog.tombStart || waterLever != 1) return false;
	const auto var = [this](const char* key) {
		const auto found = campaign().find(key);
		return found == campaign().end() ? 0.0f : found->second;
	};
	if (var("z.gz11g") != 1.0f || var("q.gz11d1.q16ag") != 2.0f || var("start_zone11dun1") != 1.0f) return false;
	// A startup still running or suspended is not doubled.
	for (const auto& inst : instances) {
		const bool main = inst->name == "WorldScript" && (inst->frames.empty() || inst->frames[0].body == &prog.world);
		if ((inst->name == "Start" || main) && (!inst->killed || !inst->frames.empty())) return false;
	}
	spawn("Start", {Value()});
	return true;
}

namespace {
const std::map<std::string, size_t> VisibilityReads = {{"GSGetVar", 2}, {"GetObjectByName", 1}, {"GetObjectByID", 1}, {"IsEqual", 2},
	{"IsGreater", 2}, {"IsLess", 2}, {"Not", 1}, {"IsEqualString", 2}};
struct VisibilityInfo { std::set<std::string> names; bool flags = false, hide = false; };
bool visibilityExpr(const Node& e, VisibilityInfo& info) {
	if (e.kind != Node::Call) return true;
	const auto read = VisibilityReads.find(e.text);
	if (read == VisibilityReads.end() || e.args.size() != read->second) return false;
	if (e.text == "GSGetVar") info.flags = true;
	return std::all_of(e.args.begin(), e.args.end(), [&](const Node& a) { return visibilityExpr(a, info); });
}
bool visibilityFamily(const Program& p, const std::string& name, VisibilityInfo& info, std::set<std::string>& visiting) {
	if (visiting.count(name)) return false;
	if (info.names.count(name)) return true;
	const auto def = p.scripts.find(name);
	// Every choice ends at once, its default too: a condition without an else is a wait.
	if (def == p.scripts.end() || def->second.blocks.empty() || !def->second.blocks.back().conds.empty()) return false;
	visiting.insert(name);
	for (const Block& b : def->second.blocks) {
		for (const Node& c : b.conds)
			if (!visibilityExpr(c, info)) return false;
		if (b.body.empty() || b.body[0].kind != Stmt::Call || b.body[0].name != "KillScript" || !b.body[0].args.empty()) return false;
		for (size_t i = 1; i < b.body.size(); ++i) {
			const Stmt& s = b.body[i];
			if (s.kind != Stmt::Call) return false;
			for (const Node& a : s.args)
				if (!visibilityExpr(a, info)) return false;
			if (s.name == "HideObject") {
				if (s.args.size() != 2 || s.args[1].kind != Node::Num || (s.args[1].num != 0.0f && s.args[1].num != 1.0f)) return false;
				info.hide = true;
			} else {
				const auto callee = p.scripts.find(s.name);
				if (callee == p.scripts.end() || s.args.size() != callee->second.params.size() || !visibilityFamily(p, s.name, info, visiting)) return false;
			}
		}
	}
	visiting.erase(name);
	info.names.insert(name);
	return true;
}
}

std::vector<VM::VisibilityRule> VM::visibilityRules(const Program& program) {
	std::vector<VisibilityRule> out;
	if (!program.errors.empty()) return out;
	for (const Stmt& call : program.world) {
		const auto def = call.kind == Stmt::Call ? program.scripts.find(call.name) : program.scripts.end();
		if (def == program.scripts.end() || call.args.size() != def->second.params.size()) continue;
		VisibilityInfo info;
		std::set<std::string> visiting;
		if (!visibilityFamily(program, call.name, info, visiting) || !info.flags || !info.hide) continue;
		if (!std::all_of(call.args.begin(), call.args.end(), [&](const Node& a) { return visibilityExpr(a, info); })) continue;
		out.push_back({&call, info.names});
	}
	return out;
}

int VM::refreshSceneVisibility() {
	// An unfinished startup still owns its original execution.
	for (const auto& inst : instances)
		if (inst->name == "WorldScript" && !inst->frames.empty() && inst->frames[0].body == &prog.world) return 0;
	int run = 0;
	std::function<void(const std::string&, const std::vector<Value>&)> runFamily = [&](const std::string& name, const std::vector<Value>& args) {
		const ScriptDef& def = prog.scripts.at(name);
		Instance inst;
		inst.name = name;
		for (size_t i = 0; i < def.params.size() && i < args.size(); ++i) inst.locals[def.params[i]] = args[i];
		for (const Block& b : def.blocks) {
			bool pass = true;
			for (const Node& c : b.conds)
				if (!truthy(eval(c, inst), host)) { pass = false; break; }
			if (!pass) continue;
			for (size_t i = 1; i < b.body.size(); ++i) {
				std::vector<Value> values;
				for (const Node& a : b.body[i].args) values.push_back(eval(a, inst));
				if (b.body[i].name == "HideObject") {
					// Visibility never touches a dead unit, a hero or a player's unit.
					if (!host || !host->visibilityTarget(values[0])) continue;
					bool known = false;
					host->call("HideObject", values, known);
				} else {
					runFamily(b.body[i].name, values);
				}
			}
			return;
		}
	};
	for (const VisibilityRule& rule : visibilityRules(prog)) {
		const bool running = std::any_of(instances.begin(), instances.end(), [&](const std::shared_ptr<Instance>& i) { return rule.names.count(i->name) > 0; });
		if (running) continue;
		Instance top;
		std::vector<Value> args;
		for (const Node& a : rule.call->args) args.push_back(eval(a, top));
		runFamily(rule.call->name, args);
		++run;
	}
	return run;
}

float arrivalHour(double gameHours, float sceneHour) {
	return hasGameHours(gameHours) ? std::fmod(float(gameHours), 24.0f) : sceneHour;
}

int absenceSteps(double nowHours, double leftHours) {
	if (!hasGameHours(leftHours)) return 0;
	return std::max(0, std::min(int((float(nowHours) - float(leftHours)) * 100.0f), 1000));
}

bool absenceReaches(float x, float y, float centreX, float centreY) {
	const float dx = x - centreX, dy = y - centreY;
	const float reach = AbsenceWakeMetres + 3.0f * 32.0f;
	return dx * dx + dy * dy <= reach * reach;
}

bool wakesUp(const std::string& mpr, float deployX, float deployY) {
	std::string name = mpr;
	for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
	const float dx = deployX - 54.0f, dy = deployY - 138.0f;
	return name == "zone1" && dx * dx + dy * dy < 300.0f;
}

AuthoredTalk authoredTalk(bool astral, const std::string& zone, const std::string& currentParty, bool cage,
	const std::string& target, const std::map<std::string, float>& vars) {
	const auto var = [&vars](const char* key) {
		const auto found = vars.find(key);
		return found == vars.end() ? 0.0f : found->second;
	};
	std::string who = target;
	for (char& c : who) c = char(std::tolower(static_cast<unsigned char>(c)));
	AuthoredTalk out;
	if (astral && zone == "bz23k") {
		if (who == "haburu") { out.name = "Haburu"; out.topic = "b.Haburu.fq15"; out.x = 41.93026f; out.y = 84.56726f; }
	} else if (!astral && zone == "bz13h" && currentParty == "HeroAlone" && cage) {
		// Both the Kr60 rescue handoff and the Kr61 return cross this cage;
		// only the topic of the current quest phase uses the staging.
		const char* topic = var("q.gz15h.q61h") == 2.0f ? "b.Nalo.Kr61" : var("q.gz15h.q60h") == 2.0f ? "b.Nalo.Kr60" : nullptr;
		if (topic && who == "nalo") { out.name = "Nalo"; out.topic = topic; out.x = 66.54526f; out.y = 55.33020f; }
	} else if (!astral && zone == "bz4g" && currentParty.empty() && cage && var("b.bz4g.Ha29") == 2.0f) {
		// Zak stays inside the original pen while the commander and Hermit
		// speak from outside; no walking route reaches either.
		if (who == "hwleader") {
			out.name = "HWLeader"; out.topic = "b.HWLeader.Ha29_1"; out.x = 70.68f; out.y = 62.84f;
		} else if (who == "oliz") {
			out.name = "OLiz"; out.x = 77.64449f; out.y = 75.97987f;
			out.topic = var("b.OLiz.Ha29_2") == 2.0f ? "b.OLiz.Ha29_3" : "b.OLiz.Ha29_2";
		}
		out.captive = !out.name.empty();
		out.tolerance = 0.05f;
	}
	return out;
}

}  // namespace ei::script
