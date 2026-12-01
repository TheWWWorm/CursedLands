// The parity scenarios (tools/parity/cases*.py) through the EIFormats rules.
//
//   eiparity --inputs inputs.json --output trace.json
//   eiparity --classify --inputs inputs.json --output reach.json
//
// Reads authored inputs only and writes the same trace schema as the Godot side
// (tools/parity/remake_trace.gd). Expected results never enter this process;
// tools/parity/unreal_side.py compares the traces. Fixture code here supplies the
// contract's declared boundaries (records, heights, a word queue) and calls the
// library. A scenario whose rule exists only in an Unreal class is classified as
// not reachable, naming the functions, and is not run.
#ifdef _MSC_VER
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "../EIFormats.h"
#include "../EIFormats_aiopts.h"
#include "../EIFormats_campaignai.h"
#include "../EIFormats_codec.h"
#include "../EIFormats_fog.h"
#include "../EIFormats_modjson.h"
#include "../EIFormats_nav.h"
#include "../EIFormats_script_queries.h"
#include "../EIFormats_spells.h"
#include "../EIFormats_talk.h"
#include "../EIFormats_training.h"
#include "../EIScript.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace ei;
using Json = modjson::Value;
using script::Node;
using script::Stmt;
using script::VM;
using SValue = script::Value;

// ------------------------------------------------------------ trace writing --
std::string jsonText(const std::string& s) {
	std::string out = "\"";
	for (unsigned char c : s) {
		if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
		else if (c == '\n') out += "\\n";
		else if (c == '\r') out += "\\r";
		else if (c == '\t') out += "\\t";
		else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
		else out += char(c);
	}
	return out + "\"";
}
// A .mob's script holds Latin-1 bytes; the inputs and traces are UTF-8 JSON.
std::string latin1FromUtf8(const std::string& s) {
	std::string out;
	for (size_t i = 0; i < s.size(); ++i) {
		const unsigned char c = static_cast<unsigned char>(s[i]);
		if (c >= 0xc2 && c <= 0xc3 && i + 1 < s.size()) out += char(((c & 3) << 6) | (static_cast<unsigned char>(s[++i]) & 0x3f));
		else out += char(c);
	}
	return out;
}
std::string utf8FromLatin1(const std::string& s) {
	std::string out;
	for (unsigned char c : s) {
		if (c < 0x80) out += char(c);
		else { out += char(0xc0 | (c >> 6)); out += char(0x80 | (c & 0x3f)); }
	}
	return out;
}
std::string integer(int64_t v) { return std::to_string(v); }
std::string real(double v) { char b[64]; std::snprintf(b, sizeof b, "%.17g", v); return b; }
std::string boolean(bool v) { return v ? "true" : "false"; }
uint32_t bitsOf(float v) { uint32_t u; std::memcpy(&u, &v, 4); return u; }
std::string bits(float v) { return integer(int64_t(bitsOf(v))); }
using Field = std::pair<std::string, std::string>;
std::string object(const std::vector<Field>& fields) {
	std::string out = "{";
	for (size_t i = 0; i < fields.size(); ++i) out += (i ? "," : "") + jsonText(fields[i].first) + ":" + fields[i].second;
	return out + "}";
}
std::string array(const std::vector<std::string>& items) {
	std::string out = "[";
	for (size_t i = 0; i < items.size(); ++i) out += (i ? "," : "") + items[i];
	return out + "]";
}

// ------------------------------------------------------------- input reading --
const Json& field(const Json& j, const char* key) {
	const Json* found = j.get(key);
	if (!found) throw std::runtime_error(std::string("missing input field ") + key);
	return *found;
}
const Json* optional(const Json& j, const char* key) { return j.get(key); }
double number(const Json& j) {
	if (j.isBool()) return j.boolean ? 1 : 0;
	if (!j.isNumber()) throw std::runtime_error("expected a number");
	return j.number;
}
double number(const Json& j, const char* key) { return number(field(j, key)); }
double numberOr(const Json& j, const char* key, double fallback) {
	const Json* found = j.get(key);
	return found && !found->isBool() && found->type != Json::Type::Null ? number(*found) : fallback;
}
float f32(const Json& j, const char* key) { return float(number(j, key)); }
bool flag(const Json& j, const char* key, bool fallback = false) {
	const Json* found = j.get(key);
	return found && found->isBool() ? found->boolean : fallback;
}
std::string readFile(const std::string& path) {
	std::ifstream in(path, std::ios::binary);
	if (!in) throw std::runtime_error("cannot read " + path);
	std::stringstream s;
	s << in.rdbuf();
	return s.str();
}

using States = std::vector<std::string>;

// -------------------------------------------------------- combat and damage --
States captureAttack(const Json& d, bool probability) {
	// AEIUnitAI::RollBlow: the distance ground to ground, the target's use radius
	// and both action rates. Zero attacker z: the fixture stands it at height 0.
	const float dx = float(number(d, "distance")), dz = float(numberOr(d, "height", 0));
	const float distance = std::sqrt(dx * dx + dz * dz);
	const Vec2 adjust = play::hitAdjustment(distance, f32(d, "radius"), float(number(d, "attack_actions")), float(number(d, "defence_actions")));
	const int attack = int(number(d, "attack")), defence = int(number(d, "defence"));
	const float spread = std::max(0.0f, float(number(d, "spread")));
	if (probability) return {object({{"probability", real(play::hitProbability(attack, defence, spread, adjust))}})};
	const float roll = play::hitRoll(attack, spread, 0, adjust, play::aimPenalty(int(number(d, "aim"))));
	return {object({{"hit", boolean(roll >= float(defence))}})};
}

std::string bodyObservation(const play::Body& b) {
	std::vector<std::string> parts;
	for (const play::BodyPart& p : b.parts)
		parts.push_back(object({{"cur_bits", bits(p.cur)}, {"max_bits", bits(p.max)}, {"state", integer(p.state)}}));
	return object({{"hp_bits", bits(play::bodyHp(b))}, {"max_hp_bits", bits(b.maxHp)}, {"parts", array(parts)}});
}

States captureBody(const Json& d) {
	play::Body b;
	b.empty = false;
	b.maxHp = f32(d, "max_hp");
	const Json& rows = field(d, "parts");
	for (size_t i = 0; i < 6; ++i) {
		const Json& r = rows.array.at(i);
		play::BodyPart& p = b.parts[i];
		p.type = int(number(r, "type"));
		p.state = int(number(r, "state"));
		p.size = f32(r, "size");
		p.lethal = f32(r, "lethal");
		p.cur = f32(r, "cur");
		p.max = f32(r, "max");
	}
	States states{bodyObservation(b)};
	for (const Json& op : field(d, "operations").array) {
		const std::string kind = field(op, "kind").string;
		if (kind == "heal") play::healBody(b, f32(op, "value"));
		else if (kind == "rescale") play::setBodyMaxHp(b, f32(op, "value"));
		states.push_back(bodyObservation(b));
	}
	return states;
}

// ----------------------------------------------------------------- effects --
States captureEffects(const Json& d) {
	spells::Buffs buffs;
	spells::Buff feeble;
	feeble.ticks = int(number(d, "counter"));
	feeble.noCast = true;
	buffs["feeblemind"] = feeble;
	States states;
	for (size_t i = 0; i < field(d, "ticks").array.size(); ++i) {
		spells::tickBuffs(buffs);
		const auto found = buffs.find("feeblemind");
		const bool alive = found != buffs.end();
		states.push_back(object({{"alive", boolean(alive)}, {"ticks", alive ? integer(found->second.ticks) : "null"}}));
	}
	return states;
}

// ------------------------------------------------------------- spell targets --
States captureRank(const Json& d) {
	struct Row { float x, y, z; bool dead; int id; };
	std::vector<Row> rows;
	const Json& units = field(d, "units");
	for (size_t i = 0; i < units.array.size(); ++i) {
		const Json& u = units.array[i];
		const Json& pos = field(u, "pos");
		rows.push_back({float(number(pos.array.at(0))), float(number(pos.array.at(1))), float(number(pos.array.at(2))), flag(u, "dead"), int(i)});
	}
	std::vector<int> pool;
	for (const Json& i : field(d, "pool").array) pool.push_back(int(number(i)));
	const int target = int(number(d, "target"));
	// Spells: the explicit target leads the candidates.
	if (target >= 0) {
		pool.erase(std::remove(pool.begin(), pool.end(), target), pool.end());
		pool.insert(pool.begin(), target);
	}
	const Json& point = field(d, "point");
	const float px = float(number(point.array.at(0))), py = float(number(point.array.at(1))), pz = float(number(point.array.at(2)));
	States states;
	for (;;) {
		std::vector<spells::CastCandidate> candidates;
		for (int i : pool) candidates.push_back({rows[size_t(i)].x, rows[size_t(i)].y, rows[size_t(i)].z, rows[size_t(i)].dead, i == target});
		std::vector<int> passed;
		const int pick = spells::castPick(candidates, px, py, pz, &passed);
		const int picked = pick >= 0 ? pool[size_t(pick)] : -1;
		// The dead nodes the walk removed, then the pick, as the original list.
		std::vector<int> next;
		for (size_t i = 0; i < pool.size(); ++i)
			if (int(i) != pick && std::find(passed.begin(), passed.end(), int(i)) == passed.end()) next.push_back(pool[i]);
		pool = std::move(next);
		std::vector<std::string> remaining;
		for (int i : pool) remaining.push_back(integer(i));
		states.push_back(object({{"remaining", array(remaining)}, {"selected", integer(picked)}}));
		if (picked < 0 || pool.empty()) break;
	}
	return states;
}

