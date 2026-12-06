// The local-lighting rules (EIFormats_lights.h) against the remake. Values
// marked "Godot" were printed by Godot 4.7 headless calling the real
// LocalLighting / SpellLighting / SurfaceMaterials functions (prepare_particle,
// apply_particle, _shadow_score, _in_view, _exposed_lava, _scan_lava +
// _sync_lava, _select_shadows, _set_shadow_targets / _advance_shadows,
// leaf_region / bark_region, SpellLighting.sample); "Godot, transcribed" ones
// by Godot evaluating the inline _process / foliage_mask expressions; the rest
// are derived by hand from the GDScript.
#include "../EIFormats_lights.h"
#include "ei_test.h"

#include <cmath>
#include <string>

using namespace ei::lights;

namespace {

bool nearVec(Vec3 a, Vec3 b, float eps = 1e-4f) { return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps); }

// A 2 x 2 sector field: lava over x 10..39, y 10..29; x >= 36 sits 3 cm above
// the ground (not exposed), y >= 28 has no finite surface; a water pool at
// x 44..49, y 10..15. Ground height 0.01 x (bilinear of the same grid).
LavaField testField() {
	LavaField f;
	f.width = f.height = 2 * Sector;
	f.liquidGround.assign(64 * 64, 0);
	f.water.assign(64 * 64, -100.0f);
	for (int y = 0; y < 64; ++y)
		for (int x = 0; x < 64; ++x) {
			const std::size_t i = std::size_t(y * 64 + x);
			if (x >= 10 && x < 40 && y >= 10 && y < 30) {
				f.liquidGround[i] = LavaGround;
				f.water[i] = 0.5f;
				if (x >= 36) f.water[i] = 0.01f * (float(x) + 0.5f) + 0.03f;
				if (y >= 28) f.water[i] = INFINITY;
			} else if (x >= 44 && x < 50 && y >= 10 && y < 16) {
				f.water[i] = 0.9f;
			}
		}
	f.heightAt = [](float x, float) { return 0.01f * x; };
	return f;
}

// Godot: Camera3D at (25.37, 30, -2) looking at (25.37, 0, -19.61), 1600 x 900 viewport.
const std::vector<Plane> Frustum = {
	{{-0.0000000f, 0.8623995f, 0.5062284f}, 24.8095264f},
	{{0.0000000f, -0.8623995f, -0.5062284f}, 3969.7658691f},
	{{-0.7933534f, 0.5249956f, 0.3081723f}, -4.9938545f},
	{{0.0000000f, 0.9266135f, -0.3760152f}, 28.5504341f},
	{{0.7933534f, 0.5249956f, 0.3081723f}, 35.2608986f},
	{{-0.0000000f, 0.1233775f, 0.9923598f}, 1.7166065f},
};
const Vec3 Camera = {25.37f, 30.0f, -2.0f};

ShadowCandidate cand(uint64_t id, float score, bool shadowEnabled = false) {
	const bool lava = id >= 5;
	return {id, score, lava, lava ? 1.0f : 0.8f, shadowEnabled};
}

// "id:strength:opacity" of the resident maps, in order.
std::string fades(const ShadowBudget& b) {
	std::string s;
	char buf[64];
	for (const ShadowFadeState& f : b.fades) {
		std::snprintf(buf, sizeof buf, "%d:%.4f:%.4f ", int(f.id), f.strength, f.opacity * f.strength);
		s += buf;
	}
	return s;
}

std::string wanted(const ShadowBudget& b) {
	std::string s;
	for (const ShadowWant& w : b.wanted) s += std::to_string(w.id) + " ";
	return s;
}

std::string since(const ShadowBudget& b) {
	std::string s;
	char buf[32];
	for (const auto& [id, t] : b.since) {
		std::snprintf(buf, sizeof buf, "%d@%.2f ", int(id), t);
		s += buf;
	}
	return s;
}

}  // namespace

