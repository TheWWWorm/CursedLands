// Hero training (game/skills.gd, game/perks.gd) against prices worked out by
// enumerating every legal learning order (the remake's definition).
#include "../EIFormats_camp.h"
#include "../EIFormats_training.h"
#include "../EIFormats_spells.h"
#include "ei_test.h"

#include <cmath>
#include <cstring>
#include <limits>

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
Bytes cstr(const char* s) { return Bytes(s, s + std::strlen(s) + 1); }
Bytes num(uint32_t v) { Bytes b; put32(b, v); return b; }
Bytes flt(float v) { uint32_t u; std::memcpy(&u, &v, 4); return num(u); }

// perks.pdb with its real layout: two three-rank families (costs 10 / 20 / 30
// and 15 / 25 / 35) and an inactive first rank.
Database perksDb() {
	Bytes rows;
	auto row = [&rows](const char* code, const char* req, uint32_t cost, uint32_t mod, bool active) {
		Bytes b;
		for (const Bytes& f : {node(0, cstr(code)), node(1, cstr(code)), node(10, cstr(req)), node(18, num(cost)), node(19, num(mod)),
				 node(22, Bytes{uint8_t(active ? 1 : 0)})})
			b.insert(b.end(), f.begin(), f.end());
		const Bytes r = node(0, b);
		rows.insert(rows.end(), r.begin(), r.end());
	};
	row("Sword1", "none", 10, 5, true);
	row("Sword2", "Sword1", 20, 10, true);
	row("Sword3", "Sword2", 30, 15, true);
	row("Health1", "none", 15, 10, true);
	row("Health2", "Health1", 25, 20, true);
	row("Health3", "Health2", 35, 30, true);
	row("Div1", "none", 5, 1, false);
	Database db;
	db.parseFile(node(0, node(0, rows)), {{"perks", "SSI       SSIIIFFFIIIIBI",
		"name,code,texture_type,required_perk,skill_type,skill_type_id,unknown,sl,str,dex,int,cost,modifier,multiplier,add,active,exclusive"}});
	return db;
}
// PAR-8a7f111: Lost in Astral's floors (perks.pdb str/dex/int): Lift1 Str 21, Axe1 Str 30, Bow1 Dex 30, Fire1 Int 30.
Database floorsDb() {
	Bytes rows;
	auto row = [&rows](const char* code, float str, float dex, float intel) {
		Bytes b;
		for (const Bytes& f : {node(0, cstr(code)), node(1, cstr(code)), node(10, cstr("none")), node(15, flt(str)), node(16, flt(dex)),
				 node(17, flt(intel)), node(18, num(10)), node(19, num(5)), node(22, Bytes{uint8_t(1)})})
			b.insert(b.end(), f.begin(), f.end());
		const Bytes r = node(0, b);
		rows.insert(rows.end(), r.begin(), r.end());
	};
	row("Lift1", 21, 0, 0);
	row("Axe1", 30, 0, 0);
	row("Bow1", 0, 30, 0);
	row("Fire1", 0, 0, 30);
	Database db;
	db.parseFile(node(0, node(0, rows)), {{"perks", "SSI       SSIIIFFFIIIIBI",
		"name,code,texture_type,required_perk,skill_type,skill_type_id,unknown,sl,str,dex,int,cost,modifier,multiplier,add,active,exclusive"}});
	return db;
}

EI_TEST_CASE(testScriptProtection, "Lua armor override uses seven channels and the addon coverage weights") {
	play::ScriptArmorSlots slots{};
	for (size_t i = 0; i < slots.size(); ++i)
		for (size_t c = 0; c < 7; ++c) {
			slots[i][0][c] = float(i + 1 + c);
			slots[i][1][c] = float(10 * (i + 1) + c);
		}
	const auto values = play::scriptProtection(2.f, slots);
	// Torso 2+4, arms 20+40+7, legs 3+5+6. Only the head has the smaller weight.
	for (size_t c = 0; c < 7; ++c)
		CHECK(std::abs(values[c] - (28.15f + 2.45f * float(c))) < 0.0001f);
}

EI_TEST_CASE(testPerkFloors, "lia perk attribute floors") {
	// game.exe UnitStats::CanLearn 0x5260a0: a rank whose Str/Dex/Int floor the hero misses is not learnable, so the
	// camp never lists it. An untouched 25/25/25 LiA hero sees only Lift1; the clerk's warrior (Str 30, Dex 20) also
	// Axe1; the mage (Str 20, Int 30) only Fire1; without the attributes every rank is offered, as before.
	const Database db = floorsDb();
	training::Perks perks(db);
	play::Training t;
	const std::array<float, 3> plain{25, 25, 25}, warrior{30, 20, 25}, mage{20, 25, 30};
	CHECK((perks.available(t, &plain) == std::vector<std::string>{"lift1"}));
	CHECK((perks.available(t, &warrior) == std::vector<std::string>{"lift1", "axe1"}));
	CHECK((perks.available(t, &mage) == std::vector<std::string>{"fire1"}));
	CHECK(perks.available(t).size() == 4);
	float exp = 1000;
	CHECK(!perks.learn(t, exp, "fire1", &warrior) && t.perks.empty() && near(exp, 1000));
	CHECK(perks.learn(t, exp, "fire1", &mage) && (t.perks == std::vector<std::string>{"fire1"}));
	play::Training w;
	const camp::SkillsView v = camp::skillsView(perks, w, 1000, true, true, 0, 0, &warrior);
	std::vector<std::string> offered;
	for (const camp::SkillLine& l : v.lines)
		if (l.kind == camp::SkillLine::Available) offered.push_back(l.code);
	CHECK((offered == std::vector<std::string>{"lift1", "axe1"}) && v.availCount == 2);
}

// AUD-dd94b05: an edited table whose Fire2 requires Sword1 beside Sword2 (a fork at Sword1, same rank prices),
// Fire3 under Fire2, and two ranks that require each other.
Database forkDb() {
	Bytes rows;
	auto row = [&rows](const char* code, const char* req, uint32_t cost) {
		Bytes b;
		for (const Bytes& f : {node(0, cstr(code)), node(1, cstr(code)), node(10, cstr(req)), node(18, num(cost)), node(19, num(1)),
				 node(22, Bytes{uint8_t(1)})})
			b.insert(b.end(), f.begin(), f.end());
		const Bytes r = node(0, b);
		rows.insert(rows.end(), r.begin(), r.end());
	};
	row("Sword1", "none", 10);
	row("Sword2", "Sword1", 20);
	row("Sword3", "Sword2", 30);
	row("Fire2", "Sword1", 20);
	row("Fire3", "Fire2", 30);
	row("Loop1", "Loop2", 10);
	row("Loop2", "Loop1", 10);
	Database db;
	db.parseFile(node(0, node(0, rows)), {{"perks", "SSI       SSIIIFFFIIIIBI",
		"name,code,texture_type,required_perk,skill_type,skill_type_id,unknown,sl,str,dex,int,cost,modifier,multiplier,add,active,exclusive"}});
	return db;
}
}  // namespace

EI_TEST_CASE(testPerkForkCountsOnce, "AUD-dd94b05: a shared prerequisite in an edited perk tree is paid for once") {
	const Database db = forkDb();
	training::Perks perks(db);
	// The linear family as before: Sword1 80, Sword2 200 x 2.
	CHECK(perks.total({"sword1"}) == 80 && perks.total({"sword1", "sword2"}) == 480 && perks.total({"sword1", "fire2"}) == 480);
	// Three owned ranks: Sword1, then Sword2 and Fire2 in either order, 80 + 400 + 800 (before: Sword1 charged twice, as a fourth rank).
	CHECK(perks.total({"sword1", "sword2", "fire2"}) == 1280 && perks.total({"fire2", "sword1", "sword2"}) == 1280);
	// Purchase, and the refund of one rank, are the differences.
	CHECK(perks.cost({"sword1", "sword2"}, "fire2") == 800 && perks.cost({"sword1", "fire2"}, "sword2") == 800);
	play::Training t;
	t.perks = {"sword1", "sword2"};
	float exp = 800;
	CHECK(perks.learn(t, exp, "fire2") && near(exp, 0));
	// A deeper fork: a rank under each branch keeps the shared root once (five ranks, not six).
	const double five = perks.total({"sword1", "sword2", "sword3", "fire2", "fire3"});
	const double fourA = perks.total({"sword1", "sword2", "sword3", "fire2"});
	CHECK(five > fourA && fourA > 1280 && perks.total({"sword1", "sword2", "fire2", "fire3"}) == fourA);
	// A prerequisite loop ends (before: an endless walk); each rank's prerequisite costs as much, so both are free.
	CHECK(perks.total({"loop1", "loop2"}) == 0);
}