// ------------------------------------------------------------ senses, reach --
States captureSight(const Json& d) {
	const float dark = f32(d, "dark"), night = f32(d, "night"), weather = f32(d, "weather");
	States states;
	for (const Json& posture : field(d, "postures").array)
		states.push_back(object({{"factor_bits", bits(fog::sightFactor(dark, night, weather))}, {"posture", integer(int64_t(number(posture)))}}));
	return states;
}

States captureDarkness(const Json& d) { return {object({{"darkness_bits", bits(fog::darkness(f32(d, "hour")))}})}; }

States captureEye(const Json& d) {
	const int posture = int(number(d, "posture"));
	const int stance = posture == 0 ? play::StanceCrawl : posture == 1 ? play::StanceKneel : play::StanceStand;
	const float ground = f32(d, "ground");
	return {object({{"eye_bits", bits(float(ground + play::eyeOffset(f32(d, "half"), stance, flag(d, "dead"))))}})};
}

States captureReach(const Json& d) {
	const std::string kind = field(d, "kind").string;
	const float own = f32(d, "own_figure"), other = f32(d, "target_figure");
	if (kind == "steal") return {object({{"reach_bits", bits(play::stealReach(float(own + 0.2f), other))}})};
	return {object({{"reach_bits", bits(play::lootReach(own, other))}})};
}

States captureRelations(const Json& d) {
	Mob mob;
	const int actor = int(number(d, "actor")), target = int(number(d, "target"));
	States states;
	for (const Json& v : field(d, "values").array) {
		mob.setRelation(actor, target, int(number(v)));
		int64_t actorFriend = 0, actorEnemy = 0, targetFriend = 0, targetEnemy = 0;
		for (int side = 0; side < 32; ++side) {
			const int a = mob.relation(actor, side), b = mob.relation(target, side);
			if (a == 0) actorFriend |= int64_t(1) << side;
			if (a == 2) actorEnemy |= int64_t(1) << side;
			if (b == 0) targetFriend |= int64_t(1) << side;
			if (b == 2) targetEnemy |= int64_t(1) << side;
		}
		states.push_back(object({{"actor_enemy", integer(actorEnemy)}, {"actor_friend", integer(actorFriend)},
			{"target_enemy", integer(targetEnemy)}, {"target_friend", integer(targetFriend)}}));
	}
	return states;
}

// ---------------------------------------------------------------- movement --
std::vector<int> ints(const Json& j) {
	std::vector<int> out;
	out.reserve(j.array.size());
	for (const Json& v : j.array) out.push_back(int(number(v)));
	return out;
}

States capturePathRefine(const Json& d) {
	nav::TurnFixture fixture;
	fixture.width = int(number(field(d, "size").array.at(0)));
	fixture.height = int(number(field(d, "size").array.at(1)));
	fixture.heightSteps = ints(field(d, "heights"));
	fixture.stamps = ints(field(d, "stamps"));
	fixture.slope = ints(field(d, "slope"));
	fixture.threshold = int(number(d, "threshold"));
	fixture.cls = int(number(d, "cls"));
	for (int value : ints(field(d, "values"))) {
		fixture.land.push_back(value == 0 ? 1 : 0);
		fixture.cost.push_back(nav::StepCostTable[value]);
	}
	std::vector<int32_t> cells;
	for (int cell : ints(field(d, "cells"))) cells.push_back(cell);
	const Json& end = field(d, "end");
	std::vector<int32_t> refined;
	int cost = 0;
	if (!nav::Grid::refineSupplied(fixture, cells, number(d, "facing"), {float(number(end.array.at(0))), float(number(end.array.at(1)))}, flag(d, "flat"), &refined, &cost))
		throw std::runtime_error("refineSupplied gave no route");
	std::vector<std::string> out;
	for (int32_t cell : refined) out.push_back(integer(cell));
	return {object({{"cells", array(out)}, {"cost", integer(cost)}})};
}

// ----------------------------------------------------------------- scripts --
struct Supplied {
	script::ObjectFacts facts;
	int lever = 0;
	float ground = 0;
};

// The script's world: supplied records and no logic. Every answer comes from
// script::objectQuery or the VM itself.
bool astralInputs = false, rawTopics = false;

class FixtureHost : public script::Host, public script::QueryFacts {
public:
	std::map<int64_t, Supplied> objects;
	std::map<std::pair<float, float>, float> heights;
	float purse = 0, hour = 0;
	std::set<int64_t> questItems;
	std::vector<int64_t> party;
	std::map<std::string, int64_t> unknownBuiltins;
	std::map<int64_t, play::Lever> levers;
	std::map<int64_t, int64_t> reported;

	SValue call(const std::string& name, const std::vector<SValue>& args, bool& known) override {
		SValue out;
		if (script::objectQuery(name, args, *this, out)) {
			// Some fixtures give two records one uid; the port's script ids are unique, so
			// such a record runs under a private id and reads back the supplied one.
			if (name == "GetObjectID" && out.num != 0.0f && !args.empty() && reported.count(args[0].obj)) out = SValue::number(float(reported[args[0].obj]));
			return out;
		}
		// The port's lever commands: FEIScriptHost::call over ei::play::leverSetState.
		if (name == "SwitchLeverState" || name == "SwitchLeverStateEx" || name == "EnableLever") {
			const auto lever = !args.empty() && args[0].kind == SValue::Obj ? levers.find(args[0].obj) : levers.end();
			if (lever == levers.end()) return {};
			if (name == "EnableLever") lever->second.enabled = args.size() > 1 && VM::truthy(args[1], this);
			else play::leverSetState(lever->second, args.size() > 1 ? int(VM::num(args[1])) : -1);
			return {};
		}
		known = false;
		++unknownBuiltins[name];
		return {};
	}
	bool valid(int64_t id) const override { return objects.count(id) != 0; }
	bool position(int64_t id, float& x, float& y) const override {
		const auto it = objects.find(id);
		if (it == objects.end()) { x = y = 0; return false; }
		x = float(it->second.facts.x);
		y = float(it->second.facts.y);
		return true;
	}
	script::ObjectFacts object(int64_t id) const override {
		const auto it = objects.find(id);
		return it == objects.end() ? script::ObjectFacts{} : it->second.facts;
	}
	float groundHeight(float x, float y) const override {
		const auto it = heights.find({x, y});
		return it == heights.end() ? 0.0f : it->second;
	}
	double quantizedHeight(float x, float y) const override { return groundHeight(x, y); }
	int leverState(int64_t id) const override {
		const auto lever = levers.find(id);
		if (lever != levers.end()) return lever->second.state;
		const auto it = objects.find(id);
		return it == objects.end() ? 0 : it->second.lever;
	}
	float money() const override { return purse; }
	bool hasQuestItem(const SValue& item) const override { return questItems.count(int64_t(VM::num(item))) != 0; }
	float worldHour() const override { return hour; }
	int partyCount() const override { return int(party.size()); }
	int64_t partyMember(int k) const override { return k >= 0 && k < int(party.size()) ? party[size_t(k)] : 0; }
	bool partyMemberAlive(int k) const override { return object(partyMember(k)).alive; }
	bool rosterAway() const override { return false; }
	bool astralCampaign() const override { return astralInputs; }
};

// What a world builtin's rule depends on when EIFormats does not hold it.
struct ExpressionContext {
	std::vector<int64_t> unitIds;  // 0 for a null record or an absent index
	std::map<std::string, SValue>* locals = nullptr;
};

