// The AI's attack options (game/ai.gd options / _score / choose); the values
// are worked out by hand from the GDScript.
#include "../EIFormats_aiopts.h"
#include "ei_test.h"

#include <cmath>
#include <cstring>

using namespace ei;

namespace {
void put32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
Bytes node(int id, const Bytes& body) {
	Bytes b{uint8_t(id)};
	if (body.size() < 64) {
		b.push_back(uint8_t(body.size() * 2));
	} else {
		put32(b, uint32_t(body.size() * 2 + 1));
	}
	b.insert(b.end(), body.begin(), body.end());
	return b;
}
Bytes str(const char* s) { return Bytes(s, s + std::strlen(s) + 1); }
Bytes u32(uint32_t v) { Bytes b; put32(b, v); return b; }
Bytes f32(float v) { Bytes b(4); std::memcpy(b.data(), &v, 4); return b; }
Bytes cat(std::initializer_list<Bytes> parts) {
	Bytes b;
	for (const Bytes& p : parts) b.insert(b.end(), p.begin(), p.end());
	return b;
}

const char* const ProtoSpec = "SSSFIFIFFFFIIIIUSSIIbIXFFFFF";
const char* const ProtoCols = "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout";

// 42 spell prototypes: 0 lightning (bolt), 3 fireball (area, radius 3), 6
// firewall (lasting, radius 2, 80 ticks), 9 protect_fire, 12 speed, 24
// healing, 25 slow; the rest "p<i>" (type 8 except where the table says).
Database optsDb() {
	struct P { const char* code; const char* sub; float range, area, effect; uint32_t duration; };
	const float pi = 3.14159265358979323846f;
	Bytes rows;
	for (int i = 0; i < 42; ++i) {
		P p{nullptr, "x", 10.0f, 0.0f, 5.0f, 10};
		switch (i) {
		case 0: p = {"lightning", "lightning", 10.0f, 0.0f, 8.0f, 1}; break;
		case 3: p = {"fireball", "fire", 12.0f, 9.0f * pi, 7.0f, 1}; break;
		case 6: p = {"firewall", "fire", 10.0f, 4.0f * pi, 5.0f, 80}; break;
		case 9: p = {"protect_fire", "x", 8.0f, 0.0f, 10.0f, 200}; break;
		case 12: p = {"speed", "x", 8.0f, 0.0f, 10.0f, 300}; break;
		case 24: p = {"healing", "x", 8.0f, 0.0f, 15.0f, 1}; break;
		case 25: p = {"slow", "x", 10.0f, 0.0f, 10.0f, 300}; break;
		default: break;
		}
		const std::string code = p.code ? p.code : "p" + std::to_string(i);
		const Bytes r = node(0, cat({node(0, str(code.c_str())), node(1, str(code.c_str())), node(2, str(p.sub)), node(5, f32(5.0f)),
			node(8, f32(p.range)), node(9, f32(p.area)), node(10, f32(p.effect)), node(12, u32(1)), node(13, u32(p.duration))}));
		rows.insert(rows.end(), r.begin(), r.end());
	}
	Database db;
	db.parseFile(node(0, node(0, rows)), {{"spell_prototypes", ProtoSpec, ProtoCols}});
	return db;
}

aiopts::Candidate cand(int id, float x, float hp, int healMax = 20) {
	aiopts::Candidate c;
	c.id = id;
	c.pos = {x, 0.0f};
	c.hp = hp;
	c.healMax = healMax;
	return c;
}
bool approx(float a, float b) { return std::fabs(a - b) < 1e-3f; }
}  // namespace

