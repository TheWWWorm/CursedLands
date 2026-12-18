// See EIFormats_godotimport.h. Each function names the GDScript writer it reads
// (game/campaign_state.gd unless said otherwise).
#include "EIFormats_godotimport.h"

#include "EIFormats.h"
#include "EIFormats_camp.h"
#include "EIFormats_campgrants.h"
#include "EIFormats_training.h"
#include "EIFormats_mobimport.h"
#include "EIFormats_progression.h"
#include "EIFormats_rule_profiles.h"
#include "EIFormats_script_identity.h"
#include "EIFormats_script_world_fx.h"
#include "EIFormats_tame.h"
#include "EIScript.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace ei::godotimport {
namespace {
using godotvariant::Type;
constexpr float Tick = 0.055f;
// A positive legacy remaining time (seconds) as whole ticks: a near-integral count as it is, else rounded up.
int legacyEffectTicks(float left) {
	const double seconds = double(left), ticks = seconds / double(Tick);
	if (ticks >= double(std::numeric_limits<int>::max())) return std::numeric_limits<int>::max();
	const double n = std::round(ticks);
	if (std::fabs(seconds - n * double(Tick)) <= std::max(0.0000001, std::fabs(seconds) * 0.000000000001)) return std::max(1, int(n));
	return std::max(1, int(std::ceil(ticks)));
}
constexpr float RadToDeg = 57.29577951308232f;
constexpr int MaxZoneUnits = 200000;

float f(const Value* v, float fallback = 0.0f) {
	if (!v) return fallback;
	const double d = v->num(fallback);
	return std::isfinite(d) ? float(d) : fallback;
}
int i32(const Value* v, int fallback = 0) {
	if (!v) return fallback;
	const int64_t n = v->integer(fallback);
	return n >= INT32_MIN && n <= INT32_MAX ? int(n) : fallback;
}
bool flag(const Value* v, bool fallback = false) { return v ? v->flag(fallback) : fallback; }
std::string str(const Value* v, const std::string& fallback = {}) { return v && v->isString() ? v->s : fallback; }
bool finite2(const Value* v) { return v && v->nums.size() >= 2 && std::isfinite(v->nums[0]) && std::isfinite(v->nums[1]); }
// levers.gd export_row: ordinary motion stores a fractional elapsed tick.
// Fast motion stores whole logic ticks, and the row's figure pose already
// includes its render fraction. Resume from that pose over the ticks left.
LeverMotion leverMotion(const Value* row, float pose) {
	if (!row || !row->isDict() || !std::isfinite(pose)) return {};
	const auto number = [&](const char* key) {
		const Value* value = row->find(std::string_view(key));
		return value && value->isNum() ? value->num() : std::numeric_limits<double>::quiet_NaN();
	};
	const auto endpoint = [](double x) { return x >= 0 && x <= 1; };
	if (number("v") != 1) return {};
	const double from = number("from"), target = number("target"), elapsed = number("elapsed");
	if (!endpoint(target)) return {};
	if (str(row->find(std::string_view("kind"))) == "ordinary") {
		const double ticks = number("ticks");
		if (!std::isfinite(float(from)) || !std::isfinite(float(ticks)) || float(ticks) <= 0
			|| !(elapsed >= 0 && float(elapsed) < float(ticks) + 1.0f)) return {};
		return {LeverMotion::Ordinary, float(from), float(target), float(ticks), float(elapsed), float(target), 0};
	}
	const double seq = number("seq"), total = number("total"), physical = number("physical");
	if (number("stage") != 0 || !(seq >= 1 && seq <= INT32_MAX && std::floor(seq) == seq)
		|| !(total > 0 && total <= progression::FastDropTicks && std::floor(total) == total)
		|| !(elapsed >= 0 && elapsed < total && std::floor(elapsed) == elapsed)
		|| !endpoint(from) || !endpoint(pose) || !endpoint(physical) || (target == 0 && physical == 0)) return {};
	const int left = int(total - elapsed);
	return {LeverMotion::Fast, pose, float(target), float(left), 0, float(physical), left};
}

std::vector<std::string> strings(const Value* v) {
	std::vector<std::string> out;
	if (v && v->isList())
		for (const Value& x : v->items)
			if (x.isString()) out.push_back(x.s);
	return out;
}
std::vector<int> ints(const Value* v) {
	std::vector<int> out;
	if (v && v->isList())
		for (const Value& x : v->items) out.push_back(i32(&x));
	return out;
}
// A dictionary key as Godot wrote it, a number or its text.
bool keyId(const Value& k, int64_t& out) {
	if (k.type == Type::Int) { out = k.i; return true; }
	if (k.isString() && !k.s.empty()) {
		char* end = nullptr;
		const long long n = std::strtoll(k.s.c_str(), &end, 10);
		if (end && *end == 0) { out = n; return true; }
	}
	return false;
}
std::vector<std::pair<std::string, int>> bagOf(const Value* items) {
	std::vector<std::pair<std::string, int>> out;
	if (!items || !items->isList()) return out;
	for (const Value& x : items->items) {
		if (!x.isString()) continue;
		auto hit = std::find_if(out.begin(), out.end(), [&x](const auto& p) { return p.first == x.s; });
		if (hit != out.end()) ++hit->second;
		else out.emplace_back(x.s, 1);
	}
	return out;
}
void addQuestItems(std::vector<std::pair<std::string, int>>& bag, const Value* items) {
	if (!items || !items->isDict()) return;
	for (const auto& [k, v] : items->entries)
		if (k.isString()) {
			auto hit = std::find_if(bag.begin(), bag.end(), [&k](const auto& p) { return p.first == k.s; });
			if (hit == bag.end()) bag.emplace_back(k.s, std::max(1, i32(&v, 1)));
		}
}

// The party's order in the Unreal save, and who stands where in it.
struct PartyIndex {
	int heroes = 0;
	std::map<int, int> mercs;          // merc number -> party index
	std::map<std::string, int> pets;   // pet id -> party index
	std::map<std::string, int> heroNames;
};

class Mapper {
public:
	Mapper(const Value& save, Context& context, Result& result) : save_(save), ctx_(context), out_(result), a_(result.archive) {}
	void run();

private:
	bool refuse(Refusal r, std::string detail = {}) {
		if (out_.refusal == Refusal::None) { out_.refusal = r; out_.detail = std::move(detail); }
		return false;
	}
	void note(const std::string& text) {
		if (std::find(out_.notes.begin(), out_.notes.end(), text) == out_.notes.end()) out_.notes.push_back(text);
	}
	bool checks();
	void rules();
	void clock();
	void varsAndBags();
	bool party();
	Unit heroRecord(const Value& h, bool roster, const std::string& party);
	void bodyInto(Unit& u, const Value* body, const std::string& zone);
	void gearInto(Unit& u, const Value& h);
	void trainingInto(Unit& u, const Value& h);
	void campChoiceInto(Unit& u, const Value& h, const Character& c);
	void parties();
	void pets();
	void simple();
	bool zones();
	bool zone(const std::string& id, const Value& z, Zone& out);
	bool buildIndex(const std::string& zoneId, const Value* z, std::vector<MobUnit>& out, Zone& zone);
	void threads(const Value& vm, Zone& out);
	void storyOrders(const Value* orders, Zone& out);
	int64_t storyActor(const Value* ref);
	void spells(const Value* lasting, Zone& out);
	ScriptValue value(const Value& v);
	int64_t object(const Value& v);
	int64_t heroObject(const Value* key);
	int64_t actorObject(const Value* ref);
	void refInto(const Value* ref, int& party, int& spawn);
	void uidRefInto(const Value* pair, int& party, int& spawn);