EI_TEST_CASE(testLightsFire, "lights fire") {
	// Godot: prepare_particle + apply_particle(true) with the original light at (4, 5, 6).
	CHECK(near(firePhase({12.5f, 3.25f, 40.75f}), 2.854259f, 2e-5f));
	CHECK(near(firePhase({-3.1f, 0.4f, 7.9f}), 1.230600f, 2e-5f));
	CHECK(near(firePhase({1, 2, 3}), 4.084000f, 2e-5f));
	struct Case {
		float range, energy, energyOut, y, source;
	};
	for (const Case& c : {Case{3.0f, 0.9f, 1.53f, 5.3f, 0.12f}, Case{8.0f, 1.3f, 2.21f, 5.45f, 0.24f}, Case{1.5f, 1.0f, 1.7f, 5.15f, 0.08f}}) {
		const FireLight f = fireLight({4, 5, 6}, c.range, c.energy, 0.55f, 0.0, 0.0f);  // flutter(0, 0) = 1
		CHECK(near(f.energy, c.energyOut, 1e-5f));
		CHECK(nearVec(f.position, {4, c.y, 6}));
		CHECK(near(f.sourceRadius, c.source));
		CHECK(near(f.shadowBlur, 2.5f));
		CHECK(near(f.color.r, 1.0f) && near(f.color.g, 0.7f) && near(f.color.b, 0.42f));
		CHECK(near(f.haloStrength, 0.55f * 0.24f));
	}
	CHECK(near(Quality.shadowBias, 0.025f) && near(Quality.shadowNormalBias, 0.35f) && near(Quality.fadeBegin, 65.0f)
		&& near(Quality.fadeShadow, 55.0f) && near(Quality.fadeLength, 20.0f) && near(LocalSpecular, 0.012f));
	// Godot, transcribed: the _process flutter.
	struct Flutter {
		double t;
		float phase, value;
	};
	for (const Flutter& f : {Flutter{0.0, 0.0f, 1.0f}, Flutter{0.0, 2.5f, 1.026193712f}, Flutter{0.0, 6.0f, 1.005430384f},
			 Flutter{0.37, 0.0f, 0.997977587f}, Flutter{0.37, 2.5f, 0.936298415f}, Flutter{0.37, 6.0f, 1.031282581f},
			 Flutter{5.0, 0.0f, 0.962139396f}, Flutter{5.0, 2.5f, 0.962975919f}, Flutter{5.0, 6.0f, 1.007401235f},
			 Flutter{123.456, 0.0f, 1.034964302f}, Flutter{123.456, 2.5f, 1.038738593f}, Flutter{123.456, 6.0f, 1.012670289f}})
		CHECK(near(fireFlutter(f.t, f.phase), f.value, 1e-6f));
	// The flutter scales light and halo together and stays within +-9 %.
	const FireLight live = fireLight({4, 5, 6}, 3.0f, 1.0f, 0.5f, 0.37, 2.5f);
	CHECK(near(live.energy, 1.7f * 0.936298415f, 1e-5f) && near(live.haloStrength, 0.5f * 0.24f * 0.936298415f, 1e-6f));
	for (int i = 0; i < 2000; ++i) {
		const float v = fireFlutter(i * 0.0173, firePhase({float(i), 1.0f, 2.0f}));
		CHECK(v >= 0.91f && v <= 1.09f);
	}
	// Godot, transcribed: the spell end fade.
	CHECK(near(spellFade(100, 97, 0.02f, 8), 1.0f, 1e-6f));
	CHECK(near(spellFade(100, 99, 0.03f, 8), 0.131480090f, 1e-5f));
	CHECK(near(spellFade(100, 99, 0.03f, 40), 0.016348054f, 1e-5f));
	CHECK(near(spellFade(100, 100, 0.01f, 2), 0.0f));
	CHECK(near(spellFade(100, 96, 0.0f, 40), 0.740740741f, 1e-5f));
	CHECK(near(spellHaloScale(0.3f, 0.6f), 0.5f) && near(spellHaloScale(1.0f, 0.0f), 1.0f) && near(spellHaloScale(-1.0f, 1.0f), 0.0f));
}