EI_TEST_CASE(testAiOptions, "AI attack options, scores and choice") {
	CHECK(aiopts::optionType(0) == 1 && aiopts::optionType(41) == 1 && aiopts::optionType(5) == 2 && aiopts::optionType(8) == 3);
	CHECK(aiopts::optionType(32) == 4 && aiopts::optionType(29) == 5 && aiopts::optionType(33) == 6 && aiopts::optionType(24) == 7);
	CHECK(aiopts::optionType(18) == 8 && aiopts::optionType(-1) == 8);
	const Database db = optsDb();
	aiopts::UnitInfo info;
	info.weaponTypeId = 8;
	info.weaponDamage = 6.0f;
	info.spells = {"Lightning ", "fireball", "firewall", "protect_fire", "speed", "healing", "slow", "p20", ""};
	const aiopts::Options os = aiopts::options(db, info);
	CHECK(os.a.size() == 5 && os.b.size() == 3);
	CHECK(os.a[0].type == 0 && os.a[0].slot.empty() && os.a[0].v[2] == 6);
	CHECK(os.a[1].type == 1 && os.a[1].slot == "lightning" && os.a[1].v[5] == 8 && os.a[1].range == 10.0f);
	CHECK(os.a[2].type == 2 && os.a[2].v[3] == 7 && approx(os.a[2].radius, 3.0f));
	CHECK(os.a[3].type == 3 && os.a[3].dur == 80 && os.a[4].type == 4 && os.a[4].key == "slow");
	CHECK(os.b[0].key == "protect_fire" && os.b[0].type == 5 && os.b[1].type == 6 && os.b[2].type == 7);
	CHECK(approx(os.power, 10.4f));
	aiopts::UnitInfo spellOnly = info;
	spellOnly.weaponTypeId = 16;
	spellOnly.attackRange = 14.0f;
	const aiopts::Options so = aiopts::options(db, spellOnly);
	CHECK(so.a.size() == 4 && so.a[0].slot == "lightning" && so.a[0].range == 14.0f);
	aiopts::UnitInfo hero = spellOnly;
	hero.hero = true;
	CHECK(aiopts::options(db, hero).a.size() == 1 && aiopts::options(db, hero).b.empty());
	aiopts::UnitInfo scripted = info;
	scripted.scripted = true;
	CHECK(aiopts::options(db, scripted).a.size() == 1);
	// GH-336: named characters take the original's weapon-only branch even for type 16.
	spellOnly.scripted = true;
	const aiopts::Options named = aiopts::options(db, spellOnly);
	CHECK(named.a.size() == 1 && named.a[0].type == 0 && named.b.empty());
	CHECK(aiopts::healingMax(20.4f, {}) == 20 && aiopts::healingMax(20.0f, {0.25f}) == 15);

	// Scores: the caster at 0 (20 / 20), foe A 4 m away (lightning armour 3), foe B 5 m.
	aiopts::Caster u;
	u.hp = 20.0f;
	u.maxHp = 20.0f;
	aiopts::Candidate a = cand(1, 4.0f, 20.0f);
	a.armour[5] = 3;
	aiopts::Candidate b = cand(2, 5.0f, 20.0f);
	const std::vector<aiopts::Candidate> foes = {a, b};
	CHECK(approx(aiopts::score(u, a, os.a[0], foes, false, -1e20f), 6.0f - 100.0f - 6.0f));
	CHECK(approx(aiopts::score(u, a, os.a[0], foes, true, -1e20f), 16.0f - 100.0f - 6.0f));
	CHECK(approx(aiopts::score(u, a, os.a[1], foes, false, -1e20f), 6.5f + 3.0f - 100.0f - 8.0f));
	CHECK(approx(aiopts::score(u, a, os.a[2], foes, false, -1e20f), 1.3f * 14.0f + 3.0f - 100.0f - 2.0f));
	CHECK(approx(aiopts::score(u, a, os.a[3], foes, false, -1e20f), 133.0f - 100.0f));  // (80 / 4 >> 1) x 10
	aiopts::Candidate walking = a;
	walking.walking = true;
	CHECK(aiopts::score(u, walking, os.a[3], foes, false, -1e20f) == aiopts::NoScore);
	CHECK(approx(aiopts::score(u, a, os.a[4], foes, false, -1e20f), 1.0f - 100.0f));
	aiopts::Candidate slowed = a;
	slowed.effects = {"slow"};
	CHECK(aiopts::score(u, slowed, os.a[4], foes, false, -1e20f) == aiopts::NoScore);
	// Under the threshold: returned before the distance terms.
	CHECK(approx(aiopts::score(u, a, os.a[0], foes, false, 50.0f), 6.0f));
	// Heals: badly hurt (5 of 20) 3 x its power + its power again while the caster is unhurt; lightly hurt 5; nearly whole none.
	aiopts::Candidate hurt = cand(3, 10.0f, 5.0f);
	hurt.power = 6.0f;
	const std::vector<aiopts::Candidate> friends = {hurt};
	CHECK(approx(aiopts::score(u, hurt, os.b[2], friends, false, -1e20f), 24.0f - 500.0f));
	aiopts::Caster wounded = u;
	wounded.hp = 10.0f;
	CHECK(approx(aiopts::score(wounded, hurt, os.b[2], friends, false, -1e20f), 18.0f - 500.0f));
	CHECK(approx(aiopts::score(u, cand(3, 10.0f, 12.0f), os.b[2], friends, false, -1e20f), 5.0f - 500.0f));
	CHECK(aiopts::score(u, cand(3, 10.0f, 19.0f), os.b[2], friends, false, -1e20f) == aiopts::NoScore);

	// Choice: the firewall at A first; refused, the protection on the caster itself.
	const std::vector<aiopts::Candidate> self = {cand(0, 0.0f, 20.0f)};
	auto safe = [](const aiopts::Option&, const aiopts::Candidate&) { return true; };
	std::vector<int> ignored;
	auto ign = [&](const aiopts::Candidate& c) { ignored.push_back(c.id); };
	aiopts::Choice ch = aiopts::choose(os, u, foes, self, {}, false, safe, safe, ign);
	CHECK(ch.valid && !ch.friendly && ch.option.slot == "firewall" && ch.target == 1);
	auto noWall = [](const aiopts::Option& o, const aiopts::Candidate&) { return o.slot != "firewall"; };
	ch = aiopts::choose(os, u, foes, self, {}, false, safe, noWall, ign);
	CHECK(ch.valid && ch.friendly && ch.option.slot == "protect_fire" && ch.target == 0 && ignored.empty());
	// Friendly only (the calm and fear ticks): no foes, no other buffs; nothing for a protected caster.
	ch = aiopts::choose(os, u, {}, self, {}, true, safe, safe, ign);
	CHECK(ch.valid && ch.option.slot == "protect_fire");
	std::vector<aiopts::Candidate> guarded = self;
	guarded[0].effects = {"protect_fire"};
	CHECK(!aiopts::choose(os, u, {}, guarded, {}, true, safe, safe, ign).valid);
	// Nothing accepted: each target goes to the ignore list at its last entry.
	auto never = [](const aiopts::Option&, const aiopts::Candidate&) { return false; };
	CHECK(!aiopts::choose(os, u, foes, self, {}, false, safe, never, ign).valid);
	CHECK((ignored == std::vector<int>{0, 1, 2}));  // the caster's buffs (1) outrank both foes' last entries
	// The current action is kept when nothing beats it (+10), and a weapon-only unit's at once.
	aiopts::Current wall{"firewall", a};
	ch = aiopts::choose(os, u, foes, self, wall, false, safe, never, ign);
	CHECK(ch.valid && ch.option.slot == "firewall" && ch.target == 1);
	aiopts::Options weaponOnly;
	weaponOnly.a = {os.a[0]};
	ch = aiopts::choose(weaponOnly, u, {a}, {}, {"", a}, false, never, never, ign);
	CHECK(!ch.valid);  // the area check refuses the current action first
	ch = aiopts::choose(weaponOnly, u, {a}, {}, {"", a}, false, safe, never, ign);
	CHECK(ch.valid && ch.option.type == 0 && ch.target == 1);
	// AUD-735abed: the target bonus is asked only for the attacks it can change (types 0-3), and the choice is the same.
	int asked = 0, attacks = 0, support = 0;
	auto bonus = [&](const aiopts::Option& o, const aiopts::Candidate&) { ++asked; support += o.type > 3; return 0.0f; };
	for (const auto& o : os.a) attacks += o.type <= 3 ? int(foes.size()) : 0;
	for (const auto& o : os.b) attacks += o.type <= 3 ? int(self.size()) : 0;
	const aiopts::Choice plain = aiopts::choose(os, u, foes, self, {}, false, safe, safe, ign);
	const aiopts::Choice bonused = aiopts::choose(os, u, foes, self, {}, false, safe, safe, ign, bonus);
	CHECK(bonused.valid == plain.valid && bonused.option.slot == plain.option.slot && bonused.target == plain.target);
	int supportOptions = 0;
	for (const auto* list : {&os.a, &os.b}) for (const auto& o : *list) supportOptions += o.type > 3;
	CHECK(supportOptions > 0);
	CHECK(support == 0);  // before: every heal, buff and support option asked too
	CHECK(asked == attacks);
}