EI_TEST_CASE(testHeroTraining, "hero training prices") {
	// Skills.cost on the curve 50 x 1.61 ^ (level / 5), truncated, at least 1.
	CHECK(training::spanCost(0, 1) == 4 && training::spanCost(1, 2) == 5 && training::spanCost(50, 51) == 584 && training::spanCost(99, 100) == 62204);
	play::Training t;
	t.skills[0] = 50;
	t.skills[1] = 100;
	CHECK(training::skillCost(t, 0) == 584 && training::skillCost(t, 1) == 0 && training::skillCost(t, 2) == 4);
	float exp = 600;
	CHECK(training::raiseSkill(t, exp, 0) && t.skills[0] == 51 && near(exp, 16) && !training::raiseSkill(t, exp, 0) && t.skills[0] == 51);
	CHECK(!training::raiseSkill(t, exp, 1) && training::skillIndex("astral") == 5 && training::skillIndex("backstab") == -1);
	// Perks._rounded_price: log(p) / log(10) puts 1000 in the hundreds.
	CHECK(training::roundedPrice(1000) == 1000 && training::roundedPrice(37.9) == 38 /* SkillPrice's ceil (ACC-d0de66d) */ && training::roundedPrice(456.7) == 500);
	CHECK(training::roundedPrice(1234.5) == 1200 && training::roundedPrice(99999) == 100000 && training::roundedPrice(-1) == 0);
	// The cheapest legal order: each later rank costs twice as much.
	const Database db = perksDb();
	training::Perks perks(db);
	CHECK(perks.total({}) == 0 && perks.total({"sword1"}) == 80 && perks.total({"sword1", "health1"}) == 320);
	CHECK(perks.total({"sword1", "sword2", "health1"}) == 1080 && perks.total({"health1", "sword1", "sword2"}) == 1080);
	CHECK(perks.cost({}, "sword1") == 80 && perks.cost({}, "health1") == 160 && perks.cost({"sword1"}, "health1") == 240);
	CHECK(perks.cost({"sword1"}, "sword2") == 400 && perks.cost({"sword1", "sword2", "health1"}, "health2") == 1700);  // ranks truncated first (SkillPrice, ACC-d0de66d)
	CHECK(perks.cost({"sword1", "sword2", "health1"}, "sword3") == 2800 && perks.cost({"sword1"}, "sword1") == 0 && perks.cost({}, "nope1") == 0);
	// Perks.available: first ranks and the next ones, active rows only.
	play::Training h;
	CHECK((perks.available(h) == std::vector<std::string>{"sword1", "health1"}));
	h.perks = {"sword1"};
	CHECK((perks.available(h) == std::vector<std::string>{"sword2", "health1"}));
	exp = 239;
	CHECK(!perks.learn(h, exp, "health1") && !perks.learn(h, exp, "health2") && !perks.learn(h, exp, "div1"));
	exp = 250;
	CHECK(perks.learn(h, exp, "health1") && near(exp, 10) && (h.perks == std::vector<std::string>{"sword1", "health1"}));
	// _perk_desc ranks: from the first rank's row, group = its index / 3.
	const std::vector<training::Perks::Rank> r = perks.ranks("health");
	CHECK(r.size() == 3 && r[0].code == "health1" && r[0].group == 1 && r[2].modifier == 30 && perks.ranks("axe").empty());
	CHECK(training::family("sword12") == "sword" && training::family("bs") == "bs");
	// _cost_text.
	CHECK(training::costText(584) == "584" && training::costText(1234) == "1.2k" && training::costText(62204) == "62k");
	CHECK(training::costText(1500000) == "1.5m" && training::costText(25000000) == "25m" && training::costText(3000000000LL) == "3.0g");
	CHECK(training::costText(-1) == "2.1g");
	// _perk_help_effect by group.
	training::Effect e = training::perkEffect(3, 5);
	CHECK(e.key == 10 && e.value == 5 && !e.percent);
	e = training::perkEffect(15, 20);
	CHECK(e.key == 12 && e.value == 60 && e.percent);
	e = training::perkEffect(22, 10);
	CHECK(e.key == 22 && e.value == 310 && e.percent && training::perkEffect(20, 5).key == 3 && training::perkEffect(24, 1).key == 23);
	CHECK(training::perkEffect(30, 1).key == -1 && training::perkEffect(10, 2).key == 11);
	// _skill_desc numbers: the level, then level + Dex - 25 for the fighting skills and Use/Steal.
	CHECK((training::skillNumbers(0, 20, 27.5f) == std::vector<std::pair<int, int>>{{5, 20}, {6, 22}}));
	CHECK((training::skillNumbers(2, 5, 25) == std::vector<std::pair<int, int>>{{5, 5}, {9, 5}}));
	CHECK((training::skillNumbers(4, 7, 40) == std::vector<std::pair<int, int>>{{5, 7}}));
}

EI_TEST_CASE(testMercVars, "mercenary hire variables") {
	// GSSetVar(0, "apartyn1", 1) hires the map's "merc1" (basecam); other keys do nothing.
	CHECK(training::mercOfVar("apartyn1") == 1 && training::mercOfVar("apartyn12") == 12 && training::mercName(7) == "merc7");
	CHECK(training::mercOfVar("apartyn") == -1 && training::mercOfVar("apartynx") == -1 && training::mercOfVar("adeadn1") == -1);
	CHECK(training::mercOfVar("q.apartyn1") == -1 && training::mercOfVar("apartyn1a") == -1);
	// AddUnitToParty(0, "DrPlen", ...) (zone4hadagans): the main party; bz7g's
	// "JunParty::JunBoy" a named one.
	const training::PartyRef main = training::partyRef("DrPlen"), named = training::partyRef("JunParty::JunBoy");
	CHECK(main.party.empty() && main.unit == "DrPlen" && named.party == "JunParty" && named.unit == "JunBoy");
	CHECK(training::partyRef("::Hero").party.empty() && training::partyRef("::Hero").unit == "Hero");
}

EI_TEST_CASE(testScriptSkillDebt, "script skill bytes and deferred experience") {
	play::Training t;
	training::ScriptProgress p;
	float total = 100;
	CHECK(training::scriptTrain(t, total, "BackStab", 10, &p));
	CHECK(total == 179 && p.hidden[0] == 10 && t.skills[2] == 0 && p.debt == 0);
	CHECK(training::scriptTrain(t, total, "backstab", -500, &p));
	CHECK(total == 179 && p.hidden[0] == 0 && p.debt == 79);
	CHECK(training::scriptTrain(t, total, "stealth", 10, &p));
	CHECK(total == 179 && p.hidden[1] == 10 && p.debt == 0);
	CHECK(training::scriptTrain(t, total, "Awareness", 10, &p));
	CHECK(total == 258 && p.hidden[2] == 10 && p.hidden[0] == 0);
	CHECK(training::scriptTrain(t, total, "awareness", 10, &p) && total == 464);
	CHECK(training::scriptTrain(t, total, "science", 10, &p) && t.skills[2] == 10 && total == 543);
	CHECK(training::scriptTrain(t, total, "science", INT32_MIN, &p) && t.skills[2] == 0 && p.debt == 79);
	CHECK(training::scriptTrain(t, total, "melee", 5, &p) && total == 543 && p.debt == 49);
	CHECK(training::scriptTrain(t, total, "melee", INT32_MAX, &p) && t.skills[0] == 255);
	const float upper = total;
	CHECK(training::scriptTrain(t, total, "melee", 5, &p) && total == upper && t.skills[0] == 255);
	CHECK(!training::scriptTrain(t, total, "unknown", 1, &p));
}