	const Value& save_;
	Context& ctx_;
	Result& out_;
	Archive& a_;
	PartyIndex index_;
	float frozen_ = 0;
	std::map<int64_t, int> spawnOf_;  // the zone being mapped: nid -> index
};

bool Mapper::checks() {
	if (!save_.isDict()) return refuse(Refusal::NotASave);
	const Value* version = save_.find("version");
	const int v = version ? i32(version, 1) : 1;
	if (v > 2) return refuse(Refusal::FromNewerGame, std::to_string(v));
	if (v < 1) return refuse(Refusal::NotASave);
	const Value* heroes = save_.find("heroes");
	if (!heroes || !heroes->isDict()) return refuse(Refusal::NotASave);
	const Value* id = save_.find("campaign_id");
	const std::string campaign = id ? str(id) : (v == 1 ? std::string("cursed_lands") : std::string());
	if (campaign != ctx_.campaignId()) return refuse(Refusal::WrongCampaign, campaign);
	a_.campaignId = campaign;
	const Value* config = save_.find("mod_config");
	if (config && config->isDict() && !config->entries.empty()) {
		if (flag(config->find("sandbox"))) return refuse(Refusal::Sandbox);
		if (const Value* packages = config->find("packages"); packages && packages->isList()) {
			std::string required;
			for (const Value& p : packages->items)
				if (p.isDict() && flag(p.find("gameplay"), true))
					required += (required.empty() ? "" : ", ") + str(p.find("id"), "?") + " " + str(p.find("version"), "?");
				else if (p.isDict())
					note("Interface-only mod package dropped: " + str(p.find("id"), "?"));
			if (!required.empty()) return refuse(Refusal::RequiredMods, required);
		}
		if (const Value* c = config->find("campaign"); c && c->isString() && c->s != campaign) return refuse(Refusal::WrongCampaign, c->s);
	}
	return true;
}

// mod_config.rules (ModStore._profile_snapshot): the eight rules this port has become the run's
// snapshot, under the default profile; the rest (co-op rules, unit_fog, auto_exit, mechanism_motion,
// distant_ai) have no such setting per run.
void Mapper::rules() {
	const Value* config = save_.find("mod_config");
	const Value* rules = config ? config->find("rules") : nullptr;
	if (!rules || !rules->isDict()) return;
	ruleprofiles::Snapshot s;
	s.campaign = a_.campaignId;
	s.profile = "default";
	s.rules = ruleprofiles::defaults();
	for (auto& [key, value] : s.rules)
		if (const Value* v = rules->find(key)) {
			const auto* option = options::find(key);
			const int n = i32(v, value);
			if (option && n >= 0 && n < option->max) value = n;
			else note("Rule out of range, default kept: " + key);
		}
	if (ruleprofiles::valid(s)) a_.rulesSnapshot = ruleprofiles::encode(s);
	a_.difficulty = s.rules.count("difficulty") ? s.rules.at("difficulty") : -1;
}

// world_time, day, campaign_time (a null in old saves: day and hour), play_clock, god_modes.
void Mapper::clock() {
	a_.worldHour = f(save_.find("world_time"), 6.0f);
	const Value* elapsed = save_.find("campaign_time");
	if (elapsed && elapsed->isNum()) a_.gameHours = elapsed->num();
	else a_.gameHours = double(i32(save_.find("day"), 1) - 1) * 24.0 + double(a_.worldHour);
	if (const Value* clock = save_.find("play_clock"); clock && clock->isDict()) {
		const int rate = std::clamp(i32(clock->find("speed")), 0, 1);
		a_.fieldSpeed = std::clamp(i32(clock->find("field_speed"), rate), 0, 1);
		a_.clockPaused = flag(clock->find("paused"));
	}
	if (const Value* gods = save_.find("god_modes"); gods && gods->isDict())
		if (const Value* mine = gods->find(int64_t(0))) a_.godMode = i32(mine);
}

// vars ("<player>:<key>"), load_from's "constr" repair, items, quest_items and the quest bags.
void Mapper::varsAndBags() {
	bool otherPlayers = false;
	if (const Value* vars = save_.find("vars"); vars && vars->isDict())
		for (const auto& [k, v] : vars->entries) {
			if (!k.isString() || !v.isNum()) continue;
			const size_t colon = k.s.find(':');
			if (colon == std::string::npos) continue;
			if (k.s.compare(0, colon, "0") != 0) { otherPlayers = true; continue; }
			std::string key = k.s.substr(colon + 1);
			float value = float(v.num());
			// CampaignState.load_from: an older build marked "b.<npc>.constr*" told.
			if (key.rfind("b.", 0) == 0) {
				const size_t second = key.find('.', 2);
				if (second != std::string::npos && key.compare(second + 1, 6, "constr") == 0 && std::fabs(value - 2.0f) < 1e-5f) value = 1.0f;
			}
			a_.vars.emplace_back(std::move(key), value);
		}
	if (otherPlayers) note("Other co-op players' own variables were dropped.");
	a_.money = i32(save_.find("money"));
	a_.bag = bagOf(save_.find("items"));
	addQuestItems(a_.bag, save_.find("quest_items"));
	a_.questParty = str(save_.find("quest_party"), str(save_.find("current_party")));
	if (const Value* bags = save_.find("party_quest_items"); bags && bags->isDict())
		for (const auto& [k, v] : bags->entries) {
			if (!k.isString() || !v.isDict()) continue;
			std::vector<std::pair<std::string, int>> bag;
			addQuestItems(bag, &v);
			a_.partyQuestItems.emplace_back(k.s, std::move(bag));
		}
	else {
		// load_from: an older save's live items are the current party's.
		std::vector<std::pair<std::string, int>> bag;
		addQuestItems(bag, save_.find("quest_items"));
		a_.partyQuestItems.emplace_back(a_.questParty, std::move(bag));
	}
	a_.currentParty = str(save_.find("current_party"));
}

// CampaignState.body_state: parts, magic, mana, gait, phase, tame_*, peace, hate, npc_character.
void Mapper::bodyInto(Unit& u, const Value* body, const std::string& zone) {
	if (!body || !body->isDict()) return;
	if (const Value* parts = body->find("parts"); parts && parts->isList() && parts->size() == 6) {
		for (const Value& p : parts->items) {
			// Signed, as Godot and the original keep a disabled limb's health: healing adds to it
			// before the threshold check (port audit AUD-d48e12a). Only the top is capped.
			u.partFractions.push_back(std::min(f(p.at(0), 1.0f), 1.0f));
			u.partStates.push_back(i32(p.at(1), 3));
		}
	}
	if (const Value* mana = body->find("mana")) u.mana = f(mana, u.mana);
	if (const Value* gait = body->find("gait")) u.gait = std::clamp(i32(gait, 2), 0, 3);
	if (const Value* magic = body->find("magic"); magic && magic->isList()) {
		for (const Value& m : magic->items) {
			if (!m.isList() || m.size() < 3) continue;
			Effect e;
			e.name = str(m.at(0));
			if (e.name.empty()) continue;
			const Value* b = m.at(2);
			const float left = f(m.at(1));
			const Value* counted = b ? b->find("_effect_ticks") : nullptr;
			// AUD-c8400f1: an exact counter is kept as saved, signed (campaign_state.gd restores it before the next
			// update); only a time-derived one with nothing left is dropped.
			const bool exact = counted && counted->type == Type::Int;
			// AUD-f227646: an older save's seconds left. unit.gd legacy_effect_ticks takes a near-integral count; any other
			// deadline lasts until its time passes (campaign_state.gd until = now + left), which is every tick it covers,
			// so a remainder rounds up (before: to the nearest tick, so under half a tick dropped the effect).
			if (!exact && !(std::isfinite(left) && left > 0.0f)) continue;
			e.ticks = exact ? i32(counted) : legacyEffectTicks(left);
			if (b && b->isDict()) {
				e.dmgMul = f(b->find("dmg_mul"), 1.0f);
				e.hpMul = f(b->find("hp_mul"), 1.0f);
				e.actionsAdd = f(b->find("actions_add"));
				e.regenMul = f(b->find("regen_mul"), 1.0f);
				e.armor = f(b->find("armor"));
				e.resist = str(b->find("resist"));
				e.noCast = flag(b->find("no_cast"));
				if (const Value* sense = b->find("sense"); sense && sense->isList()) { e.sense = i32(sense->at(0), -1); e.senseAdd = f(sense->at(1)); }
				if (const Value* detect = b->find("detect"); detect && detect->isList()) { e.detect = i32(detect->at(0), -1); e.detectAdd = f(detect->at(1)); }
			}
			if (m.size() > 4 && f(m.at(3), -1.0f) >= 0.0f) { e.k = f(m.at(3)); e.code = str(m.at(4)); }
			u.effects.push_back(std::move(e));
		}
	}
	if (const Value* phase = body->find("phase"); phase && phase->isDict()) {
		u.phaseZone = str(phase->find("zone"));
		u.phaseLock = f(phase->find("lock"));
		u.phaseCooldown = f(phase->find("cooldown"));
		const std::string action = str(phase->find("action"));
		u.phaseKind = uint8_t(action == "attack" ? 1 : action == "cast" ? 2 : action == "anim" ? 4 : 0);
		refInto(phase->find("cast_target"), u.phaseCastParty, u.phaseCastSpawn);
		u.phaseCastLeft = f(phase->find("cast_left"));
		// _pending_hit {t, target, roll, reach2}: a blow already swung lands.
		if (const Value* hit = phase->find("hit"); hit && hit->isDict() && hit->find("t")) {
			u.phaseBlowIn = f(hit->find("t"));
			refInto(hit->find("target"), u.phaseBlowParty, u.phaseBlowSpawn);
			u.phaseBlowReach2 = f(hit->find("reach2"), -1.0f);
			const Value* roll = hit->find("roll");
			u.phaseBlowLands = roll && roll->isDict() ? flag(roll->find("hit"), true) : true;
			u.phaseBlowBackstab = roll && roll->isDict() && flag(roll->find("backstab"));
			u.phaseBlowAim = roll && roll->isDict() ? i32(roll->find("aim"), -1) : -1;
		}
	}
	u.tameStage = i32(body->find("tame_stage"));
	u.tameSide = i32(body->find("tame_faction"), -1);
	u.tameOriginalSide = i32(body->find("tame_original_faction"), -1);
	u.peaceSides = ints(body->find("peace"));
	if (const Value* hate = body->find("hate"); hate && hate->isDict() && str(hate->find("zone")) == zone) u.hostility = ints(hate->find("factions"));
	if (const Value* npc = body->find("npc_character"); npc && npc->isDict()) {
		trainingInto(u, *npc);
		gearInto(u, *npc);
		if (const Value* c = npc->find("complexion"); c && c->nums.size() >= 3)
			for (int k = 0; k < 3; ++k) u.build[k] = float(c->nums[size_t(k)]);
		u.recomputePools = true;
		if (const Value* name = npc->find("name"); name && name->isString()) u.displayName = name->s;
	}
}

// exp, exp_total, exp_debt, skills (Skills.LIST), perks, spells; str, dex and int are absolute in
// Godot and grants over the npcs row here.
void Mapper::trainingInto(Unit& u, const Value& h) {
	u.experience = f(h.find("exp"));
	u.totalExperience = f(h.find("exp_total"), u.experience);
	u.experienceDebt = f(h.find("exp_debt"));
	u.skills.assign(play::SkillCount, 0);
	if (const Value* skills = h.find("skills"); skills && skills->isDict())
		for (int k = 0; k < play::SkillCount; ++k) u.skills[size_t(k)] = i32(skills->find(play::SkillList[k]));
	u.trainedPerks = strings(h.find("perks"));
	// training_refund.gd prepare (AUD-4ae3f87): a version-2 record keeps its credit; an older or missing one prices
	// the ranks' acquisition order.
	{
		double stored = 0;
		bool valid = false;
		if (const Value* r = h.find("training_refund"); r && r->isDict())
			if (const Value* v = r->find("version"); v && v->isNum() && v->num() == 2.0)
				if (const Value* c = r->find("credit"); c && c->isNum()) {
					stored = c->num();
					valid = true;
				}
		u.refundCredit = ctx_.refundCredit(u.trainedPerks, valid ? &stored : nullptr);
	}
	u.spells = strings(h.find("spells"));
	u.hasSpells = true;
	const Character c = ctx_.character(str(h.find("prototype")));
	if (c.npc) {
		u.grants = {int(std::lround(f(h.find("str"), c.str) - c.str)), int(std::lround(f(h.find("dex"), c.dex) - c.dex)), int(std::lround(f(h.find("int"), c.intel) - c.intel))};
	} else {
		u.grants = {0, 0, 0};
		if (h.find("str")) note("A character without an npcs row keeps its prototype's attributes: " + str(h.find("prototype")));
	}
	campChoiceInto(u, h, c);
}

// camp_grants.gd lia_camp_choice {branch, role, effects, xp?}: the LiA clerk's receipt (AUD-c4f7d0d). A receipt
// without "xp" comes from a build that raised the clerk's skills without their price: repair_xp adds each skill
// effect's span cost from the npcs row's starting level to the lifetime experience once, as Godot's load does.
void Mapper::campChoiceInto(Unit& u, const Value& h, const Character& c) {
	const Value* choice = h.find("lia_camp_choice");
	if (!choice || !choice->isDict()) return;
	const std::string branch = str(choice->find("branch")), role = str(choice->find("role"));
	std::string text = branch + "|" + role + "|";
	const std::vector<std::string> effects = strings(choice->find("effects"));
	for (size_t i = 0; i < effects.size(); ++i) text += (i ? "," : "") + effects[i];
	const Value* xp = choice->find("xp");
	if (xp) {
		const std::vector<std::string> paid = strings(xp);
		text += "|";
		for (size_t i = 0; i < paid.size(); ++i) text += (i ? "," : "") + paid[i];
	}
	campgrants::Receipt r = campgrants::sanitize(text);
	if (r.empty()) {
		note("A Lost in Astral camp receipt this version cannot read was dropped.");
		return;
	}
	if (!xp) {
		r.xp.clear();
		for (const std::string& e : r.effects) {
			if (campgrants::attribute(e)) continue;
			int from = 0;
			for (int k = 0; k < play::SkillCount; ++k)
				if (e == play::SkillList[k] && size_t(k) < c.skills.size()) from = c.skills[size_t(k)];
			u.totalExperience = float(double(u.totalExperience) + training::spanCost(from, from + campgrants::amount(r.role, r.branch, e)));
			r.xp.push_back(e);
		}
	}
	u.campChoice = campgrants::encode(r);
}

// armors / weapons ("<id>@<lost>~<spent>"; here plain ids and a wear list), weapon_slots, quick.
void Mapper::gearInto(Unit& u, const Value& h) {
	const auto split = [this](const Value* list, std::vector<std::string>& ids, std::vector<float>& wear) {
		for (const std::string& item : strings(list)) {
			ids.push_back(camp::unworn(item));
			wear.push_back(camp::wearOf(item));
			if (item.find('~') != std::string::npos) note("A worn item's spent charge is refilled.");
		}
	};
	split(h.find("armors"), u.armors, u.armorWear);
	split(h.find("weapons"), u.weapons, u.weaponWear);
	for (const std::string& slot : strings(h.find("weapon_slots"))) u.weaponSlots.push_back(camp::unworn(slot));
	u.quickItems = strings(h.find("quick"));
	u.items = true;
	u.gear = true;
}

// A hero record (ensure_hero, add_party_unit, npc_character, store_party_positions).
Unit Mapper::heroRecord(const Value& h, bool roster, const std::string& zone) {
	Unit u;
	u.prototype = str(h.find("prototype"));
	u.displayName = str(h.find("name"));
	u.mobName = str(h.find("guest_unit_name"), str(h.find("unit_name"), u.displayName));
	u.roster = roster;
	u.side = 0;
	const Character c = ctx_.character(u.prototype);
	u.lookTemplate = c.figure;
	for (int k = 0; k < 3; ++k) { u.lookComplexion[k] = c.complexion[k]; u.build[k] = c.complexion[k]; }
	if (const Value* look = h.find("complexion"); look && look->nums.size() >= 3)
		for (int k = 0; k < 3; ++k) { u.lookComplexion[k] = float(look->nums[size_t(k)]); u.build[k] = u.lookComplexion[k]; }
	trainingInto(u, h);
	gearInto(u, h);
	u.recomputePools = true;
	u.hp = f(h.find("hp"));
	u.mana = f(h.find("mana"));
	u.aggressive = flag(h.find("aggressive"), true);
	if (const Value* pos = h.find("pos"); finite2(pos)) {
		u.x = float(pos->nums[0]);
		u.y = float(pos->nums[1]);
		u.yaw = -f(h.find("facing")) * RadToDeg;
	} else {
		u.noPosition = true;
	}
	u.gait = std::clamp(i32(h.find("gait"), 2), 0, 3);
	bodyInto(u, h.find("body"), zone);
	u.running = u.gait == 3;
	u.dead = flag(h.find("dead"));
	if (u.dead) {
		u.hp = 0;
		if (const Value* pool = h.find("blood_pool"); pool && pool->isDict() && !flag(pool->find("sent"))) u.poolLeft = f(pool->find("left"), -1.0f);
	} else if (u.hp <= 0 && u.partFractions.empty()) {
		u.hp = -1;  // ensure_hero's -1: full
	}
	if (const Value* character = h.find("travel_waiting"); character && flag(character)) { u.travelWaiting = true; u.travelWaitingZone = str(h.find("travel_waiting_zone")); }
	return u;
}

bool Mapper::party() {
	const Value* heroes = save_.find("heroes");
	const Value* mine = heroes ? heroes->find(int64_t(0)) : nullptr;
	if (!mine || !mine->isList() || mine->items.empty() || !mine->items[0].isDict()) return refuse(Refusal::NoParty);
	if (heroes->entries.size() > 1) note("Other co-op players' heroes stay behind: only the host's party is imported.");
	if (const Value* coop = save_.find("coop"); coop && coop->isDict() && (coop->find("host") || coop->find("applied"))) note("Co-op progress credit for joining players was dropped.");
	const std::string zone = str(save_.find("current_zone"));
	int k = 0;
	for (const Value& h : mine->items) {
		if (!h.isDict()) return refuse(Refusal::NoParty);
		const std::string prototype = str(h.find("prototype"));
		if (!ctx_.character(prototype).found) return refuse(Refusal::UnknownPrototype, prototype);
		const std::string unit = str(h.find("unit_name"));
		// The port's default hero is always "Human Hero"; any other first member, and every later one,
		// is deployed from its own record.
		const bool main = k == 0 && prototype == "Human Hero";
		Unit u = heroRecord(h, !main, zone);
		if (!main && u.mobName.empty()) u.mobName = unit.empty() ? prototype : unit;
		if (const Value* cap = h.find("quick"); cap && cap->isList() && cap->size() > 4) {
			// cap_belts: entries past the belt's four go to the bag.
			for (size_t j = 4; j < u.quickItems.size(); ++j) a_.bag.emplace_back(u.quickItems[j], 1);
			u.quickItems.resize(4);
		}
		index_.heroNames[u.mobName] = k;
		a_.party.push_back(std::move(u));
		++k;
	}
	index_.heroes = k;
	if (const Value* mercs = save_.find("mercs"); mercs && mercs->isDict()) {
		for (const auto& [key, m] : mercs->entries) {
			int64_t n = 0;
			if (!keyId(key, n) || !m.isDict()) continue;
			if (!ctx_.character(str(m.find("prototype"))).found) return refuse(Refusal::UnknownPrototype, str(m.find("prototype")));
			if (i32(m.find("controller")) != 0) { note("A mercenary under another co-op player stays behind."); continue; }
			const std::string owner = str(m.find("party"));
			if (owner != a_.currentParty) continue;  // parties() files it with its own party
			Unit u = heroRecord(m, false, zone);
			u.merc = int(n);
			u.mobName = "merc" + std::to_string(n);
			u.villageSide = i32(m.find("village_faction"), 0);
			index_.mercs[int(n)] = int(a_.party.size());
			a_.party.push_back(std::move(u));
		}
	}
	if (const Value* dismissed = save_.find("dismissed_mercs"); dismissed && dismissed->isDict()) {
		for (const auto& [key, m] : dismissed->entries) {
			int64_t n = 0;
			if (!keyId(key, n) || !m.isDict() || !ctx_.character(str(m.find("prototype"))).found) continue;
			Unit u = heroRecord(m, false, zone);
			u.merc = int(n);
			u.mobName = "merc" + std::to_string(n);
			u.dismissedMerc = true;
			u.noPosition = true;
			a_.party.push_back(std::move(u));
		}
	}
	return true;
}

// parties (rosters not in play), party_bags, and a mercenary recruited into one.
void Mapper::parties() {
	std::map<std::string, Party> named;
	std::vector<std::string> order;
	const auto get = [&](const std::string& name) -> Party& {
		auto it = named.find(name);
		if (it == named.end()) { order.push_back(name); it = named.emplace(name, Party{}).first; it->second.name = name; }
		return it->second;
	};
	const std::string zone = str(save_.find("current_zone"));
	if (const Value* rosters = save_.find("parties"); rosters && rosters->isDict())
		for (const auto& [k, list] : rosters->entries) {
			if (!k.isString() || !list.isList() || k.s == a_.currentParty) continue;
			Party& p = get(k.s);
			for (const Value& h : list.items)
				if (h.isDict() && ctx_.character(str(h.find("prototype"))).found) {
					Unit u = heroRecord(h, true, zone);
					u.pending = true;
					u.noPosition = true;
					p.members.push_back(std::move(u));
				}
		}
	if (const Value* bags = save_.find("party_bags"); bags && bags->isDict())
		for (const auto& [k, bag] : bags->entries) {
			if (!k.isString() || !bag.isDict() || k.s == a_.currentParty) continue;
			Party& p = get(k.s);
			p.money = i32(bag.find("money"));
			p.bag = bagOf(bag.find("items"));
		}
	if (const Value* mercs = save_.find("mercs"); mercs && mercs->isDict())
		for (const auto& [key, m] : mercs->entries) {
			int64_t n = 0;
			if (!keyId(key, n) || !m.isDict() || str(m.find("party")) == a_.currentParty || !ctx_.character(str(m.find("prototype"))).found) continue;
			Unit u = heroRecord(m, false, zone);
			u.merc = int(n);
			u.mobName = "merc" + std::to_string(n);
			u.villageSide = i32(m.find("village_faction"), 0);
			u.noPosition = true;
			get(str(m.find("party"))).members.push_back(std::move(u));
		}
	for (const std::string& name : order) a_.parties.push_back(std::move(named[name]));
}

// pets (collect_pets): {rec, hp, mana, controller, pos, facing, id, faction, body, party, xp_stats}.
void Mapper::pets() {
	const Value* list = save_.find("pets");
	if (!list || !list->isList()) return;
	const std::string zone = str(save_.find("current_zone"));
	for (const Value& pet : list->items) {
		if (!pet.isDict()) continue;
		const Value* rec = pet.find("rec");
		if (!rec || !rec->isDict()) continue;
		if (i32(pet.find("controller")) != 0) { note("A pet of another co-op player stays behind."); continue; }
		Unit u;
		u.petRecord = true;
		u.petParty = str(pet.find("party"));
		u.prototype = str(rec->find("prototype"), str(rec->find("parent_template")));
		const Character c = ctx_.character(u.prototype);
		if (!c.found) { note("A pet whose prototype this data does not have was dropped: " + u.prototype); continue; }
		u.mobName = str(rec->find("name"), u.prototype);
		u.lookTemplate = str(rec->find("template"), c.figure);
		u.lookTexture = str(rec->find("texture"));
		u.lookParts = strings(rec->find("parts"));
		if (const Value* look = rec->find("complexion"); look && look->nums.size() >= 3)
			for (int k = 0; k < 3; ++k) u.lookComplexion[k] = float(look->nums[size_t(k)]);
		else
			for (int k = 0; k < 3; ++k) u.lookComplexion[k] = c.complexion[k];
		u.side = i32(pet.find("faction"), 0);
		u.hp = f(pet.find("hp"));
		u.mana = f(pet.find("mana"));
		auto stats = ints(rec->find("stats"));
		if (play::mobImports(stats, i32(rec->find("need_import"))))
			u.importStats = std::move(stats);
		if (const Value* xp = pet.find("xp_stats"); xp && xp->isDict()) {
			u.experience = f(xp->find("exp"));
			u.totalExperience = f(xp->find("exp_total"), u.experience);
			u.experienceDebt = f(xp->find("exp_debt"));
			u.recomputePools = flag(xp->find("pools_initialized"));
			const auto perks = strings(xp->find("perks"));
			u.petXp.present = true;
			u.petXp.strength = f(xp->find("str"), 25) + ctx_.perkBonus(perks, "str");
			u.petXp.dexterity = f(xp->find("dex"), 25) + ctx_.perkBonus(perks, "dex");
			u.petXp.intelligence = f(xp->find("int"), 25) + ctx_.perkBonus(perks, "int");
			u.petXp.healthPerk = ctx_.perkBonus(perks, "health");
			u.petXp.manaPerk = ctx_.perkBonus(perks, "mana");
		}
		if (const Value* pos = pet.find("pos"); finite2(pos)) {
			u.x = float(pos->nums[0]);
			u.y = float(pos->nums[1]);
			u.yaw = -f(pet.find("facing")) * RadToDeg;
		} else {
			u.noPosition = true;
		}
		bodyInto(u, pet.find("body"), zone);
		if (u.tameStage < 3) u.tameStage = 3;
		if (u.tameSide < 0) u.tameSide = 0;
		// pet_party_active: by the party's pet key, which Lost in Astral's temporary parties share (AUD-934b5a2).
		if (u.petParty == spells::petParty(a_.campaignId, a_.currentParty)) index_.pets[str(pet.find("id"))] = int(a_.party.size());
		a_.party.push_back(std::move(u));
	}
}

// side_quests, shops (Shops.blank), island_returns, camera, and what is left at the top level.
void Mapper::simple() {
	if (const Value* quests = save_.find("side_quests"); quests && quests->isDict())
		for (const auto& [k, v] : quests->entries)
			if (k.isString() && v.isString()) a_.sideQuests.emplace_back(k.s, v.s);
	if (const Value* shops = save_.find("shops"); shops && shops->isDict())
		for (const auto& [k, row] : shops->entries) {
			int64_t id = 0;
			if (!keyId(k, id) || !row.isDict()) continue;
			Shop s;
			s.id = int(id);
			s.restock = flag(row.find("restock"), true);
			s.gipat = flag(row.find("gipat_infusions"));
			if (const Value* goods = row.find("goods"); goods && goods->isDict())
				for (const auto& [item, count] : goods->entries)
					if (item.isString()) { s.goods.push_back(item.s); s.counts.push_back(i32(&count, 1)); }
			// Session._sold_to: table -> [learned prototype names]; the camp reads "table name" (AUD-846625d: only the
			// outer keys were taken, which gave no usable entry). A flat "table name" key is read as before.
			if (const Value* sold = row.find("sold"); sold && sold->isDict())
				for (const auto& [item, names] : sold->entries) {
					if (!item.isString()) continue;
					if (names.isList()) {
						for (const Value& name : names.items)
							if (name.isString() && !name.s.empty()) s.sold.push_back(item.s + " " + name.s);
					} else s.sold.push_back(item.s);
				}
			a_.shops.push_back(std::move(s));
		}
	if (const Value* returns = save_.find("island_returns"); returns && returns->isDict())
		for (const auto& [k, row] : returns->entries) {
			if (!k.isString() || !row.isDict()) continue;
			IslandReturn r;
			r.allod = k.s;
			r.zone = str(row.find("zone"));
			r.entrance = i32(row.find("entrance"));
			if (const Value* poses = row.find("poses"); poses && poses->isList())
				for (const Value& pose : poses->items) {
					const Value* pos = pose.find("pos");
					if (!finite2(pos)) continue;
					IslandPose p;
					const Value* actor = pose.find("actor");
					if (actor && actor->isList() && actor->size() >= 2) {
						// PAR-a924f65: the host's (player 0) heroes only, as actorObject and refInto; another player's hero
						// stays behind (before: a guest's slot 0 or a same-named guest hero overwrote the host's pose). A
						// companion's slot with its name appended (actor_refs.gd: a shared role) is the same unit on
						// every seat, so it maps whoever's party it was saved in.
						const std::string kind = str(actor->at(0));
						const int slot = i32(actor->at(2), -1);
						int party = -1, spawn = -1;
						if (kind == "hero_slot" && actor->size() >= 4 && slot > 0 && slot < index_.heroes) party = slot;
						else refInto(actor, party, spawn);
						if (party >= 0 && size_t(party) < a_.party.size()) p.unit = a_.party[size_t(party)].displayName;
					}
					if (p.unit.empty()) continue;
					p.x = float(pos->nums[0]);
					p.y = float(pos->nums[1]);
					p.facing = -f(pose.find("facing")) * RadToDeg;  // Unreal yaw, as a hero's (port audit AUD-b1f5c87)
					r.poses.push_back(std::move(p));
				}
			a_.islandReturns.push_back(std::move(r));
		}
	if (const Value* camera = save_.find("camera"); camera && camera->isDict() && !camera->entries.empty()) {
		const Value* at = camera->find("at");
		if (at && (at->size() >= 3 || at->nums.size() >= 3)) {
			a_.camera = true;
			for (int k = 0; k < 3; ++k) a_.cameraAt[k] = at->isList() ? f(at->at(size_t(k))) : float(at->nums[size_t(k)]);
			a_.cameraYawRad = f(camera->find("yaw"));
			a_.cameraDistanceM = f(camera->find("distance"));
			a_.cameraPitchRad = f(camera->find("pitch"));
			a_.cameraTiltRad = f(camera->find("tilt"));
			a_.cameraFree = flag(camera->find("free"));
			a_.cameraOriginalStyle = i32(camera->find("style"), 1) == 0;
		}
		a_.minimapZoom = f(camera->find("minimap_zoom"), 1.0f);
	}
}

// The value a VM global or local holds: vm.gd _ser.
int64_t Mapper::heroObject(const Value* key) {
	if (!key || !key->isList() || key->size() < 2 || i32(key->at(0), -1) != 0) return 0;
	const int slot = i32(key->at(1), -1);
	return slot >= 0 && slot < index_.heroes ? scriptidentity::PartyBase + slot : 0;
}

int64_t Mapper::actorObject(const Value* ref) {
	if (!ref || !ref->isList() || ref->size() < 2) return 0;
	const std::string kind = str(ref->at(0));
	if (kind == "uid") return ref->at(1)->integer();
	if (kind == "merc") return script::nameId("merc" + std::to_string(ref->at(1)->integer()));
	if (kind == "hero_slot") { const int player = i32(ref->at(1), -1), slot = i32(ref->at(2), -1); return player == 0 && slot >= 0 && slot < index_.heroes ? scriptidentity::PartyBase + slot : 0; }
	if (kind == "hero") { auto it = index_.heroNames.find(str(ref->at(1))); return it != index_.heroNames.end() && i32(ref->at(2), 0) == 0 ? scriptidentity::PartyBase + it->second : 0; }
	if (kind == "pet") { auto it = index_.pets.find(str(ref->at(1))); return it != index_.pets.end() ? scriptidentity::PartyBase + it->second : 0; }
	return 0;
}

int64_t Mapper::object(const Value& v) {
	if (!v.isDict()) return 0;
	if (const Value* actor = v.find("actor"); actor && v.find("u")) return actorObject(actor);
	if (const Value* hero = v.find("h")) return heroObject(hero);
	if (const Value* unit = v.find("u")) return unit->integer();
	if (const Value* thing = v.find("o")) return thing->integer();
	return 0;
}

ScriptValue Mapper::value(const Value& v) {
	ScriptValue out;
	if (v.isNum() || v.isBool()) { out.kind = 1; out.num = float(v.num()); }
	else if (v.isString()) { out.kind = 2; out.str = v.s; }
	else if (v.isDict()) { const int64_t id = object(v); if (id) { out.kind = 3; out.obj = id; } }
	else if (v.isList()) {
		out.kind = 4;
		for (const Value& item : v.items) out.group.push_back(object(item));
	}
	return out;
}

// An actor ref (ActorRefs.of) as the port's party index or spawn index.
void Mapper::refInto(const Value* ref, int& party, int& spawn) {
	party = spawn = -1;
	if (!ref || !ref->isList() || ref->size() < 2) return;
	const std::string kind = str(ref->at(0));
	if (kind == "uid") { auto it = spawnOf_.find(ref->at(1)->integer()); if (it != spawnOf_.end()) spawn = it->second; return; }
	if (kind == "merc") { auto it = index_.mercs.find(i32(ref->at(1), -1)); if (it != index_.mercs.end()) party = it->second; return; }
	if (kind == "hero_slot") { const int player = i32(ref->at(1), -1), slot = i32(ref->at(2), -1); if (player == 0 && slot >= 0 && slot < index_.heroes) party = slot; return; }
	if (kind == "hero") { auto it = index_.heroNames.find(str(ref->at(1))); if (it != index_.heroNames.end() && i32(ref->at(2), 0) == 0) party = it->second; return; }
	if (kind == "pet") { auto it = index_.pets.find(str(ref->at(1))); if (it != index_.pets.end()) party = it->second; return; }
}

// corpse_pools.gd _ref: [uid, actor ref or []].
void Mapper::uidRefInto(const Value* pair, int& party, int& spawn) {
	party = spawn = -1;
	if (!pair || !pair->isList() || pair->size() < 2) return;
	const Value* actor = pair->at(1);
	if (actor && actor->isList() && actor->size() >= 2) { refInto(actor, party, spawn); return; }
	auto it = spawnOf_.find(pair->at(0)->integer());
	if (it != spawnOf_.end()) spawn = it->second;
}

// A zone's record list as the port builds it: the .mob's units, a side quest's merged after them
// (AEIMapActor::MergeSideQuest, not those it already has), then each AddMob file's.
bool Mapper::buildIndex(const std::string& zoneId, const Value* z, std::vector<MobUnit>& records, Zone& zone) {
	const ZoneInfo info = ctx_.zone(zoneId, frozen_);
	if (!info.found) return false;
	zone.id = zoneId;
	zone.map = info.map;
	zone.mob = info.mob;
	if (!ctx_.mobUnits(info.mob + ".mob", records)) return false;
	std::set<int64_t> have;
	for (const MobUnit& m : records) have.insert(m.nid);
	const Value* vm = z ? z->find("vm") : nullptr;
	const std::string quest = vm ? str(vm->find("quest")) : std::string();
	if (!quest.empty()) {
		std::vector<MobUnit> more;
		if (!ctx_.mobUnits(quest + ".mob", more)) return false;
		for (MobUnit& m : more)
			if (have.insert(m.nid).second) records.push_back(std::move(m));
	}
	// AEIMapActor::AddMob keeps every UNIT of an added file as a record, renumbering one whose id
	// is taken; restore_zone spawns no second unit for such an id (world.units.has), so the record
	// stands for nothing here. It keeps its place, or every later index would shift.
	if (z)
		for (const std::string& file : strings(z->find("added"))) {
			zone.addedMobs.push_back(file);
			std::vector<MobUnit> more;
			if (!ctx_.mobUnits(file, more)) return false;
			for (MobUnit& m : more) {
				if (!have.insert(m.nid).second) m.nid = -1 - int64_t(records.size());
				records.push_back(std::move(m));
			}
		}
	spawnOf_.clear();
	for (size_t k = 0; k < records.size(); ++k) spawnOf_[records[k].nid] = int(k);
	return records.size() <= size_t(MaxZoneUnits);
}

// A serialized unit reference uses the roster role when present. As in
// vm.gd _deser, a missing roster role cannot fall back to a recycled UID.
int64_t Mapper::storyActor(const Value* ref) {
	if (!ref || !ref->isDict() || !ref->find("u")) return 0;
	const int64_t id = object(*ref);
	if (ref->find("h") && !ref->find("actor"))
		if (const Value* role = ref->find("role"); role && (!id || !role->isString() ||
			a_.party[size_t(id - scriptidentity::PartyBase)].mobName != role->s)) return 0;
	return id;
}

void Mapper::storyOrders(const Value* orders, Zone& out) {
	if (!orders || !orders->isList()) return;
	const auto point = [](const Value* p) {
		// Godot writes a float Vector2 in game metres.
		return p && p->type == Type::Vector2 && finite2(p) &&
			std::abs(p->nums[0]) <= std::numeric_limits<float>::max() &&
			std::abs(p->nums[1]) <= std::numeric_limits<float>::max();
	};
	for (const Value& row : orders->items) {
		const int64_t actor = storyActor(row.find("actor"));
		const Value* steps = row.find("orders");
		if (!actor || !steps || !steps->isList()) continue;
		for (const Value& step : steps->items) {
			StoryCommand command;
			command.actor = actor;
			const std::string type = str(step.find("type"));
			if (type == "move") {
				const Value* to = step.find("to");
				if (!point(to)) { refuse(Refusal::Damaged, "Malformed Godot story move"); return; }
				command.kind = StoryCommandKind::Move;
				command.x = float(to->nums[0]);
				command.y = float(to->nums[1]);
				command.run = flag(step.find("run"));
			} else if (type == "rotate") {
				const Value* angle = step.find("angle");
				if (!angle || !angle->isNum() || !std::isfinite(angle->num())) {
					refuse(Refusal::Damaged, "Malformed Godot story turn"); return;
				}
				command.kind = StoryCommandKind::Turn;
				command.yaw = -float(std::remainder(angle->num(), 6.283185307179586)) * RadToDeg;
			} else if (type == "anim") {
				command.kind = StoryCommandKind::Clip;
				command.name = str(step.find("name"));
				if (command.name.empty()) { refuse(Refusal::Damaged, "Malformed Godot story clip"); return; }
			} else if (type == "attack" || type == "follow") {
				command.kind = type == "attack" ? StoryCommandKind::Attack : StoryCommandKind::Follow;
				command.target = storyActor(step.find("target"));
				if (!command.target || command.target == actor) continue;
			} else if (type == "cast") {
				const Value* at = step.find("point");
				command.kind = StoryCommandKind::Cast;
				command.target = storyActor(step.find("target"));
				command.name = str(step.find("spell"));
				if (command.name.empty() || (!command.target && !point(at))) {
					refuse(Refusal::Damaged, "Malformed Godot story cast"); return;
				}
				if (point(at)) { command.x = float(at->nums[0]); command.y = float(at->nums[1]); }
			} else {
				continue;
			}
			out.storyOrders.push_back(std::move(command));
		}
	}
}

// vm.gd save_state: globals, instances, areas, alarms, qobjs, q_recording, sciences, time_fixed,
// quest, queued story orders, script_ai and the LiA patch stamp.
void Mapper::threads(const Value& vm, Zone& out) {
	if (!vm.isDict() || vm.entries.empty()) return;
	out.scriptState = true;
	out.timeFixed = flag(vm.find("time_fixed"));
	out.fxAuto = std::min(-1, i32(vm.find("fx_auto"), -1));  // vm.gd _fx_auto (AUD-00afbe9)
	if (const Value* globals = vm.find("globals"); globals && globals->isDict())
		for (const auto& [k, v] : globals->entries)
			if (k.isString()) out.globals[k.s] = value(v);
	if (const Value* list = vm.find("instances"); list && list->isList())
		for (const Value& s : list->items) {
			if (!s.isDict()) continue;
			ScriptThread t;
			t.name = str(s.find("s"));
			if (t.name.empty()) continue;
			t.source = str(s.find("src"));
			t.sourcePresent = s.find("src") != nullptr;
			t.killed = flag(s.find("k"));
			t.blockIndex = i32(s.find("b"), -1);
			t.waitLeft = f(s.find("w"));
			t.pollLeft = f(s.find("p"));
			t.sleepTicks = i32(s.find("st"));
			const Value* sleep = s.find("sc");
			const Value* wait = s.find("wc");
			t.sleeping = sleep && sleep->isList() && sleep->size() > 0;
			t.waiting = wait && wait->isList() && wait->size() > 0;
			t.waitUnit = storyActor(s.find("wu"));
			if (const Value* locals = s.find("l"); locals && locals->isDict())
				for (const auto& [k, v] : locals->entries)
					if (k.isString()) t.locals[k.s] = value(v);
			if (const Value* frames = s.find("f"); frames && frames->isList() && frames->size() > 0) {
				for (const Value& e : frames->items) {
					if (!e.isDict()) break;
					ScriptFrame frame;
					frame.i = i32(e.find("i"));
					if (const Value* items = e.find("it"); items && items->isList()) {
						frame.loop = true;
						frame.forVar = str(e.find("v"));
						frame.k = i32(e.find("k"));
						for (const Value& item : items->items) frame.items.push_back(object(item));
						if (size_t(frame.k) >= frame.items.size()) break;
					}
					t.frames.push_back(std::move(frame));
				}
			} else if (t.blockIndex >= 0 && s.find("i") && i32(s.find("i")) > 0) {
				// _restore_frames: an older build's running block and statement.
				ScriptFrame frame;
				frame.i = i32(s.find("i"));
				t.frames.push_back(std::move(frame));
			}
			out.threads.push_back(std::move(t));
		}
	if (const Value* areas = vm.find("areas"); areas && areas->isDict())
		for (const auto& [k, shapes] : areas->entries) {
			int64_t id = 0;
			if (!keyId(k, id) || !shapes.isList()) continue;
			for (const Value& shape : shapes.items) {
				ScriptArea a;
				a.id = int(id);
				// vm.gd SetRectArea: PackedFloat32Array [a, b, c, d]; SetCircleArea: Vector3 (x, y, r).
				if (shape.isList() && shape.size() == 4) {
					a.a = f(shape.at(0)); a.b = f(shape.at(1)); a.c = f(shape.at(2)); a.d = f(shape.at(3));
				} else if (shape.nums.size() == 3) {
					a.round = true;
					a.a = float(shape.nums[0]); a.b = float(shape.nums[1]); a.c = float(shape.nums[2]);
				} else continue;
				out.areas.push_back(a);
			}
		}
	if (const Value* alarms = vm.find("alarms"); alarms && alarms->isList()) {
		out.alarms = true;
		for (size_t k = 0; k < 5 && k < alarms->size(); ++k) {
			const Value* row = alarms->at(k);
			if (!row || !row->isList()) continue;
			out.alarmOn[k] = flag(row->at(0));
			out.alarmTime[k] = i32(row->at(1));
			out.alarmX[k] = f(row->at(2));
			out.alarmY[k] = f(row->at(3));
		}
	}
	if (const Value* quests = vm.find("qobjs"); quests && quests->isDict())
		for (const auto& [k, row] : quests->entries) {
			if (!k.isString() || !row.isDict()) continue;
			Quest q;
			q.id = k.s;
			q.defined = flag(row.find("defined"));
			q.finished = flag(row.find("finished"));
			q.cur = i32(row.find("cur"));
			if (const Value* objs = row.find("objs"); objs && objs->isList())
				for (const Value& o : objs->items) {
					if (!o.isList() || o.size() < 4) continue;
					q.kinds.push_back(str(o.at(0)));
					q.args.push_back(str(o.at(1)));
					q.args2.push_back(f(o.at(2)));
					q.done.push_back(flag(o.at(3)));
				}
			out.quests.push_back(std::move(q));
		}
	out.questRecording = str(vm.find("q_recording"));
	if (const std::string quest = str(vm.find("quest")); !quest.empty()) out.questSource = "q:" + quest;
	if (const Value* patch = vm.find("lia_patch"); patch && patch->isDict()) {
		out.liaPatch = true;
		out.liaRevision = i32(patch->find("revision"));
		out.liaScript = str(patch->find("script"));
	}
	storyOrders(vm.find("story_orders"), out);
	if (const Value* rows = vm.find("script_ai"); rows && rows->isList())
		for (const Value& row : rows->items) {
			if (!row.isDict()) continue;
			const Value* actor = row.find("actor");
			const Value* unit = actor ? actor->find("u") : nullptr;
			auto at = unit ? spawnOf_.find(unit->integer()) : spawnOf_.end();
			if (at == spawnOf_.end() || size_t(at->second) >= out.units.size()) continue;
			Unit& u = out.units[size_t(at->second)];
			const std::string mode = str(row.find("mode"));
			const Value* data = row.find("data");
			if (mode == "sentry" || mode == "guard") {
				const Value* point = data ? data->find("point") : nullptr;
				if (!finite2(point)) continue;
				u.scriptMode = mode == "sentry" ? 3 : 1;
				u.scriptX = float(point->nums[0]);
				u.scriptY = float(point->nums[1]);
				u.scriptRadius = f(data->find("radius"), -1.0f);
				u.scriptStay = f(data->find("stay"), -1.0f);
			} else if (mode == "none") {
				u.scriptMode = 6;
			} else if (mode == "follow") {
				note("An NPC told to follow someone by a script goes back to its own business until a script says so again.");
			}
			if (const Value* um = row.find("um"); um && um->isDict()) {
				u.hasUm = true;
				const std::string fight = str(um->find("fight"));
				u.umFight = fight == "none" ? 0 : fight == "revenge" ? 2 : 1;
				u.umSuspicion = flag(um->find("susp"));
				u.umCorpse = flag(um->find("corpse"));
				u.umFear = i32(um->find("fear"), -1);
			}
		}
	if (const Value* sciences = vm.find("sciences"); sciences && sciences->isDict())
		for (const auto& [k, row] : sciences->entries) {
			int64_t nid = 0;
			if (!keyId(k, nid)) continue;
			auto lever = std::find_if(out.levers.begin(), out.levers.end(), [nid](const Lever& l) { return l.nid == nid; });
			if (lever != out.levers.end() && lever->science.empty()) lever->science = ints(&row);
		}
}

// Spells.save_lasting: k = tick, missile, area, shot, cast, danger, teleport, fireworks, clairvoyance.
void Mapper::spells(const Value* lasting, Zone& out) {
	if (!lasting || !lasting->isList()) return;
	const auto ref = [this](const Value* r) {
		int party = -1, spawn = -1;
		refInto(r, party, spawn);
		return party >= 0 ? -2 - party : spawn;
	};
	for (const Value& rec : lasting->items) {
		if (!rec.isDict()) continue;
		const std::string k = str(rec.find("k"));
		const Value* at = rec.find("at");
		Spell s;
		s.spell = str(rec.find("spell"));
		s.caster = ref(rec.find("caster"));
		s.target = ref(rec.find("target"));
		if (at && at->isList()) { s.pointX = f(at->at(0)); s.pointY = f(at->at(1)); }
		s.counter = i32(rec.find("counter"));
		if (k == "danger") {
			s.kind = 4;
			s.radius = f(rec.find("radius"));
			if (const Value* span = rec.find("span"); span && span->isList()) { s.spanX = f(span->at(0)); s.spanY = f(span->at(1)); s.spanZ = f(span->at(2)); }
			s.wall = flag(rec.find("wall"));
			s.seconds = f(rec.find("remaining"));
		} else if (k == "tick") {
			s.kind = 0;
			s.left = i32(rec.find("left"), -1);
			s.hit = flag(rec.find("hit"));
			if (const Value* dir = rec.find("dir"); dir && dir->isList()) { s.dirX = f(dir->at(0)); s.dirY = f(dir->at(1)); }
		} else if (k == "area") {
			s.kind = 1;
			s.ticks = i32(rec.find("counter"));
		} else if (k == "missile") {
			s.kind = 2;
			s.ticks = std::max(0, i32(rec.find("counter")) - 1);
			if (const Value* pos = rec.find("pos"); pos && pos->isList()) { s.posX = f(pos->at(0)); s.posY = f(pos->at(1)); }
		} else if (k == "cast") {
			s.kind = 3;
			s.seconds = f(rec.find("ticks"), 0.0f) * Tick;
			if (!flag(rec.find("paid"))) continue;
		} else if (k == "teleport" || k == "fireworks" || k == "clairvoyance") {
			// AUD-6982b0c: the port's timed spell (UEISpellSubsystem::SaveTimed kind 5: code, caster, point, radius,
			// counter, duration). Godot keeps no spell id here, so the record names the bare code (its mods only set
			// the radius and duration, which the record carries). Godot's teleport keeps the counter its tick ran with,
			// the other two the next one (_fireworks_tick / _clairvoyance_tick store counter - 1); the port's restore
			// counts down before its step, as a native save's counter is the one that ran.
			s.kind = 5;
			s.spell = k == "clairvoyance" ? "clairvoyence" : k;
			s.radius = f(rec.find("radius"));
			s.ticks = std::max(0, i32(rec.find("duration")));
			if (k == "teleport") {
				if (s.caster == -1) continue;  // no caster: the teleport is cancelled on its next tick
				s.ticks = std::max(1, i32(rec.find("duration"), std::max(s.counter - 30, 1)));
			} else {
				s.counter += 1;
				if (k == "clairvoyance" && s.caster == -1) continue;
			}
		} else {
			note("A spell effect still running was dropped: " + (k.empty() ? std::string("unknown") : k));
			continue;
		}
		out.runningSpells.push_back(std::move(s));
	}
}

// store_zone: one zone's dictionary.
bool Mapper::zone(const std::string& id, const Value& z, Zone& out) {
	std::vector<MobUnit> records;
	if (!buildIndex(id, &z, records, out)) return false;
	const Value* dead = z.find("dead");
	const Value* removed = z.find("removed");
	const Value* looted = z.find("looted");
	const Value* units = z.find("units");
	const Value* carried = z.find("carried");
	const Value* ai = z.find("ai");
	const Value* loot = z.find("loot");
	const Value* blood = z.find("blood_pools");
	const Value* controls = z.find("controls");
	std::set<int64_t> removedSet, lootedSet, deadSet;
	if (removed && removed->isList()) for (const Value& v : removed->items) removedSet.insert(v.integer());
	if (looted && looted->isList()) for (const Value& v : looted->items) lootedSet.insert(v.integer());
	if (dead && dead->isList()) for (const Value& v : dead->items) deadSet.insert(v.integer());
	out.units.resize(records.size());
	std::map<int64_t, const Value*> rows;
	if (units && units->isDict())
		for (const auto& [k, row] : units->entries) {
			int64_t nid = 0;
			if (keyId(k, nid)) rows[nid] = &row;
		}
	// What a unit carries and leaves (its bag, a dead unit's loot and blood pool, a player's control): the same for a
	// zone's own unit and for one left there from elsewhere (PAR-0dd0c93: the detached ones came back without it).
	const auto bagInto = [&](Unit& u, int64_t nid) {
		if (carried && carried->isDict())
			if (const Value* bag = carried->find(nid); bag && bag->isDict()) {
				u.questItems = strings(bag->find("quest_items"));
				if (const Value* pockets = bag->find("pockets")) { u.pocketsRolled = true; u.pockets = strings(pockets); }
				// campaign_state.gd: a robbed unit still in the world keeps its robbed flag (AUD-974a661).
				if (flag(bag->find("looted"))) { u.pocketsRolled = true; u.looted = true; }
			}
		if (u.dead) {
			if (loot && loot->isDict()) u.loot = strings(loot->find(nid));
			if (blood && blood->isDict())
				if (const Value* pool = blood->find(nid); pool && pool->isDict() && !flag(pool->find("sent"))) u.poolLeft = f(pool->find("left"), -1.0f);
		}
		if (controls && controls->isDict() && controls->find(nid)) u.controlled = true;
	};
	for (size_t i = 0; i < records.size(); ++i) {
		Unit& u = out.units[i];
		const int64_t nid = records[i].nid;
		u.mobName = records[i].name;
		u.quickItems = records[i].quickItems;
		if (nid < 0) {
			u.present = false;  // a record an added file repeated: see buildIndex
			continue;
		}
		if (lootedSet.count(nid) || removedSet.count(nid)) {
			u.present = false;
			u.looted = lootedSet.count(nid) != 0;
			continue;
		}
		auto rowIt = rows.find(nid);
		if (rowIt == rows.end() || !rowIt->second->isList() || rowIt->second->size() < 3) {
			u.untouched = !units || !units->isDict() || units->entries.empty();
			if (!u.untouched) { u.present = false; note("A zone unit the save does not list was left out."); }
			continue;
		}
		const Value& row = *rowIt->second;
		u.x = f(row.at(0));
		u.y = f(row.at(1));
		u.hp = f(row.at(2));
		u.side = i32(row.at(3), -1);
		u.scriptHidden = flag(row.at(4));
		u.dead = deadSet.count(nid) != 0;
		u.yaw = row.size() > 6 ? -f(row.at(6)) * RadToDeg : 0.0f;
		u.placement = row.size() > 7 ? f(row.at(7)) : 0.0f;
		if (row.size() > 5) bodyInto(u, row.at(5), id);
		u.running = u.gait == 3;
		u.items = true;
		bagInto(u, nid);
		if (ai && ai->isDict())
			if (const Value* st = ai->find(nid); st && st->isDict()) {
				if (const Value* calm = st->find("calm"); calm && calm->isDict() && flag(calm->find("busy"))) {
					u.calmBusy = true;
					u.calmUntilLeft = calm->find("until") ? calm->find("until")->num(-1.0) : -1.0;
					if (const Value* look = calm->find("look"); look && look->isList())
						for (const Value& g : look->items) {
							if (!g.isList() || g.size() < 3) continue;
							// PAR-51f014a: ai.gd keeps [EI radians, whole ticks, rest, turn per tick in radians]; the port's glance
							// is Unreal degrees, seconds and degrees per second, as EIMapActor's patrol glances convert them.
							u.calmLook.push_back({-f(g.at(0)) * RadToDeg, f(g.at(1)) * Tick, f(g.at(3)) * RadToDeg / Tick, flag(g.at(2))});
						}
				}
				if (const Value* walk = st->find("walk"); walk && walk->isDict() && finite2(walk->find("to"))) {
					u.calmWalk = true;
					u.calmWalkX = float(walk->find("to")->nums[0]);
					u.calmWalkY = float(walk->find("to")->nums[1]);
					u.running = flag(walk->find("run"), u.running);
				}
				if (const Value* post = st->find("post"); post && post->isList() && post->size() == 2 && finite2(post->at(0)) && finite2(post->at(1))) {
					u.supportPost = true;
					u.postFromX = float(post->at(0)->nums[0]); u.postFromY = float(post->at(0)->nums[1]);
					u.postToX = float(post->at(1)->nums[0]); u.postToY = float(post->at(1)->nums[1]);
				}
				if (const Value* attack = st->find("attack"); attack && attack->isDict()) refInto(attack->find("target"), u.attackParty, u.attackSpawn);
				if (const Value* alarm = st->find("alerted")) { u.alerted = true; const int left = i32(alarm, -1); if (left >= 0) u.alarmLeft = left; }
			}
	}
	// CorpsePools: who noticed whom, the bodies seen and queued, the investigation.
	if (const Value* pools = z.find("pool_membership"); pools && pools->isDict()) {
		if (const Value* marks = pools->find("pools"); marks && marks->isList())
			for (const Value& row : marks->items) {
				const Value* m = row.find("mark");
				if (!m || !m->isDict()) continue;
				Pool p;
				p.x = f(m->find("x")); p.y = f(m->find("y")); p.r = f(m->find("r"));
				p.life = i32(m->find("life")); p.fade = i32(m->find("fade")); p.alpha = f(m->find("alpha"));
				p.code = i32(m->find("code")); p.turn = i32(m->find("turn")); p.angle = f(m->find("angle")); p.age = i32(m->find("age"));
				if (p.r > 0 && p.r < 100 && p.life > 0 && p.age >= 0 && p.age < p.life && p.alpha > 0 && p.alpha <= 1) out.pools.push_back(p);
			}
		if (const Value* controllers = pools->find("controllers"); controllers && controllers->isList())
			for (const Value& row : controllers->items) {
				if (!row.isDict()) continue;
				int party = -1, spawn = -1;
				uidRefInto(row.find("unit"), party, spawn);
				if (spawn < 0 || size_t(spawn) >= out.units.size() || !out.units[size_t(spawn)].present) continue;
				Unit& u = out.units[size_t(spawn)];
				if (const Value* noticed = row.find("noticed"); noticed && noticed->isList())
					for (const Value& known : noticed->items) {
						int kp = -1, ks = -1;
						uidRefInto(&known, kp, ks);
						if (kp >= 0 || ks >= 0) { u.noticedParty.push_back(kp); u.noticedSpawn.push_back(ks); }
					}
				const auto bodies = [&](const Value* list, std::vector<int>& into) {
					if (!list || !list->isList()) return;
					for (const Value& body : list->items) {
						int bp = -1, bs = -1;
						uidRefInto(&body, bp, bs);
						if (bs >= 0) into.push_back(bs);
					}
				};
				bodies(row.find("corpses"), u.suspicion.seenCorpses);
				bodies(row.find("pending"), u.suspicion.pendingCorpses);
				if (const Value* s = row.find("suspicion"); s && s->isDict() && finite2(s->find("pos"))) {
					Suspicion& w = u.suspicion;
					w.has = true;
					w.active = flag(s->find("active"));
					w.busy = flag(s->find("busy"));
					w.x = float(s->find("pos")->nums[0]);
					w.y = float(s->find("pos")->nums[1]);
					if (finite2(s->find("dest"))) { w.destX = float(s->find("dest")->nums[0]); w.destY = float(s->find("dest")->nums[1]); }
					w.l0 = f(s->find("l0"));
					w.delta = f(s->find("d"), -2.0f);
					w.m = f(s->find("m"));
					w.age0 = int(std::lround(f(s->find("t0")) / Tick));
					w.ageLast = int(std::lround(f(s->find("last")) / Tick));
					w.corpse = s->find("corpse") != nullptr;
					if (const Value* look = s->find("look"); look && look->isList())
						for (const Value& g : look->items) {
							if (!g.isList() || g.size() < 2) continue;
							w.lookYaw.push_back(f(g.at(0)));
							w.lookTicks.push_back(i32(g.at(1)));
						}
					w.orderKind = 1;
					if (const Value* order = row.find("investigation_order"); order && order->isDict()) {
						const std::string type = str(order->find("type"));
						if (type == "move") w.orderKind = 2;
						else if (type == "wait") {
							// PAR-8059286: ai.gd's suspicion wait is {t: seconds left, face: EI radians} (unit.gd "wait").
							w.orderKind = 3;
							w.glanceYaw = order->find("face") ? -f(order->find("face")) * RadToDeg : u.yaw;
							w.glanceLeft = std::max(0.0f, f(order->find("t"), 1.0f));
						}
					}
				}
			}
	}
	if (const Value* detached = z.find("detached"); detached && detached->isList())
		for (const Value& rec : detached->items) {
			if (!rec.isDict()) continue;
			Unit u;
			u.prototype = str(rec.find("prototype"), str(rec.find("parent_template")));
			const Character c = ctx_.character(u.prototype);
			if (!c.found) { note("A unit left in a zone whose prototype this data does not have was dropped: " + u.prototype); continue; }
			u.mobName = str(rec.find("name"), u.prototype);
			u.lookTemplate = str(rec.find("template"), c.figure);
			u.lookTexture = str(rec.find("texture"));
			u.lookParts = strings(rec.find("parts"));
			if (const Value* look = rec.find("complexion"); look && look->nums.size() >= 3)
				for (int k = 0; k < 3; ++k) u.lookComplexion[k] = float(look->nums[size_t(k)]);
			if (const Value* at = rec.find("position"); at && at->nums.size() >= 2) { u.x = float(at->nums[0]); u.y = float(at->nums[1]); }
			u.zoneUnit = true;
			u.side = i32(rec.find("faction"), -1);
			const int64_t nid = rec.find("nid") ? rec.find("nid")->integer() : 0;
			const Value* row = units && units->isDict() ? units->find(nid) : nullptr;
			const bool bRow = row && row->isList() && row->size() >= 3;
			// campaign_state.gd: a looted pet's body is kept in "detached" and "looted" with no units row, and comes
			// back as an off-tree tombstone, never as a unit (PAR-0dd0c93: it stood up with 0 health).
			if (lootedSet.count(nid) && !bRow) { note("A looted body left in a zone was dropped."); continue; }
			if (bRow) {
				u.x = f(row->at(0)); u.y = f(row->at(1)); u.hp = f(row->at(2)); u.side = i32(row->at(3), u.side);
				u.scriptHidden = flag(row->at(4));
				u.yaw = row->size() > 6 ? -f(row->at(6)) * RadToDeg : 0.0f;
				if (row->size() > 5) bodyInto(u, row->at(5), id);
			}
			// A dead one comes over dead, with its loot and its blood pool (restore_zone kills it again).
			u.dead = deadSet.count(nid) != 0;
			u.looted = u.looted || lootedSet.count(nid) != 0;
			bagInto(u, nid);
			out.detached.push_back(std::move(u));
		}
	// CampaignState.store_zone "bodies": an LMP hero's body {rec, facing, loot, owner, conn} lies where it fell, its
	// owner's to loot (AUD-37e8e0c: before, dropped). The host is player 0 in both; other players' bodies stay behind
	// as their heroes do (their owner is a controller index here, a session id in the port).
	if (const Value* bodies = z.find("bodies"); bodies && bodies->isList()) {
		int others = 0;
		for (const Value& b : bodies->items) {
			const Value* rec = b.isDict() ? b.find("rec") : nullptr;
			if (!rec || !rec->isDict()) continue;
			if (i32(b.find("owner"), 0) != 0) { ++others; continue; }
			Unit u;
			u.prototype = str(rec->find("prototype"), str(rec->find("parent_template")));
			const Character c = ctx_.character(u.prototype);
			if (!c.found) { note("A network hero's body whose prototype this data does not have was dropped: " + u.prototype); continue; }
			u.mobName = str(rec->find("name"), u.prototype);
			u.lookTemplate = str(rec->find("template"), c.figure);
			u.lookTexture = str(rec->find("texture"));
			u.lookParts = strings(rec->find("parts"));
			if (const Value* look = rec->find("complexion"); look && look->nums.size() >= 3)
				for (int k = 0; k < 3; ++k) u.lookComplexion[k] = float(look->nums[size_t(k)]);
			if (const Value* at = rec->find("position"); at && at->nums.size() >= 2) { u.x = float(at->nums[0]); u.y = float(at->nums[1]); }
			if (rec->find("armors") || rec->find("weapons")) gearInto(u, *rec);
			u.side = i32(rec->find("faction"), -1);
			u.yaw = -f(b.find("facing")) * RadToDeg;
			u.dead = true;
			u.hp = 0;
			u.lmpOwner = 0;
			// store_zone's "blood_pool": the pool still to come under the body, as a hero's (PAR-1c0f2f3: before, dropped).
			if (const Value* pool = b.find("blood_pool"); pool && pool->isDict() && !flag(pool->find("sent"))) u.poolLeft = f(pool->find("left"), -1.0f);
			// Session._lmp_respawn: "money[n]" and one "bag:<item>" per copy; the port's specs are "<item>[count]".
			std::vector<std::pair<std::string, int>> bag;
			for (const std::string& item : strings(b.find("loot"))) {
				if (item.rfind("bag:", 0) != 0) { u.loot.push_back(item); continue; }
				const std::string id = item.substr(4);
				auto hit = std::find_if(bag.begin(), bag.end(), [&id](const auto& p) { return p.first == id; });
				if (hit != bag.end()) ++hit->second;
				else bag.emplace_back(id, 1);
			}
			for (const auto& [id, n] : bag) u.loot.push_back(id + "[" + std::to_string(n) + "]");
			out.lmpBodies.push_back(std::move(u));
		}
		if (others > 0) note("Other network players' heroes' bodies lying in a zone were left behind.");
	}
	if (const Value* levers = z.find("levers"); levers && levers->isDict())
		for (const auto& [k, row] : levers->entries) {
			int64_t nid = 0;
			if (!keyId(k, nid)) continue;
			Lever l;
			l.nid = nid;
			if (row.isList()) {
				l.state = i32(row.at(0));
				l.t = f(row.at(1));
				l.enabled = flag(row.at(2), true);
				const Value* data = row.at(3);
				const Value* useV = data && data->isDict() ? data->find("use_v") : nullptr;
				l.exactUse = useV && i32(useV) == 1;
				l.motion = leverMotion(row.at(3), f(row.at(1), std::numeric_limits<float>::quiet_NaN()));
				if (row.size() > 4) if (const Value* science = row.at(4); science && science->isList() && science->size() == 3) l.science = ints(science);
			} else {
				l.state = i32(&row);
				l.t = float(l.state);
				l.exactUse = false;
			}
			out.levers.push_back(std::move(l));
		}
	if (const Value* traps = z.find("traps"); traps && traps->isDict())
		for (const auto& [k, row] : traps->entries) {
			int64_t nid = 0;
			if (!keyId(k, nid) || !row.isList() || row.size() < 2) continue;
			Trap t;
			t.nid = nid;
			t.active = flag(row.at(0), true);
			t.timer = i32(row.at(1));
			t.hasMask = row.size() >= 3;
			t.mask = t.hasMask ? i32(row.at(2)) : 0;
			out.traps.push_back(t);
		}
	if (const Value* water = z.find("water"); water && water->isDict())
		for (const auto& [k, row] : water->entries) {
			int64_t material = 0;
			if (!keyId(k, material)) continue;
			Water w;
			w.material = int(material);
			if (row.isDict()) { w.ticks = f(row.find("ticks")); w.offset = f(row.find("offset")); w.step = f(row.find("step")); }
			else if (row.isList()) { w.ticks = f(row.at(0)); w.offset = f(row.at(1)); w.step = f(row.at(2)); }
			else continue;
			out.water.push_back(w);
		}
	if (const Value* table = z.find("diplomacy"); table && table->isList() && table->size() >= 1024) out.diplomacy = ints(table);
	std::set<int64_t> sceneDone;
	out.sceneState = z.find("objs") != nullptr || z.find("moved") != nullptr;
	if (const Value* objs = z.find("objs"); objs && objs->isDict())
		for (const auto& [k, state] : objs->entries) {
			int64_t nid = 0;
			if (!keyId(k, nid)) continue;
			SceneObject o;
			o.nid = nid;
			o.removed = i32(&state) == 2;
			o.hidden = i32(&state) == 1;
			if (const Value* moved = z.find("moved"); moved && moved->isDict())
				if (const Value* p = moved->find(nid); p && p->isList() && p->size() >= 3 && !o.removed) { o.hasPosition = true; o.x = f(p->at(0)); o.y = f(p->at(1)); o.z = f(p->at(2)); }
			sceneDone.insert(nid);
			out.sceneObjects.push_back(o);
		}
	if (const Value* moved = z.find("moved"); moved && moved->isDict())
		for (const auto& [k, p] : moved->entries) {
			int64_t nid = 0;
			if (!keyId(k, nid) || sceneDone.count(nid) || !p.isList() || p.size() < 3) continue;
			SceneObject o;
			o.nid = nid;
			o.hasPosition = true;
			o.x = f(p.at(0)); o.y = f(p.at(1)); o.z = f(p.at(2));
			out.sceneObjects.push_back(o);
		}
	// zone.fx: per source key, its tracked commands in order (Session._track("fxcmd")); the port's journal keeps the
	// same commands, so they replay at load as a native save's do (AUD-00afbe9). A randomized sound has no replay
	// in the port, and a command the journal refuses is left out.
	if (const Value* fx = z.find("fx"); fx && fx->isDict()) {
		out.fxState = true;
		scriptworldfx::Journal journal;
		int left = 0;
		for (const auto& entry : fx->entries) {
			const Value& list = entry.second;
			if (!list.isList()) continue;
			for (const Value& e : list.items) {
				if (!e.isDict()) continue;
				scriptworldfx::Command c;
				c.name = str(e.find("f"));
				const bool attach = c.name == "AttachParticles" || c.name == "AttachParticleSource";
				if (const Value* a = e.find("a"); a && a->isList())
					for (size_t i = 0; i < a->items.size(); ++i) {
						const Value& x = a->items[i];
						// vm.gd _obj_id: an attached object is its uid / nid (0 none), as the port's script ids.
						if (attach && i == 1) c.args.push_back(script::Value::object(x.isNum() ? x.integer() : 0));
						else if (x.isString()) c.args.push_back(script::Value::string(x.s));
						else if (x.isNum() || x.isBool()) c.args.push_back(script::Value::number(float(x.num())));
						else c.args.push_back(script::Value());
					}
				c.id = !c.args.empty() && c.args[0].kind == script::Value::Num && std::isfinite(c.args[0].num) &&
					std::fabs(c.args[0].num) < 2.0e9f ? int32_t(c.args[0].num) : 0;
				if (!scriptworldfx::family(c.name) || !journal.track(c)) ++left;
			}
		}
		for (const scriptworldfx::Command& c : journal.commands()) {
			FxCommand o;
			o.name = c.name;
			o.id = c.id;
			for (const script::Value& v : c.args) {
				ScriptValue s;
				s.kind = uint8_t(v.kind);
				s.num = v.num;
				s.str = v.str;
				s.obj = v.obj;
				s.group = v.group;
				o.args.push_back(std::move(s));
			}
			out.fx.push_back(std::move(o));
		}
		if (left) note("Some sounds or effects made by a zone's script do not come back until the script makes them again.");
	}
	// Tornadoes.save_state rows [x, y, vx, vy, life, age]; an older five-field row restarts at age 0 (AUD-49c2477).
	if (const Value* tornado = z.find("tornado"); tornado && tornado->isList())
		for (const Value& r : tornado->items) {
			if (!r.isList() || r.size() < 5) continue;
			for (size_t k = 0; k < 5; ++k) out.tornadoes.push_back(f(&r.items[k]));
			out.tornadoes.push_back(r.size() > 5 ? std::max(0.0f, f(&r.items[5])) : 0.0f);
		}
	if (const Value* vm = z.find("vm")) threads(*vm, out);
	spells(z.find("lasting"), out);
	out.left = z.find("left") && z.find("left")->isNum() ? z.find("left")->num() : -1.0e30;  // NoGameHours (AUD-36bfd34)
	return true;
}

bool Mapper::zones() {
	const std::string current = str(save_.find("current_zone"));
	if (current.empty()) return refuse(Refusal::UnknownZone, "(none)");
	const Value* all = save_.find("zones");
	if (all && !all->isDict()) all = nullptr;
	// zoneMap: zone 6's frozen terrain follows this variable.
	for (const auto& [key, value] : a_.vars)
		if (key == "z.gz6g.frozen") frozen_ = value;
	const Value* here = all ? all->find(current) : nullptr;
	if (here && !here->isDict()) here = nullptr;
	const ZoneInfo info = ctx_.zone(current, frozen_);
	if (!info.found) return refuse(Refusal::UnknownZone, current);
	if (here) {
		if (!zone(current, *here, a_.current)) return refuse(Refusal::ZoneRecords, current);
	} else {
		std::vector<MobUnit> records;
		if (!buildIndex(current, nullptr, records, a_.current)) return refuse(Refusal::ZoneRecords, current);
		a_.current.units.resize(records.size());
		for (Unit& u : a_.current.units) u.untouched = true;
		note("The save holds no record of its own zone, which starts as the map has it.");
	}
	if (all)
		for (const auto& [k, z] : all->entries) {
			if (!k.isString() || k.s == current || !z.isDict()) continue;
			Zone other;
			if (!zone(k.s, z, other)) {
				note("A visited zone this data does not have was dropped and starts anew: " + k.s);
				continue;
			}
			a_.zones.push_back(std::move(other));
		}
	return true;
}

void Mapper::run() {
	if (!checks()) return;
	rules();
	clock();
	varsAndBags();
	if (!party()) return;
	parties();
	pets();
	simple();
	zones();
}

class GameDataContext final : public Context {
public:
	GameDataContext(const GameData& game, std::string campaign)
		: game_(game), campaign_(std::move(campaign)), map_(daylight::parseCampaign(game.text("map.txt"))) {}
	std::string campaignId() const override { return campaign_; }
	ZoneInfo zone(const std::string& id, float frozen) override {
		ZoneInfo info;
		const auto* z = map_.zone(lower(id));
		if (!z) return info;
		info.found = true;
		info.map = daylight::zoneMap(*z, frozen);
		info.mob = z->mob;
		info.allod = z->allod;
		return info;
	}
	bool mobUnits(const std::string& file, std::vector<MobUnit>& out) override {
		const std::string key = lower(file);
		auto hit = mobs_.find(key);
		if (hit == mobs_.end()) {
			const Bytes bytes = game_.readFile("maps/" + key);
			if (bytes.empty()) return false;
			std::vector<MobUnit> units;
			const Mob mob = Mob::load(bytes);
			for (const MobObject& o : mob.objects)
				if (o.kind == "UNIT" && !o.templ.empty()) units.push_back({int64_t(o.nid), o.name, o.quickItems});
			hit = mobs_.emplace(key, std::move(units)).first;
		}
		out = hit->second;
		return true;
	}
	Character character(const std::string& prototype) override {
		auto hit = characters_.find(prototype);
		if (hit != characters_.end()) return hit->second;
		Character c;
		if (game_.db) {
			const play::UnitStats s = play::unitStats(*game_.db, prototype);
			c.found = s.found;
			c.figure = s.figure;
			c.complexion[0] = s.complexion.x;
			c.complexion[1] = s.complexion.y;
			c.complexion[2] = s.complexion.z;
			if (const DbRow* npc = s.found ? game_.db->find("npcs", prototype) : nullptr) {
				c.npc = true;
				c.str = float(Database::number(*npc, "str", 25));
				c.dex = float(Database::number(*npc, "dex", 25));
				c.intel = float(Database::number(*npc, "int", 25));
				const play::Training t = play::heroTraining(*game_.db, prototype);
				c.skills.assign(t.skills.begin(), t.skills.end());
			}
		}
		characters_[prototype] = c;
		return c;
	}
	float perkBonus(const std::vector<std::string>& perks, const std::string& family) const override {
		return game_.db ? play::perkBest(*game_.db, perks, family) : 0;
	}
	double refundCredit(const std::vector<std::string>& perks, const double* stored) override {
		if (!game_.db) return Context::refundCredit(perks, stored);
		training::Perks p(*game_.db);
		return training::legacyCredit(p, perks, stored);
	}

private:
	const GameData& game_;
	std::string campaign_;
	daylight::Campaign map_;
	std::map<std::string, std::vector<MobUnit>> mobs_;
	std::map<std::string, Character> characters_;
};
}  // namespace