EI_TEST_CASE(testLightsSpells, "lights spells") {
	const SpellProfile* healing = spellProfile(0x2006);
	CHECK(healing && near(healing->radius, 3.2f) && near(healing->energy, 0.85f) && near(healing->color.r, 0.48f));
	CHECK(spellProfile(0x2000) == nullptr && spellProfile(0x204c) != nullptr);
	// CL-548: a script's fire (0x2003) has a warm light; a fireball (its spell's own light) and a map campfire (the
	// map's fire light) still have none here, so nothing is lit twice.
	const SpellProfile* fire = spellProfile(0x2003);
	CHECK(fire && near(fire->color.r, 1.0f) && fire->color.b < 0.3f && fire->radius >= 2.0f && fire->energy > 0.0f);
	CHECK(spellProfile(0x2001) == nullptr && spellProfile(0x2002) == nullptr && spellProfile(0x2010) == nullptr);
	// Godot: SpellLighting.sample on 20 particles (one zero-sized), fraction 0.25.
	std::vector<SpellParticle> parts;
	for (int i = 0; i < 20; ++i)
		parts.push_back({{float(i) - 1.0f, 0.5f, 2.0f * i + 1.0f}, {float(i), 1.0f, 2.0f * i}, float(100 + i * 5), float(255 - i * 10), i == 5 ? 0.0f : 0.3f});
	const SpellSample s = sampleSpell(*healing, parts, 0.25f);
	CHECK(s.valid && nearVec(s.position, {8.717474f, 0.625f, 19.684948f}) && near(s.energy, 0.459027778f, 1e-6f));
	CHECK(near(s.radius, 3.2f) && near(s.color.b, 1.0f));
	parts.resize(3);
	const SpellSample s3 = sampleSpell(*healing, parts, 0.6f);
	CHECK(s3.valid && nearVec(s3.position, {0.585891f, 0.8f, 2.371781f}) && near(s3.energy, 0.23625f, 1e-6f));
	// No visible particle, no light.
	for (SpellParticle& p : parts) p.alphaPrevious = p.alphaCurrent = 0;
	CHECK(!sampleSpell(*healing, parts, 0.5f).valid);
	// By hand: 30 equal rows along x and one bright row 70 m away; the far one is
	// dropped and the 24 nearest stay.
	std::vector<SpellSample> rows;
	for (int i = 29; i >= 0; --i) rows.push_back({true, {float(i), 0, 0}, {}, 2.0f, 1.0f});
	rows.push_back({true, {70, 0, 0}, {}, 2.0f, 100.0f});
	limitSpellLights(rows, {0, 0, 0});
	CHECK(rows.size() == 24 && near(rows.front().position.x, 0.0f) && near(rows.back().position.x, 23.0f));
}