EI_TEST_CASE(testScriptGrants, "script skill and attribute grants") {
	// GiveSkill(GetObjectByName("Hero"), "sense", 10) (bz2g): ten levels at
	// their price (curve(10) - curve(0) = 79) join the total experience only.
	play::Training t;
	t.skills[4] = 0;
	float total = 271.0f;
	CHECK(training::scriptTrain(t, total, "Sense", 10) && t.skills[4] == 10 && total == 350.0f);
	CHECK(training::scriptTrain(t, total, "science", 10) && t.skills[2] == 10 && total == 350.0f + float(training::spanCost(0, 10)));
	CHECK(!training::scriptTrain(t, total, "backstab", 5) && t.skills[0] == 0);
	// GiveStrength / GiveDexterity (basecam, bz14h: 3 each): the attribute and the build.
	Vec3 c{0.5f, 0.5f, 0.5f};
	CHECK(training::scriptAttribute(t, c, "GiveStrength", 3) && t.str == 3 && near(c.y, 0.7f) && near(c.x, 0.5f));
	CHECK(training::scriptAttribute(t, c, "GiveDexterity", 3) && t.dex == 3 && near(c.x, 0.3f));
	c.x = 0.1f;
	CHECK(training::scriptAttribute(t, c, "GiveDexterity", 1) && t.dex == 4 && c.x == 0.0f);
	CHECK(training::scriptAttribute(t, c, "GiveIntelligence", 2) && t.intel == 2 && c.x == 0.0f && near(c.y, 0.7f));
	CHECK(!training::scriptAttribute(t, c, "GiveSkill", 2));
}

EI_TEST_CASE(testCampSkills, "camp skills widget") {
	const Database db = perksDb();
	training::Perks perks(db);
	play::Training t;
	t.skills = {50, 100, 0, 0, 0, 0};
	t.perks = {"sword1"};
	camp::SkillsView v = camp::skillsView(perks, t, 500, true, true, 5, 9);
	CHECK(v.lines.size() == 8 && v.arrows.empty() && v.knownScroll == 0 && v.availScroll == 0 && v.knownCount == 1 && v.availCount == 1);
	// Skills: melee costs 584 (more than the 500 left), archery is at 100, Use/Steal trains.
	const camp::SkillLine& melee = v.lines[0];
	CHECK(melee.kind == camp::SkillLine::Skill && melee.code == "melee" && melee.level == 50 && melee.cost == 584 && melee.plate);
	CHECK(!melee.affordable && melee.command.empty() && near(melee.rect.x, 215) && near(melee.rect.y, 135) && near(melee.hit.w, 175));
	CHECK(!v.lines[1].plate && v.lines[1].command.empty() && v.lines[2].command == "train" && v.lines[2].target == "science");
	CHECK(near(v.lines[3].rect.y, 195) && near(v.lines[5].rect.y, 225));
	// The known family at its rank with the next rank's price; the available first ranks.
	const camp::SkillLine& known = v.lines[6];
	CHECK(known.kind == camp::SkillLine::Known && known.code == "sword1" && known.level == 1 && known.cost == 400);
	CHECK(known.command == "perk" && known.target == "sword2" && near(known.rect.y, 330));
	const camp::SkillLine& avail = v.lines[7];
	CHECK(avail.kind == camp::SkillLine::Available && avail.code == "health1" && avail.cost == 240 && avail.command == "perk");
	CHECK(near(avail.rect.x, 415) && near(avail.rect.y, 135) && near(avail.hit.w, 165));
	// Away from a camp only the player's own available ranks keep a command.
	v = camp::skillsView(perks, t, 500, false, true, 0, 0);
	CHECK(v.lines[2].command.empty() && v.lines[6].command.empty() && v.lines[7].command == "perk");
	v = camp::skillsView(perks, t, 500, false, false, 0, 0);
	CHECK(v.lines[7].command.empty());
	CHECK(camp::skillListAt(300, 400) == 1 && camp::skillListAt(500, 200) == 2 && camp::skillListAt(100, 200) == 0);
	// _hero_rows "spells": attributes, a blank, the pools, the load.
	camp::HeroInfo h;
	h.str = 27.6f; h.dex = 25; h.intel = 20; h.maxHp = 41.9f; h.maxMana = 30; h.actions = 15; h.totalExperience = 1200; h.load = 300; h.maxLoad = 276;
	auto str = [](const std::string& k) { return "[" + k + "]"; };
	auto perk = [](const std::string& c) { return std::make_pair("<" + c + ">", "about " + c); };
	const std::vector<camp::HeroRow> rows = camp::attributeRows(h, str, perk);
	CHECK(rows.size() == 10 && rows[0].label == "<strength>" && rows[0].value == "27" && rows[0].helpText == "about strength");
	CHECK(rows[3].label.empty() && rows[4].value == "41" && rows[7].label == "<experience>" && rows[7].value == "1200");
	CHECK(rows[8].value == "300/276" && rows[9].red && rows[9].value == "[infounit_17]");
}

EI_TEST_CASE(testAttributeEffects, "an attribute's help shows what its current value gives") {
	// GitHub #371. The lines of the original's info widget (0x52c360): Strength health % and max load, Dexterity
	// stamina % and actions, Intelligence experience % and spell cost %.
	auto str = [](const std::string& k) { return "[" + k + "]\r\n"; };  // a texts.res line keeps its line end
	auto perk = [](const std::string& c) { return std::make_pair("<" + c + ">", "about " + c); };
	auto lines = [&](float s, float d, float i, float load, float actions) {
		camp::HeroInfo h;
		h.str = s; h.dex = d; h.intel = i; h.maxLoad = load; h.actions = actions;
		std::vector<std::string> out;
		const std::vector<camp::HeroRow> rows = camp::attributeRows(h, str, perk);
		for (size_t r = 0; r < rows.size(); ++r)
			for (const auto& [label, value] : rows[r].helpLines) out.push_back(std::to_string(r) + " " + label + value);
		return out;
	};
	using Lines = std::vector<std::string>;
	CHECK(lines(25, 25, 25, 300, 15) == (Lines{"0 [infoskill_0] 100%", "0 [infoskill_1] 300", "1 [infoskill_2] 100%", "1 [infoskill_3] 15",
		"2 [infoskill_4] 100%", "2 [infoskill_24] 100%"}));
	// They follow the attribute, truncated: 1.04 ^ 10 = 148.02 %, 25 / 35 = 71.4 %.
	CHECK(lines(35, 15, 35, 420, 13) == (Lines{"0 [infoskill_0] 140%", "0 [infoskill_1] 420", "1 [infoskill_2] 60%", "1 [infoskill_3] 13",
		"2 [infoskill_4] 148%", "2 [infoskill_24] 71%"}));
	CHECK(lines(29, 57, 15, 348, 21.4f) == (Lines{"0 [infoskill_0] 116%", "0 [infoskill_1] 348", "1 [infoskill_2] 228%", "1 [infoskill_3] 21",
		"2 [infoskill_4] 67%", "2 [infoskill_24] 166%"}));
	// The percentages are the rules' own: the pool at 35 Strength against the pool at 25, a cast at 40 Intelligence.
	CHECK(near(play::basePool(1000, 35, false) / play::basePool(1000, 25, false), 1.40f) && near(spells::castCost(100, 40, true), 62.5f));
	CHECK(lines(25, 25, 40, 300, 15).back() == "2 [infoskill_24] 62%");
	CHECK(lines(25, 25, 0, 300, 15).back() == "2 [infoskill_4] 37%");  // no Intelligence casts nothing: no price
}

