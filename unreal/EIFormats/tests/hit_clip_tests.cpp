// A human's hit clip (CL-223): the original 0x550a80 queries AC_SUFFER by the gait posture and motion, so a
// moving hero plays the moving hit (uhit14 walking, uhit13 running) instead of a standing one.
#include "../EIFormats.h"
#include "ei_test.h"

using namespace ei;

namespace {
// unhuma.adb's AC_SUFFER rows (database.res): name, code (weapon mask | state | action | modifier).
std::vector<anim::AdbClip> maleHits() {
	auto row = [](const char* n, uint32_t state, uint32_t mod, uint32_t weapons) {
		anim::AdbClip c;
		c.name = n;
		c.code = weapons | state | anim::AC_SUFFER | mod * anim::MOD_1;
		c.weight = 100;
		return c;
	};
	return {row("uhit01", anim::ST_ATTACK, 24, 0x7f), row("uhit02", anim::ST_NEUTRAL, 24, 0x7f),
		row("uhit06", anim::ST_LIE, 24, 0), row("uhit13", anim::ST_ATTACK, 8, 0x7f), row("uhit14", anim::ST_NEUTRAL, 16, 0x7f),
		row("uhit18", anim::ST_WARRY, 24, 0x7f), row("uhit20", anim::ST_WARRY, 16, 0x7f), row("uhit21", anim::ST_REST, 24, 0)};
}
std::string pick(const std::vector<anim::AdbClip>& adb, uint32_t code, uint32_t& seq) {
	if (code == 0) return {};
	return anim::adbPick(adb, code, true, false, [](const std::string&) { return true; }, [&seq] { return seq++; });
}
}  // namespace

EI_TEST_CASE(testHumanHitClip, "a human's hit clip follows its posture and motion") {
	const std::vector<anim::AdbClip> adb = maleHits();
	const uint32_t sword = 0x2;
	for (uint32_t seq = 0; seq < 8; ++seq) {  // every roll: each query has one clip
		uint32_t s = seq;
		// Standing still, relaxed or alert (the attack bit is dropped): the standing hit.
		CHECK(pick(adb, anim::humanHitCode(anim::ST_ATTACK, false, false, sword), s) == "uhit02");
		CHECK(pick(adb, anim::humanHitCode(anim::ST_NEUTRAL, false, true, sword), s) == "uhit02");
		// Walking: the moving hit; running: the attack-state moving hit (0x54a620 gait 3 -> +0x16d).
		CHECK(pick(adb, anim::humanHitCode(anim::ST_ATTACK, true, false, sword), s) == "uhit14");
		CHECK(pick(adb, anim::humanHitCode(anim::ST_NEUTRAL, true, true, sword), s) == "uhit13");
		// Kneeling: still and moving; resting; unarmed rows by the weapon-less retry.
		CHECK(pick(adb, anim::humanHitCode(anim::ST_WARRY, false, false, sword), s) == "uhit18");
		CHECK(pick(adb, anim::humanHitCode(anim::ST_WARRY, true, false, sword), s) == "uhit20");
		CHECK(pick(adb, anim::humanHitCode(anim::ST_REST, false, false, 0), s) == "uhit21");
	}
	// Crawling: no hit row at all.
	CHECK(anim::humanHitCode(anim::ST_LIE, false, false, sword) == 0);
	CHECK(anim::humanHitCode(anim::ST_LIE, true, false, sword) == 0);
	// The old query (combat state, any modifier) drew the standing uhit01 for a moving hit on some rolls.
	bool standingDrawn = false;
	for (uint32_t seq = 0; seq < 16; ++seq) {
		uint32_t s = seq;
		const std::string old = anim::adbPickAction(adb, anim::adbCode("hit", anim::ST_ATTACK, sword),
			[](const std::string&) { return true; }, [&s] { return s++; });
		standingDrawn = standingDrawn || old == "uhit01";
	}
	CHECK(standingDrawn);
	// unhufe.adb keeps its walking hit in the attack state: the original's query finds none (no clip).
	std::vector<anim::AdbClip> female = adb;
	for (anim::AdbClip& c : female)
		if (c.name == "uhit14") c.code |= anim::ST_ATTACK;
	uint32_t s = 0;
	CHECK(pick(female, anim::humanHitCode(anim::ST_ATTACK, true, false, sword), s).empty());
}