Node makeExpression(const Json& e, ExpressionContext& c) {
	Node n;
	if (e.isObject()) {
		if (const Json* g = e.get("global")) { n.kind = Node::Var; n.text = g->string; return n; }
		if (const Json* s = e.get("string")) { n.kind = Node::Str; n.text = latin1FromUtf8(s->string); return n; }
		if (const Json* s = e.get("local")) { n.kind = Node::Var; n.text = s->string; return n; }
		if (const Json* g = e.get("group")) { n.kind = Node::Var; n.text = "group_" + g->string; return n; }
		if (const Json* i = e.get("iterator")) {
			n.kind = Node::Var;
			n.text = "iterator_" + i->string;
			if (c.locals) c.locals->emplace(n.text, SValue());
			return n;
		}
		if (const Json* u = e.get("unit")) {
			const int index = int(number(*u));
			n.kind = Node::Var;
			n.text = "unit_" + std::to_string(index);
			if (c.locals) (*c.locals)[n.text] = SValue::object(index >= 0 && index < int(c.unitIds.size()) ? c.unitIds[size_t(index)] : 0);
			return n;
		}
		n.kind = Node::Call;
		n.text = field(e, "call").string;
		for (const Json& a : field(e, "args").array) n.args.push_back(makeExpression(a, c));
		return n;
	}
	if (e.type == Json::Type::Null) { n.kind = Node::Var; n.text = "NULL"; return n; }
	n.kind = Node::Num;
	n.num = float(number(e));
	return n;
}

// quest_units: the supplied records.
std::vector<int64_t> supplyUnits(FixtureHost& host, const Json& rows) {
	std::vector<int64_t> ids;
	for (const Json& row : rows.array) {
		if (row.type == Json::Type::Null) { ids.push_back(0); continue; }
		const int64_t uid = int64_t(numberOr(row, "uid", 1));
		int64_t id = uid;
		if (host.objects.count(id)) {
			id = 1000000000 + int64_t(ids.size());
			host.reported[id] = uid;
		}
		Supplied s;
		const Json* pos = row.get("pos");
		const float x = pos ? float(number(pos->array.at(0))) : 0.0f, y = pos ? float(number(pos->array.at(1))) : 0.0f;
		s.facts.exists = true;
		s.facts.x = x;
		s.facts.y = y;
		if (const Json* lever = row.get("lever"); lever && lever->isObject()) {
			play::Lever l;
			l.state = int(number(*lever, "state"));
			l.states = int(number(*lever, "states"));
			l.cycled = flag(*lever, "cycled");
			l.enabled = flag(*lever, "enabled", true);
			host.levers[id] = l;
		} else {
			s.lever = int(numberOr(row, "lever", 0));
		}
		host.heights[{x, y}] = float(numberOr(row, "ground", 0));
		if (flag(row, "map_object")) {
			s.facts.object = true;
			s.facts.objectZ = float(numberOr(row, "relative_z", 0));
		} else {
			s.facts.unit = true;
			s.facts.alive = !flag(row, "dead");
			s.facts.hp = float(numberOr(row, "hp", 10));
			s.facts.maxHp = float(numberOr(row, "max_hp", 10));
			s.facts.looted = flag(row, "looted");
			s.facts.blocked = flag(row, "blocked");
		}
		host.objects[id] = s;
		ids.push_back(id);
	}
	return ids;
}

void supplyEnvironment(FixtureHost& host, const Json& d) {
	host.purse = float(numberOr(d, "money", 0));
	host.hour = float(numberOr(d, "world_time", 0));
	host.questItems.clear();
	if (const Json* items = d.get("quest_items"))
		for (const Json& id : items->array) host.questItems.insert(int64_t(number(id)));
}

// quest_query's party records: a record without a world actor keeps its place.
void supplyParty(FixtureHost& host, const Json& d, const std::vector<int64_t>& ids) {
	host.party.clear();
	if (const Json* party = d.get("party"))
		for (const Json& row : party->array) {
			const int index = int(numberOr(row, "unit", -1));
			host.party.push_back(index >= 0 && index < int(ids.size()) ? ids[size_t(index)] : 0);
		}
}

void setVariable(VM& vm, const std::string& key, float value) {
	Node call;
	call.kind = Node::Call;
	call.text = "GSSetVar";
	Node player, name, number;
	name.kind = Node::Str;
	name.text = key;
	number.num = value;
	call.args = {player, name, number};
	VM::Instance scratch;
	vm.eval(call, scratch);
}

void supplyVariables(VM& vm, const Json& d) {
	if (const Json* v = d.get("variables")) {
		if (v->isArray()) {
			for (const Json& pair : v->array) setVariable(vm, latin1FromUtf8(pair.array.at(0).string), float(number(pair.array.at(1))));
		} else {
			for (const auto& entry : v->object) setVariable(vm, entry.first, float(number(entry.second)));
		}
	}
}

void supplyGroups(const Json& d, const std::vector<int64_t>& ids, std::map<std::string, SValue>& locals) {
	if (const Json* groups = d.get("groups"))
		for (const auto& entry : groups->object) {
			std::vector<int64_t> members;
			for (const Json& i : entry.second.array) members.push_back(ids.at(size_t(number(i))));
			locals["group_" + entry.first] = SValue::groupOf(std::move(members));
		}
}

void supplyAreas(VM& vm, const Json& d) {
	vm.areas.clear();
	if (const Json* areas = d.get("areas"))
		for (const Json& area : areas->array) {
			const float id = float(number(area, "id"));
			for (const Json& shape : field(area, "shapes").array) {
				const bool rect = shape.has("rect");
				const Json& values = field(shape, rect ? "rect" : "circle");
				Node call;
				call.kind = Node::Call;
				call.text = rect ? "AddRectToArea" : "AddRoundToArea";
				Node first;
				first.num = id;
				call.args.push_back(first);
				for (const Json& v : values.array) {
					Node arg;
					arg.num = float(number(v));
					call.args.push_back(arg);
				}
				VM::Instance scratch;
				vm.eval(call, scratch);
			}
		}
}

States captureQuestPredicate(const Json& d) {
	FixtureHost host;
	VM vm(script::Program{}, &host);
	const std::vector<int64_t> ids = supplyUnits(host, field(d, "units"));
	supplyEnvironment(host, d);
	supplyParty(host, d, ids);
	supplyVariables(vm, d);
	supplyAreas(vm, d);
	VM::Instance inst;
	supplyGroups(d, ids, inst.locals);
	ExpressionContext c{ids, &inst.locals};
	const Node expression = makeExpression(field(d, "expression"), c);
	const SValue result = vm.eval(expression, inst);
	return {object({{"truth", boolean(VM::truthy(result, &host))}, {"value_bits", bits(VM::num(result))}})};
}

States captureQuestTrigger(const Json& d) {
	States states;
	int dispatches = 0;
	for (const Json& snapshot : field(d, "snapshots").array) {
		FixtureHost host;
		VM vm(script::Program{}, &host);
		const std::vector<int64_t> ids = supplyUnits(host, field(snapshot, "units"));
		supplyEnvironment(host, snapshot);
		supplyVariables(vm, snapshot);
		supplyAreas(vm, snapshot);
		VM::Instance inst;
		supplyGroups(snapshot, ids, inst.locals);
		ExpressionContext c{ids, &inst.locals};
		std::vector<Node> conditions;
		for (const Json& e : field(d, "conditions").array) conditions.push_back(makeExpression(e, c));
		// VM::poll's gate over these conditions, in order and stopping at the first false.
		std::vector<std::string> evaluated;
		bool fired = true;
		for (size_t k = 0; k < conditions.size(); ++k) {
			evaluated.push_back(integer(int64_t(k)));
			if (!VM::truthy(vm.eval(conditions[k], inst), &host)) { fired = false; break; }
		}
		dispatches += fired ? 1 : 0;
		states.push_back(object({{"dispatches", integer(dispatches)}, {"evaluated", array(evaluated)}, {"fired", boolean(fired)}}));
	}
	return states;
}

std::vector<Stmt> programBody(const Json& rows, ExpressionContext& c) {
	std::vector<Stmt> body;
	for (const Json& row : rows.array) {
		Stmt st;
		if (const Json* set = row.get("set")) {
			st.kind = Stmt::Set;
			st.name = set->string;
			st.expr = makeExpression(field(row, "value"), c);
		} else if (const Json* each = row.get("for")) {
			st.kind = Stmt::For;
			st.name = "iterator_" + each->string;
			st.expr = makeExpression(field(row, "group"), c);
			st.body = programBody(field(row, "body"), c);
		} else if (row.has("call") && field(row, "call").string == "For") {
			const Json& args = field(row, "args");
			st.kind = Stmt::For;
			st.name = "iterator_" + field(args.array.at(0), "iterator").string;
			if (c.locals) c.locals->emplace(st.name, SValue());
			st.expr = makeExpression(args.array.at(1), c);
			st.body = programBody(field(row, "body"), c);
		} else {
			st.kind = Stmt::Call;
			st.name = field(row, row.has("script") ? "script" : "call").string;
			if (const Json* args = row.get("args"))
				for (const Json& a : args->array) st.args.push_back(makeExpression(a, c));
		}
		body.push_back(std::move(st));
	}
	return body;
}