EI_TEST_CASE(testTrainingRefund, "skills reset and unlearning") {
	// TrainingRefund: skills are valued from level 0, abilities by their total.
	const Database db = perksDb();
	training::Perks perks(db);
	play::Training t, base;
	t.skills = {2, 0, 0, 0, 0, 0};
	t.perks = {"sword1", "sword2"};
	base.skills = {1, 0, 0, 0, 0, 0};
	base.perks = {"sword1"};
	CHECK(near(training::skillValue(t), 9) && near(training::skillValue(base), 4) && near(training::skillValue(play::Training()), 0));
	CHECK(near(training::refundAmount(perks, t, base, true), 489) && near(training::refundAmount(perks, t, base, false), 405));
	CHECK(training::refundReason(perks, t, 0, &base, true).empty() && training::refundReason(perks, t, 0, &base, false).empty());
	CHECK(training::refundReason(perks, t, 0, nullptr, false) == "Starting skills are unavailable for this character.");
	// rank_value: a skill's last step; a rank another known rank requires is locked.
	CHECK(near(training::rankValue(perks, t, false, "melee"), 5) && near(training::rankValue(perks, t, false, "archery"), 0));
	CHECK(near(training::rankValue(perks, t, true, "sword1"), 0) && near(training::rankValue(perks, t, true, "sword2"), 400));
	CHECK(near(training::rankValue(perks, t, true, "health1"), 0) && near(training::rankValue(perks, t, true, "nope1"), 0));
	CHECK(near(training::rankValue(perks, t, false, "backstab"), 0));
	play::Training u = t;
	float exp = 0;
	CHECK(training::unlearnRank(perks, u, exp, true, "sword2") && near(exp, 400) && (u.perks == std::vector<std::string>{"sword1"}));
	CHECK(training::unlearnRank(perks, u, exp, false, "melee") && near(exp, 405) && u.skills[0] == 1);
	CHECK(!training::unlearnRank(perks, u, exp, false, "archery") && near(exp, 405));
	// AUD-90e8fa0: the camp screen stages a raise and then a right-click unlearn of the same skill on its preview copy;
	// Accept replays that list on the hero's current training, which must come back to where it started (not one rank
	// lower), and Cancel only discards the copy.
	{
		play::Training hero = t, preview = t;
		float heroExp = 1000, previewExp = 1000;
		CHECK(training::raiseSkill(preview, previewExp, 0) && preview.skills[0] == t.skills[0] + 1 && previewExp < 1000);
		CHECK(training::unlearnRank(perks, preview, previewExp, false, "melee") && preview.skills[0] == t.skills[0] && near(previewExp, 1000));
		CHECK(hero.skills == t.skills && near(heroExp, 1000));  // the staged steps never touched the hero
		play::Training accepted = hero;
		float acceptedExp = heroExp;
		CHECK(training::raiseSkill(accepted, acceptedExp, 0) && training::unlearnRank(perks, accepted, acceptedExp, false, "melee"));
		CHECK(accepted.skills == t.skills && near(acceptedExp, 1000));
	}
	CHECK(training::highestRank(t, "sword") == "sword2" && training::highestRank(t, "health").empty());
	// A partial reset restores the starting allocation, a full one empties it.
	u = t;
	u.str = 3;
	u.dex = 2;
	exp = 10;
	CHECK(training::refund(perks, u, exp, &base, false) && near(exp, 415) && u.skills == base.skills && u.perks == base.perks);
	// training_refund.gd resets skills and perks only: the script's attribute grants stay.
	CHECK(u.str == 3 && u.dex == 2 && u.intel == 0);
	CHECK(training::refundReason(perks, u, exp, &base, false) == "Starting skills are already restored.");
	CHECK(training::refundReason(perks, u, exp, &base, true).empty() && !training::refund(perks, u, exp, &base, false));
	CHECK(training::refund(perks, u, exp, &base, true) && near(exp, 499) && u.skills == play::Training().skills && u.perks.empty());
	CHECK(training::refundReason(perks, u, exp, &base, true) == "No allocated points to refund." && !training::refund(perks, u, exp, &base, true));
	// Restoring the starting ranks then costs their value back.
	CHECK(training::refundReason(perks, u, 83, &base, false) == "Not enough points to restore starting skills.");
	CHECK(training::refundReason(perks, u, 84, &base, false).empty());
	exp = 84;
	CHECK(training::refund(perks, u, exp, &base, false) && near(exp, 0) && u.skills == base.skills && u.perks == base.perks);
}

EI_TEST_CASE(testTrainingRefundCredit, "a Godot hero's legacy refund credit") {
	// AUD-4ae3f87 (training_refund.gd): the remake priced ranks in the order they were learnt; a hero that bought sword1
	// then health1 paid 80 + 160 x 2 = 400 against the current 320, and keeps the 80 as a one-time refund credit.
	const Database db = perksDb();
	training::Perks perks(db);
	CHECK(near(perks.legacyTotal({"sword1", "health1"}), 400) && near(perks.legacyTotal({"health1", "sword1"}), 320));
	CHECK(near(perks.legacyTotal({"sword1", "SWORD1", "nope1", "health1"}), 400));  // each known rank once
	CHECK(near(training::legacyCredit(perks, {"sword1", "health1"}, nullptr), 80));
	CHECK(near(training::legacyCredit(perks, {"health1", "sword1"}, nullptr), 0));
	// A version-2 record keeps its credit; an invalid one is priced again.
	const double kept = 25, negative = -5, huge = 5.0e9, nan = std::nan("");
	CHECK(near(training::legacyCredit(perks, {"sword1", "health1"}, &kept), 25));
	CHECK(near(training::legacyCredit(perks, {"sword1", "health1"}, &negative), 80));
	CHECK(near(training::legacyCredit(perks, {"sword1", "health1"}, &nan), 80));
	CHECK(training::legacyCredit(perks, {"sword1", "health1"}, &huge) == 1.0e9);
	// The credit adds to both resets' amount and is spent by either; unlearning a rank leaves it.
	play::Training t, base;
	t.perks = {"sword1", "health1"};
	t.refundCredit = 80;
	CHECK(near(training::refundAmount(perks, t, t, true), 400) && near(training::refundAmount(perks, t, base, false), 400));
	play::Training u = t;
	float exp = 0;
	CHECK(training::unlearnRank(perks, u, exp, true, "health1") && near(exp, 240) && near(u.refundCredit, 80));
	CHECK(training::refund(perks, u, exp, &base, true) && near(exp, 400) && u.refundCredit == 0);
	CHECK(training::refundReason(perks, u, exp, &base, true) == "No allocated points to refund.");
	u = t;
	exp = 0;
	CHECK(training::refund(perks, u, exp, &base, false) && near(exp, 400) && u.refundCredit == 0);
	// A credit alone is something to refund.
	play::Training only;
	only.refundCredit = 10;
	CHECK(training::refundReason(perks, only, 0, &base, true).empty());
}