const char* refusalKey(Refusal reason) {
	switch (reason) {
	case Refusal::None: return "";
	case Refusal::NotASave: return "Not a Cursed Lands save file.";
	case Refusal::WrongCampaign: return "This save belongs to another campaign.";
	case Refusal::FromNewerGame: return "This save comes from a newer version.";
	case Refusal::NoParty: return "This save has no party.";
	case Refusal::UnknownZone: return "This save stands in a zone these game files do not have.";
	case Refusal::ZoneRecords: return "A zone of this save could not be read from these game files.";
	case Refusal::UnknownPrototype: return "A character of this save is not in these game files.";
	case Refusal::RequiredMods: return "This save needs mods this version does not have.";
	case Refusal::Sandbox: return "Sandbox saves cannot be imported.";
	case Refusal::Damaged: return "This save file is damaged.";
	}
	return "";
}

std::unique_ptr<Context> gameDataContext(const GameData& game, const std::string& campaignId) {
	return std::make_unique<GameDataContext>(game, campaignId);
}

std::string safeSlot(const std::string& godotSlot) {
	if (godotSlot.empty() || godotSlot.size() > 64) return {};
	for (const unsigned char c : godotSlot)
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return {};
	return godotSlot;
}

Result mapCampaign(const Value& save, Context& context) {
	Result out;
	Mapper(save, context, out).run();
	return out;
}