States captureQuestProgram(const Json& d) {
	FixtureHost host;
	const std::vector<int64_t> ids = supplyUnits(host, d.has("units") ? field(d, "units") : Json::makeArray());
	std::map<std::string, SValue> startLocals;
	ExpressionContext c{ids, &startLocals};
	script::Program program;
	program.world = programBody(field(d, "body"), c);
	VM vm(std::move(program), &host);
	std::vector<std::string> names;
	for (const auto& entry : field(d, "globals").object) {
		names.push_back(entry.first);
		vm.globals[entry.first] = SValue::number(float(number(entry.second)));
	}
	vm.start();
	const std::shared_ptr<VM::Instance> body = vm.instancesNow().front();
	body->locals = startLocals;
	std::vector<Node> observe;
	ExpressionContext observeContext{ids, &body->locals};
	for (const Json& e : field(d, "observe").array) observe.push_back(makeExpression(e, observeContext));
	States states;
	for (const Json& tick : field(d, "ticks").array) {
		if (const Json* changes = tick.get("globals"))
			for (const auto& entry : changes->object) vm.globals[entry.first] = SValue::number(float(number(entry.second)));
		vm.tick(script::SleepUnit);
		std::vector<Field> values;
		for (const std::string& name : names) values.push_back({name, bits(VM::num(vm.globals[name]))});
		std::vector<std::string> observed;
		for (const Node& e : observe) observed.push_back(bits(VM::num(vm.eval(e, *body))));
		states.push_back(object({{"finished", boolean(body->frames.empty())}, {"killed", boolean(body->killCalled)},
			{"observed_bits", array(observed)}, {"values", object(values)}}));
	}
	return states;
}

States captureScriptRandom(const Json& d, bool astral) {
	const float maximum = f32(d, "maximum");
	States states;
	for (const Json& word : field(d, "words").array) {
		const uint32_t w = uint32_t(int64_t(number(word)));
		states.push_back(object({{"value_bits", bits(script::randomValue(maximum, w, astral))}, {"word", integer(int64_t(w))}}));
	}
	return states;
}

// Persistent command bodies (cases_ext_quest_commands.py): the whole observable state.
States captureCommands(const Json& d) {
	FixtureHost host;
	const std::vector<int64_t> ids = supplyUnits(host, field(d, "units"));
	std::map<std::string, SValue> startLocals;
	ExpressionContext c{ids, &startLocals};
	script::Program program;
	program.world = programBody(field(d, "body"), c);
	VM vm(std::move(program), &host);
	vm.questChecks = false;  // the contract stops at compiling the objective list
	supplyVariables(vm, d);
	std::vector<std::string> globals, groups;
	for (const auto& entry : field(d, "globals").object) {
		globals.push_back(entry.first);
		vm.globals[entry.first] = SValue::number(float(number(entry.second)));
	}
	for (const Json& name : field(d, "groups").array) {
		groups.push_back(name.string);
		vm.globals["group_" + name.string] = SValue::groupOf({});
	}
	vm.start();
	const std::shared_ptr<VM::Instance> body = vm.instancesNow().front();
	body->locals = startLocals;
	std::vector<Node> observe;
	ExpressionContext observeContext{ids, &body->locals};
	for (const Json& e : field(d, "observe").array) observe.push_back(makeExpression(e, observeContext));
	std::map<std::string, int> catalog;
	if (const Json* rows = d.get("catalog"))
		for (const Json& row : rows->array) catalog[row.array.at(0).string] = int(number(row.array.at(1)));
	std::vector<std::string> bag;
	for (const Json& item : field(d, "quest_items").array) {
		const auto id = catalog.find(item.string);
		bag.push_back(integer(id == catalog.end() ? -1 : id->second));
	}
	const std::string money = integer(int64_t(number(d, "money")));
	States states;
	for (size_t tick = 0; tick < field(d, "ticks").array.size(); ++tick) {
		vm.tick(script::SleepUnit);
		vm.gsVarList("", false);  // brings the table up to date
		std::vector<std::string> chains;
		for (const auto& [index, chain] : vm.gsTable.buckets) {
			std::vector<std::string> keys;
			for (const std::string& key : chain) keys.push_back(array({jsonText(utf8FromLatin1(key)), bits(vm.vars[key])}));
			chains.push_back(array({integer(int64_t(index)), array(keys)}));
		}
		const std::string gs = object({{"capacity", integer(int64_t(vm.gsTable.capacity))}, {"chains", array(chains)}, {"count", integer(vm.gsTable.count)}});
		std::vector<std::string> levers;
		for (const Json& row : field(d, "units").array) {
			if (const Json* lever = row.get("lever"); lever && lever->isObject()) {
				const play::Lever& l = host.levers.at(ids[size_t(&row - field(d, "units").array.data())]);
				levers.push_back(object({{"enabled", boolean(l.enabled)}, {"state", integer(l.state)}}));
			}
		}
		std::vector<Field> groupValues;
		for (const std::string& name : groups) {
			std::vector<std::string> members;
			for (int64_t id : vm.globals["group_" + name].group)
				members.push_back(integer(std::find(ids.begin(), ids.end(), id) - ids.begin()));
			groupValues.push_back({name, array(members)});
		}
		std::vector<std::string> compiled;
		for (const VM::RecordedQuest& q : vm.quests) {
			if (!q.defined) continue;
			std::vector<std::string> objectives;
			for (const VM::QuestObjective& o : q.objs) {
				const bool numeric = o.kind == "QObjArea" || o.kind == "QObjGetItem";
				objectives.push_back(array({jsonText(o.kind), jsonText(numeric ? "" : o.arg), bits(numeric ? std::strtof(o.arg.c_str(), nullptr) : o.arg2)}));
			}
			compiled.push_back(object({{"objectives", array(objectives)}, {"quest", jsonText(q.id)}}));
		}
		const std::vector<Field> journalFields{Field{"compiled", array(compiled)}, Field{"recording", jsonText(vm.questRecording)}};
		const std::string journal = object(journalFields);
		std::vector<Field> values;
		for (const std::string& name : globals) values.push_back({name, bits(VM::num(vm.globals[name]))});
		std::vector<std::string> observed;
		for (const Node& e : observe) observed.push_back(bits(VM::num(vm.eval(e, *body))));
		states.push_back(object({{"bag", array(bag)}, {"finished", boolean(body->frames.empty())}, {"globals", object(values)}, {"groups", object(groupValues)},
			{"gs", gs}, {"journal", journal}, {"killed", boolean(body->killCalled)},
			{"levers", array(levers)}, {"money", money}, {"observed_bits", array(observed)}}));
	}
	return states;
}

// The scheduler (cases_ext_quest_scheduler.py): the program goes through the parser.
std::string schedulerLiteral(const Json& v) {
	if (v.type == Json::Type::Null) return "NULL";
	if (v.isObject()) {
		if (const Json* g = v.get("global")) return g->string;
		if (const Json* l = v.get("local")) return l->string;
		if (const Json* s = v.get("string")) return "\"" + s->string + "\"";
		std::string args;
		for (const Json& a : field(v, "args").array) args += (args.empty() ? "" : ", ") + schedulerLiteral(a);
		return field(v, "call").string + "( " + args + " )";
	}
	char b[64];
	std::snprintf(b, sizeof b, "%.17g", number(v));
	return b;
}
std::string schedulerBody(const Json& rows) {
	std::string out = "(\n";
	for (const Json& row : rows.array) {
		if (const Json* set = row.get("set")) {
			out += "  " + set->string + " = " + schedulerLiteral(field(row, "value")) + "\n";
			continue;
		}
		std::string args;
		if (const Json* a = row.get("args"))
			for (const Json& arg : a->array) args += (args.empty() ? "" : ", ") + schedulerLiteral(arg);
		out += "  " + field(row, row.has("script") ? "script" : "call").string + "( " + args + " )\n";
	}
	return out + ")";
}

class SchedulerTrace : public VM::Observer {
public:
	std::vector<std::string> trace;
	std::map<const std::vector<Stmt>*, std::string> labels;
	void condition(const VM::Instance& inst, size_t block, size_t index) override {
		trace.push_back("c:" + inst.name + "." + std::to_string(block) + "." + std::to_string(index));
	}
	void fired(const VM::Instance& inst, size_t block) override { trace.push_back("fire:" + inst.name + "." + std::to_string(block)); }
	void thread(const VM::Instance& inst) override {
		if (pending(inst)) trace.push_back("run:" + label(inst));
	}
	static bool pending(const VM::Instance& inst) {
		return !inst.frames.empty() && !(inst.frames.size() == 1 && inst.frames[0].body->empty());
	}
	std::string label(const VM::Instance& inst) const {
		const auto found = labels.find(inst.frames[0].body);
		return found == labels.end() ? "?" : found->second;
	}
};