EI_TEST_CASE(testCampUnlearn, "camp unlearning and reset button") {
	const Database db = perksDb();
	training::Perks perks(db);
	play::Training t, base;
	t.skills = {2, 100, 0, 0, 0, 0};
	t.perks = {"sword1", "sword2"};
	base.perks = {"sword1"};
	camp::SkillsView v = camp::skillsView(perks, t, 0, true, true, 0, 0);
	// Skills: each raised one lowers by its last step; at 100 the plate shows "-".
	CHECK(v.lines[0].removable && near(v.lines[0].refund, 5) && !v.lines[0].minus && v.lines[0].plate);
	CHECK(v.lines[1].removable && near(v.lines[1].refund, 62204) && v.lines[1].minus && !v.lines[1].plate);
	CHECK(!v.lines[2].removable && !v.lines[2].minus);
	const camp::SkillLine& known = v.lines[6];
	CHECK(known.kind == camp::SkillLine::Known && known.code == "sword2" && known.removable && near(known.refund, 400) && !known.minus);
	const hud::Rect area = camp::unlearnArea(v.lines[0]);
	CHECK(near(area.x, 350) && near(area.y, 135) && near(area.w, 40) && near(area.h, 15));
	// Away from a camp nothing is unlearnt.
	v = camp::skillsView(perks, t, 0, false, true, 0, 0);
	CHECK(!v.lines[0].removable && !v.lines[1].minus && !v.lines[6].removable);
	// The third rank has no next rank: its plate shows "-".
	t.perks = {"sword1", "sword2", "sword3"};
	v = camp::skillsView(perks, t, 0, true, true, 0, 0);
	CHECK(v.lines[6].code == "sword3" && !v.lines[6].plate && v.lines[6].minus);
	// "Reset skills...": lit for the player's living hero at a camp.
	camp::RefundButton b = camp::refundButton(perks, t, 0, &base, true, false, true);
	CHECK(b.enabled && b.help == "Choose whether to restore starting skills or refund every skill and ability.");
	// GitHub #200: above the experience line again (GitHub #87 had moved it to y 462, over accept and cancel).
	CHECK(near(b.rect.x, 20) && near(b.rect.y, 355) && near(b.rect.w, 160) && near(b.rect.h, 28));
	b = camp::refundButton(perks, t, 0, &base, false, false, true);
	CHECK(!b.enabled && b.help == "You can only refund your own character's points.");
	b = camp::refundButton(perks, t, 0, &base, true, true, true);
	CHECK(!b.enabled && b.help == "A dead character cannot refund points.");
	b = camp::refundButton(perks, t, 0, &base, true, false, false);
	CHECK(!b.enabled && b.help == "Points can be refunded in a village or camp.");
	b = camp::refundButton(perks, play::Training(), 0, &base, true, false, true);
	CHECK(!b.enabled && b.help == "No allocated points to refund.");
}

EI_TEST_CASE(testResetDialog, "skills reset dialog") {
	std::vector<camp::DialogRow> rows = camp::resetDialogRows("", "");
	CHECK(rows.size() == 7 && rows[0].kind == camp::DialogRow::Title && rows[0].text == "Reset skills" && rows[1].kind == camp::DialogRow::Note);
	CHECK(rows[2].kind == camp::DialogRow::Button && rows[2].action == 0 && rows[2].enabled && rows[2].text == "Restore starting skills");
	CHECK(rows[4].action == 1 && rows[4].enabled && rows[6].action == 2 && rows[6].text == "Cancel" && camp::resetDialogFocus(rows) == 2);
	// A choice that cannot run is disabled and explained after its description.
	rows = camp::resetDialogRows("Starting skills are already restored.", "");
	CHECK(rows.size() == 8 && !rows[2].enabled && rows[4].kind == camp::DialogRow::Note && rows[4].text == "Starting skills are already restored.");
	CHECK(rows[5].action == 1 && rows[5].enabled && camp::resetDialogFocus(rows) == 5);
	rows = camp::resetDialogRows("Not enough points to restore starting skills.", "No allocated points to refund.");
	CHECK(rows.size() == 9 && rows[7].kind == camp::DialogRow::Note && rows[7].text == "No allocated points to refund." && !rows[5].enabled);
	CHECK(camp::resetDialogFocus(rows) == 5 && rows[8].action == 2 && rows[8].enabled);
	// UiScale.dialog: 1 up to 1280 x 800, the safe rect's fit above, at most 3.
	CHECK(near(camp::dialogScale(1280, 800), 1) && near(camp::dialogScale(1920, 1080), 1048.0f / 768.0f));
	CHECK(near(camp::dialogScale(3840, 2160), 2128.0f / 768.0f) && near(camp::dialogScale(800, 600), 1) && near(camp::dialogScale(9000, 9000), 3));
}

// campaign_state.gd's named parties: _bag_name, party_member's name match,
// copy_stats on attributes (the port's grants) and move_loot.
EI_TEST_CASE(testNamedParties, "named parties") {
	CHECK(training::partyName("JunParty", "", {"JunParty"}) == "JunParty");
	CHECK(training::partyName("JunParty", "JunParty", {}) == "JunParty");
	CHECK(training::partyName("Nobody", "HeroAlone", {"JunParty"}).empty());  // an unknown name: the main party
	CHECK(training::partyName("", "HeroAlone", {"HeroAlone"}).empty());
	CHECK(training::memberIs("", 0, "Hero") && training::memberIs("", 0, "hero") && !training::memberIs("", 1, "Hero"));
	CHECK(training::memberIs("JunBoy", 1, "junboy") && !training::memberIs("JunBoy", 0, "Hero") && !training::memberIs("Jun", 1, "JunBoy"));
	// npcs: Zak 23 / 30 / 25, a Jun 40 / 20 / 15; a prototype without a row: 25 / 25 / 20.
	Bytes rows;
	auto row = [&rows](const char* name, uint32_t str, uint32_t dex, uint32_t intel) {
		Bytes b;
		for (const Bytes& f : {node(0, cstr(name)), node(1, num(str)), node(2, num(dex)), node(3, num(intel))})
			b.insert(b.end(), f.begin(), f.end());
		const Bytes r = node(0, b);
		rows.insert(rows.end(), r.begin(), r.end());
	};
	row("Human Hero", 23, 30, 25);
	row("Jun Male Hero", 40, 20, 15);
	Database db;
	db.parseFile(node(0, node(0, rows)), {{"npcs", "SIII", "name,str,dex,int"}});
	CHECK(Database::number(*db.find("npcs", "Jun Male Hero"), "str") == 40.0f);
	// Zak with +3 strength grants: 26 / 30 / 25 -> the Jun's grants -14 / +10 / +10.
	CHECK((training::copiedGrants(db, "Human Hero", {3, 0, 0}, "Jun Male Hero") == std::array<int, 3>{-14, 10, 10}));
	CHECK((training::copiedGrants(db, "Jun Male Hero", {-14, 10, 10}, "Human Hero") == std::array<int, 3>{3, 0, 0}));
	CHECK((training::copiedGrants(db, "Human Hero", {0, 0, 0}, "Human Hero Hadagan") == std::array<int, 3>{-2, 5, 5}));
	// move_loot: AddLoot adds, CopyLoot replaces; the source keeps its own.
	std::map<std::string, int> a{{"sword", 1}, {"potion", 2}}, b{{"potion", 1}, {"ring", 1}};
	int am = 50, bm = 7;
	training::moveLoot(a, am, b, bm, false, false);
	CHECK((b == std::map<std::string, int>{{"potion", 3}, {"ring", 1}, {"sword", 1}}) && bm == 57 && am == 50 && a.size() == 2);
	training::moveLoot(a, am, b, bm, true, false);
	CHECK((b == a) && bm == 50);
	training::moveLoot(a, am, a, am, true, true);  // CopyLoot within one party
	CHECK(a.empty() && am == 50);
	std::map<std::string, int> c{{"gem", 2}};
	int cm = 5;
	training::moveLoot(c, cm, c, cm, false, true);  // AddLoot within one party
	CHECK(c["gem"] == 4 && cm == 10);
}

