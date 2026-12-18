// EIFormats_godotvariant.h / EIFormats_godotimport.h: a Godot save as data. The hex below was written
// by Godot 4.7 itself (var_to_bytes, store_var, open_compressed), so the decoder is checked against the
// engine, not against what its author believes the format is.
#include "../EIFormats_godotimport.h"
#include "../EIFormats_godotvariant.h"
#include "../EIFormats_script_identity.h"
#include "../EIScript.h"
#include "ei_test.h"

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace ei;
using namespace ei::godotvariant;
using namespace ei::godotimport;

namespace {
const char* const Hex_all =
	"1b0000002d00000004000000030000006e696c0000000000040000000100000074000000010000000100000004000000"
	"010000006600000001000000000000000400000001000000690000000200000005000000040000000300000062696700"
	"0200010000f2052a0100000004000000030000006e65670002000000fdffffff04000000020000007069000003000000"
	"00006040040000000500000074656e7468000000030001009a9999999999b93f04000000010000007300000004000000"
	"0d00000068c3a96c6c6f20d0bcd0b8d1800000000400000002000000736e000015000000040000006e616d6504000000"
	"0200000076320000050000000000c03f000020c00400000003000000763269000600000003000000fcffffff04000000"
	"0200000072320000070000000000803f0000004000004040000080400400000003000000723269000800000001000000"
	"020000000300000004000000040000000200000076330000090000000000803f00000040000040400400000003000000"
	"763369000a0000000400000005000000060000000400000002000000743200000b0000000000803f0000000000000000"
	"0000803f00000000000000000400000002000000763400000c0000000000803f00000040000040400000804004000000"
	"03000000763469000d000000010000000200000003000000040000000400000002000000706c00000e00000000000000"
	"0000803f00000000000000400400000001000000710000000f0000000000000000000000000000000000803f04000000"
	"0200000061620000100000000000803f0000004000004040000080400000a0400000c040040000000200000062610000"
	"110000000000803f0000000000000000000000000000803f0000000000000000000000000000803f0400000002000000"
	"74330000120000000000803f0000000000000000000000000000803f0000000000000000000000000000803f00000000"
	"0000000000000000040000000200000070720000130000000000803f000000000000000000000000000000000000803f"
	"000000000000000000000000000000000000803f000000000000000000000000000000000000803f0400000001000000"
	"63000000140000000000803e0000003f0000403f0000803f04000000020000006e700000160000000200008001000000"
	"000000000100000061000000010000006200000001000000630000000400000003000000726964001700000000000000"
	"00000000040000000200000063620000190000000400000002000000736900001a000000000000000000000000000000"
	"0400000003000000617272001c000000030000000200000001000000040000000300000074776f001c00000001000000"
	"0300000000004040040000000500000074797065640000001c0001000200000002000000020000000100000002000000"
	"02000000040000000700000074797065645f64001b00050004000000020000000100000004000000010000006b000000"
	"02000000070000000400000002000000706200001d000000050000000102030405000000040000000300000070333200"
	"1e0000000200000001000000feffffff0400000003000000703634001f00000002000000010000000000000000f2052a"
	"0100000004000000040000007066333220000000010000000000003f0400000004000000706636342100000001000000"
	"9a9999999999b93f04000000020000007073000022000000040000000300000061620000040000006162630005000000"
	"6162636400000000010000000000000004000000030000007076320023000000010000000000803f0000004004000000"
	"030000007076330024000000010000000000803f00000040000040400400000002000000706300002500000001000000"
	"0000803f00000000000000000000803f04000000030000007076340026000000010000000000803f0000004000004040"
	"0000804002000000050000000400000006000000696e746b657900001500000003000000736e6b000200000001000000";
const char* const Hex_plain =
	"f80000001b00000002000000040000000100000061000000020000000100000004000000040000007465787404000000"
	"c80000007878787878787878787878787878787878787878787878787878787878787878787878787878787878787878"
	"787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878"
	"787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878"
	"787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878787878"
	"787878787878787878787878";
const char* const Hex_c0 =
	"47435046000000000010000000020000c100000008fc0100001b00000003200300042003000120030061200300022003"
	"400b401340030374657874400700c820170078e0be0040cf4003046d6f72651c20d7001e200340f74000400740ff4007"
	"c0034123400b403340070005202840070006a0070007a0070008a0070009a007000aa007000ba007000ca007000da007"
	"000ea007000fa0070010a0070011a0070012a0070013a0070014a0070015a0070016a0070017a0070018a0070019a007"
	"001aa00741e740af0b1c000000020000001d00000047435046";
const char* const Hex_c1 =
	"4743504601000000001000000002000075000000789cddcf490e82401046e1025a6510c1011019eec6a297c4c4f4a28f"
	"e8a15858268f8433d0c9cb57bdfc9740a4139148339a7e65d2426e43ce7af7f7abf99dbc75dbfcfed85e1dd92d9bfde1"
	"a6080d1ef088278c31c114333c638e172cb0c42bdef08e0facb0c6069fd8e20b3bec71d07e5c0a65c247435046";
const char* const Hex_c3 =
	"47435046030000000010000000020000810000001f8b080000000000000addcf490e82401046e1025a6510c1011019ee"
	"c6a297c4c4f4a28fe8a15858268f8433d0c9cb57bdfc9740a4139148339a7e65d2426e43ce7af7f7abf99dbc75dbfcfe"
	"d85e1dd92d9bfde1a6080d1ef088278c31c114333c638e172cb0c42bdef08e0facb0c6069fd8e20b3bec71d07e874353"
	"240002000047435046";
const char* const Hex_c2 =
	"474350460200000000100000000200009a00000028b52ffd6000018504008404fc0100001b0000000300000004000000"
	"01000000610000000274657874c8000000786d6f72651c0000001e0005060708090a0b0c0d0e0f101112131415161718"
	"191a1b1c1d000000262040032229ec59e693992cf966268b7c99cd229fccb2cc273359f2cd4c16f9329b453e272f9a6d"
	"b3380c4ed6c2235890000369ee9ef27d490022243d357a18dc5bd033340647435046";
const char* const Hex_objid =
	"18000100c605002b06000000";
const char* const Hex_objfull =
	"180000000a000000526566436f756e74656400000100000006000000736372697074000000000000";
std::vector<uint8_t> bytesOf(const char* hex) {
	std::vector<uint8_t> out;
	const auto nib = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
	for (; hex[0] && hex[1]; hex += 2) out.push_back(uint8_t(nib(hex[0]) * 16 + nib(hex[1])));
	return out;
}

Value text(const std::string& s) { Value v; v.type = Type::String; v.s = s; return v; }
Value num(double d) { Value v; v.type = Type::Float; v.f = d; return v; }
Value whole(int64_t n) { Value v; v.type = Type::Int; v.i = n; return v; }
Value truth(bool b) { Value v; v.type = Type::Bool; v.i = b; return v; }
Value vec2(double x, double y) { Value v; v.type = Type::Vector2; v.nums = {x, y}; return v; }
Value vec3(double x, double y, double z) { Value v; v.type = Type::Vector3; v.nums = {x, y, z}; return v; }
Value list(std::vector<Value> items = {}) { Value v; v.type = Type::Array; v.items = std::move(items); return v; }
Value dict(std::vector<std::pair<std::string, Value>> rows = {}) {
	Value v;
	v.type = Type::Dictionary;
	for (auto& [k, x] : rows) v.entries.emplace_back(text(k), std::move(x));
	return v;
}
void put(Value& d, const std::string& k, Value x) {
	for (auto& [key, old] : d.entries)
		if (key.s == k) { old = std::move(x); return; }
	d.entries.emplace_back(text(k), std::move(x));
}

// The installed campaign as a table: two zones, a side quest's and an added mob's units.
class Fixture final : public Context {
public:
	std::string campaign = "cursed_lands";
	std::string campaignId() const override { return campaign; }
	ZoneInfo zone(const std::string& id, float frozen) override {
		ZoneInfo z;
		if (id == "gz1g") { z.found = true; z.map = "zone1"; z.mob = "zone1"; z.allod = "gipat"; }
		if (id == "bz1g") { z.found = true; z.map = frozen > 0 ? "basefrozen" : "basegipat"; z.mob = "basecam"; z.allod = "gipat"; }
		return z;
	}
	bool mobUnits(const std::string& file, std::vector<MobUnit>& out) override {
		out.clear();
		if (file == "zone1.mob") { out = {{100, "Guard", {"potion.a"}}, {200, "Wolf", {}}, {300, "Dead", {}}, {400, "Taken", {}}, {500, "Gone", {}}}; return true; }
		if (file == "basecam.mob") { out = {{600, "Elder", {}}, {700, "Smith", {}}}; return true; }
		if (file == "quest.mob") { out = {{200, "Wolf", {}}, {900, "QuestUnit", {}}}; return true; }
		if (file == "extra.mob") { out = {{950, "Extra", {}}}; return true; }
		if (file == "repeats.mob") { out = {{100, "GuardAgain", {}}, {960, "After", {}}}; return true; }
		return false;
	}
	Character character(const std::string& prototype) override {
		Character c;
		if (prototype == "Human Hero") { c.found = c.npc = true; c.str = 20; c.dex = 30; c.intel = 25; c.figure = "unhuma"; c.skills = {0, 0, 2, 0, 0, 0}; }
		if (prototype == "Merc Proto") { c.found = true; c.npc = true; c.str = 22; c.dex = 22; c.intel = 18; c.figure = "unhumb"; }
		if (prototype == "Wolf Proto") { c.found = true; c.figure = "anwolf"; }
		return c;
	}
	float perkBonus(const std::vector<std::string>& perks, const std::string& family) const override {
		static const std::map<std::string, float> modifiers{{"str", 3}, {"dex", 5}, {"int", 7}, {"health", 11}, {"mana", 13}};
		const auto modifier = modifiers.find(family);
		return modifier != modifiers.end() && std::find(perks.begin(), perks.end(), family + "1") != perks.end()
			? modifier->second : 0.0f;
	}
	// AUD-4ae3f87: what the mapper asked for; a priced credit is 70 + the rank count here.
	bool creditStored = false;
	double creditValue = -1;
	double refundCredit(const std::vector<std::string>& perks, const double* stored) override {
		creditStored = creditStored || stored != nullptr;
		if (stored) creditValue = *stored;
		return stored ? *stored : 70.0 + double(perks.size());
	}
};

Value heroRow() {
	return dict({{"prototype", text("Human Hero")}, {"name", text("Zak")}, {"level", whole(1)}, {"exp", num(186)}, {"exp_total", num(457)},
		{"exp_debt", num(3)},
		{"skills", dict({{"melee", whole(10)}, {"sense", whole(12)}, {"astral", whole(9)}, {"science", whole(3)}})},
		{"str", num(23)}, {"dex", num(30)}, {"int", num(25)}, {"hp", num(42.5)}, {"mana", num(50)},
		{"complexion", vec3(0.2, 0.35, 0.9)},
		{"armors", list({text("shirt.wool@1.5"), text("boots.wool")})},
		{"weapons", list({text("dagger.bronze@2~3")})}, {"quick", list({text("wand 6.rock@0~4"), text("potion.a")})},
		{"spells", list({text("healing"), text("eagle_sight")})}, {"perks", list({text("bs1")})},
		{"pos", vec2(149.5, 184.75)}, {"gait", whole(3)}, {"facing", num(1.0)},
		{"body", dict({{"parts", list({list({num(1), whole(3)}), list({num(0.5), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(0.25), whole(2)})})},
			{"magic", list({list({text("strength"), num(5.5), dict({{"dmg_mul", num(1.5)}, {"hp_mul", num(1.25)}, {"_effect_ticks", whole(100)}}), num(2.0), text("strength")})})},
			{"mana", num(48)}, {"gait", whole(3)}})},
		{"follow_live", list()}});
}

// Session._track("fxcmd") rows: a particle source attached to unit 100, a light, a randomized sound (no port
// replay) and a short-arity bolt (refused), AUD-00afbe9.
Value fxCmd(const std::string& name, std::vector<Value> args) {
	return dict({{"t", text("fxcmd")}, {"f", text(name)}, {"a", list(std::move(args))}});
}
Value fxRow() {
	return dict({
		{"p-1", list({fxCmd("CreateParticleSource", {whole(-1), num(1), num(2), num(3), num(1), text("fire")}),
			fxCmd("AttachParticleSource", {whole(-1), whole(100)})})},
		{"l5", list({fxCmd("CreatePointLight", {whole(5), num(1), num(2), num(3), num(4), num(1), num(0.5), num(0.25)})})},
		{"r1", list({fxCmd("CreateRandomizedFXSource", {whole(1), num(1), num(2)})})},
		{"b-2", list({fxCmd("CreateLightning", {whole(-2), num(1)})})}});
}

Value zoneRow() {
	Value units = dict();
	const Value parts = list({list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)})});
	units.entries.emplace_back(whole(100), list({num(10.5), num(20.5), num(30), whole(6), truth(false), dict({{"parts", parts}, {"magic", list()}, {"mana", num(19)}, {"gait", whole(2)}}), num(-1.5), num(0.25)}));
	units.entries.emplace_back(text("200"), list({num(11), num(21), num(7), whole(3), truth(true), dict({{"parts", parts}, {"magic", list()}, {"mana", num(1)}, {"gait", whole(1)},
		{"tame_stage", whole(1)}, {"tame_faction", whole(0)}, {"tame_original_faction", whole(3)}, {"peace", list({whole(4)})},
		{"hate", dict({{"zone", text("gz1g")}, {"factions", list({whole(0), whole(9)})}})},
		{"phase", dict({{"zone", text("gz1g")}, {"action", text("attack")}, {"lock", num(0.25)}, {"cooldown", num(1.5)},
			{"hit", dict({{"t", num(0.1)}, {"target", list({text("hero_slot"), whole(0), whole(0)})}, {"reach2", num(4)}, {"roll", dict({{"hit", truth(true)}, {"backstab", truth(true)}})}})},
			{"cast_target", list({text("hero_slot"), whole(0), whole(0)})}, {"cast_left", num(0.75)}})}}), num(0.5), num(0)}));
	units.entries.emplace_back(whole(300), list({num(12), num(22), num(0), whole(3), truth(false), dict(), num(0), num(0)}));
	Value ai = dict();
	ai.entries.emplace_back(whole(100), dict({{"calm", dict({{"busy", truth(true)}, {"until", num(3.5)}, {"look", list({list({num(0.5), num(16), truth(true), num(0.25)})})}})},
		{"walk", dict({{"to", vec2(70, 80)}, {"run", truth(false)}})}, {"post", list({vec2(1, 2), vec2(3, 4)})}, {"alerted", whole(12)}}));
	ai.entries.emplace_back(whole(200), dict({{"attack", dict({{"target", list({text("hero_slot"), whole(0), whole(0)})}, {"aim", whole(2)}})}}));
	Value carried = dict();
	carried.entries.emplace_back(whole(100), dict({{"quest_items", list({text("key")})}, {"pockets", list({text("coin")})}, {"looted", truth(true)}}));
	Value loot = dict();
	loot.entries.emplace_back(whole(300), list({text("money [2]")}));
	Value levers = dict();
	levers.entries.emplace_back(whole(77), list({whole(1), num(1), truth(false), dict(), list({whole(0), whole(1), whole(2)})}));
	Value traps = dict();
	traps.entries.emplace_back(whole(88), list({truth(false), whole(5), whole(2)}));
	traps.entries.emplace_back(whole(89), list({truth(true), whole(3)}));  // an older row: active and timer only
	Value diplomacy;
	diplomacy.type = Type::PackedInt32;
	diplomacy.items.resize(1024, whole(1));
	Value areas = dict();
	Value rect;
	rect.type = Type::PackedFloat32;
	rect.items = {num(1), num(2), num(3), num(4)};
	areas.entries.emplace_back(whole(4), list({rect, vec3(5, 6, 7)}));
	Value vm = dict({{"globals", dict({{"G", dict({{"u", whole(100)}})}, {"H", dict({{"u", whole(1500000128)}, {"h", list({whole(0), whole(0)})}})},
			{"O", dict({{"o", whole(77)}})}, {"N", num(3)}, {"S", text("hi")}, {"Gone", Value()}, {"Other", dict({{"u", whole(5)}, {"h", list({whole(1), whole(0)})}})},
			{"Grp", list({dict({{"u", whole(100)}}), Value(), dict({{"u", whole(200)}})})}})},
		{"instances", list({dict({{"s", text("WorldScript")}, {"src", text("q:quest")}, {"l", dict()}, {"k", truth(false)}, {"b", whole(-1)}, {"i", whole(2)}, {"w", num(1.5)}, {"p", num(0.5)},
			{"f", list({dict({{"i", whole(2)}}), dict({{"i", whole(1)}, {"v", text("i")}, {"it", list({dict({{"u", whole(100)}}), dict({{"u", whole(200)}})})}, {"k", whole(1)}})})},
			{"sc", list({whole(1)})}, {"st", whole(9)}, {"wu", dict({{"u", whole(200)}})}})})},
		{"areas", areas}, {"alarms", list({list({truth(true), whole(5), num(7), num(8)})})},
		{"qobjs", dict({{"q1", dict({{"objs", list({list({text("QObjArea"), text("4"), num(0), truth(true)})})}, {"defined", truth(true)}, {"cur", whole(1)}})}})},
		{"q_recording", text("")}, {"sciences", dict()}, {"story_orders", list()}, {"time_fixed", truth(true)}, {"fx_auto", whole(-3)}, {"script_ai", list()}, {"quest", text("quest")},
		{"lia_patch", dict({{"revision", whole(3)}, {"script", text("x")}})}});
	Value row = dict({{"dead", list({whole(300)})}, {"removed", list({whole(400), whole(500)})}, {"units", units}, {"levers", levers}, {"vm", vm}, {"loot", loot}, {"carried", carried},
		{"blood_pools", dict()}, {"added", list({text("extra.mob")})}, {"detached", list()}, {"left", num(9.25)}, {"ai", ai}, {"looted", list({whole(400)})},
		{"diplomacy", diplomacy}, {"water", dict()}, {"traps", traps},
		{"tornado", list({list({num(1), num(2), num(0.5), num(-0.5), whole(30), whole(4)}), list({num(3), num(4), num(0), num(1), whole(20)})})},
		{"objs", dict()}, {"moved", dict()}, {"fx", fxRow()}, {"music", dict()},
		// AUD-37e8e0c: an LMP hero's body (the host's) and another player's.
		{"bodies", list({dict({{"rec", dict({{"prototype", text("Human Hero")}, {"name", text("Zak")}, {"nid", whole(77)}, {"position", vec3(5, 6, 0)}})},
				{"facing", num(1.0)}, {"loot", list({text("money[27]"), text("bag:potion.a"), text("bag:potion.a"), text("bag:key")})}, {"owner", whole(0)}, {"conn", whole(0)},
				{"blood_pool", dict({{"left", num(2.5)}, {"sent", truth(false)}})}}),
			dict({{"rec", dict({{"prototype", text("Human Hero")}, {"nid", whole(78)}, {"position", vec3(7, 8, 0)}})}, {"facing", num(0.0)}, {"loot", list()}, {"owner", whole(1)}, {"conn", whole(2)}})})},
		// AUD-6982b0c: Spells.save_lasting's teleport before its move, fireworks and clairvoyance partway, an arrow.
		{"lasting", list({dict({{"k", text("teleport")}, {"caster", list({text("uid"), whole(100)})}, {"at", list({num(5), num(6)})}, {"counter", whole(31)}, {"duration", whole(1)}, {"light_id", text("")}}),
			dict({{"k", text("fireworks")}, {"at", list({num(7), num(8)})}, {"radius", num(10)}, {"duration", whole(40)}, {"counter", whole(19)}}),
			dict({{"k", text("clairvoyance")}, {"caster", list({text("uid"), whole(100)})}, {"at", list({num(9), num(10)})}, {"radius", num(28)}, {"counter", whole(14)}}),
			dict({{"k", text("shot")}, {"source", list({whole(100), list()})}, {"target", list({whole(200), list()})}, {"pos", vec3(1, 2, 3)}, {"at", list({num(0), num(0)})}, {"counter", whole(0)}})})},
		{"pool_membership", dict({{"members", list()}, {"pools", list({dict({{"id", whole(1)}, {"mark", dict({{"x", num(1)}, {"y", num(2)}, {"r", num(0.5)}, {"life", whole(100)}, {"fade", whole(10)}, {"alpha", num(0.5)}, {"code", whole(2)}, {"turn", whole(1)}, {"angle", num(1)}, {"age", whole(5)}})}})})},
			{"controllers", list({dict({{"unit", list({whole(100), list()})}, {"noticed", list({list({whole(200), list()}), list({whole(0), list({text("hero"), text("Zak"), whole(0)})})})}, {"corpses", list({list({whole(300), list()})})},
				{"pending", list()}, {"suspicion", dict({{"pos", vec2(5, 6)}, {"look", list({list({num(1), whole(16)})})}, {"t0", num(0.55)}, {"last", num(0.11)}, {"l0", num(1000)}, {"d", num(-2)}, {"m", num(900)}, {"active", truth(true)}})}})})}})}});
	return row;
}