States captureScheduler(const Json& d) {
	std::string text = "GlobalVars ( ";
	bool first = true;
	for (const auto& entry : field(d, "globals").object) {
		text += (first ? "" : ", ") + entry.first + " : float";
		first = false;
	}
	text += " )\n";
	for (const Json& s : field(d, "scripts").array) {
		std::string params;
		if (const Json* p = s.get("params"))
			for (const Json& row : p->array) params += (params.empty() ? "" : ", ") + row.array.at(0).string + " : " + row.array.at(1).string;
		text += "DeclareScript " + field(s, "name").string + " ( " + params + " )\n";
	}
	for (const Json& s : field(d, "scripts").array) {
		text += "Script " + field(s, "name").string + "\n(\n";
		for (const Json& block : field(s, "blocks").array) {
			std::string conds;
			for (const Json& c : field(block, "conds").array) conds += (conds.empty() ? "" : "\n") + ("    " + schedulerLiteral(c));
			text += "  if\n  (\n" + conds + "\n  )\n  then\n  " + schedulerBody(field(block, "body")) + "\n";
		}
		text += ")\n";
	}
	text += "WorldScript\n" + schedulerBody(field(d, "world")) + "\n";
	script::Program program = script::Program::parse(text);
	if (!program.errors.empty()) throw std::runtime_error("scheduler program did not parse: " + program.errors[0]);
	FixtureHost host;
	VM vm(std::move(program), &host);
	std::vector<std::string> names;
	for (const auto& entry : field(d, "globals").object) {
		names.push_back(entry.first);
		vm.globals[entry.first] = SValue::number(float(number(entry.second)));
	}
	SchedulerTrace observer;
	for (const auto& [name, def] : vm.program().scripts)
		for (size_t b = 0; b < def.blocks.size(); ++b) observer.labels[&def.blocks[b].body] = name + "." + std::to_string(b);
	observer.labels[&vm.program().world] = "World";
	vm.observer = &observer;
	vm.start();
	States states;
	for (const Json& tick : field(d, "ticks").array) {
		observer.trace.clear();
		if (const Json* changes = tick.get("globals"))
			for (const auto& entry : changes->object) vm.globals[entry.first] = SValue::number(float(number(entry.second)));
		if (const Json* event = tick.get("briefing")) {
			vm.globals[field(*event, "flag").string] = SValue::number(2.0f);
			std::vector<SValue> args;
			if (const Json* a = event->get("args"))
				for (const Json& arg : a->array) args.push_back(arg.isObject() ? SValue::string(field(arg, "string").string) : SValue::number(float(number(arg))));
			vm.fireEvent(field(*event, "script").string, args);
		}
		vm.tick(script::SleepUnit);
		std::map<std::string, int> scripts, bodies;
		for (const auto& inst : vm.instancesNow()) {
			if (inst->name != "WorldScript" && !inst->killed) ++scripts[inst->name];
			if (SchedulerTrace::pending(*inst)) ++bodies[observer.label(*inst)];
		}
		std::vector<Field> values, scriptCounts, bodyCounts;
		for (const std::string& name : names) values.push_back({name, bits(VM::num(vm.globals[name]))});
		for (const auto& [name, count] : scripts) scriptCounts.push_back({name, integer(count)});
		for (const auto& [name, count] : bodies) bodyCounts.push_back({name, integer(count)});
		std::vector<std::string> trace;
		for (const std::string& entry : observer.trace) trace.push_back(jsonText(entry));
		states.push_back(object({{"bodies", object(bodyCounts)}, {"fatal", std::string("\"\"")}, {"globals", object(values)}, {"scripts", object(scriptCounts)}, {"trace", array(trace)}}));
	}
	return states;
}

// ---------------------------------------------------------------- dialogue --
States captureTopics(const Json& d) {
	FixtureHost host;
	VM vm(script::Program{}, &host);
	supplyVariables(vm, d);
	const Json& npc = field(d, "npc");
	const std::string name = field(npc, "name").string;
	const Json* idName = npc.get("id_name");
	const int64_t uid = script::nameId(idName ? idName->string : name);
	const Json* texts = d.get("texts");
	const auto textOf = [&](const std::string& key) -> std::string {
		std::string lower = key;
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		const Json* text = texts ? texts->get(lower) : nullptr;
		if (!text) return {};
		std::string out = text->string;
		out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());
		return out;
	};
	const auto pending = talk::pending(vm.gsVarList("b.", true), name, uid, flag(d, "multiplayer"));
	std::vector<talk::TopicRow> rows = talk::visibleTopics(pending, textOf);
	// --raw-topics: the list before the remake's missing-title repair, as the original builds it.
	if (rawTopics) {
		rows.clear();
		for (const talk::Topic& t : pending) rows.push_back({t, textOf("briefing " + t.id)});
	}
	std::vector<std::string> topics, titles;
	for (const talk::TopicRow& row : rows) {
		topics.push_back(jsonText(row.topic.id));
		titles.push_back(jsonText(row.title));
	}
	return {object({{"open", boolean(!rows.empty())}, {"titles", array(titles)}, {"topics", array(topics)}})};
}

States captureZone(const Json& d) {
	FixtureHost host;
	VM vm(script::Program{}, &host);
	supplyVariables(vm, d);
	const std::string zone = field(d, "zone").string;
	std::string lower = zone;
	std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	const std::string key = talk::zoneBriefing(vm.gsVarList("b." + lower, true), zone);
	return {object({{"briefing", jsonText(key.empty() ? "" : key.substr(zone.size() + 3))}, {"started", boolean(!key.empty())}})};
}

// AEIPlayGameMode::RecalcMercBriefings's count, over ei::training::mercBriefings.
States captureMerc(const Json& d) {
	FixtureHost host;
	VM vm(script::Program{}, &host);
	supplyVariables(vm, d);
	const auto var = [&](const std::string& key) {
		const auto found = vm.vars.find(key);
		return found == vm.vars.end() ? 0.0f : found->second;
	};
	std::array<training::MercRoster, 11> mercs{};
	int hired = 0, slot = 0;
	for (const Json& member : field(d, "party").array) {
		std::string name = field(member, "name").string;
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		int merc = -1;
		if (name.rfind("merc", 0) == 0 && name.size() > 4) merc = std::atoi(name.c_str() + 4);
		if (merc >= 1 && merc <= 10) {
			mercs[size_t(merc)].known = mercs[size_t(merc)].here = true;
			hired += var("adeadn" + std::to_string(merc)) >= 1.0f ? 0 : 1;
			continue;
		}
		for (int i = 1; i <= 10; ++i) mercs[size_t(i)].named = mercs[size_t(i)].named || name == training::mercName(i);
		hired += slot > 0 && !flag(member, "dead") && flag(member, "present", true) ? 1 : 0;
		++slot;
	}
	std::map<std::string, float> final;
	for (const auto& [key, value] : training::mercBriefings(field(d, "zone").string, var, mercs, hired)) final[key] = value;
	for (const auto& [key, value] : final)
		if (var(key) != value) setVariable(vm, key, value);
	std::vector<Field> values;
	for (const auto& [key, value] : vm.vars)
		if (value != 0.0f && (key.rfind("b.merc", 0) == 0 || key.rfind("amerc_", 0) == 0)) values.push_back({key, real(value)});
	return {object({{"variables", object(values)}})};
}

// ------------------------------------------------------------- AI decisions --
// The fixture stands in for the Unreal glue around the rules: AEIUnitAI::FearLogic
// and OnAttacked, UEIHostilitySubsystem::CallForHelp and its sound delivery. It
// reads supplied records; the decisions are ei::play's and ei::aiopts'.
struct AiUnit {
	Vec2 pos;
	float z = 0;
	int side = 1;
	bool party = false, dead = false, noticed = false, ranged = false, spell = false;
	int moveClass = 3;
	float wound = 1, help = 10;
	play::Body body;
	play::Suspicion susp;
};