EI_TEST_CASE(testArenaApproachFinishing, "arena target choice scores approach beyond effective reach and finishing damage") {
	using namespace aiopts;
	Caster caster;
	caster.hp = caster.maxHp = 100;
	caster.trialsBudget = true;
	Option weapon;
	weapon.v[2] = 10;
	Options os;
	os.a = {weapon};
	Candidate durable = cand(1, 3, 100), finishing = cand(2, 10, 5);
	durable.weaponReach = finishing.weaponReach = 10;
	auto yes = [](const Option&, const Candidate&) { return true; };
	auto ignore = [](const Candidate&) {};
	Current current{"", durable};
	CHECK(approx(score(caster, durable, weapon, {durable, finishing}, true, -1e20f), 0));
	CHECK(approx(score(caster, finishing, weapon, {durable, finishing}, false, -1e20f), 25));
	CHECK(choose(os, caster, {durable, finishing}, {}, current, false, yes, yes, ignore).target == 2);
	// The same pair retains the campaign's full centre-distance penalty.
	Caster campaign = caster;
	campaign.trialsBudget = false;
	CHECK(approx(score(campaign, finishing, weapon, {finishing}, false, -1e20f), -240));
	CHECK(choose(os, campaign, {durable, finishing}, {}, current, false, yes, yes, ignore).target == 1);
	// Finishing does not justify a long approach or bypass actual acceptance.
	finishing.pos.x = 12;
	CHECK(approx(score(caster, finishing, weapon, {finishing}, false, -1e20f), -25));
	CHECK(choose(os, caster, {durable, finishing}, {}, current, false, yes, yes, ignore).target == 1);
	finishing.pos.x = 10;
	auto blocked = [](const Option&, const Candidate& c) { return c.id != 2; };
	CHECK(choose(os, caster, {durable, finishing}, {}, current, false, yes, blocked, ignore).target == 1);
	// AUD-7dde3af: Trials scores walls by 0.65 of one hit, skip opening buffs that do not help an open fight and
	// protections nobody needs, and keep a lightly hurt healer attacking. The campaign keeps its own scores.
	{
		Option wall;
		wall.type = 3;
		wall.v[3] = 20;
		wall.radius = 1;
		wall.dur = 80;
		Caster campaign = caster;
		campaign.trialsBudget = false;
		const float trialsWall = score(caster, durable, wall, {durable}, false, -1e20f);
		const float campaignWall = score(campaign, durable, wall, {durable}, false, -1e20f);
		CHECK(trialsWall < campaignWall);
		Option infra;
		infra.type = 5;
		infra.key = "infravision";
		CHECK(score(caster, durable, infra, {durable}, false, -1e20f) == NoScore);
		CHECK(score(campaign, durable, infra, {durable}, false, -1e20f) != NoScore);
		Option prot;
		prot.type = 5;
		prot.key = "prot_fire";
		CHECK(protectedType("prot_fire") == 3 && protectedType("prot_electro") == 5 && protectedType("haste") == -1);
		CHECK(score(caster, durable, prot, {durable}, false, -1e20f) == NoScore);
		Caster facingFire = caster;
		facingFire.enemySchools = 1u << 3;
		CHECK(score(facingFire, durable, prot, {durable}, false, -1e20f) != NoScore);
		CHECK(score(campaign, durable, prot, {durable}, false, -1e20f) != NoScore);
		Option heal;
		heal.type = 7;
		Candidate self = cand(7, 0, 75);
		self.healMax = 100;
		Caster healer = caster;
		healer.selfId = 7;
		CHECK(score(healer, self, heal, {self}, false, -1e20f) == NoScore);
		Caster campaignHealer = healer;
		campaignHealer.trialsBudget = false;
		CHECK(score(campaignHealer, self, heal, {self}, false, -1e20f) != NoScore);
		Candidate ally = cand(8, 0, 75);
		ally.healMax = 100;
		CHECK(score(healer, ally, heal, {ally}, false, -1e20f) != NoScore);
		self.hp = 40;
		CHECK(score(healer, self, heal, {self}, false, -1e20f) != NoScore);
	}
	// AUD-b8d7909: a unit that cannot cast does not rank a spell in Trials; the campaign still scores it.
	{
		Option bolt;
		bolt.type = 1;
		bolt.v[2] = 50;
		Caster mute = caster;
		mute.cannotCast = true;
		CHECK(score(caster, durable, bolt, {durable}, false, -1e20f) != NoScore);
		CHECK(score(mute, durable, bolt, {durable}, false, -1e20f) == NoScore);
		CHECK(score(mute, durable, weapon, {durable}, false, -1e20f) != NoScore);
		Caster muteCampaign = mute;
		muteCampaign.trialsBudget = false;
		CHECK(score(muteCampaign, durable, bolt, {durable}, false, -1e20f) != NoScore);
	}
	// Melee effective reach includes both radii; supply the per-target value.
	finishing.pos.x = 2.5f;
	finishing.weaponReach = 2.6f;
	CHECK(approx(score(caster, finishing, weapon, {finishing}, false, -1e20f), 25));
	finishing.weaponReach = 1.6f;
	CHECK(approx(score(caster, finishing, weapon, {finishing}, false, -1e20f), 2.5f));
	// Spells use their own range; weapon reach is irrelevant to them.
	Option bolt = weapon;
	bolt.type = 1; bolt.slot = "lightning"; bolt.range = 10;
	finishing.pos.x = 10; finishing.weaponReach = 0;
	CHECK(approx(score(caster, finishing, bolt, {finishing}, false, -1e20f), 31));
	finishing.pos.x = 11;
	CHECK(approx(score(caster, finishing, bolt, {finishing}, false, -1e20f), 6));
	// Keep exact Godot gate order, fractional HP and zero-damage handling.
	finishing.pos.x = 10; finishing.weaponReach = 10;
	CHECK(approx(score(caster, finishing, weapon, {finishing}, false, 11), 10));
	finishing.hp = 10;
	CHECK(approx(score(caster, finishing, weapon, {finishing}, false, -1e20f), 23));
	finishing.hp = 10.2f;
	CHECK(approx(score(caster, finishing, weapon, {finishing}, false, -1e20f), 8));
	Option zero;
	finishing.hp = 0;
	CHECK(approx(score(caster, finishing, zero, {finishing}, false, -1e20f), -40));
	// Debuffs and friendly support preserve their original distance terms.
	Option debuff; debuff.type = 4;
	CHECK(approx(score(caster, finishing, debuff, {finishing}, false, -1e20f), -249));
	Option protection; protection.type = 5; protection.range = 8;
	CHECK(approx(score(caster, finishing, protection, {finishing}, false, -1e20f), -499));
	// Invalid lasting options cannot be revived by finishing or Hunter bonuses.
	Option lasting = bolt; lasting.type = 3;
	finishing.walking = true;
	CHECK(score(caster, finishing, lasting, {finishing}, false, -1e20f, 1000) == NoScore);
}