// vm.gd recalc_merc_briefings / merc_briefing_done's key, branch by branch.
EI_TEST_CASE(testMercBriefings, "mercenary conversation topics") {
	CHECK(training::mercHome(1) == "bz1g" && training::mercHome(10) == "bz14h" && training::mercHome(0).empty() && training::mercHome(11).empty());
	CHECK((training::mercTopic("b.merc1.n1_1") == std::pair<int, int>{1, 1}));
	CHECK((training::mercTopic("B.Merc10.N3_10") == std::pair<int, int>{10, 3}));
	CHECK((training::mercTopic("b.merc1.n10_1") == std::pair<int, int>{1, 10}));
	CHECK((training::mercTopic("b.merc3.n3_10") == std::pair<int, int>{0, 0}));  // the story's farewell form: not a topic
	CHECK((training::mercTopic("b.merc1.n1_1x") == std::pair<int, int>{0, 0}) && (training::mercTopic("q.merc1.n1_1") == std::pair<int, int>{0, 0}));
	std::map<std::string, float> vars;
	auto get = [&vars](const std::string& k) { const auto it = vars.find(k); return it != vars.end() ? it->second : 0.0f; };
	auto run = [&](const std::string& zone, const std::array<training::MercRoster, 11>& m, int hired) {
		for (const auto& [k, v] : training::mercBriefings(zone, get, m, hired))
			vars[k] = v;
	};
	std::array<training::MercRoster, 11> none{};
	// Nothing known about merc 1: "nothing to say" unless the zone set n8.
	run("bz1g", none, 0);
	CHECK(vars["b.merc1.n11_1"] == 1.0f && vars["b.merc10.n11_10"] == 1.0f);
	vars["b.merc2.n8_2"] = 1.0f;
	run("bz1g", none, 0);
	CHECK(vars["b.merc2.n11_2"] == 0.0f);
	// The zone offers merc 1 (amerc_1 = 1): hire; once dismissed (2): hire again.
	vars["amerc_1"] = 1.0f;
	run("bz1g", none, 0);
	CHECK(vars["b.merc1.n1_1"] == 1.0f && vars["b.merc1.n3_1"] == 0.0f && vars["b.merc1.n11_1"] == 0.0f);
	vars["amerc_1"] = 2.0f;
	run("bz1g", none, 1);
	CHECK(vars["b.merc1.n1_1"] == 0.0f && vars["b.merc1.n3_1"] == 1.0f && vars["b.merc1.n9_1"] == 0.0f);
	// Two living members besides the hero: "party full".
	run("bz1g", none, 2);
	CHECK(vars["b.merc1.n9_1"] == 1.0f && vars["b.merc1.n3_1"] == 0.0f);
	// Hired and in the party: dismissal is offered at home only.
	std::array<training::MercRoster, 11> here{};
	here[1].known = here[1].here = true;
	run("bz1g", here, 1);
	CHECK(vars["b.merc1.n2_1"] == 1.0f && vars["b.merc1.n1_1"] == 0.0f && vars["b.merc1.n9_1"] == 0.0f);
	run("gz2g", here, 1);
	CHECK(vars["b.merc1.n2_1"] == 0.0f);
	// Recruited but in another party (Zak alone): every topic closed.
	std::array<training::MercRoster, 11> away{};
	away[1].known = true;
	vars["b.merc1.n2_1"] = 1.0f;
	run("bz1g", away, 0);
	CHECK(vars["b.merc1.n2_1"] == 0.0f && vars["b.merc1.n1_1"] == 0.0f && vars["b.merc1.n11_1"] == 0.0f);
	// The farewell (n10 set by a script): everything closed and amerc cleared.
	vars["b.merc1.n10_1"] = 1.0f;
	run("bz1g", none, 0);
	CHECK(vars["amerc_1"] == 0.0f && vars["b.merc1.n10_1"] == 0.0f && vars["b.merc1.n3_1"] == 0.0f);
}

// Combat.named_weapon_ratings on the prototype path (no npcs row): a named
// unit with a weapon item rates from it.
EI_TEST_CASE(testNamedWeaponRatings, "named weapon ratings") {
	auto rowOf = [](std::initializer_list<Bytes> fields) {
		Bytes b;
		int id = 0;
		for (const Bytes& f : fields) {
			const Bytes n = node(id++, f);
			b.insert(b.end(), n.begin(), n.end());
		}
		return node(0, b);
	};
	Bytes weapons = rowOf({cstr("Sword"), cstr("sword"), num(1), num(10), num(6)});
	const Bytes bow = rowOf({cstr("Bow"), cstr("bow"), num(5), num(4), num(0)});
	weapons.insert(weapons.end(), bow.begin(), bow.end());
	const Bytes protos = rowOf({cstr("Bandit"), num(12), num(60)});
	Database db;
	db.parseFile(node(0, node(0, weapons)), {{"weapons", "SSIII", "name,type,type_id,attack,defence"}});
	db.parseFile(node(0, node(0, protos)), {{"monster_prototypes", "SII", "name,general_skills,mana"}});
	int att = 0, def = 0;
	// T = 12 (melee = round(general_skills)) + 60 / 3 - 25 = 7: sword 10 + 7 / 6 + 7.
	CHECK(play::namedWeaponRatings(db, "Bandit", "sword.iron", att, def) && att == 17 && def == 13);
	// A bow uses archery (also 12): 4 + 7 / 0 + 7.
	CHECK(play::namedWeaponRatings(db, "Bandit", "Bow", att, def) && att == 11 && def == 7);
	const play::RatingEffects fx{0.5f, -1.25f, 0.75f, 4.5f};
	CHECK(fx.rating(17, false, true, 1, 1.f) == 18);
	CHECK(fx.rating(17, false, true, 8, 1.f) == 18);
	CHECK(fx.rating(17.75f, false, true, 1, 1.f) == 19);
	CHECK(fx.rating(17, false, true, -1, 1.f) == 17);
	CHECK(fx.rating(20, true, true, 2, 1.f) == 19);
	CHECK(fx.rating(17, false, true, 5, 1.f) == 22);
	CHECK(fx.rating(20, true, true, 6, 1.f) == 0);
	CHECK(fx.rating(41.4f, false, false, 5, 0.66f) == 27);
	CHECK(fx.rating(-1.5f, true, false, -1, 1.f) == -2);
	CHECK(!play::namedWeaponRatings(db, "Bandit", "ring.gold", att, def) && !play::namedWeaponRatings(db, "Bandit", "", att, def));
}

// 54f630's named branch (AUD-f0e3349): the held item's damage and factors, scaled by the material as Items.damage.
EI_TEST_CASE(testHeldItemDamage, "held item damage") {
	auto f32 = [](float v) { Bytes b(4); std::memcpy(b.data(), &v, 4); return b; };
	auto fields = [](std::initializer_list<Bytes> parts) {
		Bytes b;
		int id = 0;
		for (const Bytes& f : parts) {
			const Bytes n = node(id++, f);
			b.insert(b.end(), n.begin(), n.end());
		}
		return node(0, b);
	};
	Bytes mix;
	for (float v : {0.0f, 0.0f, 0.25f, 0.75f, 0.0f, 0.0f, 0.0f}) {
		const Bytes x = f32(v);
		mix.insert(mix.end(), x.begin(), x.end());
	}
	const Bytes weapons = fields({cstr("Sword"), f32(4.0f), f32(6.0f), mix});
	const Bytes materials = fields({cstr("Iron"), f32(1.5f)});
	Database db;
	db.parseFile(node(0, node(0, weapons)), {{"weapons", "SFFf", "name,min_damage,max_damage,damage"}});
	db.parseFile(node(0, node(0, materials)), {{"materials", "SF", "name,damage"}});
	float lo = 0, hi = 0, types[7] = {};
	CHECK(play::heldItemDamage(db, "sword.iron", lo, hi, types));
	CHECK(lo == 6.0f && hi == 15.0f);  // 4 x 1.5, then + 6 x 1.5
	CHECK(types[2] == 0.25f && types[3] == 0.75f && types[0] == 0.0f && types[6] == 0.0f);
	CHECK(play::heldItemDamage(db, "Sword", lo, hi, types) && lo == 4.0f && hi == 10.0f);
	// GH-312: an enchanted or worn weapon keeps its material's damage (before: the bare sword's 4..10).
	for (const char* id : {"sword.iron|acid_fog{it;e2}", "Sword.Iron[acid_fog {it;e2}]", "sword.iron@1.25~2"})
		CHECK(play::heldItemDamage(db, id, lo, hi, types) && lo == 6.0f && hi == 15.0f);
	CHECK(!play::heldItemDamage(db, "ring.gold", lo, hi, types) && !play::heldItemDamage(db, "", lo, hi, types));
}