EI_TEST_CASE(testLightsLava, "lights lava") {
	const LavaField f = testField();
	// Godot: _exposed_lava.
	CHECK(exposedLava(f, 10, 10) && exposedLava(f, 34, 10));
	CHECK(!exposedLava(f, 36, 10) && !exposedLava(f, 10, 28) && !exposedLava(f, 44, 10) && !exposedLava(f, 9, 10));
	CHECK(!exposedLava(f, -1, 0) && !exposedLava(f, 64, 0));
	// Godot: _in_view with radius 0 and 6.
	CHECK(inView(Frustum, {25, 0, -20}, 0) && inView(Frustum, {25, 0, -20}, 6));
	CHECK(!inView(Frustum, {80, 0, -20}, 0) && !inView(Frustum, {80, 0, -20}, 6));
	CHECK(!inView(Frustum, {25, 0, 40}, 0) && !inView(Frustum, {25, 0, 40}, 6));
	CHECK(!inView(Frustum, {-2, 0, -20}, 0) && inView(Frustum, {-2, 0, -20}, 6));
	CHECK(inView({}, {1e6f, 0, 0}, 0));
	// Godot: _scan_lava + _sync_lava into an empty pool.
	const std::vector<LavaCandidate> first = chooseLava(f, Camera, Frustum, {25.37f, 0.0f, -19.61f}, {});
	const int firstCells[] = {1688, 664, 1314, 1680, 672, 656};
	const Vec3 firstPos[] = {{24.5f, 1, -26.5f}, {24.5f, 1, -10.5f}, {34.5f, 1, -20.5f}, {16.5f, 1, -26.5f}, {32.5f, 1, -10.5f}, {16.5f, 1, -10.5f}};
	CHECK(first.size() == 6);
	std::vector<LavaSlot> pool;
	CHECK(syncLava(pool, first).size() == 6);
	CHECK(pool.size() == 6);
	std::vector<int> previous;
	for (std::size_t i = 0; i < pool.size() && i < 6; ++i) {
		CHECK(pool[i].cell == firstCells[i] && pool[i].active && nearVec(pool[i].pos, firstPos[i]) && pool[i].energy == 0.0f);
		previous.push_back(pool[i].cell);
		pool[i].energy = 0.3f;
	}
	// Every pair keeps LavaSpacing; only bank cells (x 10/34, y 10/26) are used.
	for (const LavaCandidate& a : first) {
		const int x = a.cell % 64, y = a.cell / 64;
		CHECK(x == 10 || x == 34 || y == 10 || y == 26);
		for (const LavaCandidate& b : first)
			if (a.cell != b.cell) CHECK(distanceSquared(a.pos, b.pos) >= LavaSpacing * LavaSpacing);
	}
	// Godot: panning keeps the two still-chosen banks (with their energy) and
	// moves the other slots in pool order.
	const std::vector<LavaCandidate> second = chooseLava(f, Camera, Frustum, {31.13f, 0.0f, -14.27f}, previous);
	const std::vector<std::size_t> forget = syncLava(pool, second);
	const int secondCells[] = {1688, 930, 668, 1680, 1442, 660};
	const float secondEnergy[] = {0.3f, 0, 0, 0.3f, 0, 0};
	const Vec3 secondPos[] = {{24.5f, 1, -26.5f}, {34.5f, 1, -14.5f}, {28.5f, 1, -10.5f}, {16.5f, 1, -26.5f}, {34.5f, 1, -22.5f}, {20.5f, 1, -10.5f}};
	CHECK(second.size() == 6 && pool.size() == 6);
	for (std::size_t i = 0; i < pool.size() && i < 6; ++i)
		CHECK(pool[i].cell == secondCells[i] && pool[i].active && near(pool[i].energy, secondEnergy[i]) && nearVec(pool[i].pos, secondPos[i]));
	CHECK(forget == (std::vector<std::size_t>{1, 2, 4, 5}));
	// By hand: no lava in reach, every slot goes inactive and fades at 2 / s.
	const std::vector<LavaCandidate> none = chooseLava(f, Camera, Frustum, {200.0f, 0.0f, -200.0f}, previous);
	CHECK(none.empty());
	CHECK(syncLava(pool, none).size() == 6);
	stepLava(pool, 0.1f);
	CHECK(!pool[0].active && near(pool[0].energy, 0.1f) && near(pool[1].energy, 0.0f));
	LavaSlot on;
	on.active = true;
	std::vector<LavaSlot> one = {on};
	stepLava(one, 0.1f);
	CHECK(near(one[0].energy, 0.2f));
	stepLava(one, 0.3f);
	CHECK(near(one[0].energy, LavaEnergy));
	// Godot's move drops a lit bank's light to nothing at once. The fading list carries it down at 2 / s instead,
	// where it was, and only what was lit and moved; a bank that stays keeps its light and is not listed.
	{
		std::vector<LavaCandidate> here(2), there(2);
		here[0].cell = 10;
		here[0].pos = {1, 0, 0};
		here[1].cell = 20;
		here[1].pos = {2, 0, 0};
		there[0].cell = 10;
		there[0].pos = {1, 0, 0};
		there[1].cell = 30;
		there[1].pos = {3, 0, 0};
		std::vector<LavaSlot> lit, fading;
		syncLavaFading(lit, here, fading);
		CHECK(fading.empty() && lit.size() == 2);
		lit[0].energy = lit[1].energy = LavaEnergy;
		syncLavaFading(lit, there, fading);
		CHECK(lit[0].cell == 10 && near(lit[0].energy, LavaEnergy) && lit[1].cell == 30 && lit[1].energy == 0.0f);
		CHECK(fading.size() == 1 && fading[0].cell == 20 && !fading[0].active && near(fading[0].energy, LavaEnergy) && nearVec(fading[0].pos, {2, 0, 0}));
		stepLava(fading, 0.1f);
		CHECK(near(fading[0].energy, LavaEnergy - 0.2f));
		stepLava(fading, 1.0f);
		CHECK(fading[0].energy == 0.0f);
		syncLavaFading(lit, there, fading);
		CHECK(fading.empty());
	}
	// Godot, transcribed: the lava light's slow 3.5 % shimmer.
	LavaSlot shimmer;
	shimmer.energy = LavaEnergy;
	shimmer.cell = 0;
	CHECK(near(lavaLightEnergy(shimmer, 0.0), 0.58f, 1e-6f));
	shimmer.cell = 1234;
	CHECK(near(lavaLightEnergy(shimmer, 1.3), 0.592081876f, 1e-6f));
	shimmer.cell = 4097;
	CHECK(near(lavaLightEnergy(shimmer, 77.7), 0.600150905f, 1e-6f));
	// GitHub #237: flat over the range (omni_attenuation 0), never brighter than its energy right under it
	// (the inverse-square candela light was 24 x at the lava surface 0.5 m below), gone at the radius.
	CHECK(near(lavaIlluminance(LavaEnergy, 0.5f), LavaEnergy * (1.0f - 0.25f / 36.0f), 1e-6f));
	CHECK(lavaIlluminance(LavaEnergy, 0.0f) <= LavaEnergy && lavaIlluminance(LavaEnergy, 3.0f) > 0.7f * LavaEnergy);
	CHECK(lavaIlluminance(LavaEnergy, LavaRadius) == 0.0f && LavaFalloffExponent == 1.0f);
	// CL-123: the fire's light on the ground round it (the light lifted by fireLift) follows Godot's 1 / d omni
	// within about 25% (log RMS, weighted by the ground's area); the inverse-square candela light it replaced
	// (energy x r / d^2) was off by far more and bleached the ground under the flame.
	for (const float r : {3.0f, 6.0f, 15.0f, 25.0f}) {
		const float lift = fireLift(r);
		double fit = 0.0, old = 0.0, weight = 0.0;
		for (int i = 1; i < 200; ++i) {
			const float rho = r * 0.98f * float(i) / 200.0f, d = std::sqrt(lift * lift + rho * rho);
			const double g = std::log(godotFireIlluminance(1.7f, r, d));
			const double a = std::log(fireIlluminance(1.7f, r, d)) - g, b = std::log(1.7 * r / (d * d)) - g;
			fit += rho * a * a;
			old += rho * b * b;
			weight += rho;
		}
		CHECK(std::sqrt(fit / weight) < 0.25);
		CHECK(std::sqrt(old / weight) > 1.0);
	}
	CHECK(fireIlluminance(1.0f, 10.0f, 10.0f) == 0.0f && near(fireIlluminance(1.0f, 10.0f, 0.0f), 0.35f, 1e-6f));
	CHECK(godotFireIlluminance(1.0f, 10.0f, 1.0f) > 0.99f && godotFireIlluminance(1.0f, 10.0f, 10.0f) == 0.0f);
}