struct AiFixture {
	Mob mob;
	std::vector<AiUnit> units;
	std::vector<play::DelayedSound> sounds;
	int tick = 0;
	play::Tuning saved = play::tuning();
	explicit AiFixture(const Json& d) {
		play::Tuning t = saved;
		if (const Json* c = d.get("config")) {
			t.rangedAttackDist = float(numberOr(*c, "RangedAttackDist", t.rangedAttackDist));
			t.rangedRunDist = float(numberOr(*c, "RangedRunDist", t.rangedRunDist));
			t.damageLevelRunLimit = float(numberOr(*c, "DamageLevelRunLimit", t.damageLevelRunLimit));
			t.callForHelpRadius = float(numberOr(*c, "CallForHelpRadius", t.callForHelpRadius));
			t.callForHelpRadiusDefault = float(numberOr(*c, "CallForHelpRadiusDefault", t.callForHelpRadiusDefault));
		}
		play::setTuning(t);
		if (const Json* rows = d.get("relations"))
			for (const Json& r : rows->array) mob.setRelation(int(number(r.array.at(0))), int(number(r.array.at(1))), int(number(r.array.at(2))));
		for (const Json& row : field(d, "units").array) {
			AiUnit u;
			place(u, field(row, "pos"));
			u.side = int(numberOr(row, "side", 1));
			u.party = flag(row, "party");
			u.dead = flag(row, "dead");
			u.noticed = flag(row, "noticed");
			u.ranged = flag(row, "ranged");
			u.spell = flag(row, "spell0");
			u.moveClass = int(numberOr(row, "move_class", 3));
			u.wound = float(numberOr(row, "wound", 1));
			u.help = float(numberOr(row, "help_radius", 10));
			if (const Json* parts = row.get("parts")) {
				size_t k = 0;
				u.body.empty = parts->array.empty();
				for (const Json& p : parts->array) {
					if (k >= 6) break;
					play::BodyPart& part = u.body.parts[k++];
					part.type = int(number(p, "type"));
					part.state = int(number(p, "state"));
					part.cur = f32(p, "cur");
					part.max = f32(p, "max");
					part.size = float(numberOr(p, "size", 0.2));
					part.lethal = float(numberOr(p, "lethal", 0));
				}
			}
			units.push_back(std::move(u));
		}
	}
	~AiFixture() { play::setTuning(saved); }
	AiFixture(const AiFixture&) = delete;
	AiFixture& operator=(const AiFixture&) = delete;
	static void place(AiUnit& u, const Json& pos) {
		u.pos = {float(number(pos.array.at(0))), float(number(pos.array.at(1)))};
		u.z = pos.array.size() > 2 ? float(number(pos.array[2])) : 0.0f;
	}
	void moves(const Json& step) {
		if (const Json* m = step.get("moves"))
			for (const auto& entry : m->object) place(units.at(size_t(std::atoi(entry.first.c_str()))), entry.second);
	}
	std::vector<play::Listener> listeners() const {
		std::vector<play::Listener> out;
		for (const AiUnit& u : units) {
			play::Listener l;
			l.side = u.side;
			l.pos = {u.pos.x, u.pos.y, u.z};
			l.dead = u.dead;
			l.party = u.party;
			out.push_back(l);
		}
		return out;
	}
	std::function<int(int, int)> relation() const { return [this](int a, int b) { return mob.relation(a, b); }; }
	void suspect(AiUnit& u, Vec2 at, float level, float delta) {
		if (!u.party && !u.dead) play::suspect(u.susp, at, level, delta, tick);  // AEIUnitAI::Suspect
	}
	void callForHelp(int caller, Vec2 at, int threat) {
		play::callForHelp(sounds, listeners(), caller, at, threat, play::helpRadius(units.at(size_t(caller)).help), relation());
	}
	// UEIHostilitySubsystem::Tick's delivery.
	void soundTick() {
		for (const play::DelayedSound& e : play::soundTick(sounds)) {
			AiUnit& u = units.at(size_t(e.unit));
			if (!u.dead) suspect(u, e.at, play::HelpSuspicion, -3.0f);
		}
	}
	std::vector<Field> perception(const AiUnit& u) const {
		if (!u.susp.has) return {{"level", "0"}, {"delta", "0"}, {"point_bits", "[0,0]"}};
		return {{"level", integer(int64_t(play::suspicionLevel(u.susp, tick)))}, {"delta", integer(int64_t(u.susp.delta))},
			{"point_bits", array({bits(u.susp.pos.x), bits(u.susp.pos.y)})}};
	}
};

Vec2 pointOf(const Json& j) { return {float(number(j.array.at(0))), float(number(j.array.at(1)))}; }

States captureSuspicion(const Json& d) {
	AiFixture w(d);
	std::vector<size_t> watched;
	for (size_t i = 0; i < w.units.size(); ++i)
		if (!w.units[i].party && !w.units[i].dead) watched.push_back(i);
	const auto events = [&](const Json& step, const char* when) {
		if (const Json* rows = step.get("events"))
			for (const Json& e : rows->array) {
				const Json* at = e.get("when");
				if ((at ? at->string : std::string("after")) != when) continue;
				const int unit = int(numberOr(e, "unit", 0));
				const std::string kind = field(e, "kind").string;
				if (kind == "suspect") w.suspect(w.units.at(size_t(unit)), pointOf(field(e, "point")), f32(e, "level"), f32(e, "delta"));
				else if (kind == "help") w.callForHelp(unit, pointOf(field(e, "point")), -1);
				else if (kind == "hit") {
					// AEIUnitAI::OnAttacked's hit_hook: a non-friend's spot, or without an attacker its own.
					const Json* by = e.get("by");
					if (by && by->type != Json::Type::Null) {
						const int attacker = int(number(*by));
						if (w.mob.relation(w.units.at(size_t(unit)).side, w.units.at(size_t(attacker)).side) != 0) w.callForHelp(unit, w.units[size_t(attacker)].pos, attacker);
					} else {
						w.callForHelp(unit, w.units.at(size_t(unit)).pos, -1);
					}
				}
			}
	};
	States states;
	for (const Json& tick : field(d, "ticks").array) {
		++w.tick;
		w.moves(tick);
		events(tick, "before");
		std::vector<std::string> rows;
		for (size_t i : watched) {
			std::vector<Field> row = w.perception(w.units[i]);
			std::vector<std::string> pending;
			for (const play::DelayedSound& s : w.sounds)
				if (s.unit == int(i)) pending.push_back(integer(s.ticks));
			row.push_back({"pending", array(pending)});
			rows.push_back(object(row));
		}
		std::vector<Field> state;
		state.push_back({"units", array(rows)});
		states.push_back(object(state));
		events(tick, "after");
		w.soundTick();
	}
	return states;
}

States captureFear(const Json& d) {
	AiFixture w(d);
	AiUnit& u = w.units.at(0);
	const int fearFlag = int(number(d, "flag"));
	play::FearState fear;
	int attacker = -1, attackedTick = -1000;
	std::string current;
	const auto hit = [&](int by) {
		// AEIUnitAI::OnAttacked.
		AiUnit& a = w.units.at(size_t(by));
		if (w.mob.relation(u.side, a.side) != 0) {
			w.callForHelp(0, a.pos, by);
			attacker = by;
			attackedTick = w.tick;
			if (current != "fear") w.suspect(u, a.pos, play::HitSuspicion, -2.0f);
		}
		if (!a.dead && w.mob.relation(u.side, a.side) == 2) a.noticed = true;
	};
	const auto events = [&](const Json& step, const char* when) {
		if (const Json* rows = step.get("events"))
			for (const Json& e : rows->array) {
				const Json* at = e.get("when");
				if ((at ? at->string : std::string("after")) != when) continue;
				if (field(e, "kind").string == "suspect") w.suspect(u, pointOf(field(e, "point")), f32(e, "level"), f32(e, "delta"));
				else hit(int(number(e, "by")));
			}
	};
	States states;
	for (const Json& tick : field(d, "ticks").array) {
		++w.tick;
		w.moves(tick);
		std::vector<Vec2> danger;
		if (const Json* rows = tick.get("danger"))
			for (const Json& p : rows->array) danger.push_back(pointOf(p));
		const Json* cur = tick.get("current");
		current = cur ? cur->string : "calm";
		const Json* walking = tick.get("walking");
		events(tick, "before");
		// NextEnemy: the nearest living hostile of the noticed list.
		int threat = -1;
		float nearest = 0;
		for (size_t i = 1; i < w.units.size(); ++i) {
			const AiUnit& o = w.units[i];
			if (!o.noticed || o.dead || w.mob.relation(u.side, o.side) != 2) continue;
			const float dx = o.pos.x - u.pos.x, dy = o.pos.y - u.pos.y, dist = dx * dx + dy * dy;
			if (threat < 0 || dist < nearest) { threat = int(i); nearest = dist; }
		}
		play::FearInput in;
		in.kiter = play::kites(u.ranged, u.moveClass, u.spell, !u.body.empty && play::legsBlockRunning(u.body), u.wound);
		in.fighting = current == "aggression";
		in.walking = walking && walking->string == "other";
		in.fleeing = walking && walking->string == "fear";
		in.threat = threat >= 0;
		in.pos = u.pos;
		if (threat >= 0) in.threatPos = w.units[size_t(threat)].pos;
		if (attacker >= 0 && w.tick - attackedTick <= 1) {
			const float dx = w.units[size_t(attacker)].pos.x - u.pos.x, dy = w.units[size_t(attacker)].pos.y - u.pos.y;
			in.attackerDist = std::sqrt(dx * dx + dy * dy);
		}
		in.fearOn = current == "fear";
		in.danger = [&danger](Vec2 p) {
			return std::any_of(danger.begin(), danger.end(), [&](const Vec2& q) { return q.x == p.x && q.y == p.y; });
		};
		const bool inDanger = in.danger(in.pos) || (fear.hasDanger && in.danger(fear.danger));
		if (fearFlag == 1 && threat < 0 && !inDanger && fear.r > 0.0f) {
			float bestDist2 = fear.r * fear.r;
			const AiUnit* closest = nullptr;
			for (size_t i = 1; i < w.units.size(); ++i) {
				const AiUnit& o = w.units[i];
				const float dx = o.pos.x - u.pos.x, dy = o.pos.y - u.pos.y;
				const float dist2 = dx * dx + dy * dy;
				if (o.party && !o.dead && o.noticed && dist2 < bestDist2) {
					bestDist2 = dist2;
					closest = &o;
				}
			}
			if (closest) w.suspect(u, closest->pos, play::HitSuspicion, -2.0f);
		}
		in.suspicion = u.susp.has;
		in.suspicionLevel = u.susp.has ? play::suspicionLevel(u.susp, w.tick) : -1e30f;
		in.suspicionPos = u.susp.pos;
		const auto noRoll = [](float lo, float hi) { return (lo + hi) * 0.5f; };
		const auto noRoute = [](Vec2, Vec2&) { return false; };  // the fixture has no navigation grid
		const int priority = play::fearPriority(fear, in, noRoll, noRoute);
		std::vector<Field> state = w.perception(u);
		state.push_back({"decision_priority", integer(priority)});
		state.push_back({"j_bits", bits(fear.j)});
		state.push_back({"r_bits", bits(fear.r)});
		state.push_back({"kept_danger", boolean(fear.hasDanger)});
		states.push_back(object(state));
		events(tick, "after");
	}
	return states;
}