std::vector<std::string> godotUserDirs(const Environment& env) {
	static const std::string Tail = "/app_userdata/Cursed Lands";
	std::vector<std::string> out;
	const auto add = [&out](std::string path) {
		if (path.empty()) return;
		for (char& c : path) if (c == '\\') c = '/';
		for (size_t at = path.find("//", 1); at != std::string::npos; at = path.find("//", at)) path.erase(at, 1);
		while (path.size() > 1 && path.back() == '/') path.pop_back();
		if (std::find(out.begin(), out.end(), path) == out.end()) out.push_back(std::move(path));
	};
	// A portable or self-contained install keeps its data beside the game.
	if (!env.exeDir.empty()) {
		add(env.exeDir + "/data/godot" + Tail);
		add(env.exeDir + "/editor_data" + Tail);
	}
	if (env.windows) {
		if (!env.appData.empty()) add(env.appData + "/Godot" + Tail);
	} else if (env.mac) {
		if (!env.home.empty()) add(env.home + "/Library/Application Support/Godot" + Tail);
	} else {
		if (!env.xdgDataHome.empty()) add(env.xdgDataHome + "/godot" + Tail);
		if (!env.home.empty()) add(env.home + "/.local/share/godot" + Tail);
	}
	return out;
}

std::string saveLedgerKey(const std::string& campaignId, const std::string& relativePath, uint64_t size, int64_t modified) {
	return campaignId + "|" + relativePath + "|" + std::to_string(size) + "|" + std::to_string(modified);
}

std::string sourceLedgerKey(const std::string& campaignId, const std::string& fullPath, uint64_t size, int64_t modified) {
	std::string path = fullPath;
	for (char& c : path) {
		if (c == '\\') c = '/';
		else if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
	}
	return campaignId + "|path:" + path + "|" + std::to_string(size) + "|" + std::to_string(modified);
}

bool refusalFinal(Refusal reason) {
	switch (reason) {
	case Refusal::NotASave: case Refusal::WrongCampaign: case Refusal::NoParty: case Refusal::Sandbox: case Refusal::Damaged: return true;
	default: return false;
	}
}
}  // namespace ei::godotimport