EI_TEST_CASE(testLightsShadows, "lights shadows") {
	// Godot: _shadow_score.
	CHECK(near(shadowScore(FireColor, 1.7f * 1.2f, 5.0f, 50.0f, 0.8f), 1.250000023f, 1e-5f));
	CHECK(near(shadowScore(LavaColor, 0.58f, 6.0f, 100.0f, 1.0f), 4.837164890f, 1e-4f));
	CHECK(std::isinf(shadowScore({0.5f, 0.5f, 0.5f}, 1.0f, 0.0f, 1.0f, 1.0f)));
	CHECK(std::isinf(shadowScore({1, 1, 1}, 0.0f, 4.0f, 1.0f, 1.0f)));
	// By hand: distance weights and the incumbent margin.
	CHECK(near(fireShadowDistanceSquared({0, 0, 0}, {3, 0, 4}, {0, 10, 0}), 40.0f));
	CHECK(!shadowCandidate({0, 0, -66}, 5.0f, {0, 0, 0}, {}, false) && shadowCandidate({0, 0, -66}, 5.0f, {0, 0, 0}, {}, true));
	CHECK(!shadowCandidate({80, 0, -20}, 5.0f, Camera, Frustum, true));
	// Godot: _select_shadows for lava (5..7) then fire (0..4). 1 is held (since
	// 9.0 at time 10), 4 is a non-held incumbent (rank 4.5 / 1.25), 6 has no
	// shadow so its tenure is forgotten.
	ShadowBudget budget;
	budget.since = {{1, 9.0}, {4, 5.0}, {6, 3.0}};
	CHECK(budget.incumbent(1, true) && !budget.incumbent(1, false) && !budget.incumbent(2, true));
	const std::vector<ShadowCandidate> fire = {cand(0, 3.0f), cand(1, 9.0f, true), cand(2, 2.0f), cand(3, 4.0f), cand(4, 4.5f, true)};
	const std::vector<ShadowCandidate> lava = {cand(5, 1.0f), cand(6, 2.0f), cand(7, 7.0f)};
	const std::vector<ShadowCandidate> chosen = chooseShadows(fire, lava, budget, 10.0);
	CHECK(chosen.size() == 4 && chosen[0].id == 5 && chosen[1].id == 6 && chosen[2].id == 1 && chosen[3].id == 2);
	CHECK(budget.since.count(6) == 0);
	// By hand: without fades exactly the selection keeps (or starts) tenure.
	commitShadows(budget, chosen, 10.0);
	CHECK(since(budget) == "1@9.00 2@10.00 5@10.00 6@10.00 ");
	// Only one lava light: fires get three slots.
	CHECK(chooseShadows(fire, {cand(5, 1.0f)}, budget, 10.0).size() == 4);
	// Godot: _set_shadow_targets / _advance_shadows from an empty budget.
	ShadowBudget b;
	const LightAlive alive = [](uint64_t) { return true; };
	setShadowTargets(b, {cand(5, 0), cand(2, 0), cand(0, 0), cand(3, 0)}, {0, 1, 2, 3, 5, 6}, 1.0, alive);
	CHECK(fades(b) == "5:0.0000:0.0000 2:0.0000:0.0000 0:0.0000:0.0000 3:0.0000:0.0000 ");
	CHECK(wanted(b) == "5 2 0 3 " && since(b) == "0@1.00 2@1.00 3@1.00 5@1.00 ");
	advanceShadows(b, 0.1f, 1.0, alive);
	CHECK(fades(b) == "5:0.2500:0.2500 2:0.2500:0.2000 0:0.2500:0.2000 3:0.2500:0.2000 ");
	advanceShadows(b, 0.25f, 1.5, alive);
	CHECK(fades(b) == "5:0.8750:0.8750 2:0.8750:0.7000 0:0.8750:0.7000 3:0.8750:0.7000 ");
	// 0 turns ineligible (hard release), 3 is no longer wanted (fades out), 6
	// (lava) is admitted into the freed slot, 1 waits for a free one.
	setShadowTargets(b, {cand(5, 0), cand(6, 0), cand(2, 0), cand(1, 0)}, {1, 2, 3, 5, 6}, 2.0, alive);
	CHECK(fades(b) == "5:0.8750:0.8750 2:0.8750:0.7000 3:0.8750:0.7000 6:0.0000:0.0000 ");
	CHECK(wanted(b) == "5 6 2 1 " && since(b) == "2@1.00 5@1.00 6@2.00 ");
	advanceShadows(b, 0.3f, 2.0, alive);
	CHECK(fades(b) == "5:1.0000:1.0000 2:1.0000:0.8000 3:0.1250:0.1000 6:0.7500:0.7500 ");
	advanceShadows(b, 0.3f, 2.0, alive);
	CHECK(fades(b) == "5:1.0000:1.0000 2:1.0000:0.8000 6:1.0000:1.0000 1:0.0000:0.0000 ");
	CHECK(since(b) == "1@2.00 2@1.00 5@1.00 6@2.00 ");
	advanceShadows(b, 0.3f, 2.0, alive);
	CHECK(fades(b) == "5:1.0000:1.0000 2:1.0000:0.8000 6:1.0000:1.0000 1:0.7500:0.6000 ");
	// By hand: a vanished light loses its map and its wish at once; forget drops both.
	advanceShadows(b, 0.0f, 3.0, [](uint64_t id) { return id != 2; });
	CHECK(fades(b) == "5:1.0000:1.0000 6:1.0000:1.0000 1:0.7500:0.6000 " && wanted(b) == "5 6 1 ");
	forgetShadow(b, 6);
	CHECK(fades(b) == "5:1.0000:1.0000 1:0.7500:0.6000 " && wanted(b) == "5 1 " && b.since.count(6) == 0);
	// By hand: lava never takes more than LavaShadowLimit maps.
	ShadowBudget l;
	setShadowTargets(l, {cand(5, 0), cand(6, 0), cand(7, 0), cand(0, 0)}, {0, 5, 6, 7}, 0.0, alive);
	CHECK(fades(l) == "5:0.0000:0.0000 6:0.0000:0.0000 0:0.0000:0.0000 ");
}