Value saveRow() {
	Value zones = dict({{"gz1g", zoneRow()}, {"bz1g", dict({{"dead", list()}, {"removed", list()}, {"units", dict()}, {"levers", dict()}, {"left", num(2)}})}, {"nowhere", dict({{"units", dict()}})}});
	Value heroes = dict();
	heroes.entries.emplace_back(whole(0), list({heroRow()}));
	Value shops = dict();
	shops.entries.emplace_back(whole(1), dict({{"restock", truth(false)}, {"goods", dict({{"apple", whole(3)}})}, {"sold", dict({{"weapons sword", truth(true)}})}}));
	// AUD-846625d: the real save shape, table -> learned names.
	shops.entries.emplace_back(whole(2), dict({{"restock", truth(true)}, {"goods", dict({{"apple", whole(1)}})},
		{"sold", dict({{"weapons", list({text("axe"), text("bow")})}, {"spell_modifiers", list({text("rune1")})}})}}));
	Value mercs = dict();
	Value merc = heroRow();
	put(merc, "prototype", text("Merc Proto"));
	put(merc, "name", text("Merc"));
	put(merc, "merc", whole(4));
	put(merc, "party", text(""));
	put(merc, "village_faction", whole(7));
	mercs.entries.emplace_back(whole(4), merc);
	Value god = dict();
	god.entries.emplace_back(whole(0), whole(1));
	Value config = dict({{"api", whole(1)}, {"campaign", text("cursed_lands")}, {"profile", text("default")}, {"name", text("Current defaults")},
		{"rules", dict({{"difficulty", whole(1)}, {"merc_travel", whole(1)}, {"coop_scale", whole(2)}})}, {"values", dict()},
		{"packages", list({dict({{"id", text("skin")}, {"version", text("1")}, {"gameplay", truth(false)}})})}, {"sandbox", truth(false)}, {"revision", whole(0)}});
	return dict({{"version", whole(2)}, {"campaign_id", text("cursed_lands")}, {"mod_config", config},
		{"vars", dict({{"0:q.gz1g.q0g", num(2)}, {"0:b.elder.constr1", num(2)}, {"1:amerc_3", num(1)}, {"0:z.gz6g.frozen", num(0)}})},
		{"heroes", heroes}, {"zones", zones}, {"money", whole(89)},
		{"items", list({text("rune:e1"), text("apple"), text("apple")})}, {"quest_items", dict({{"knife", truth(true)}})},
		{"party_quest_items", dict({{"", dict({{"knife", truth(true)}})}})}, {"quest_party", text("")}, {"parties", dict()}, {"current_party", text("")}, {"party_bags", dict()},
		{"mercs", mercs}, {"dismissed_mercs", dict()}, {"pets", list()}, {"side_quests", dict({{"sq", text("active")}})}, {"shops", shops}, {"current_zone", text("gz1g")},
		{"world_time", num(9.5)}, {"day", whole(2)}, {"campaign_time", num(33.5)}, {"coop", dict()},
		{"camera", dict({{"at", list({num(21.5), num(5.5), num(-138.5)})}, {"yaw", num(-0.5236)}, {"pitch", num(-1)}, {"distance", num(24)}, {"style", whole(1)}, {"tilt", num(0)}, {"free", truth(false)}, {"minimap_zoom", num(2)}})},
		{"play_clock", dict({{"paused", truth(true)}, {"speed", whole(1)}})}, {"god_modes", god}, {"island_returns", dict()}});
}