States captureScore(const Json& d) {
	AiFixture w(d);
	const Json& rows = field(d, "units");
	std::vector<aiopts::Candidate> candidates;
	std::vector<aiopts::Caster> casters;
	for (size_t i = 0; i < rows.array.size(); ++i) {
		const Json& row = rows.array[i];
		aiopts::Candidate c;
		c.id = int(i);
		c.pos = w.units[i].pos;
		c.hp = float(numberOr(row, "hp", 10));
		const float maxHp = float(numberOr(row, "max_hp", 10));
		std::vector<float> severed;
		if (const Json* parts = row.get("parts"))
			for (const Json& p : parts->array)
				if (int(number(p, "state")) == 1) severed.push_back(float(numberOr(p, "lethal", 0)));
		c.healMax = aiopts::healingMax(maxHp, severed);
		if (const Json* armour = row.get("armour"))
			for (size_t k = 0; k < 7 && k < armour->array.size(); ++k) c.armour[k] = int(number(armour->array[k]));
		c.walking = flag(row, "walking");
		if (const Json* effects = row.get("effects"))
			for (const Json& e : effects->array) c.effects.push_back("effect" + std::to_string(int(number(e))));
		c.power = float(numberOr(row, "power", 0));
		candidates.push_back(c);
		aiopts::Caster caster;
		caster.pos = c.pos;
		caster.hp = c.hp;
		caster.maxHp = maxHp;
		casters.push_back(caster);
	}
	States states;
	for (const Json& e : field(d, "evals").array) {
		const Json& o = field(e, "option");
		aiopts::Option option;
		option.type = int(number(o, "type"));
		if (const Json* v = o.get("v"))
			for (size_t k = 0; k < 7 && k < v->array.size(); ++k) option.v[k] = int(number(v->array[k]));
		option.n1 = int(numberOr(o, "n1", 0));
		option.range = float(numberOr(o, "range", 0));
		option.radius = float(numberOr(o, "radius", 0));
		option.dur = int(numberOr(o, "dur", 0));
		option.key = "effect" + std::to_string(int(numberOr(o, "effect", 0)));
		std::vector<aiopts::Candidate> list;
		for (const Json& i : field(e, "list").array) list.push_back(candidates.at(size_t(number(i))));
		const int candidate = int(number(e, "candidate"));
		const Json* cur = e.get("cur");
		const bool isCurrent = cur && cur->type != Json::Type::Null && int(number(*cur)) == candidate;
		const float score = aiopts::score(casters.at(size_t(number(e, "caster"))), candidates.at(size_t(candidate)), option, list, isCurrent, f32(e, "threshold"));
		std::vector<Field> state;
		state.push_back({"score_bits", bits(score)});
		states.push_back(object(state));
	}
	return states;
}

// noticed_retention: AEIUnitAI::NoticedTick's drop pass.
States captureRetention(const Json& d) {
	const float reach = campaignai::noticeRadius(f32(d, "sight"), !flag(d, "party"), f32(d, "sight_factor"), f32(d, "visibility"), f32(d, "detect"));
	const float life = f32(d, "life") * f32(d, "life_detect");
	const bool kept = campaignai::keepsNoticed(flag(d, "party"), flag(d, "hostile"), flag(d, "fighting"), f32(d, "distance"), reach, life);
	return {object(std::vector<Field>{{"retained", boolean(kept)}})};
}

// npc_diplomacy: the commands as FEIScriptHost::call runs them over the .mob matrix.
States captureDiplomacy(const Json& d) {
	Mob mob;
	mob.diplomacy.assign(1024, 1);  // the supplied matrix: all neutral, then the listed entries
	if (const Json* rows = d.get("diplomacy"))
		for (const Json& r : rows->array) mob.diplomacy[size_t(number(r.array.at(0))) * 32 + size_t(number(r.array.at(1)))] = int(number(r.array.at(2)));
	std::vector<int> sides;
	for (const Json& row : field(d, "units").array) sides.push_back(int(numberOr(row, "side", 0)));
	const auto unitIndex = [&](const Json& v) { return v.isObject() && v.has("unit") ? int(number(v, "unit")) : -1; };
	States states;
	for (const Json& command : field(d, "commands").array) {
		const std::string name = field(command, "call").string;
		const Json& args = field(command, "args");
		if (name == "SetDiplomacy") {
			mob.setRelation(int(float(number(args.array.at(0)))), int(float(number(args.array.at(1)))), script::diplomacyFromScript(float(number(args.array.at(2)))));
		} else if (name == "SetPlayer") {
			const int u = unitIndex(args.array.at(0));
			if (u >= 0 && u < int(sides.size())) sides[size_t(u)] = int(float(number(args.array.at(1))));
		}  // SetEnemy: neither the port's host nor the remake's VM has it
		std::vector<std::string> relations;
		for (const Json& pair : field(d, "pairs").array)
			relations.push_back(bits(float(script::diplomacyToScript(mob.relation(int(number(pair.array.at(0))), int(number(pair.array.at(1))))))));
		std::vector<std::string> rows;
		for (const Json& index : field(d, "observe").array) {
			const int u = int(number(index));
			const bool present = u >= 0 && u < int(sides.size());
			int64_t enemy = 0;
			if (present)
				for (int side = 0; side < 32; ++side)
					if (mob.relation(sides[size_t(u)], side) == 2) enemy |= int64_t(1) << side;
			rows.push_back(object(std::vector<Field>{{"enemy_bits", integer(enemy)}, {"side", present ? integer(sides[size_t(u)]) : std::string("null")}}));
		}
		states.push_back(object(std::vector<Field>{{"relation_bits", array(relations)}, {"units", array(rows)}}));
	}
	return states;
}