EI_TEST_CASE(testAiDamageSixteenBit, "AUD-7657fc9: 0x522ae0 drops a channel whose 16-bit difference has its sign bit set") {
	aiopts::Option o;
	const std::array<int, 7> none{};
	o.v = {32777, 0, 0, 0, 0, 0, 0};
	CHECK(aiopts::damage(o, none) == 0);  // 0x8009: the sign bit
	o.v = {32767, 0, 0, 0, 0, 0, 0};
	CHECK(aiopts::damage(o, none) == 32767);
	o.v = {5, 10, 0, 0, 0, 0, 0};
	CHECK(aiopts::damage(o, {10, 3, 0, 0, 0, 0, 0}) == 7);  // -5 dropped, 7 kept
}

namespace {
bool sameOptions(const aiopts::Options& x, const aiopts::Options& y) {
	auto same = [](const std::vector<aiopts::Option>& p, const std::vector<aiopts::Option>& q) {
		if (p.size() != q.size()) return false;
		for (size_t i = 0; i < p.size(); ++i)
			if (p[i].type != q[i].type || p[i].slot != q[i].slot || p[i].idx != q[i].idx || p[i].v != q[i].v || p[i].range != q[i].range
				|| p[i].radius != q[i].radius || p[i].effect != q[i].effect || p[i].n1 != q[i].n1 || p[i].dur != q[i].dur
				|| p[i].point != q[i].point || p[i].key != q[i].key)
				return false;
		return true;
	};
	return same(x.a, y.a) && same(x.b, y.b) && x.power == y.power;
}
}  // namespace