const Value* field(const Value& d, const char* k) { return d.find(std::string_view(k)); }
}  // namespace

EI_TEST_CASE(testGodotVariantAllTypes, "godot variant: every type as Godot wrote it") {
	const auto bytes = bytesOf(Hex_all);
	const Decoded d = decode(bytes.data(), bytes.size());
	CHECK(d.ok && d.consumed == bytes.size());
	const Value& v = d.value;
	CHECK(v.isDict());
	CHECK(field(v, "nil") && field(v, "nil")->isNil());
	CHECK(field(v, "t")->flag() && !field(v, "f")->flag(true));
	CHECK(field(v, "i")->integer() == 5 && field(v, "big")->integer() == 5000000000LL && field(v, "neg")->integer() == -3);
	CHECK(field(v, "pi")->num() == 3.5 && field(v, "tenth")->num() == 0.1);
	CHECK(field(v, "s")->text() == "h\xc3\xa9llo \xd0\xbc\xd0\xb8\xd1\x80");
	CHECK(field(v, "sn")->isString() && field(v, "sn")->text() == "name");
	CHECK(field(v, "v2")->component(1) == -2.5 && field(v, "v2i")->component(1) == -4);
	CHECK(field(v, "r2")->nums.size() == 4 && field(v, "r2i")->component(3) == 4);
	CHECK(field(v, "v3")->component(2) == 3 && field(v, "v3i")->component(2) == 6);
	CHECK(field(v, "t2")->nums.size() == 6 && field(v, "v4")->component(3) == 4 && field(v, "v4i")->component(3) == 4);
	CHECK(field(v, "pl")->nums.size() == 4 && field(v, "q")->component(3) == 1 && field(v, "ab")->component(5) == 6);
	CHECK(field(v, "ba")->nums.size() == 9 && field(v, "t3")->nums.size() == 12 && field(v, "pr")->nums.size() == 16);
	CHECK(field(v, "c")->component(0) == 0.25);
	CHECK(field(v, "np")->text() == "a/b:c");
	CHECK(field(v, "rid")->type == Type::Rid && field(v, "cb")->type == Type::Callable && field(v, "si")->type == Type::Signal);
	CHECK(field(v, "arr")->size() == 3 && field(v, "arr")->at(2)->at(0)->num() == 3.0);
	CHECK(field(v, "typed")->size() == 2 && field(v, "typed")->at(1)->integer() == 2);
	CHECK(field(v, "typed_d")->find(std::string_view("k"))->integer() == 7);
	CHECK(field(v, "pb")->size() == 5 && field(v, "pb")->at(4)->integer() == 5);
	CHECK(field(v, "p32")->at(1)->integer() == -2 && field(v, "p64")->at(1)->integer() == 5000000000LL);
	CHECK(field(v, "pf32")->at(0)->num() == 0.5 && field(v, "pf64")->at(0)->num() == 0.1);
	const Value* ps = field(v, "ps");
	CHECK(ps->size() == 4 && ps->at(0)->text() == "ab" && ps->at(1)->text() == "abc" && ps->at(2)->text() == "abcd" && ps->at(3)->text().empty());
	CHECK(field(v, "pv2")->at(0)->component(1) == 2 && field(v, "pv3")->at(0)->component(2) == 3);
	CHECK(field(v, "pc")->at(0)->component(0) == 1 && field(v, "pv4")->at(0)->component(3) == 4);
	CHECK(v.find(int64_t(5)) && v.find(int64_t(5))->text() == "intkey");
	CHECK(field(v, "snk")->integer() == 1);
}

EI_TEST_CASE(testGodotVariantFile, "godot variant: store_var framing and compressed files") {
	for (const char* hex : {Hex_plain, Hex_c0, Hex_c1, Hex_c3}) {
		const auto bytes = bytesOf(hex);
		const Decoded d = decodeFile(bytes);
		CHECK(d.ok);
		CHECK(field(d.value, "a") && field(d.value, "a")->integer() == 1);
		CHECK(field(d.value, "text") && field(d.value, "text")->text() == std::string(200, 'x'));
	}
	const Decoded three = decodeFile(bytesOf(Hex_c0));
	CHECK(field(three.value, "more") && field(three.value, "more")->size() == 30 && field(three.value, "more")->at(29)->integer() == 29);
	const Decoded zstd = decodeFile(bytesOf(Hex_c2));
	CHECK(!zstd.ok && zstd.error.find("Zstandard") != std::string::npos);
	const auto enc = std::vector<uint8_t>{'G', 'D', 'E', 'C', 0, 0, 0, 0, 0, 0, 0, 0};
	CHECK(!decodeFile(enc).ok);
}

EI_TEST_CASE(testGodotVariantObjects, "godot variant: objects stay numbers and full objects are refused") {
	const auto id = bytesOf(Hex_objid);
	const Decoded d = decode(id.data(), id.size());
	CHECK(d.ok && d.value.type == Type::Object && d.value.i != 0 && d.value.entries.empty());
	const auto full = bytesOf(Hex_objfull);
	const Decoded f = decode(full.data(), full.size());
	CHECK(!f.ok && !f.error.empty());
}

EI_TEST_CASE(testGodotVariantTruncated, "godot variant: every truncation is refused and nothing reads outside") {
	for (const char* hex : {Hex_plain, Hex_c0, Hex_c1, Hex_c3}) {
		const auto bytes = bytesOf(hex);
		for (size_t n = 0; n + 1 < bytes.size(); ++n) {
			const std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + std::ptrdiff_t(n));
			CHECK(!decodeFile(cut).ok);
		}
	}
	const auto all = bytesOf(Hex_all);
	for (size_t n = 0; n + 1 < all.size(); ++n) {
		const Decoded d = decode(all.data(), n);
		CHECK(!d.ok);
	}
}