EI_TEST_CASE(testLightsFoliage, "lights foliage") {
	// Godot: SurfaceMaterials.leaf_region / bark_region.
	CHECK(near(leafRegion("tree02", 0.1f, 0.3f), 1.0f) && !barkRegion("tree02", 0.1f, 0.3f));
	CHECK(near(leafRegion("tree03", 0.9f, 0.5f), 0.0f) && barkRegion("tree03", 0.9f, 0.5f));
	CHECK(near(leafRegion("tree04", 0.4f, 0.2f), 1.0f) && !barkRegion("tree04", 0.4f, 0.2f));
	CHECK(near(leafRegion("oak00", 0.2f, 0.7f), 1.0f) && !barkRegion("oak00", 0.2f, 0.7f));
	CHECK(near(leafRegion("oak01", 0.2f, 0.3f), 0.0f) && barkRegion("oak01", 0.2f, 0.3f));
	CHECK(near(leafRegion("bushset03", 0.9f, 0.1f), 1.0f) && !barkRegion("bushset03", 0.9f, 0.1f));
	CHECK(near(leafRegion("bush03a", 0.6f, 0.6f), 0.0f) && !barkRegion("bush03a", 0.6f, 0.6f));
	CHECK(near(leafRegion("tree02", 0.3f, 0.2f), 0.0f) && barkRegion("tree02", 0.3f, 0.2f));
	CHECK(near(leafRegion("tree04", 0.6f, 0.5f), 0.0f) && barkRegion("tree04", 0.6f, 0.5f));
	// Godot, transcribed: the foliage_mask pigment rule in a leaf region.
	struct Px {
		uint8_t r, g, b, a;
		bool warm;
		int leaf;
	};
	for (const Px& p : {Px{60, 140, 40, 255, false, 255}, Px{120, 100, 60, 255, false, 0}, Px{200, 120, 30, 200, true, 200},
			 Px{60, 50, 40, 255, true, 0}, Px{60, 140, 40, 128, false, 128}, Px{110, 108, 70, 255, false, 214}})
		CHECK(foliageTexel("tree02", 0.1f, 0.3f, p.r, p.g, p.b, p.a, p.warm).leaf == p.leaf);
	// By hand: bark relief needs an opaque bark texel; names and recolour donors.
	CHECK(foliageTexel("tree02", 0.3f, 0.2f, 90, 60, 40, 250, false).bark == 255);
	CHECK(foliageTexel("tree02", 0.3f, 0.2f, 90, 60, 40, 240, false).bark == 0);
	CHECK(foliageTexel("tree02", 0.3f, 0.2f, 60, 140, 40, 255, false).leaf == 0);
	CHECK(foliageName("Tree01.MMP") == "tree01" && foliageMasked("tree01") && foliageLayout("tree01") == "tree02");
	CHECK(foliageMasked("bush03d") && foliageLayout("oak00") == "oak00" && !foliageMasked("rock01") && !foliageMasked("tree07"));
	// _same_coverage: the cut-outs (alpha > 127) must agree texel for texel; the
	// colours may differ (an orange recolour of the green donor).
	const std::vector<uint8_t> green = {60, 140, 40, 255, 0, 0, 0, 0, 60, 140, 40, 200};
	const std::vector<uint8_t> orange = {200, 120, 30, 250, 9, 9, 9, 100, 210, 90, 20, 128};
	const std::vector<uint8_t> holed = {200, 120, 30, 250, 9, 9, 9, 128, 210, 90, 20, 128};
	CHECK(sameCoverage(orange, green) && !sameCoverage(holed, green) && !sameCoverage(orange, {60, 140, 40, 255}));
	// With its donor a warm recolour's leaf is the donor's green pigment x its own alpha.
	CHECK(foliageTexel("tree02", 0.1f, 0.3f, green[0], green[1], green[2], orange[3], false).leaf == 250);
	// By hand: gfx.gd light() leaf transmission.
	CHECK(near(leafTransmission({0, 0, 1}, {0, 0, -1}), 1.0f) && near(leafTransmission({0, 0, 1}, {0, 0, 1}), 0.0f));
	CHECK(near(leafTransmission({0, 0, 1}, {0.8660254f, 0, -0.5f}), 0.35355339f, 1e-5f));
	const float pi = 3.14159265f;
	const Rgb lit = leafLight({0.5f, 1.0f, 0.25f}, {pi, pi, pi}, 1.0f, 1.0f, FigureLeaf);
	CHECK(near(lit.r, 0.0825f) && near(lit.g, 0.165f) && near(lit.b, 0.04125f));
}