EI_TEST_CASE(testMercTravel, "mercenary travel farewell") {
	// vm.gd merc_briefing_done: the standard topic and the story's own key.
	CHECK(training::mercFarewell("b.merc1.n10_1") == 1);
	CHECK(training::mercFarewell("B.Merc10.N10_10") == 10);
	CHECK(training::mercFarewell("b.merc7.n7_10") == 7);
	CHECK(training::mercFarewell("b.merc1.n2_1") == 0);   // dismissal, not a farewell
	CHECK(training::mercFarewell("b.merc1.n8_10") == 0);  // neither form
	CHECK(training::mercFarewell("b.merc1.n10_2") == 0);
	CHECK(training::mercFarewell("b.Rick.R36_4") == 0);
	CHECK(training::mercFarewell("b.merc1.n10_1x") == 0);
	// AUD-4f0cc02: the zone's unhired NPC merc<N> is the arriving companion N; no other NPC is.
	CHECK(training::mercLeftWithParty("merc1", false, false, {1}));
	CHECK(training::mercLeftWithParty("Merc1", false, false, {3, 1}));
	CHECK(!training::mercLeftWithParty("merc1", false, false, {}));
	CHECK(!training::mercLeftWithParty("merc1", false, false, {10}));
	CHECK(!training::mercLeftWithParty("merc10", false, false, {1}));
	CHECK(!training::mercLeftWithParty("merc1", true, false, {1}));  // hired: the companion itself
	CHECK(!training::mercLeftWithParty("merc1", false, true, {1}));  // a pet
	CHECK(!training::mercLeftWithParty("Elder", false, false, {1}));
	CHECK(!training::mercLeftWithParty("", false, false, {0}));
	// A waiting record stays in the farewell's zone, deploys anywhere else.
	CHECK(training::mercTravelDeploys(false, "", "bz7g"));
	CHECK(!training::mercTravelDeploys(true, "bz7g", "BZ7G"));
	CHECK(training::mercTravelDeploys(true, "bz7g", "gz11k"));
	// CL-319: the one rule for the host deploy, saved script identities and the guest opening actors.
	CHECK(training::partyRecordOnField(false, "", "bz7g", false, "", "a"));
	CHECK(!training::partyRecordOnField(true, "bz7g", "BZ7G", false, "", "a"));
	CHECK(training::partyRecordOnField(true, "bz7g", "gz11k", false, "", "a"));
	CHECK(training::partyRecordOnField(false, "", "bz7g", true, "a", "a") && !training::partyRecordOnField(false, "", "bz7g", true, "b", "a"));
	CHECK(!training::partyRecordOnField(true, "bz7g", "bz7g", true, "a", "a") && training::petPartyActive(false, "b", "a"));
	// AUD-bcb4ed9: a fallen mercenary stays behind on travel; a load, a living one, a hero or a pet deploys.
	CHECK(!training::partyRecordArrives(true, true, false, true));
	CHECK(training::partyRecordArrives(false, true, false, true) && training::partyRecordArrives(true, true, false, false));
	CHECK(training::partyRecordArrives(true, false, false, true) && training::partyRecordArrives(true, true, true, true));
}

EI_TEST_CASE(testLuaPartyLoot, "Lua loot transfers merge quest counts and bound repeated additions") {
	training::QuestBags b;
	b.stored["first"]["key"] = 2;
	b.stored["second"]["key"] = 1;
	training::moveQuestLoot(b, "first", "second", false, true);
	CHECK(b.stored["second"]["key"] == 3 && b.stored["first"]["key"] == 2);
	training::moveQuestLoot(b, "second", "second", false, true);
	CHECK(b.stored["second"]["key"] == 6);
	training::moveQuestLoot(b, "first", "second", false);
	CHECK(b.stored["second"]["key"] == 2);
	const int max = std::numeric_limits<int>::max();
	std::map<std::string,int> loot = {{"rune", max}};
	int money = max;
	training::moveLoot(loot, money, loot, money, false, true);
	CHECK(loot["rune"] == max && money == max);
}

EI_TEST_CASE(testPartyQuestBags, "named parties keep quest-item snapshots; AddLoot carries a party's given-back items (CL-735)") {
	// Named parties hold the snapshot written when their items were collected (LiA 1.02, docs/validation/
	// lia-party-inventory-2026-10-24.md); the player's store (held) is what the zone did not give back.
	const auto all = [](const std::string&) { return true; };
	training::QuestBags b;
	std::map<std::string, int> live;
	training::storeQuestBags(b, live);                 // RedeployParty: the main party's (empty) live list stored
	training::restoreQuestBags(b, live, "HeroAlone", all);
	CHECK(b.owner == "HeroAlone" && live.empty() && b.stored.count("") && b.held.empty());
	live["ambushkey00"] = 1;                           // GiveQuestItem: the live list
	// SetCurrentParty "" leaves the live list (HaveItem still 1); AddLoot reads the snapshots, HeroAlone's empty:
	// a live item never collected does not move (the native experiment: the fresh party lacked it).
	training::moveQuestLoot(b, "HeroAlone", "", false);
	CHECK(live.count("ambushkey00") && b.stored[""].empty());
	training::storeQuestBags(b, live);                 // RedeployParty: HeroAlone's key collected, the main one's loaded
	training::restoreQuestBags(b, live, "", all);
	CHECK(live.empty() && b.stored["HeroAlone"].count("ambushkey00") && b.owner.empty());
	training::moveQuestLoot(b, "HeroAlone", "", false);  // AddLoot: into the main party's snapshot, not the live list
	CHECK(live.empty() && b.stored[""].count("ambushkey00"));
	// Deploying HeroAlone gives its key back live; its snapshot keeps it.
	training::storeQuestBags(b, live);
	training::restoreQuestBags(b, live, "HeroAlone", all);
	CHECK(live.count("ambushkey00") && b.stored["HeroAlone"].count("ambushkey00") && b.held.empty());
	training::moveQuestLoot(b, "HeroAlone", "Pretty", false);
	CHECK(b.stored.count("Pretty") && b.stored["Pretty"].count("ambushkey00"));
	training::moveQuestLoot(b, "HeroAlone", "HeroAlone", true);  // CopyLoot within one party clears it
	CHECK(b.stored["HeroAlone"].empty() && live.count("ambushkey00"));
	// Collecting writes the owner's snapshot from the store and the live list (counts summed, Party::AddItem).
	b.owner = "x";
	b.held = {{"coin", 1}};
	live = {{"coin", 2}};
	training::storeQuestBags(b, live);
	CHECK(live.empty() && b.held.empty() && b.stored["x"]["coin"] == 3);

	// LiA's duel (gz32j -> cz2j -> bz31j): Kel's fragments were collected into Jigran1 leaving gz32j; cz2j (a brief
	// zone) gives them back live. Its VCheck#0#1 makes Jigran2, AddLoot(Jigran1, Jigran2), SetCurrentParty(Jigran2),
	// RedeployParty: Jigran2 has the fragments, and they are live in bz31j for VCheck#0#6 (HaveItem 101..103).
	training::QuestBags duel;
	std::map<std::string, int> kel = {{"kel1", 1}, {"kel2", 1}, {"kel3", 1}};
	duel.owner = "Jigran1";
	training::storeQuestBags(duel, kel);               // leaving gz32j
	training::restoreQuestBags(duel, kel, "Jigran1", all);  // deploying in cz2j
	CHECK(kel.size() == 3 && duel.stored["Jigran1"].size() == 3);
	duel.stored["Jigran2"];                            // CreateParty
	training::moveQuestLoot(duel, "Jigran1", "Jigran2", false);
	CHECK(duel.stored["Jigran2"].size() == 3);
	training::storeQuestBags(duel, kel);               // RedeployParty after SetCurrentParty(Jigran2)
	training::restoreQuestBags(duel, kel, "Jigran2", all);
	CHECK(kel.size() == 3 && duel.owner == "Jigran2");
	training::storeQuestBags(duel, kel);               // LeaveToZone bz31j
	training::restoreQuestBags(duel, kel, "Jigran2", all);
	CHECK(kel == (std::map<std::string, int>{{"kel1", 1}, {"kel2", 1}, {"kel3", 1}}));
	// A network trip gives everything back at the departure; the arrival gives nothing twice.
	training::QuestBags trip;
	std::map<std::string, int> carried = {{"map00", 1}};
	training::storeQuestBags(trip, carried);
	training::restoreQuestBags(trip, carried, "", all);
	training::restoreQuestBags(trip, carried, "", all);
	CHECK(carried == (std::map<std::string, int>{{"map00", 1}}) && trip.held.empty());
}