EI_TEST_CASE(testGodotVariantCorrupt, "godot variant: damaged bytes never crash or allocate past the limits") {
	uint32_t lfsr = 0x1234abcd;
	const auto next = [&lfsr]() { lfsr ^= lfsr << 13; lfsr ^= lfsr >> 17; lfsr ^= lfsr << 5; return lfsr; };
	for (const char* hex : {Hex_all, Hex_plain, Hex_c0, Hex_c1, Hex_c3}) {
		const auto bytes = bytesOf(hex);
		for (int round = 0; round < 2000; ++round) {
			std::vector<uint8_t> bad = bytes;
			for (int k = 0; k < 1 + int(next() % 8); ++k) {
				const uint8_t mark[] = {0xff, 0x00, 0x7f, 0x80, uint8_t(next())};
				bad[next() % bad.size()] = mark[next() % 5];
			}
			Limits small;
			small.maxNodes = 100000;
			small.maxInflated = 1024 * 1024;
			const Decoded a = decode(bad.data(), bad.size(), small);
			const Decoded b = decodeFile(bad.data(), bad.size(), small);
			CHECK(!a.ok || a.consumed <= bad.size());
			CHECK(b.ok || !b.error.empty());
		}
	}
	// A count that claims more than the file: refused before any allocation.
	const std::vector<uint8_t> huge = {0x1c, 0, 0, 0, 0xff, 0xff, 0xff, 0x7f, 0, 0, 0, 0};
	const Decoded d = decode(huge.data(), huge.size());
	CHECK(!d.ok && d.error.find("claims") != std::string::npos);
	const std::vector<uint8_t> dictionary = {0x1b, 0, 0, 0, 0xff, 0xff, 0xff, 0x7f};
	CHECK(!decode(dictionary.data(), dictionary.size()).ok);
	const std::vector<uint8_t> packed = {0x1f, 0, 0, 0, 0xff, 0xff, 0xff, 0x7f, 0, 0, 0, 0};
	CHECK(!decode(packed.data(), packed.size()).ok);
	const std::vector<uint8_t> longText = {4, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 'a'};
	CHECK(!decode(longText.data(), longText.size()).ok);
	const std::vector<uint8_t> unknown = {99, 0, 0, 0};
	CHECK(!decode(unknown.data(), unknown.size()).ok);
	// Nesting past the limit stops; it does not run the stack out.
	std::vector<uint8_t> deep;
	for (int k = 0; k < 200000; ++k) {
		for (const uint8_t b : {uint8_t(0x1c), uint8_t(0), uint8_t(0), uint8_t(0), uint8_t(1), uint8_t(0), uint8_t(0), uint8_t(0)}) deep.push_back(b);
	}
	const Decoded nested = decode(deep.data(), deep.size());
	CHECK(!nested.ok && nested.error.find("nested") != std::string::npos);
	// A stated length past the file, and a value shorter than its stated length.
	const std::vector<uint8_t> frame = {200, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
	CHECK(!decodeFile(frame).ok);
	const std::vector<uint8_t> shortValue = {9, 0, 0, 0, 2, 0, 0, 0, 5, 0, 0, 0, 0};
	CHECK(!decodeFile(shortValue).ok);
}

EI_TEST_CASE(testGodotImportTop, "godot import: the campaign's top-level fields") {
	Fixture ctx;
	const Result r = mapCampaign(saveRow(), ctx);
	CHECK(r.ok());
	const Archive& a = r.archive;
	CHECK(a.campaignId == "cursed_lands");
	CHECK(a.current.id == "gz1g" && a.current.map == "zone1" && a.current.mob == "zone1");
	CHECK(a.money == 89 && a.gameHours == 33.5 && a.worldHour == 9.5);
	CHECK(a.fieldSpeed == 1 && a.clockPaused && a.godMode == 1 && a.difficulty == 1);
	CHECK(a.rulesSnapshot.find("\"merc_travel\" 1") != std::string::npos && a.rulesSnapshot.find("\"difficulty\" 1") != std::string::npos);
	CHECK(a.rulesSnapshot.find("\"default\"") != std::string::npos);
	std::map<std::string, float> vars(a.vars.begin(), a.vars.end());
	CHECK(vars.at("q.gz1g.q0g") == 2);
	CHECK(vars.at("b.elder.constr1") == 1);  // load_from's repair of an older build's mark
	CHECK(!vars.count("amerc_3") && !vars.count("1:amerc_3"));
	std::map<std::string, int> bag(a.bag.begin(), a.bag.end());
	CHECK(bag.at("apple") == 2 && bag.at("rune:e1") == 1 && bag.at("knife") == 1);
	CHECK(a.partyQuestItems.size() == 1 && a.partyQuestItems[0].first.empty() && a.partyQuestItems[0].second[0].first == "knife");
	CHECK(a.sideQuests.size() == 1 && a.sideQuests[0].second == "active");
	CHECK(a.shops.size() == 2 && a.shops[0].id == 1 && !a.shops[0].restock && a.shops[0].counts[0] == 3 && a.shops[0].sold[0] == "weapons sword");
	CHECK(a.shops[1].id == 2 && a.shops[1].sold == std::vector<std::string>({"weapons axe", "weapons bow", "spell_modifiers rune1"}));
	CHECK(a.camera && a.cameraAt[2] == -138.5f && a.minimapZoom == 2.0f && !a.cameraFree);
	// One visited zone mapped; one this data does not have is left out, in the notes.
	CHECK(a.zones.size() == 1 && a.zones[0].id == "bz1g" && a.zones[0].map == "basegipat" && a.zones[0].left == 2.0);
	bool dropped = false, skin = false, coop = false;
	for (const std::string& n : r.notes) {
		dropped = dropped || n.find("nowhere") != std::string::npos;
		skin = skin || n.find("skin") != std::string::npos;
		coop = coop || n.find("co-op") != std::string::npos;
	}
	CHECK(dropped && skin && coop);
}

EI_TEST_CASE(testGodotImportParty, "godot import: heroes, attributes as grants, wear and mercenaries") {
	Fixture ctx;
	const Result r = mapCampaign(saveRow(), ctx);
	CHECK(r.ok() && r.archive.party.size() == 2);
	const Unit& h = r.archive.party[0];
	CHECK(h.prototype == "Human Hero" && h.displayName == "Zak" && !h.roster && h.merc == -1 && h.side == 0);
	CHECK(h.experience == 186 && h.totalExperience == 457 && h.experienceDebt == 3);
	CHECK(h.skills == std::vector<int>({10, 0, 3, 0, 12, 9}));  // Skills.LIST order
	CHECK(h.grants == std::vector<int>({3, 0, 0}));             // 23 against the npcs row's 20
	CHECK(h.trainedPerks == std::vector<std::string>({"bs1"}) && h.hasSpells && h.spells.size() == 2);
	CHECK(h.armors == std::vector<std::string>({"shirt.wool", "boots.wool"}));
	CHECK(near(h.armorWear[0], 1.5f) && h.armorWear[1] == 0.0f);
	CHECK(h.weapons == std::vector<std::string>({"dagger.bronze"}) && near(h.weaponWear[0], 2.0f));
	CHECK(h.quickItems == std::vector<std::string>({"wand 6.rock@0~4", "potion.a"}) && h.items && h.gear);
	CHECK(near(h.x, 149.5f) && near(h.y, 184.75f) && !h.noPosition && h.groundPoint);
	CHECK(near(h.yaw, -57.29578f, 1e-3f));  // Unreal's yaw is -facing: Private/EIGameplayCheck.cpp's fx, fy
	CHECK(h.gait == 3 && h.running && near(h.mana, 48.0f) && h.recomputePools);
	CHECK(near(h.build[0], 0.2f) && near(h.lookComplexion[2], 0.9f));
	CHECK(h.partFractions.size() == 6 && near(h.partFractions[1], 0.5f) && h.partStates[5] == 2);
	CHECK(h.effects.size() == 1 && h.effects[0].name == "strength" && h.effects[0].ticks == 100);
	CHECK(near(h.effects[0].dmgMul, 1.5f) && near(h.effects[0].hpMul, 1.25f) && h.effects[0].code == "strength" && near(h.effects[0].k, 2.0f));
	const Unit& m = r.archive.party[1];
	CHECK(m.merc == 4 && m.mobName == "merc4" && m.prototype == "Merc Proto" && m.villageSide == 7 && m.lookTemplate == "unhumb" && !m.roster);
	CHECK(m.grants == std::vector<int>({1, 8, 7}));
}

// Port audit AUD-b1f5c87 and AUD-d48e12a: an island return's facing becomes Unreal yaw like a hero's,
// and a disabled limb keeps its signed health.
namespace ei::training { int spanCost(double from, double to); }  // EIFormats_training.h (its ei::text clashes with text() here)
// Port audit AUD-c4f7d0d: the LiA clerk's receipt comes over; one without "xp" (an older build raised the skills
// without their price) gets camp_grants.gd repair_xp: each skill effect's span cost from the npcs row's start.
EI_TEST_CASE(testGodotImportCampReceipt, "godot import: the LiA clerk receipt and its lifetime-XP repair") {
	Fixture ctx;
	const auto mapped = [&ctx](bool paid) {
		Value source = saveRow();
		Value hero = heroRow();
		Value choice = dict({{"branch", text("a")}, {"role", text("hero")}, {"effects", list({text("str"), text("dex"), text("science")})}});
		if (paid) put(choice, "xp", list({text("science")}));
		put(hero, "lia_camp_choice", choice);
		Value heroes = dict();
		heroes.entries.emplace_back(whole(0), list({hero}));
		put(source, "heroes", heroes);
		return mapCampaign(source, ctx);
	};
	const Result old = mapped(false);
	CHECK(old.ok() && !old.archive.party.empty());
	if (!old.archive.party.empty()) {
		const Unit& h = old.archive.party[0];
		// Branch a gives science +6: from the npcs row's 2 to 8, once; str and dex are attributes, no price.
		CHECK(h.campChoice == "a|hero|str,dex,science|science");
		CHECK(h.totalExperience == float(457.0 + training::spanCost(2, 8)) && h.experience == 186);
	}
	const Result repaired = mapped(true);
	CHECK(repaired.ok() && !repaired.archive.party.empty());
	if (!repaired.archive.party.empty()) {
		CHECK(repaired.archive.party[0].campChoice == "a|hero|str,dex,science|science" && repaired.archive.party[0].totalExperience == 457);
	}
	// No receipt: nothing.
	const Result none = mapCampaign(saveRow(), ctx);
	CHECK(none.ok() && none.archive.party[0].campChoice.empty() && none.archive.party[0].totalExperience == 457);
}

// Port audit AUD-4ae3f87: training_refund.gd's one-time credit comes over; a record that is not version 2 is
// priced from the ranks (TrainingRefund.prepare).
EI_TEST_CASE(testGodotImportRefundCredit, "godot import: the training refund credit") {
	Fixture ctx;
	const auto mapped = [&ctx](const Value* record) {
		ctx.creditStored = false;
		ctx.creditValue = -1;
		Value source = saveRow();
		Value hero = heroRow();
		if (record) put(hero, "training_refund", *record);
		Value heroes = dict();
		heroes.entries.emplace_back(whole(0), list({hero}));
		put(source, "heroes", heroes);
		return mapCampaign(source, ctx);
	};
	const Value current = dict({{"version", whole(2)}, {"credit", num(80)}});
	Result r = mapped(&current);
	CHECK(r.ok() && !r.archive.party.empty() && ctx.creditStored && ctx.creditValue == 80);
	if (!r.archive.party.empty()) CHECK(r.archive.party[0].refundCredit == 80);
	const Value older = dict({{"version", whole(1)}, {"credit", num(80)}});
	r = mapped(&older);
	CHECK(r.ok() && !ctx.creditStored && !r.archive.party.empty() && r.archive.party[0].refundCredit == 71);  // one rank, bs1
	r = mapped(nullptr);
	CHECK(r.ok() && !ctx.creditStored && !r.archive.party.empty() && r.archive.party[0].refundCredit == 71);
	const Value wrong = dict({{"version", whole(2)}, {"credit", text("80")}});
	r = mapped(&wrong);
	CHECK(r.ok() && !ctx.creditStored && !r.archive.party.empty() && r.archive.party[0].refundCredit == 71);
}

EI_TEST_CASE(testGodotImportIslandFacingAndLimbs, "godot import: island-return yaw and a disabled limb's signed health") {
	Fixture ctx;
	Value source = saveRow();
	Value hero = heroRow();
	Value body = dict({{"parts", list({list({num(1), whole(3)}), list({num(-0.75), whole(0)}), list({num(1.5), whole(3)}),
		list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)})})}});
	put(hero, "body", body);
	Value heroes = dict();
	heroes.entries.emplace_back(whole(0), list({hero}));
	put(source, "heroes", heroes);
	const auto pose = [](double facing) {
		return dict({{"actor", list({text("hero_slot"), whole(0), whole(0)})}, {"pos", vec2(40.5, 60.25)}, {"facing", num(facing)}});
	};
	Value returns = dict();
	// PAR-a924f65: a guest's hero slot 0 and a guest hero sharing the host hero's name stay behind (before: either
	// overwrote the host's hero's pose).
	const auto guest = [](Value actor) { return dict({{"actor", actor}, {"pos", vec2(1, 2)}, {"facing", num(0)}}); };
	returns.entries.emplace_back(text("gipat"), dict({{"zone", text("gz2g")}, {"entrance", whole(2)}, {"poses", list({pose(1.5707963),
		guest(list({text("hero_slot"), whole(1), whole(0)})), guest(list({text("hero"), text("Zak"), whole(1)})), pose(-0.7853982)})}}));
	put(source, "island_returns", returns);
	const Result r = mapCampaign(source, ctx);
	CHECK(r.ok() && r.archive.islandReturns.size() == 1);
	if (!r.ok() || r.archive.islandReturns.size() != 1) return;
	const IslandReturn& back = r.archive.islandReturns[0];
	CHECK(back.allod == "gipat" && back.zone == "gz2g" && back.entrance == 2 && back.poses.size() == 2);
	if (back.poses.size() != 2) return;
	CHECK(back.poses[0].unit == "Zak" && near(back.poses[0].x, 40.5f) && near(back.poses[0].y, 60.25f));
	CHECK(near(back.poses[0].facing, -90.0f, 1e-3f) && near(back.poses[1].facing, 45.0f, 1e-3f));
	const Unit& h = r.archive.party[0];
	CHECK(h.partFractions.size() == 6 && near(h.partFractions[1], -0.75f) && h.partStates[1] == 0 && near(h.partFractions[2], 1.0f));
}