// npc_alarm: UEIHostilitySubsystem::RaiseAlarm and Tick over ei::play::AlarmWorld.
States captureAlarm(const Json& d) {
	play::AlarmWorld world;
	std::vector<play::AlarmUnit> units;
	std::vector<Vec2> positions;
	std::vector<size_t> watched;
	const Json& rows = field(d, "units");
	for (size_t i = 0; i < rows.array.size(); ++i) {
		const Json& row = rows.array[i];
		play::AlarmUnit u;
		u.dead = flag(row, "dead");
		u.party = flag(row, "party");
		u.use = {0};
		u.raise = {0};
		u.cond = {0};
		if (const Json* descriptor = row.get("descriptor")) u.use[0] = int(numberOr(*descriptor, "alarm_use", 0));
		const Json* pos = row.get("pos");
		positions.push_back(pos ? pointOf(*pos) : Vec2{});
		const Json* alert = row.get("alert");
		if (alert) {
			u.raise[0] = int(number(*alert, "raise"));
			u.left = int(number(*alert, "countdown"));
			watched.push_back(i);
		}
		units.push_back(std::move(u));
		if (alert && flag(*alert, "alerted")) world.alert(units, int(i));
	}
	int tick = int(numberOr(d, "tick", 0));
	States states;
	for (const Json& step : field(d, "steps").array) {
		if (const Json* command = step.get("command")) {
			const Json& args = field(*command, "args");
			const Vec2 at = args.array.size() >= 3 ? Vec2{float(number(args.array[1])), float(number(args.array[2]))} : Vec2{};
			// The contract's world has no AI unit list (world.units is empty on the remake's side too).
			std::vector<play::AlarmUnit> none;
			world.invoke(none, int(float(number(args.array.at(0)))), at, true, tick);
		} else {
			world.tick(units, positions, ++tick);
		}
		std::vector<std::string> table;
		for (const Json& query : field(d, "queries").array) {
			const int i = int(number(query));
			const play::Alarm alarm = i >= 0 && i < play::AlarmSlots ? world.alarms[size_t(i)] : play::Alarm{};
			table.push_back(object(std::vector<Field>{{"on_bits", bits(alarm.on ? 1.0f : 0.0f)}, {"time_bits", bits(float(alarm.time))}, {"x_bits", bits(alarm.pos.x)}, {"y_bits", bits(alarm.pos.y)}}));
		}
		std::vector<std::string> countdowns;
		for (size_t i : watched) countdowns.push_back(integer(units[i].left));
		states.push_back(object(std::vector<Field>{{"alarms", array(table)}, {"countdowns", array(countdowns)}}));
	}
	return states;
}

// ---------------------------------------------------------- reach of each kind --
const std::map<std::string, std::string>& unreachableKinds() {
	static const std::map<std::string, std::string> kinds = {
		{"clock", "GameWorld._sample_frame has no counterpart in EIFormats: the port's logic ticks are per actor and subsystem (AEIUnit::Tick, AEIUnitAI::Tick, UEIScriptSubsystem::Tick, UEISpellSubsystem::Tick, UEIHostilitySubsystem::Tick) over UWorld delta seconds"},
		{"village_gate", "UEIBriefingSubsystem::CanTalkTo over AEIUnitAI state; the port has no posted-command record"},
		{"npc_motivation", "FEIScriptHost::call UM*/Guard/Sentry/Idle/Follow (EIScriptSubsystem.cpp) over AEIUnitAI::Configure, ScriptCalm and Motivations"},
		{"npc_ai_motivation", "AEIUnitAI::Think (EIUnitAI.cpp) arbitrating FearTick, the suspicion walk and CalmTick"},
		{"perception_group", "FEIScriptHost::Noticed and FEIScriptHost::PlayerVisible (EIScriptSubsystem.cpp) over AEIUnitAI::NoticedUnits, SensesNow and UAIPerceptionComponent"},
		{"perception_ticks", "AEIUnitAI::NoticedTick, AEIUnitAI::SensesNow (EIUnitAI.cpp)"},
		{"perception_candidates", "AEIUnitAI::NoticedTick candidate refresh (EIUnitAI.cpp) over TActorIterator"},
		{"dialogue_complete", "UEIBriefingSubsystem::Complete and GiveRewards (EIBriefings.cpp), AEIPlayGameMode::MercBriefingDone, AEIPlayGameState::Money"},
		{"quest_cmd_items", "FEIScriptHost::call GiveQuestItem/EraseQuestItem/GiveMoney (EIScriptSubsystem.cpp) over AEIPlayGameState::Bag"},
	};
	return kinds;
}

std::string reasonNotReachable(const std::string& kind, const Json& d) {
	const auto& kinds = unreachableKinds();
	const auto found = kinds.find(kind);
	if (found != kinds.end()) return found->second;
	if (kind == "interaction_reach" && field(d, "kind").string == "lever")
		return "AEIUnitAI::UseReachTo (EIUnitAI.cpp) in centimetres over AEILever::UseRadius";
	return {};
}

States capture(const std::string& kind, const Json& d, bool astral) {
	if (kind == "attack") return captureAttack(d, false);
	if (kind == "attack_chance") return captureAttack(d, true);
	if (kind == "body_health") return captureBody(d);
	if (kind == "effect_lifetime") return captureEffects(d);
	if (kind == "cast_rank") return captureRank(d);
	if (kind == "sight_factor") return captureSight(d);
	if (kind == "darkness") return captureDarkness(d);
	if (kind == "eye_height") return captureEye(d);
	if (kind == "interaction_reach") return captureReach(d);
	if (kind == "faction_relation") return captureRelations(d);
	if (kind == "path_refine") return capturePathRefine(d);
	if (kind == "script_random") return captureScriptRandom(d, astral);
	if (kind == "quest_predicate" || kind == "quest_query") return captureQuestPredicate(d);
	if (kind == "quest_trigger") return captureQuestTrigger(d);
	if (kind == "quest_program") return captureQuestProgram(d);
	if (kind == "quest_cmd_gsvar" || kind == "quest_cmd_groups" || kind == "quest_cmd_levers" || kind == "quest_cmd_journal") return captureCommands(d);
	if (kind == "quest_scheduler") return captureScheduler(d);
	if (kind == "noticed_retention") return captureRetention(d);
	if (kind == "npc_diplomacy") return captureDiplomacy(d);
	if (kind == "npc_alarm") return captureAlarm(d);
	if (kind == "npc_ai_fear") return captureFear(d);
	if (kind == "npc_ai_suspicion") return captureSuspicion(d);
	if (kind == "npc_ai_target_score") return captureScore(d);
	if (kind == "dialogue_topics") return captureTopics(d);
	if (kind == "dialogue_zone") return captureZone(d);
	if (kind == "dialogue_merc") return captureMerc(d);
	throw std::runtime_error("no adapter for kind " + kind);
}

int run(int argc, char** argv) {
	std::string inputPath, outputPath;
	bool classify = false;
	for (int i = 1; i < argc; ++i) {
		const std::string a = argv[i];
		if (a == "--classify") classify = true;
		else if (a == "--raw-topics") rawTopics = true;
		else if (a == "--inputs" && i + 1 < argc) inputPath = argv[++i];
		else if (a == "--output" && i + 1 < argc) outputPath = argv[++i];
		else throw std::runtime_error("usage: eiparity [--classify] --inputs FILE --output FILE");
	}
	if (inputPath.empty() || outputPath.empty()) throw std::runtime_error("usage: eiparity [--classify] --inputs FILE --output FILE");
	const std::string raw = readFile(inputPath);
	Json inputs;
	if (!modjson::parse(raw, inputs, 96)) throw std::runtime_error("invalid JSON in " + inputPath);
	if (number(inputs, "schema") != 1) throw std::runtime_error("unsupported input schema");
	const bool astral = field(field(inputs, "reference"), "campaign").string == "lost_in_astral";
	astralInputs = astral;
	std::vector<std::string> rows;
	for (const Json& row : field(inputs, "scenarios").array) {
		const std::string id = field(row, "id").string, kind = field(row, "kind").string;
		const Json& d = field(row, "inputs");
		const std::string reason = reasonNotReachable(kind, d);
		if (classify) {
			rows.push_back(object({{"id", jsonText(id)}, {"not_reachable", reason.empty() ? "null" : jsonText(reason)}}));
			continue;
		}
		if (!reason.empty()) throw std::runtime_error(id + " is not reachable; classify first");
		States states;
		try {
			states = capture(kind, d, astral);
		} catch (const std::exception& e) {
			throw std::runtime_error(id + ": " + e.what());
		}
		std::vector<std::string> steps;
		for (size_t i = 0; i < states.size(); ++i) steps.push_back(object({{"state", states[i]}, {"step", integer(int64_t(i))}}));
		rows.push_back(object({{"id", jsonText(id)}, {"steps", array(steps)}}));
	}
	const std::string text = object({{"input_sha256", jsonText(codec::sha256Hex(raw))}, {"role", jsonText(classify ? "classification" : "unreal")},
		{"scenarios", array(rows)}, {"schema", "1"}});
	std::ofstream out(outputPath, std::ios::binary);
	out << text << "\n";
	if (!out.good()) throw std::runtime_error("cannot write " + outputPath);
	return 0;
}
}  // namespace

int main(int argc, char** argv) {
	try {
		return run(argc, argv);
	} catch (const std::exception& e) {
		std::fprintf(stderr, "eiparity: %s\n", e.what());
		return 2;
	}
}