// CL-969: the death rows of unhuma.adb, unmodr.adb-like front/behind creatures and unmogo2.adb, which has no plain row.
EI_TEST_CASE(testDeathClipSide, "a death clip follows the posture and the side of the blow") {
	using anim::BlowSide;
	// 0x5518f0: the larger part decides, a tie goes to the sides; nothing to the right is the left.
	CHECK(anim::blowSide(1.0f, 0.5f) == BlowSide::Front && anim::blowSide(-1.0f, 0.5f) == BlowSide::Behind);
	CHECK(anim::blowSide(0.5f, 1.0f) == BlowSide::Right && anim::blowSide(0.5f, -1.0f) == BlowSide::Left);
	CHECK(anim::blowSide(1.0f, 1.0f) == BlowSide::Right && anim::blowSide(0.0f, 0.0f) == BlowSide::Left);
	auto row = [](const char* n, uint32_t state, uint32_t mod, uint32_t weapons) {
		anim::AdbClip c;
		c.name = n;
		c.code = weapons | state | anim::AC_DEATH | mod * anim::MOD_1;
		c.weight = 100;
		return c;
	};
	const std::vector<anim::AdbClip> male = {row("udeath01", anim::ST_ATTACK, 25, 0x7f), row("udeath02", 0, 25, 0x7f),
		row("udeath04", 0, 26, 0x7f), row("udeath06", 0, 27, 0x7f), row("udeath08", 0, 28, 0x7f), row("udeath09", anim::ST_WARRY, 24, 0x7f),
		row("udeath14", anim::ST_ATTACK, 24, 0x7f), row("udeath15", 0, 24, 0x7f), row("udeath17", anim::ST_ATTACK, 9, 0x7f),
		row("udeath20", anim::ST_LIE, 24, 0), row("udeath27", anim::ST_REST, 24, 0)};
	const uint32_t sword = 0x2;
	auto human = [&](uint32_t state, BlowSide side, uint32_t roll) { return pick(male, anim::deathCode(state, true, side, sword), roll); };
	for (uint32_t roll = 0; roll < 12; ++roll) {
		for (uint32_t standing : {anim::ST_NEUTRAL, anim::ST_ATTACK}) {
			CHECK(human(standing, BlowSide::Behind, roll) == "udeath02" && human(standing, BlowSide::Front, roll) == "udeath04");
			CHECK(human(standing, BlowSide::Right, roll) == "udeath06" && human(standing, BlowSide::Left, roll) == "udeath08");
			CHECK(human(standing, BlowSide::None, roll) == "udeath15");
		}
		CHECK(human(anim::ST_WARRY, BlowSide::Front, roll) == "udeath09" && human(anim::ST_LIE, BlowSide::Right, roll) == "udeath20");
		CHECK(human(anim::ST_REST, BlowSide::Behind, roll) == "udeath27");
	}
	// A creature: front or behind only, and without that row the plain one (the second query).
	const std::vector<anim::AdbClip> wolf = {row("udeath01", anim::ST_ATTACK, 24, 0), row("udeath02", anim::ST_ATTACK, 25, 0)};
	auto beast = [&](BlowSide side) {
		uint32_t roll = 0;
		const uint32_t code = anim::deathCode(anim::ST_NEUTRAL, false, side, 0);
		const std::string first = pick(wolf, code, roll);
		return first.empty() ? pick(wolf, anim::sidelessDeath(code), roll) : first;
	};
	CHECK(beast(BlowSide::Behind) == "udeath02" && beast(BlowSide::Front) == "udeath01");
	CHECK(beast(BlowSide::Left) == "udeath01" && beast(BlowSide::None) == "udeath01");
}