EI_TEST_CASE(testGodotImportPetProgression,"godot import: pet XP, active MOB stats and untouched starting pools") {
	Fixture ctx;
	std::vector<Value> words(42, whole(0));
	words[1] = whole(61);
	words[3] = whole(39);
	words[15] = whole(0x3fc00000);  // attack range as float bits
	words[41] = whole(37 << 16);    // authored tame skill
	Value block = list(words);
	block.type = Type::PackedInt32;
	Value rec = dict({{"prototype", text("Wolf Proto")}, {"need_import", whole(1)}, {"stats", block}});
	Value xp = dict({{"exp", num(120.5)}, {"exp_total", num(500.25)}, {"exp_debt", num(7.5)}, {"pools_initialized", truth(true)},
		{"str", num(16)}, {"dex", num(22)}, {"int", num(28)}, {"perks", list({text("str1"), text("dex1"), text("int1"), text("health1"), text("mana1")})}});
	const Value body = dict({{"mana", num(3.25)}, {"parts", list({list({num(1), whole(3)}), list({num(0.5), whole(3)}),
		list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(0.25), whole(2)})})}});
	Value progressed = dict({{"id", text("grown")}, {"rec", rec}, {"hp", num(20)}, {"mana", num(8)}, {"body", body}, {"xp_stats", xp}});
	Value untouched = dict({{"id", text("untouched")}, {"rec", rec}, {"xp_stats", dict({{"exp", num(17)}, {"exp_debt", num(2)}})}});
	Value legacy = dict({{"id", text("legacy")}, {"rec", rec}});
	put(rec, "need_import", whole(0));
	Value disabled = dict({{"id", text("disabled")}, {"rec", rec}});
	Value source = saveRow();
	put(source, "pets", list({progressed, untouched, legacy, disabled}));
	const Result mapped = mapCampaign(source, ctx);
	CHECK(mapped.ok() && mapped.archive.party.size() == 6);
	if (!mapped.ok() || mapped.archive.party.size() != 6) return;
	const Unit& grown = mapped.archive.party[2];
	CHECK(grown.petRecord && grown.recomputePools && grown.petXp.present);
	CHECK(grown.experience == 120.5f && grown.totalExperience == 500.25f && grown.experienceDebt == 7.5f);
	CHECK(grown.petXp.strength == 19 && grown.petXp.dexterity == 27 && grown.petXp.intelligence == 35);
	CHECK(grown.petXp.healthPerk == 11 && grown.petXp.manaPerk == 13 && grown.skills.empty());
	CHECK(grown.hp == 20 && grown.mana == 3.25f && grown.partFractions.size() == 6 && grown.partFractions[1] == 0.5f);
	CHECK(grown.importStats.size() == 42 && grown.importStats[15] == 0x3fc00000 && grown.importStats[41] == 37 << 16);
	const Unit& uninitialized = mapped.archive.party[3];
	CHECK(uninitialized.petXp.present && !uninitialized.recomputePools && uninitialized.totalExperience == 17);
	CHECK(uninitialized.experience == 17 && uninitialized.experienceDebt == 2 && uninitialized.petXp.intelligence == 25);
	CHECK(!mapped.archive.party[4].petXp.present && !mapped.archive.party[4].recomputePools && mapped.archive.party[4].importStats == grown.importStats);
	CHECK(mapped.archive.party[5].importStats.empty());
}

EI_TEST_CASE(testGodotImportPetOfASharedParty, "AUD-934b5a2: a reference to a pet holds in Lost in Astral's temporary parties") {
	// The wolf attacks the pet "grown". Returns the party index its target came over as: -1 when the pet is not on the field.
	const auto target = [](const char* campaign, const char* current, const char* owner) {
		Fixture ctx;
		ctx.campaign = campaign;
		Value s = saveRow();
		put(s, "campaign_id", text(campaign));
		Value config = *s.find(std::string_view("mod_config"));
		put(config, "campaign", text(campaign));
		put(s, "mod_config", config);
		put(s, "current_party", text(current));
		put(s, "pets", list({dict({{"id", text("grown")}, {"party", text(owner)}, {"rec", dict({{"prototype", text("Wolf Proto")}})}})}));
		Value zones = *s.find(std::string_view("zones"));
		Value here = zoneRow();
		Value ai = *here.find(std::string_view("ai"));
		for (auto& entry : ai.entries)
			if (entry.first.integer() == 200) entry.second = dict({{"attack", dict({{"target", list({text("pet"), text("grown")})}, {"aim", whole(2)}})}});
		put(here, "ai", ai);
		put(zones, "gz1g", here);
		put(s, "zones", zones);
		const Result r = mapCampaign(s, ctx);
		CHECK(r.ok() && r.archive.current.units.size() > 1);
		if (!r.ok() || r.archive.current.units.size() < 2) return -2;
		const int party = r.archive.current.units[1].attackParty;
		CHECK(party < 0 || (party < int(r.archive.party.size()) && r.archive.party[size_t(party)].petRecord));
		return party;
	};
	CHECK(target("lost_in_astral", "", "") >= 0);
	CHECK(target("lost_in_astral", "FSusel", "") >= 0);  // before: -1, the wolf lost its target
	CHECK(target("lost_in_astral", "Shaina", "") == -1);
	CHECK(target("lost_in_astral", "Shaina", "Shaina") >= 0);
	CHECK(target("cursed_lands", "Zak Alone", "") == -1);
	CHECK(target("cursed_lands", "Zak Alone", "Zak Alone") >= 0);
}

EI_TEST_CASE(testGodotImportZone, "godot import: a zone's units by record index, script and world") {
	Fixture ctx;
	const Result r = mapCampaign(saveRow(), ctx);
	CHECK(r.ok());
	const Zone& z = r.archive.current;
	// zone1's five, the quest mob's new one (its wolf is already there), then the added mob's.
	CHECK(z.units.size() == 7);
	const Unit& guard = z.units[0];
	CHECK(guard.present && !guard.dead && near(guard.x, 10.5f) && near(guard.y, 20.5f) && near(guard.hp, 30.0f) && guard.side == 6 && !guard.scriptHidden);
	CHECK(near(guard.placement, 0.25f) && near(guard.yaw, 85.94367f, 1e-3f) && near(guard.mana, 19.0f));
	CHECK(guard.quickItems == std::vector<std::string>({"potion.a"}));
	CHECK(guard.questItems == std::vector<std::string>({"key"}) && guard.pocketsRolled && guard.pockets == std::vector<std::string>({"coin"}));
	CHECK(guard.looted && !guard.dead);  // AUD-974a661: robbed while alive
	// AUD-6982b0c: the timed spells come over as the port's kind 5 (before: dropped with a note); the arrow is not kept
	// by a native save either.
	CHECK(z.runningSpells.size() == 3);
	if (z.runningSpells.size() == 3) {
		const Spell& tp = z.runningSpells[0];
		CHECK(tp.kind == 5 && tp.spell == "teleport" && tp.caster != -1 && tp.counter == 31 && tp.ticks == 1 && near(tp.pointX, 5.0f) && near(tp.pointY, 6.0f));
		const Spell& fw = z.runningSpells[1];
		CHECK(fw.kind == 5 && fw.spell == "fireworks" && fw.caster == -1 && fw.counter == 20 && fw.ticks == 40 && near(fw.radius, 10.0f) && near(fw.pointX, 7.0f));
		const Spell& cv = z.runningSpells[2];
		CHECK(cv.kind == 5 && cv.spell == "clairvoyence" && cv.caster == tp.caster && cv.counter == 15 && near(cv.radius, 28.0f) && near(cv.pointY, 10.0f));
	}
	// AUD-37e8e0c: the host's LMP body comes over dead with its loot as the port's specs; another player's stays behind.
	CHECK(z.lmpBodies.size() == 1);
	if (z.lmpBodies.size() == 1) {
		const Unit& body = z.lmpBodies[0];
		CHECK(body.dead && body.hp == 0 && body.lmpOwner == 0 && body.prototype == "Human Hero" && near(body.x, 5.0f) && near(body.y, 6.0f));
		CHECK(body.loot == std::vector<std::string>({"money[27]", "potion.a[2]", "key[1]"}) && near(body.yaw, -57.29578f, 1e-3f));
		CHECK(near(body.poolLeft, 2.5f));  // PAR-1c0f2f3: the pool still to come (before: -1, dropped)
	}
	CHECK(std::none_of(r.notes.begin(), r.notes.end(), [](const std::string& n) { return n.find("bodies lying in a zone were dropped") != std::string::npos; }));
	CHECK(std::any_of(r.notes.begin(), r.notes.end(), [](const std::string& n) { return n.find("Other network players' heroes' bodies") != std::string::npos; }));
	// AUD-49c2477: running tornadoes come over (before: dropped with a note); a five-field row has age 0.
	CHECK(z.tornadoes == std::vector<float>({1, 2, 0.5f, -0.5f, 30, 4, 3, 4, 0, 1, 20, 0}));
	// AUD-00afbe9: the script's sources come over as the port's journal keeps them (before: dropped with a note).
	CHECK(z.fxState && z.fxAuto == -3 && z.fx.size() == 3);
	if (z.fx.size() == 3) {
		CHECK(z.fx[0].name == "CreateParticleSource" && z.fx[0].id == -1 && z.fx[0].args.size() == 6 && z.fx[0].args[5].kind == 2 && z.fx[0].args[5].str == "fire");
		CHECK(z.fx[1].name == "AttachParticleSource" && z.fx[1].args[1].kind == 3 && z.fx[1].args[1].obj == 100);
		CHECK(z.fx[2].name == "CreatePointLight" && z.fx[2].id == 5 && z.fx[2].args.size() == 8);
	}
	CHECK(guard.calmBusy && guard.calmUntilLeft == 3.5 && guard.calmLook.size() == 1 && guard.calmLook[0].rest);
	// PAR-51f014a: [0.5 rad, 16 ticks, rest, 0.25 rad per tick] in Unreal units (before: copied raw, 0.5 / 16 / 0.25).
	if (!guard.calmLook.empty())
		CHECK(near(guard.calmLook[0].yaw, -28.64789f, 1e-3f) && near(guard.calmLook[0].hold, 0.88f, 1e-4f) && near(guard.calmLook[0].turnRate, 260.4354f, 1e-2f));
	CHECK(guard.calmWalk && near(guard.calmWalkX, 70.0f) && guard.supportPost && near(guard.postToY, 4.0f));
	CHECK(guard.alerted && guard.alarmLeft == 12);
	CHECK(guard.noticedSpawn == std::vector<int>({1, -1}) && guard.noticedParty == std::vector<int>({-1, 0}));
	CHECK(guard.suspicion.has && guard.suspicion.active && guard.suspicion.age0 == 10 && guard.suspicion.ageLast == 2 && guard.suspicion.seenCorpses == std::vector<int>({2}));
	CHECK(guard.suspicion.lookTicks == std::vector<int>({16}) && near(guard.suspicion.m, 900.0f));
	const Unit& wolf = z.units[1];
	CHECK(wolf.scriptHidden && wolf.gait == 1 && wolf.attackParty == 0 && wolf.attackSpawn == -1);
	CHECK(wolf.tameStage == 1 && wolf.tameSide == 0 && wolf.tameOriginalSide == 3 && wolf.peaceSides == std::vector<int>({4}));
	CHECK(wolf.hostility == std::vector<int>({0, 9}));
	CHECK(wolf.phaseZone == "gz1g" && wolf.phaseKind == 1 && near(wolf.phaseLock, 0.25f) && near(wolf.phaseCooldown, 1.5f));
	CHECK(near(wolf.phaseBlowIn, 0.1f) && wolf.phaseBlowParty == 0 && near(wolf.phaseBlowReach2, 4.0f));
	CHECK(wolf.phaseBlowLands && wolf.phaseBlowBackstab);
	CHECK(wolf.phaseCastParty == 0 && wolf.phaseCastSpawn == -1 && near(wolf.phaseCastLeft, 0.75f));  // AUD-bcf6aea
	CHECK(guard.phaseCastParty == -1 && guard.phaseCastSpawn == -1 && guard.phaseCastLeft == 0.0f);
	CHECK(!guard.phaseBlowBackstab);
	CHECK(z.units[2].dead && z.units[2].loot == std::vector<std::string>({"money [2]"}));
	CHECK(!z.units[3].present && z.units[3].looted);
	CHECK(!z.units[4].present && !z.units[4].looted);
	// Past a record an added file repeats, the next one keeps Unreal's index (AddMob renumbers, it does not skip).
	{
		Value s = saveRow();
		Value zones = *s.find(std::string_view("zones"));
		Value here = zoneRow();
		put(here, "added", list({text("repeats.mob")}));
		Value units = *here.find(std::string_view("units"));
		units.entries.emplace_back(whole(960), list({num(42), num(43), num(5), whole(2), truth(false), dict(), num(0), num(0)}));
		put(here, "units", units);
		put(zones, "gz1g", here);
		put(s, "zones", zones);
		const Result repeated = mapCampaign(s, ctx);
		CHECK(repeated.ok() && repeated.archive.current.units.size() == 8);
		const std::vector<Unit>& list8 = repeated.archive.current.units;
		CHECK(list8[6].mobName == "GuardAgain" && !list8[6].present && !list8[6].untouched);
		CHECK(list8[7].mobName == "After" && list8[7].present && near(list8[7].x, 42.0f));
		CHECK(list8[0].present && near(list8[0].x, 10.5f));  // the id's first record has the row
	}
	CHECK(z.addedMobs == std::vector<std::string>({"extra.mob"}));
	CHECK(z.levers.size() == 1 && z.levers[0].nid == 77 && z.levers[0].state == 1 && !z.levers[0].enabled && z.levers[0].science == std::vector<int>({0, 1, 2}));
	CHECK(z.traps.size() == 2 && !z.traps[0].active && z.traps[0].timer == 5 && z.traps[0].mask == 2 && z.traps[0].hasMask);
	// AUD-0733951: an older row keeps the map's mask (before: -1, every faction).
	CHECK(z.traps[1].nid == 89 && z.traps[1].active && z.traps[1].timer == 3 && !z.traps[1].hasMask && z.traps[1].mask == 0);
	CHECK(z.pools.size() == 1 && z.pools[0].age == 5 && z.diplomacy.size() == 1024);
	CHECK(z.scriptState && z.timeFixed && z.liaPatch && z.liaRevision == 3 && z.questSource == "q:quest" && z.left == 9.25);
	CHECK(z.globals.at("G").kind == 3 && z.globals.at("G").obj == 100);
	CHECK(z.globals.at("H").kind == 3 && z.globals.at("H").obj == scriptidentity::PartyBase);  // Godot's fresh id gives way to the hero's slot
	CHECK(z.globals.at("O").obj == 77 && z.globals.at("N").kind == 1 && z.globals.at("N").num == 3 && z.globals.at("S").str == "hi");
	CHECK(z.globals.at("Gone").kind == 0 && z.globals.at("Other").kind == 0);  // another player's hero
	CHECK(z.globals.at("Grp").kind == 4 && z.globals.at("Grp").group == std::vector<int64_t>({100, 0, 200}));
	CHECK(z.threads.size() == 1);
	const ScriptThread& t = z.threads[0];
	CHECK(t.name == "WorldScript" && t.source == "q:quest" && t.sleeping && !t.waiting && t.sleepTicks == 9 && t.waitUnit == 200);
	CHECK(t.frames.size() == 2 && t.frames[0].i == 2 && !t.frames[0].loop && t.frames[1].loop && t.frames[1].k == 1 && t.frames[1].forVar == "i" && t.frames[1].items == std::vector<int64_t>({100, 200}));
	CHECK(z.areas.size() == 2 && z.areas[0].id == 4 && !z.areas[0].round && z.areas[0].d == 4 && z.areas[1].round && z.areas[1].a == 5 && z.areas[1].c == 7);
	CHECK(z.alarms && z.alarmOn[0] && z.alarmTime[0] == 5 && z.alarmX[0] == 7);
	CHECK(z.quests.size() == 1 && z.quests[0].id == "q1" && z.quests[0].kinds[0] == "QObjArea" && z.quests[0].done[0] && z.quests[0].cur == 1 && z.quests[0].defined);
}