EI_TEST_CASE(testAiOptionsRefreshWeapon, "AI options refresh the weapon alone, as a full rebuild (AUD-c872bfe)") {
	const Database db = optsDb();
	aiopts::UnitInfo info;
	info.weaponTypeId = 8;
	info.weaponDamage = 6.0f;
	info.spells = {"Lightning ", "fireball", "firewall", "protect_fire", "speed", "healing", "slow", "p20", ""};
	const aiopts::Options built = aiopts::options(db, info);
	// The damage factor of the moment (a Strength or Weakness buff), and a weapon whose top damage passes a spell's.
	for (const float dmg : {1.0f, 3.5f, 6.0f, 9.0f, 25.0f}) {
		aiopts::UnitInfo now = info;
		now.weaponDamage = dmg;
		now.damageTypes = {0, 0, 0.5f, 0.5f, 0, 0, 0};
		CHECK(sameOptions(aiopts::refreshWeapon(db, built, now), aiopts::options(db, now)));
	}
	// A spell-only caster (weapon type 16) has no weapon option to refresh.
	aiopts::UnitInfo spellOnly = info;
	spellOnly.weaponTypeId = 16;
	spellOnly.attackRange = 14.0f;
	const aiopts::Options so = aiopts::options(db, spellOnly);
	spellOnly.weaponDamage = 40.0f;
	CHECK(sameOptions(aiopts::refreshWeapon(db, so, spellOnly), aiopts::options(db, spellOnly)));
	// A list built for another weapon type, or before the unit became scripted, is built again.
	CHECK(sameOptions(aiopts::refreshWeapon(db, built, spellOnly), aiopts::options(db, spellOnly)));
	spellOnly.scripted = true;
	CHECK(sameOptions(aiopts::refreshWeapon(db, so, spellOnly), aiopts::options(db, spellOnly)));
	spellOnly.scripted = false;
	aiopts::UnitInfo scripted = info;
	scripted.scripted = true;
	CHECK(sameOptions(aiopts::refreshWeapon(db, built, scripted), aiopts::options(db, scripted)));
	CHECK(aiopts::refreshWeapon(db, built, scripted).a.size() == 1);
	// A hero's list (the weapon alone).
	aiopts::UnitInfo hero = info;
	hero.hero = true;
	const aiopts::Options h = aiopts::options(db, hero);
	hero.weaponDamage = 12.0f;
	CHECK(sameOptions(aiopts::refreshWeapon(db, h, hero), aiopts::options(db, hero)));
}