EI_TEST_CASE(testQuestItemsBetweenZones, "a battle zone gets back only its own quest items") {
	// Q-138 / ACC-53f4846: game.exe TakeZoneQuestItems 0x5901e0 in a single-player battle zone (mode 1) gives back
	// a stored quest item whose zone list names the zone (stricmp against the zone name) or whose quest id a usable
	// object asks for; a base (mode 3) or a network game gives back all, an edge zone (mode 4) nothing.
	CHECK(training::zoneKeyIds({{8, 52, 0}, {1, 0, 5}, {}, {0, 7, 0}, {9, 52, 0}}) == std::vector<int>({52, 0}));
	training::QuestItemZone battle{"gz3g", "game", false, {52}};
	CHECK(training::questItemReturns(battle, {"GZ3G", "gz5g"}, 7));      // map00: named for gz3g
	CHECK(training::questItemReturns(battle, {}, 52));                   // a lever here asks for quest id 52
	CHECK(!training::questItemReturns(battle, {"gz6g"}, 61));            // another zone's
	CHECK(!training::questItemReturns(battle, {}, 0));                   // no key-less lock here
	training::QuestItemZone locked{"gz3g", "game", false, training::zoneKeyIds({{1, 0, 5}})};
	CHECK(training::questItemReturns(locked, {}, 0));                    // a skill lock asks for 0 (KeyId)
	CHECK(training::questItemReturns({"bz2g", "brief", false, {}}, {"gz6g"}, 61));
	CHECK(training::questItemReturns({"gz3g", "game", true, {}}, {"gz6g"}, 61));
	CHECK(!training::questItemReturns({"world", "edge", false, {52}}, {}, 52));
	CHECK(training::questItemsStoredOnLeaving("game") && training::questItemsStoredOnLeaving("brief"));
	CHECK(!training::questItemsStoredOnLeaving("edge"));
	// The trip: gz6g's dragon amulet is stored on leaving and stays stored in gz3g; map00 comes back; the base
	// gives back everything; zone19's EraseQuestItem then can only reach the live list.
	training::QuestBags b;
	std::map<std::string, int> live = {{"dragonamulet", 1}, {"map00", 1}};
	auto in = [](const training::QuestItemZone& z) {
		return [z](const std::string& item) {
			const std::vector<std::string> zones = item == "map00" ? std::vector<std::string>{"gz3g", "gz5g"}
				: std::vector<std::string>{"gz6g"};
			return training::questItemReturns(z, zones, item == "map00" ? 7 : 61);
		};
	};
	training::storeQuestBags(b, live);
	training::restoreQuestBags(b, live, "", in(battle));
	CHECK(live == (std::map<std::string, int>{{"map00", 1}}) && b.held == (std::map<std::string, int>{{"dragonamulet", 1}}));
	live.erase("map00");                                                 // EraseQuestItem in gz3g
	training::storeQuestBags(b, live);
	CHECK(b.stored[""] == (std::map<std::string, int>{{"dragonamulet", 1}}));  // the erased map is gone for good
	training::restoreQuestBags(b, live, "", in({"bz2g", "brief", false, {}}));
	CHECK(live == (std::map<std::string, int>{{"dragonamulet", 1}}) && b.held.empty());
}

EI_TEST_CASE(testMercBriefingsPerPlayer, "mercenary topics count each player's own companions") {
	// AUD-696bbe2: vm.gd recalc_merc_briefings per player. The host holds mercs 1 and 2; merc 3 waits in bz2g.
	const std::vector<training::MercHolder> held = {{1, 0, true}, {2, 0, true}};
	std::array<training::MercRoster, 11> host{}, guest{};
	CHECK(training::mercRosterFor(0, held, host) == 2 && host[1].here && host[2].here && !host[3].known);
	CHECK(training::mercRosterFor(7, held, guest) == 0 && guest[1].known && !guest[1].here && !guest[3].known);
	std::map<std::string, float> shared = {{"amerc_3", 1.0f}};
	auto get = [&shared](const std::string& k) { const auto it = shared.find(k); return it != shared.end() ? it->second : 0.0f; };
	std::map<std::string, float> hostVars, guestVars;
	for (const auto& [k, v] : training::mercBriefings("bz2g", get, host, 2)) hostVars[k] = v;
	for (const auto& [k, v] : training::mercBriefings("bz2g", get, guest, 0)) guestVars[k] = v;
	CHECK(hostVars["b.merc3.n9_3"] == 1.0f && hostVars["b.merc3.n1_3"] == 0.0f);   // the host's party is full
	CHECK(guestVars["b.merc3.n1_3"] == 1.0f && guestVars["b.merc3.n9_3"] == 0.0f); // the guest may hire it
	CHECK(guestVars["b.merc1.n2_1"] == 0.0f && guestVars["b.merc1.n1_1"] == 0.0f);  // the host's companion: no rows
	// A dead companion is still the player's but not hired.
	std::array<training::MercRoster, 11> mourning{};
	CHECK(training::mercRosterFor(7, {{4, 7, false}}, mourning) == 0 && mourning[4].here);
	// LiA's Kel stays with the host; an ordinary companion goes to whoever finished the conversation.
	CHECK(training::followerOwner(true, 3) == 0 && training::followerOwner(false, 3) == 3);
	CHECK(training::followerOwner(false, 0) == 0 && training::followerOwner(false, -1) == 0);
}

// PAR-0bd7aaa: the perk description prices the family's ranks from the training the rows show. With sword1 staged
// (the preview), sword2's price is the row's plate (400); priced from the live hero (no ranks) it was not.
EI_TEST_CASE(testPerkDescFollowsPreview, "the perk description prices ranks from the shown training") {
	const Database db = perksDb();
	training::Perks perks(db);
	play::Training live;
	live.skills = {50, 100, 0, 0, 0, 0};
	play::Training staged = live;
	staged.perks = {"sword1"};
	const camp::SkillsView v = camp::skillsView(perks, staged, 500, true, true, 0, 0);
	const camp::SkillLine& known = v.lines[6];
	CHECK(known.code == "sword1" && known.target == "sword2" && known.cost == 400);
	const std::vector<int64_t> shown = camp::perkDescCosts(perks, staged, "sword");
	CHECK(shown.size() >= 2 && shown[0] == 0 && shown[1] == known.cost);  // the staged rank is known: no price
	const std::vector<int64_t> before = camp::perkDescCosts(perks, live, "sword");
	CHECK(before.size() >= 2 && before[0] != 0);  // the live hero's: sword1 still priced
}

// PAR-ccc3c34: the strip's science level, one rule for both seats: a trained (six-skill) list's science, else 0.
EI_TEST_CASE(testTrainedSkillNeedsSix, "a trained skill needs the full six-skill list") {
	const int six[6] = {10, 20, 30, 40, 50, 60};
	CHECK(play::trainedSkill(six, 6, 2) == 30);
	const int three[3] = {10, 20, 30};
	CHECK(play::trainedSkill(three, 3, 2) == 0);  // a guest read 30 here
	CHECK(play::trainedSkill(nullptr, 0, 2) == 0 && play::trainedSkill(six, 6, 6) == 0);
}

EI_TEST_CASE(testModSkillLimit, "GH-334: lowering the training cap preserves the value of paid ranks") {
	ei::play::Training t;
	t.skills[0] = 100;
	ei::training::setSkillLimit(150);
	const int price = ei::training::skillCost(t, 0);
	const double before = ei::training::skillValue(t);
	float xp = float(price);
	const bool raised = ei::training::raiseSkill(t, xp, 0);
	ei::training::setSkillLimit(50);
	const int blocked = ei::training::skillCost(t, 0);
	const double refund = ei::training::skillValue(t);
	ei::training::setSkillLimit(100);
	CHECK(price > 0 && raised && blocked == 0 && refund == before + price);
}