EI_TEST_CASE(testGodotImportStoryOrders, "godot import: a waiting script keeps its ordered unit queue") {
	Fixture fixture;
	Value save = saveRow();
	Value zone = zoneRow();
	Value vm = *zone.find("vm");
	const Value npc = dict({{"u", whole(100)}});
	const Value hero = dict({{"u", whole(100)}, {"h", list({whole(0), whole(0)})}});
	const Value wrongRole = dict({{"u", whole(100)}, {"h", list({whole(0), whole(0)})}, {"role", text("other role")}});
	const Value otherPlayer = dict({{"u", whole(100)}, {"h", list({whole(1), whole(0)})}});
	const Value move = dict({{"type", text("move")}, {"story_move", truth(true)}, {"run", truth(true)}, {"to", vec2(54, 81.4)}});
	const Value turn = dict({{"type", text("rotate")}, {"story", truth(true)}, {"angle", num(1.5707963267948966)}});
	const Value clip = dict({{"type", text("anim")}, {"story", truth(true)}, {"name", text("uspecial13")}});
	const Value follow = dict({{"type", text("follow")}, {"story", truth(true)}, {"dist", num(2)}, {"target", hero}});
	const Value attack = dict({{"type", text("attack")}, {"story", truth(true)}, {"ai", truth(true)}, {"aim", whole(-1)}, {"target", npc}});
	const Value cast = dict({{"type", text("cast")}, {"story", truth(true)}, {"spell", text("healing")}, {"point", vec2(12.5, 13.25)}});
	put(vm, "instances", list({dict({{"s", text("VTriger#0#119")}, {"b", whole(0)}, {"k", truth(true)},
		{"f", list({dict({{"i", whole(6)}})})}, {"wu", npc}})}));
	put(vm, "story_orders", list({
		dict({{"actor", npc}, {"orders", list({clip, move, turn, follow})}}),
		dict({{"actor", hero}, {"orders", list({attack, cast})}}),
		dict({{"actor", wrongRole}, {"orders", list({move})}}),
		dict({{"actor", otherPlayer}, {"orders", list({move})}}),
		dict({{"actor", npc}, {"orders", list({dict({{"type", text("follow")}, {"target", otherPlayer}}), dict({{"type", text("unknown")}})})}})
	}));
	put(zone, "vm", vm);
	Value zones = *save.find("zones");
	put(zones, "gz1g", zone);
	put(zones, "bz1g", zone);
	put(save, "zones", zones);
	const Result result = mapCampaign(save, fixture);
	CHECK(result.ok());
	const auto check = [](const Zone& imported) {
		CHECK(imported.threads.size() == 1 && imported.threads.front().waitUnit == 100);
		CHECK(imported.storyOrders.size() == 6);
		if (imported.storyOrders.size() != 6) return;
		const auto& q = imported.storyOrders;
		CHECK(q[0].actor == 100 && q[0].kind == StoryCommandKind::Clip && q[0].name == "uspecial13");
		CHECK(q[1].actor == 100 && q[1].kind == StoryCommandKind::Move && q[1].run && near(q[1].x, 54) && near(q[1].y, 81.4f));
		CHECK(q[2].kind == StoryCommandKind::Turn && near(q[2].yaw, -90));
		CHECK(q[3].kind == StoryCommandKind::Follow && q[3].target == scriptidentity::PartyBase);
		CHECK(q[4].actor == scriptidentity::PartyBase && q[4].kind == StoryCommandKind::Attack && q[4].target == 100);
		CHECK(q[5].kind == StoryCommandKind::Cast && q[5].name == "healing" && near(q[5].x, 12.5f) && near(q[5].y, 13.25f));
	};
	check(result.archive.current);
	const auto found = std::find_if(result.archive.zones.begin(), result.archive.zones.end(), [](const Zone& row) { return row.id == "bz1g"; });
	CHECK(found != result.archive.zones.end());
	if (found != result.archive.zones.end()) check(*found);

	// A resolved recognized command with unusable data cannot leave a live
	// SleepUntilIdle thread in a world without its move.
	put(vm, "story_orders", list({dict({{"actor", npc}, {"orders", list({
		dict({{"type", text("move")}, {"to", vec3(1, 2, 3)}})
	})}})}));
	put(zone, "vm", vm);
	put(zones, "gz1g", zone);
	put(save, "zones", zones);
	CHECK(mapCampaign(save, fixture).refusal == Refusal::Damaged);
}

EI_TEST_CASE(testGodotImportLeverMotion, "godot import: ordinary and fast mechanism motion preserve their clocks") {
	Fixture ctx;
	Value save = saveRow();
	Value zones = *save.find(std::string_view("zones"));
	Value here = zoneRow();
	Value levers = *here.find(std::string_view("levers"));
	const auto row = [&](int nid, int state, double pose, Value motion) {
		levers.entries.emplace_back(whole(nid), list({whole(state), num(pose), truth(false), motion}));
	};
	const Value ordinary = dict({{"kind", text("ordinary")}, {"v", whole(1)}, {"from", num(-.1)},
		{"target", num(1)}, {"ticks", num(10)}, {"elapsed", num(3.25)}});
	const Value fast = dict({{"v", whole(1)}, {"seq", whole(5)}, {"stage", whole(0)}, {"physical", num(1)},
		{"from", num(1)}, {"target", num(0)}, {"elapsed", whole(2)}, {"total", whole(6)}});
	row(78, 1, .1475, ordinary);
	row(79, 0, .60, fast);
	Value malformed = ordinary;
	put(malformed, "elapsed", num(11.25));
	row(80, 1, .5, malformed);
	Value completed = fast;
	put(completed, "stage", whole(1));
	put(completed, "physical", num(0));
	put(completed, "elapsed", whole(6));
	row(81, 0, 0, completed);
	Value invalidFast = fast;
	put(invalidFast, "physical", num(0));
	row(82, 0, .60, invalidFast);

	put(here, "levers", levers);
	put(zones, "gz1g", here);
	put(save, "zones", zones);
	const Result mapped = mapCampaign(save, ctx);
	CHECK(mapped.ok() && mapped.archive.current.levers.size() == 6);
	const auto& rows = mapped.archive.current.levers;
	CHECK(rows[0].motion.kind == LeverMotion::None && rows[0].science == std::vector<int>({0, 1, 2}));
	const auto& slow = rows[1].motion;
	CHECK(rows[1].state == 1 && near(rows[1].t, .1475f) && !rows[1].enabled);
	CHECK(slow.kind == LeverMotion::Ordinary && near(slow.from, -.1f) && slow.target == 1 && slow.ticks == 10
		&& slow.elapsed == 3.25f && slow.physical == 1);
	const auto& drop = rows[2].motion;
	CHECK(rows[2].state == 0 && near(rows[2].t, .60f) && drop.kind == LeverMotion::Fast);
	CHECK(near(drop.from, .60f) && drop.target == 0 && drop.ticks == 4 && drop.elapsed == 0 && drop.physical == 1
		&& drop.fastTotal == 4);
	CHECK(rows[3].motion.kind == LeverMotion::None && rows[3].t == .5f);
	CHECK(rows[4].motion.kind == LeverMotion::None && rows[4].t == 0);
	CHECK(rows[5].motion.kind == LeverMotion::None && near(rows[5].t, .60f));
}

