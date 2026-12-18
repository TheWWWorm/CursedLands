// Nival .reg files (reg_file.gd EIRegFile) and GameData.ai_value.
#include "../EIFormats.h"
#include "ei_test.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

using namespace ei;

namespace {
void put16(Bytes& b, size_t at, uint16_t v) { b[at] = uint8_t(v); b[at + 1] = uint8_t(v >> 8); }
void put32(Bytes& b, size_t at, uint32_t v) { for (int k = 0; k < 4; ++k) b[at + k] = uint8_t(v >> (8 * k)); }
void add16(Bytes& b, uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
void add32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
void addText(Bytes& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }

// One section "Logic" with GuardStayTime (float 12.5), Count (int -3),
// Levels (float list 0.33, 0.5) and Name (string "abc").
Bytes logicFile() {
	Bytes b(12, 0);
	put32(b, 0, 0x45AB3EFBu);
	put16(b, 4, 1);
	put32(b, 8, 12);  // section table entry: u16, u32 offset
	const size_t off = b.size();
	add16(b, 4);
	add16(b, 5);
	addText(b, "Logic");
	const size_t table = b.size();
	b.resize(b.size() + 4 * 6, 0);
	auto key = [&](int i, uint8_t type, const std::string& name) {
		put32(b, table + size_t(i) * 6 + 2, uint32_t(b.size() - off));
		b.push_back(type);
		add16(b, uint16_t(name.size()));
		addText(b, name);
	};
	auto addFloat = [&](float f) { uint32_t u; std::memcpy(&u, &f, 4); add32(b, u); };
	key(0, 1, "GuardStayTime");
	addFloat(12.5f);
	key(1, 0, "Count");
	add32(b, uint32_t(-3));
	key(2, 0x81, "Levels");
	add16(b, 2);
	addFloat(0.33f);
	addFloat(0.5f);
	key(3, 2, "Name");
	add16(b, 3);
	addText(b, "abc");
	return b;
}
}  // namespace

EI_TEST_CASE(testRegParse, "reg file sections, typed keys and ai_value") {
	const reg::File f = reg::parse(logicFile());
	CHECK(f.size() == 1 && f.count("Logic") && f.at("Logic").size() == 4);
	CHECK(near(float(reg::value(f, "Logic", "GuardStayTime", 10)), 12.5f));
	CHECK(near(float(reg::value(f, "Logic", "Count", 0)), -3.0f));
	CHECK(near(float(reg::value(f, "Logic", "Levels", 9)), 0.33f) && near(float(reg::value(f, "Logic", "Levels", 9, 1)), 0.5f));
	CHECK(near(float(reg::value(f, "Logic", "Levels", 9, 2)), 9.0f));
	// A single value ignores the index; a missing key, section or a string falls back.
	CHECK(near(float(reg::value(f, "Logic", "GuardStayTime", 10, 3)), 12.5f));
	CHECK(near(float(reg::value(f, "Logic", "Nope", 7)), 7.0f) && near(float(reg::value(f, "RPG", "GuardStayTime", 7)), 7.0f));
	CHECK(near(float(reg::value(f, "Logic", "Name", 7)), 7.0f) && f.at("Logic").at("Name").strings.at(0) == "abc");
	CHECK(f.at("Logic").at("Levels").list && !f.at("Logic").at("Count").list);
	// No magic: empty; a truncated file keeps what was read.
	Bytes bad = logicFile();
	bad[0] = 0;
	CHECK(reg::parse(bad).empty());
	Bytes cut = logicFile();
	cut.resize(cut.size() - 4);
	const reg::File partial = reg::parse(cut);
	CHECK(partial.count("Logic") && near(float(reg::value(partial, "Logic", "GuardStayTime", 10)), 12.5f));
	GameData g;
	g.ai = f;
	CHECK(near(g.aiValue("Logic", "GuardStayTime", 10), 12.5f) && near(g.aiValue("Logic", "SentryStayTime", 10), 10.0f));
}

namespace {
// Float keys only, any sections: {section, {{key, value}, ...}}.
Bytes floatReg(const std::vector<std::pair<std::string, std::vector<std::pair<std::string, float>>>>& sections) {
	Bytes b(6 + sections.size() * 6, 0);
	put32(b, 0, 0x45AB3EFBu);
	put16(b, 4, uint16_t(sections.size()));
	for (size_t s = 0; s < sections.size(); ++s) {
		const size_t off = b.size();
		put32(b, 6 + s * 6 + 2, uint32_t(off));
		const auto& [name, keys] = sections[s];
		add16(b, uint16_t(keys.size()));
		add16(b, uint16_t(name.size()));
		addText(b, name);
		const size_t table = b.size();
		b.resize(b.size() + keys.size() * 6, 0);
		for (size_t k = 0; k < keys.size(); ++k) {
			put32(b, table + k * 6 + 2, uint32_t(b.size() - off));
			b.push_back(1);
			add16(b, uint16_t(keys[k].first.size()));
			addText(b, keys[k].first);
			uint32_t u;
			std::memcpy(&u, &keys[k].second, 4);
			add32(b, u);
		}
	}
	return b;
}
}  // namespace

EI_TEST_CASE(testTuningFromAiReg, "ai.reg tuning drives the play rules") {
	// The defaults are the shipped file's values.
	const play::Tuning shipped;
	CHECK(near(shipped.backstabAdd, 3) && near(shipped.damageLevel2Value, 0.33f) && near(shipped.itemDurabilityCritical, 0.3f));
	CHECK(near(play::basePool(50, 25), 30) && near(play::basePool(50, 25, true), 30));
	const reg::File f = reg::parse(floatReg({
		{"RPG", {{"BackstabAdd", 5}, {"DamageLevel1", 0.6f}, {"DamageLevel1Value", 0.7f}, {"DamageLevel2", 0.2f},
			{"DamageLevel2Value", 0.25f}, {"DamageLevelRunLimit", 0.4f}, {"Item Durability Critical", 0.2f},
			{"HP Val 2", 60}, {"MP Val 1", 50}, {"RotateSpeedMult", 50}}},
		{"Logic", {{"CallForHelpRadius", 9}, {"CallForHelpRadiusDefault", 6}, {"RangedAttackDist", 8}, {"RangedRunDist", 3},
			{"PlayerCallForHelp", 5}, {"SwarmRadius", 4}}}}));
	const play::Tuning t = play::tuningFrom(f);
	CHECK(near(t.backstabAdd, 5) && near(t.damageLevel1, 0.6f) && near(t.damageLevel2Value, 0.25f) && near(t.hpVal[1], 60));
	CHECK(near(t.hpVal[0], 25) && near(t.mpVal[0], 50) && near(t.callForHelpRadius, 9) && near(t.rangedRunDist, 3));
	// The turn rate: a human's run base (60 x 2 / 255 x 26 / 25.5 = 0.4798
	// cells) x RotateSpeedMult a 55 ms tick, 872.4 rad/s at the shipped 100.
	CHECK(near(shipped.rotateSpeedMult, 100) && near(t.rotateSpeedMult, 50));
	CHECK(std::fabs(play::turnRate(0.466666698455811f, 1.0f) - 872.39f) < 0.05f);
	play::setTuning(t);
	CHECK(near(play::backstabFactor(50), 5.5f));
	CHECK(std::fabs(play::turnRate(0.466666698455811f, 1.0f) - 436.20f) < 0.05f);
	CHECK(std::fabs(play::turnRate(0.08f, 0.5f) - 50.0f * 10.0f * 2.0f / 255.0f * 13.0f / 25.5f / 0.055f) < 0.01f);
	// GitHub #151: the drawn figure eases (0x535850): one 55 ms tick keeps exp(-0.3) of the angle left, the shorter
	// way round; 0.42 s leaves about a tenth; no time, no step.
	CHECK(std::fabs(play::figureYawStep(90.0f, 0.0f, 0.055f) - 90.0f * std::exp(-0.3f)) < 1e-3f);
	CHECK(std::fabs(play::figureYawStep(170.0f, -170.0f, 0.055f) - (-170.0f - 20.0f * std::exp(-0.3f))) < 1e-3f);
	CHECK(std::fabs(play::figureYawStep(90.0f, 0.0f, 0.42f)) < 10.0f && play::figureYawStep(90.0f, 0.0f, 0.42f) > 8.0f);
	CHECK(play::figureYawStep(45.0f, 0.0f, 0.0f) == 45.0f);
	play::Body b;
	b.empty = false;
	b.parts[4] = {3, 0, 1, 1, 6.0f, 10.0f, 3};   // a leg at 0.6
	CHECK(near(play::woundFactor(b, 3), 0.7f) && !play::legsBlockRunning(b) && play::limpModifier(0.7f, true) == 1);
	b.parts[4].cur = 1.5f;                       // 0.15: DamageLevel2, below the run limit
	CHECK(near(play::woundFactor(b, 3), 0.25f) && play::legsBlockRunning(b) && play::limpModifier(0.25f, true) == 2);
	CHECK(near(play::basePool(50, 25), 60) && near(play::basePool(50, 25, true), 15));
	CHECK(near(play::experiencePool(50, 25, 0, true), 15));
	CHECK(near(play::helpRadius(-1), 9) && near(play::helpRadius(6), 9) && near(play::helpRadius(4), 4));
	CHECK(near(t.playerCallForHelp, 5) && play::answersPartyCall(5.0f) && !play::answersPartyCall(6.0f));
	CHECK(near(t.swarmRadius, 4) && play::swarmCandidate(3.5f, false) && !play::swarmCandidate(4.0f, false) && play::swarmCandidate(30.0f, true));
	play::setTuning(play::Tuning{});
	CHECK(play::answersPartyCall(16.0f) && !play::answersPartyCall(16.5f));
	CHECK(play::swarmCandidate(9.9f, false) && !play::swarmCandidate(10.0f, false));
	// Swarm cohesion: 4 x 2 + 1 = 9 m walking, 4 x 1.4 + 1 = 6.6 m waiting.
	CHECK(play::followerFar(9.5f, 2.0f) && !play::followerFar(9.0f, 2.0f) && play::followerFar(7.0f, 1.4f) && !play::followerFar(6.5f, 1.4f));
	CHECK(near(play::backstabFactor(0), 3) && near(play::helpRadius(-1), 7));
	// Difficulty: Normal 1; Novice scales unnamed units' ratings and the
	// natural armour outside the party.
	CHECK(near(play::difficulty(0, play::DifficultyKey::Attack, false, false), 1));
	CHECK(near(play::difficulty(1, play::DifficultyKey::Attack, false, false), 0.66f));
	CHECK(near(play::difficulty(1, play::DifficultyKey::Defence, true, false), 1));
	CHECK(near(play::difficulty(1, play::DifficultyKey::Absorption, true, false), 0.33f));
	CHECK(near(play::difficulty(1, play::DifficultyKey::Absorption, false, true), 1));
	CHECK(near(play::difficulty(2, play::DifficultyKey::Attack, false, false), 1));
	CHECK(play::namedUnit(1500000000, false) && !play::namedUnit(42, false) && play::namedUnit(42, true) && !play::namedUnit(2000000000, false));
	// PAR-7eafe02 (0x524560): a keyed unit's rate base is dex x 0.2 + 10, any other unit's 15.
	CHECK(play::rateBase(true, 40.0f) == 18.0f && play::rateBase(true, 15.0f) == 13.0f && play::rateBase(false, 40.0f) == 15.0f);
	CHECK(play::scaledRating(41.9f, 0.66f) == 27 && play::scaledRating(41.9f, 1) == 41);
	// Follow: stop within 2 m, set off past 4 m of the goal, else hold.
	CHECK(play::followStep(1.5f, 1.5f) == play::FollowStep::Stop && play::followStep(3.0f, 3.0f) == play::FollowStep::Hold);
	CHECK(play::followStep(4.5f, 4.5f) == play::FollowStep::Walk && play::followStep(3.0f, 5.0f) == play::FollowStep::Walk);
	play::Tuning far;
	far.followMinDist = 3.0f;
	far.followMaxDist = 6.0f;
	far.difficultyAttack = {1.25f};
	far.difficultyDefence = {1.5f};
	far.difficultyAbsorption = {0.5f};
	play::setTuning(far);
	CHECK(near(play::difficulty(0, play::DifficultyKey::Attack, false, false), 1.25f));
	CHECK(near(play::difficulty(0, play::DifficultyKey::Defence, false, false), 1.5f));
	CHECK(near(play::difficulty(0, play::DifficultyKey::Absorption, true, false), 0.5f));
	CHECK(near(play::difficulty(0, play::DifficultyKey::Attack, true, false), 1));
	CHECK(near(play::difficulty(0, play::DifficultyKey::Absorption, false, true), 1));
	CHECK(near(play::difficulty(-1, play::DifficultyKey::Attack, false, false), 1));
	CHECK(play::followStep(2.5f, 2.5f) == play::FollowStep::Stop && play::followStep(5.0f, 5.0f) == play::FollowStep::Hold);
	play::setTuning(play::Tuning{});
	// tiledesc.reg: the ground's StepSound / 100 in the footstep noise; 1 without it.
	const reg::File tiles = reg::parse(floatReg({{"9", {{"StepSound", 130}}}, {"12", {{"StepSound", 0}, {"Speed", 512}}}}));
	CHECK(near(play::stepSound(tiles, 9), 1.3f) && near(play::stepSound(tiles, 12), 0) && near(play::stepSound(tiles, 3), 1));
	CHECK(near(play::stepSound(reg::File{}, 9), 1));
	CHECK(near(play::moveNoise("walk", play::StanceStand, play::stepSound(tiles, 9)), 1.3f) && near(play::moveNoise("run", play::StanceStand, play::stepSound(tiles, 12)), 0));
	// nav_grid.gd: CostMul (1 without it) to the dry A* weight: road 1, grass 2,
	// the water tile 5, swamp 35 (35.0 x 0x8bd8 / 0x8c00); closed above 70.
	const reg::File costs = reg::parse(floatReg({{"1", {{"CostMul", 2}}}, {"8", {{"CostMul", 35}}}, {"5", {{"CostMul", 71}}}}));
	CHECK(play::groundCostMul(costs, 1) == 2 && play::groundCostMul(costs, 3) == 1 && play::groundCostMul(reg::File{}, 8) == 1);
	CHECK(play::stepWeight(1, 1024) == 1.0f && play::stepWeight(0, 1024) == 1.0f && play::stepWeight(2, 1024) == 2.0f);
	CHECK(play::stepWeight(5, 1024) == 5.0f && play::stepWeight(9, 1024) == 5.0f && near(play::stepWeight(16, 1024), 0x3ffc / 1024.0f));
	CHECK(near(play::stepWeight(35, 1024), 0x8bd8 / 1024.0f) && play::stepWeight(play::groundCostMul(costs, 5), 1024) == 0.0f && play::stepWeight(-1, 1024) == 0.0f);
	// Shallow water (880) and wading (+30, 800) on the water tile.
	CHECK(near(play::stepWeight(5, 880), 0x11fd / 1024.0f) && near(play::stepWeight(35, 800), 0x8bd8 / 1024.0f) && near(play::stepWeight(2, 880), 0x732 / 1024.0f));
	// The zone autosave: the 10th frame, not from a save, the option on.
	CHECK(play::autosaveDue(1, false, true) && !play::autosaveDue(2, false, true) && !play::autosaveDue(10, false, true));
	CHECK(!play::autosaveDue(1, true, true) && !play::autosaveDue(1, false, false));
	// GameData::open loads the file's tuning (here: none, the defaults).
	CHECK(near(play::tuningFrom(reg::File{}).rangedAttackDist, 7));
}

EI_TEST_CASE(testModAiRegTuning, "PAR-764bf87: a mounted ai.reg reaches the play tuning; a copy's does not") {
	namespace fs = std::filesystem;
	const play::Tuning before = play::tuning();
	const fs::path dir = fs::temp_directory_path() / "ei_par764bf87";
	fs::remove_all(dir);
	fs::create_directories(dir / "game" / "config");
	const auto write = [](const fs::path& p, const Bytes& b) {
		std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
	};
	write(dir / "game" / "config" / "ai.reg", floatReg({{"RPG", {{"BackstabAdd", 7}}}}));
	write(dir / "mod.reg", floatReg({{"RPG", {{"BackstabAdd", 5}}}}));
	GameData g;
	g.root = (dir / "game").string();
	const auto mod = std::make_shared<const std::map<std::string, std::string>>(
		std::map<std::string, std::string>{{"config/ai.reg", (dir / "mod.reg").string()}});
	play::setTuning(play::Tuning());
	g.setLooseOverrides(mod, false);
	CHECK(near(float(reg::value(g.ai, "RPG", "BackstabAdd", 0)), 5.0f));  // the game's ai is the mod's
	CHECK(near(play::tuning().backstabAdd, 3.0f));                        // a copy (MountCopy) leaves the tuning
	g.setLooseOverrides(nullptr, false);
	g.setLooseOverrides(mod, true);
	CHECK(near(play::tuning().backstabAdd, 5.0f));  // before: 3, the mod never reached play
	g.setLooseOverrides(nullptr, true);
	CHECK(near(play::tuning().backstabAdd, 7.0f));  // unmounted: the game's own
	play::setTuning(before);
	fs::remove_all(dir);
}