EI_TEST_CASE(testGodotImportRefusals, "godot import: a save that would load broken is refused with its reason") {
	Fixture ctx;
	const auto refused = [&ctx](Value save) { return mapCampaign(save, ctx); };
	CHECK(refused(list()).refusal == Refusal::NotASave);
	CHECK(refused(dict()).refusal == Refusal::NotASave);
	{ Value s = saveRow(); put(s, "version", whole(9)); CHECK(refused(s).refusal == Refusal::FromNewerGame); }
	{ Value s = saveRow(); put(s, "campaign_id", text("lost_in_astral")); const Result r = refused(s); CHECK(r.refusal == Refusal::WrongCampaign && r.detail == "lost_in_astral"); }
	{ Value s = saveRow(); put(s, "heroes", dict()); CHECK(refused(s).refusal == Refusal::NoParty); }
	{ Value s = saveRow(); put(s, "current_zone", text("nowhere")); const Result r = refused(s); CHECK(r.refusal == Refusal::UnknownZone && r.detail == "nowhere"); }
	{
		Value s = saveRow();
		Value hero = heroRow();
		put(hero, "prototype", text("Nobody"));
		Value heroes = dict();
		heroes.entries.emplace_back(whole(0), list({hero}));
		put(s, "heroes", heroes);
		const Result r = refused(s);
		CHECK(r.refusal == Refusal::UnknownPrototype && r.detail == "Nobody");
	}
	{
		Value s = saveRow();
		Value config = *s.find(std::string_view("mod_config"));
		put(config, "packages", list({dict({{"id", text("bigmod")}, {"version", text("2")}, {"gameplay", truth(true)}})}));
		put(s, "mod_config", config);
		const Result r = refused(s);
		CHECK(r.refusal == Refusal::RequiredMods && r.detail.find("bigmod") != std::string::npos);
	}
	{
		Value s = saveRow();
		Value config = *s.find(std::string_view("mod_config"));
		put(config, "sandbox", truth(true));
		put(s, "mod_config", config);
		CHECK(refused(s).refusal == Refusal::Sandbox);
	}
	CHECK(std::string(refusalKey(Refusal::Damaged)).find("damaged") != std::string::npos);
	// A version-1 save has no campaign id: it is the original campaign's.
	{ Value s = saveRow(); s.entries.erase(std::remove_if(s.entries.begin(), s.entries.end(), [](const auto& e) { return e.first.s == "campaign_id" || e.first.s == "version"; }), s.entries.end()); CHECK(refused(s).ok()); }
	Fixture other;
	other.campaign = "lost_in_astral";
	CHECK(mapCampaign(saveRow(), other).refusal == Refusal::WrongCampaign);
}

EI_TEST_CASE(testGodotImportOlderAndOther, "godot import: older saves, co-op and scripted parties") {
	Fixture ctx;
	Value s = saveRow();
	put(s, "zones", dict());
	put(s, "campaign_time", Value());
	Result r = mapCampaign(s, ctx);
	CHECK(r.ok());
	// day and hour stand in for the elapsed clock; the zone stays as the map has it.
	CHECK(r.archive.gameHours == 24.0 + 9.5);
	for (const Unit& u : r.archive.current.units) CHECK(u.untouched);
	CHECK(r.archive.current.units.size() == 5);
	// A hero other than the default, and a second member: their own records, in order.
	Value hero = heroRow();
	put(hero, "prototype", text("Merc Proto"));
	put(hero, "unit_name", text("Shaina"));
	Value second = heroRow();
	put(second, "unit_name", text("Hero2"));
	Value belt = heroRow();
	put(belt, "quick", list({text("a"), text("b"), text("c"), text("d"), text("e")}));
	Value heroes = dict();
	heroes.entries.emplace_back(whole(0), list({hero, second, belt}));
	heroes.entries.emplace_back(whole(1), list({heroRow()}));
	s = saveRow();
	put(s, "heroes", heroes);
	put(s, "mercs", dict());
	r = mapCampaign(s, ctx);
	CHECK(r.ok() && r.archive.party.size() == 3);
	CHECK(r.archive.party[0].roster && r.archive.party[0].mobName == "Shaina" && r.archive.party[1].roster && r.archive.party[1].mobName == "Hero2");
	CHECK(r.archive.party[2].quickItems.size() == 4);  // cap_belts: the fifth goes to the bag
	bool capped = false, joiners = false;
	for (const auto& [k, n] : r.archive.bag) capped = capped || (k == "e" && n == 1);
	for (const std::string& n : r.notes) joiners = joiners || n.find("host") != std::string::npos;
	CHECK(capped && joiners);
	// Another party's bag and roster wait in Parties; the current party's name is kept.
	s = saveRow();
	put(s, "current_party", text("Zak Alone"));
	put(s, "parties", dict({{"", list({heroRow()})}}));
	put(s, "party_bags", dict({{"", dict({{"items", list({text("sword"), text("sword")})}, {"money", whole(5)}})}}));
	r = mapCampaign(s, ctx);
	CHECK(r.ok() && r.archive.currentParty == "Zak Alone" && r.archive.parties.size() == 1);
	CHECK(r.archive.parties[0].name.empty() && r.archive.parties[0].money == 5 && r.archive.parties[0].bag[0].second == 2 && r.archive.parties[0].members.size() + 0 >= 1);
	CHECK(r.archive.parties[0].members[0].pending && r.archive.parties[0].members[0].noPosition);
}

EI_TEST_CASE(testGodotImportPaths, "godot import: where the saves are, and what a slot may be called") {
	Environment win;
	win.appData = "C:\\Users\\\xd0\x98\xd0\xb2\xd0\xb0\xd0\xbd \xd0\x9f\\AppData\\Roaming\\";
	win.exeDir = "D:/Games/Cursed Lands/";
	const std::vector<std::string> dirs = godotUserDirs(win);
	CHECK(dirs.size() == 3);
	CHECK(dirs[0] == "D:/Games/Cursed Lands/data/godot/app_userdata/Cursed Lands");
	CHECK(dirs[2] == "C:/Users/\xd0\x98\xd0\xb2\xd0\xb0\xd0\xbd \xd0\x9f/AppData/Roaming/Godot/app_userdata/Cursed Lands");
	Environment linux;
	linux.windows = false;
	linux.home = "/home/a b";
	const auto penguin = godotUserDirs(linux);
	CHECK(penguin.size() == 1 && penguin[0] == "/home/a b/.local/share/godot/app_userdata/Cursed Lands");
	linux.xdgDataHome = "/data";
	CHECK(godotUserDirs(linux).front() == "/data/godot/app_userdata/Cursed Lands");
	Environment mac;
	mac.windows = false;
	mac.mac = true;
	mac.home = "/Users/a";
	CHECK(godotUserDirs(mac).front() == "/Users/a/Library/Application Support/Godot/app_userdata/Cursed Lands");
	CHECK(safeSlot("save12") == "save12" && safeSlot("route_wolf-2") == "route_wolf-2" && safeSlot("quick") == "quick");
	for (const char* bad : {"", "../x", "a/b", "a\\b", "c:", "name with space", "\xd0\x98"}) CHECK(safeSlot(bad).empty());
	CHECK(safeSlot(std::string(65, 'a')).empty());
	CHECK(saveLedgerKey("c", "saves/a.sav", 10, 20) != saveLedgerKey("c", "saves/a.sav", 11, 20));
	CHECK(saveLedgerKey("c", "saves/a.sav", 10, 20) != saveLedgerKey("c", "saves/a.sav", 10, 21));
	// Audit 2026-11-10 P2: two profiles' saves at the same relative path, size and time are different sources.
	CHECK(sourceLedgerKey("c", "C:/Users/a/AppData/Roaming/Godot/app_userdata/Cursed Lands/saves/a.sav", 10, 20)
		!= sourceLedgerKey("c", "D:/Portable/Godot/app_userdata/Cursed Lands/saves/a.sav", 10, 20));
	CHECK(sourceLedgerKey("c", "C:\\Users\\A\\saves\\a.sav", 10, 20) == sourceLedgerKey("c", "c:/users/a/saves/a.sav", 10, 20));
	CHECK(sourceLedgerKey("c", "/x/a.sav", 10, 20) != saveLedgerKey("c", "a.sav", 10, 20));
	// Only outcomes the same bytes would meet again are final; a write failure is never recorded.
	CHECK(refusalFinal(Refusal::Damaged) && refusalFinal(Refusal::NotASave) && refusalFinal(Refusal::Sandbox));
	CHECK(!refusalFinal(Refusal::UnknownZone) && !refusalFinal(Refusal::UnknownPrototype) && !refusalFinal(Refusal::RequiredMods));
	CHECK(!refusalFinal(Refusal::FromNewerGame) && !refusalFinal(Refusal::ZoneRecords) && !refusalFinal(Refusal::None));
}

EI_TEST_CASE(testGodotImportUntrustedMapping, "godot import: wrong shapes in a decoded save do not crash the mapping") {
	Fixture ctx;
	uint32_t lfsr = 0x77e1;
	const auto next = [&lfsr]() { lfsr ^= lfsr << 13; lfsr ^= lfsr >> 17; lfsr ^= lfsr << 5; return lfsr; };
	const Value junk[] = {Value(), whole(-1), num(1e300), text("x"), list(), dict(), truth(true), vec2(1, 2), list({list(), Value(), text("q")}), dict({{"u", text("no")}})};
	std::function<void(Value&, int)> damage = [&](Value& v, int depth) {
		if (v.isDict()) {
			for (auto& [k, x] : v.entries) {
				if (next() % 7 == 0) x = junk[next() % 10];
				else if (depth < 6) damage(x, depth + 1);
			}
		} else if (v.isList()) {
			for (Value& x : v.items) {
				if (next() % 7 == 0) x = junk[next() % 10];
				else if (depth < 6) damage(x, depth + 1);
			}
		}
	};
	for (int round = 0; round < 300; ++round) {
		Value s = saveRow();
		damage(s, 0);
		const Result r = mapCampaign(s, ctx);
		CHECK(r.ok() || r.refusal != Refusal::None);
	}
}

EI_TEST_CASE(testVariantContainerBudget, "AUD-615fb49: a container larger than the node budget is refused") {
	Limits tight;
	tight.maxNodes = 8;
	std::vector<uint8_t> list = {0x1c, 0, 0, 0, 0x00, 0x10, 0, 0};  // an array of 4096 nils
	list.resize(list.size() + 4096 * 4, 0);
	const Decoded a = decode(list.data(), list.size(), tight);
	CHECK(!a.ok && a.error.find("too many values") != std::string::npos);
	std::vector<uint8_t> dict = {0x1b, 0, 0, 0, 0x00, 0x10, 0, 0};  // a dictionary of 4096 nil pairs
	dict.resize(dict.size() + 4096 * 8, 0);
	const Decoded b = decode(dict.data(), dict.size(), tight);
	CHECK(!b.ok && b.error.find("too many values") != std::string::npos);
}

namespace {
struct LegacyHost : ei::script::Host {
	ei::script::Value call(const std::string&, const std::vector<ei::script::Value>&, bool& known) override {
		known = false;
		return ei::script::Value();
	}
	bool valid(int64_t id) const override { return id > 0; }
};
// Resumes two saved WorldScript rows after their first statement: the base's sets a to 10, the added mob's b to 100.
// Returns how many rows were dropped.
int resumeWorlds(bool sourcesSaved, float& a, float& b) {
	using namespace ei::script;
	Program prog = Program::parse("GlobalVars ( a : float, b : float )\nWorldScript\n(\n\ta = 1\n\ta = 10\n)\n");
	const std::vector<std::string> errors = mergeScript(prog, "WorldScript\n(\n\tb = 1\n\tb = 100\n)\n", "x", "add:x");
	CHECK(errors.empty());
	for (const std::string& e : errors) std::printf("merge: %s\n", e.c_str());
	LegacyHost host;
	VM vm(std::move(prog), &host);
	VM::SavedState s;
	for (const char* source : {"", "add:x"}) {
		VM::SavedInstance row;
		row.name = "WorldScript";
		row.source = sourcesSaved ? source : "";
		row.sourcePresent = sourcesSaved;
		VM::SavedFrame frame;
		frame.i = 1;
		row.frames.push_back(frame);
		s.instances.push_back(row);
	}
	const int dropped = vm.restoreState(s);
	for (int i = 0; i < 3; ++i) vm.tick(0.055f);
	a = VM::num(vm.globals["a"]);
	b = VM::num(vm.globals["b"]);
	return dropped;
}
}  // namespace

EI_TEST_CASE(testGodotImportLegacyWorldSources, "godot import: rows without a source bind only the first to the base") {
	// AUD-088fad8: an older Godot record names no "src". vm.gd binds the first such WorldScript to the zone's body and
	// refuses the later ones; the port read every missing source as "" and marked it known, so each row resumed the
	// base body and the added mob's continuation ran the base's commands.
	Fixture fixture;
	Value save = saveRow();
	Value zone = zoneRow();
	Value vm = *zone.find("vm");
	put(vm, "instances", list({dict({{"s", text("WorldScript")}, {"k", truth(false)}, {"b", whole(-1)}}),
		dict({{"s", text("WorldScript")}, {"src", text("")}, {"k", truth(false)}, {"b", whole(-1)}})}));
	put(zone, "vm", vm);
	Value zones = *save.find("zones");
	put(zones, "gz1g", zone);
	put(save, "zones", zones);
	const Result result = mapCampaign(save, fixture);
	CHECK(result.ok());
	const auto& threads = result.archive.current.threads;
	CHECK(threads.size() == 2 && !threads[0].sourcePresent && threads[1].sourcePresent);

	float a = 0, b = 0;
	CHECK(resumeWorlds(true, a, b) == 0 && a == 10.f && b == 100.f);  // named sources: each body resumes
	CHECK(resumeWorlds(false, a, b) == 1 && a == 10.f && b == 0.f);  // unnamed: the base once, the second refused
}

EI_TEST_CASE(testGodotImportSignedEffectCounters, "AUD-c8400f1: godot import keeps an effect's exact signed counter") {
	const auto parts = [] {
		return list({list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}),
			list({num(1), whole(3)}), list({num(1), whole(3)})});
	};
	for (const int64_t ticks : {int64_t(0), int64_t(-1), int64_t(-2147483647 - 1), int64_t(1)}) {
		Fixture ctx;
		Value source = saveRow();
		Value hero = heroRow();
		put(hero, "body", dict({{"parts", parts()}, {"magic", list({list({text("feeblemind"), num(0.0),
			dict({{"no_cast", truth(true)}, {"_effect_ticks", whole(ticks)}})})})}}));
		Value heroes = dict();
		heroes.entries.emplace_back(whole(0), list({hero}));
		put(source, "heroes", heroes);
		const Result r = mapCampaign(source, ctx);
		CHECK(r.ok() && !r.archive.party.empty());
		if (!r.ok() || r.archive.party.empty()) return;
		const Unit& h = r.archive.party[0];
		// Before: 0, -1 and the minimum were dropped.
		CHECK(h.effects.size() == 1 && h.effects[0].name == "feeblemind" && h.effects[0].ticks == int(ticks) && h.effects[0].noCast);
	}
	// A time-derived counter with nothing left is still no effect.
	Fixture ctx;
	Value source = saveRow();
	Value hero = heroRow();
	put(hero, "body", dict({{"parts", parts()}, {"magic", list({list({text("feeblemind"), num(0.0), dict({{"no_cast", truth(true)}})})})}}));
	Value heroes = dict();
	heroes.entries.emplace_back(whole(0), list({hero}));
	put(source, "heroes", heroes);
	const Result r = mapCampaign(source, ctx);
	CHECK(r.ok() && !r.archive.party.empty() && r.archive.party[0].effects.empty());
}

EI_TEST_CASE(testGodotImportLegacyLeverUse, "AUD-5b3fb82: a legacy Godot lever row is marked, an exact one keeps its flag") {
	Value levers = dict();
	levers.entries.emplace_back(whole(1), list({whole(1), num(1)}));                                  // legacy, two fields
	levers.entries.emplace_back(whole(2), list({whole(1), num(1), truth(true)}));                     // legacy, three fields
	levers.entries.emplace_back(whole(3), list({whole(1), num(1), truth(false), dict({{"use_v", whole(1)}})}));  // exact, used
	levers.entries.emplace_back(whole(4), list({whole(1), num(1), truth(true), dict({{"use_v", whole(1)}})}));   // exact, re-enabled
	levers.entries.emplace_back(whole(5), whole(1));                                                   // the oldest: a bare state
	Value zone = zoneRow();
	put(zone, "levers", levers);
	Value source = saveRow();
	put(source, "zones", dict({{"gz1g", zone}}));
	Fixture ctx;
	const Result r = mapCampaign(source, ctx);
	CHECK(r.ok());
	if (!r.ok()) return;
	const auto at = [&](int64_t nid) -> const Lever* {
		for (const Lever& l : r.archive.current.levers) if (l.nid == nid) return &l;
		return nullptr;
	};
	for (int64_t nid : {1, 2, 3, 4, 5}) CHECK(at(nid) != nullptr);
	if (!at(1) || !at(2) || !at(3) || !at(4) || !at(5)) return;
	CHECK(!at(1)->exactUse && at(1)->enabled);
	CHECK(!at(2)->exactUse && at(2)->enabled);
	CHECK(at(3)->exactUse && !at(3)->enabled);
	CHECK(at(4)->exactUse && at(4)->enabled);
	CHECK(!at(5)->exactUse);
}

EI_TEST_CASE(testGodotImportLegacyEffectSeconds, "AUD-f227646: godot import keeps a legacy effect's sub-tick and fractional time") {
	const auto parts = [] {
		return list({list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}), list({num(1), whole(3)}),
			list({num(1), whole(3)}), list({num(1), whole(3)})});
	};
	const auto ticksFor = [&](double left) -> int {
		Fixture ctx;
		Value source = saveRow();
		Value hero = heroRow();
		put(hero, "body", dict({{"parts", parts()}, {"magic", list({list({text("feeblemind"), num(left), dict({{"no_cast", truth(true)}})})})}}));
		Value heroes = dict();
		heroes.entries.emplace_back(whole(0), list({hero}));
		put(source, "heroes", heroes);
		const Result r = mapCampaign(source, ctx);
		if (!r.ok() || r.archive.party.empty()) return -100;
		const Unit& h = r.archive.party[0];
		return h.effects.empty() ? -1 : h.effects[0].ticks;
	};
	CHECK(ticksFor(0.02) == 1);        // under half a tick (before: dropped)
	CHECK(ticksFor(0.055) == 1);       // an exact tick
	CHECK(ticksFor(0.11) == 2);        // two exact ticks
	CHECK(ticksFor(0.08) == 2);        // a fractional deadline covers its second tick (before: 1)
	CHECK(ticksFor(5.5) == 100);       // near-integral: as counted
	CHECK(ticksFor(0.0) == -1);        // nothing left: no effect
	CHECK(ticksFor(-1.0) == -1);
}

EI_TEST_CASE(testGodotImportInvestigationGlance, "PAR-8059286: a suspicious NPC's glance comes over as Unreal yaw and seconds") {
	const auto slot = [](Value& d, const std::string& k) -> Value& {
		for (auto& [key, x] : d.entries)
			if (key.s == k) return x;
		return d;
	};
	Fixture ctx;
	Value source = saveRow();
	Value& ctl = slot(slot(slot(slot(source, "zones"), "gz1g"), "pool_membership"), "controllers").items[0];
	// ai.gd's suspicion wait: {t: seconds left, face: EI radians} (before: read as "left" and "angle", both lost).
	put(ctl, "investigation_order", dict({{"type", text("wait")}, {"t", num(0.825)}, {"face", num(1.0)}, {"calm", truth(true)}, {"susp", truth(true)}}));
	const Result r = mapCampaign(source, ctx);
	CHECK(r.ok() && !r.archive.current.units.empty());
	if (!r.ok() || r.archive.current.units.empty()) return;
	const Suspicion& s = r.archive.current.units[0].suspicion;  // the guard, unit 100
	CHECK(s.has && s.orderKind == 3);
	CHECK(near(s.glanceYaw, -57.29578f, 1e-3f));
	CHECK(near(s.glanceLeft, 0.825f));
}

EI_TEST_CASE(testGodotImportDetachedBodies, "PAR-0dd0c93: a dead unit left in a zone comes over dead with its loot; a looted pet's body does not stand up") {
	const auto slot = [](Value& d, const std::string& k) -> Value& {
		for (auto& [key, x] : d.entries)
			if (key.s == k) return x;
		return d;
	};
	Fixture ctx;
	Value source = saveRow();
	Value& z = slot(slot(source, "zones"), "gz1g");
	// campaign_state.gd store_zone: a dead hireling left here (units row with 0 health, in "dead", its loot, blood pool and
	// bag), and a looted pet's body (in "detached" and "looted", no units row).
	put(z, "detached", list({dict({{"prototype", text("Merc Proto")}, {"name", text("merc4")}, {"nid", whole(800)}, {"position", vec3(3, 4, 0)}}),
		dict({{"prototype", text("Wolf Proto")}, {"nid", whole(801)}, {"position", vec3(5, 6, 0)}})}));
	slot(z, "units").entries.emplace_back(whole(800), list({num(3), num(4), num(0), whole(3), truth(false), dict(), num(0), num(0)}));
	slot(z, "dead").items.push_back(whole(800));
	slot(z, "looted").items.push_back(whole(801));
	slot(z, "loot").entries.emplace_back(whole(800), list({text("sword.iron")}));
	slot(z, "blood_pools").entries.emplace_back(whole(800), dict({{"left", num(2)}}));
	slot(z, "carried").entries.emplace_back(whole(800), dict({{"quest_items", list({text("key")})}}));
	const Result r = mapCampaign(source, ctx);
	CHECK(r.ok());
	const auto& d = r.archive.current.detached;
	CHECK(d.size() == 1);  // before: 2, the looted pet stood up
	if (d.size() != 1) return;
	CHECK(d[0].mobName == "merc4");
	CHECK(d[0].dead);  // before: alive with 0 health
	CHECK(d[0].loot == std::vector<std::string>({"sword.iron"}));
	CHECK(near(d[0].poolLeft, 2.0f));
	CHECK(d[0].questItems == std::vector<std::string>({"key"}));
}

EI_TEST_CASE(testGodotImportDamageRetried, "godot import: an unreadable save or missing game files are tried again") {
    using namespace ei::godotimport;
    CHECK(damageFinal(DamageCause::TooLarge));
    CHECK(damageFinal(DamageCause::Undecodable));
    CHECK(!damageFinal(DamageCause::Unreadable));   // before (PAR-382dd6f): ledgered, never tried again
    CHECK(!damageFinal(DamageCause::NoGameFiles));  // before: ledgered
}
