#include "EIFormats_lights.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <limits>

namespace ei::lights {

namespace {

constexpr double Tau = 6.28318530717958647692;
constexpr float Inf = std::numeric_limits<float>::infinity();

float maxRgb(Rgb c) { return std::max(c.r, std::max(c.g, c.b)); }

// Godot is_zero_approx: CMP_EPSILON.
bool zeroApprox(float x) { return std::fabs(x) < 0.00001f; }

bool contains(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

bool rect(float u, float v, float x0, float y0, float x1, float y1) { return u >= x0 && u <= x1 && v >= y0 && v <= y1; }

bool oneOf(std::string_view name, std::initializer_list<std::string_view> names) {
	return std::find(names.begin(), names.end(), name) != names.end();
}

}  // namespace

float distanceSquared(Vec3 a, Vec3 b) {
	const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
	return x * x + y * y + z * z;
}

float smoothstep(float from, float to, float x) {
	if (std::fabs(from - to) <= 0.00001f) return from <= to ? (x <= from ? 0.0f : 1.0f) : (x <= to ? 1.0f : 0.0f);
	const float s = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
	return s * s * (3.0f - 2.0f * s);
}

float moveToward(float from, float to, float delta) {
	return std::fabs(to - from) <= delta ? to : from + (to > from ? delta : -delta);
}

float srgbToLinear(float c) { return c < 0.04045f ? c * (1.0f / 12.92f) : std::pow((c + 0.055f) * (1.0f / 1.055f), 2.4f); }

// ---- fires

float firePhase(Vec3 p) {
	double v = std::fmod(double(p.x) * 0.713 + double(p.y) * 1.117 + double(p.z) * 0.379, Tau);
	if (v < 0.0) v += Tau;  // fposmod
	return float(v);
}

float fireFlutter(double t, float phase) {
	const double ph = phase;
	return float(1.0 + 0.045 * std::sin(t * 8.3 + ph) + 0.025 * std::sin(t * 13.7 + ph * 2.3) + 0.02 * std::sin(t * 3.1 + ph));
}

float fireLift(float range) { return std::min(range * 0.1f, 0.45f); }

float fireSourceRadius(float range) { return std::clamp(range * 0.04f, 0.08f, 0.24f); }

float godotFireIlluminance(float energy, float range, float distance) {
	if (range <= 0.0f || distance >= range) return 0.0f;
	const float x = distance / range, w = 1.0f - x * x * x * x;
	return energy * w * w / std::max(distance, 0.0001f);
}

float fireIlluminance(float energy, float range, float distance) {
	if (range <= 0.0f || distance >= range) return 0.0f;
	const float x = distance / range;
	return energy * FireCentreGain / range * std::pow(1.0f - x * x, FireFalloffExponent);
}

FireLight fireLight(Vec3 originalPosition, float range, float energy, float haloStrength, double time, float phase) {
	const float flutter = fireFlutter(time, phase);
	FireLight f;
	f.color = FireColor;
	f.energy = energy * FireEnergy * flutter;
	f.position = {originalPosition.x, originalPosition.y + fireLift(range), originalPosition.z};
	f.sourceRadius = fireSourceRadius(range);
	f.haloColor = FireColor;
	f.haloStrength = haloStrength * FireHalo * flutter;
	return f;
}

float spellFade(int until, int tick, float acc, int durationTicks) {
	const float fadeTicks = std::min(6.0f, std::max(1.0f, float(durationTicks) * 0.25f));
	const float left = float(double(until - tick) - double(acc) / double(ParticleTick));
	return smoothstep(0.0f, fadeTicks, left);
}

float spellHaloScale(float lightEnergy, float recordEnergy) {
	return std::clamp(lightEnergy / std::max(recordEnergy, 0.001f), 0.0f, 1.0f);
}

// ---- SpellLighting

namespace {
// spell_lighting.gd PROFILES: hue, range (m), peak energy.
const SpellProfile Profiles[] = {
	{0x2006, {0.48f, 0.40f, 1.0f}, 3.2f, 0.85f},  // healing spiral
	{0x2009, {1.0f, 0.55f, 0.25f}, 3.0f, 0.35f},  // fireworks
	{0x200b, {0.6f, 0.65f, 1.0f}, 2.5f, 0.35f},   // generic casting
	{0x2014, {0.65f, 0.45f, 1.0f}, 2.0f, 0.18f},  // link
	{0x2015, {0.35f, 1.0f, 0.48f}, 2.3f, 0.22f},
	{0x2016, {0.35f, 0.65f, 1.0f}, 2.3f, 0.22f},
	{0x2017, {1.0f, 0.5f, 0.2f}, 2.3f, 0.22f},
	{0x2018, {0.7f, 0.55f, 1.0f}, 2.6f, 0.28f},  // clairvoyance / lichdom ring
	{0x2019, {0.65f, 0.35f, 1.0f}, 3.2f, 0.55f},
	{0x201a, {0.55f, 0.4f, 1.0f}, 2.3f, 0.18f},
	{0x2027, {1.0f, 0.5f, 0.2f}, 2.5f, 0.45f},
	{0x2028, {0.35f, 0.65f, 1.0f}, 2.5f, 0.45f},
	{0x2029, {0.35f, 1.0f, 0.48f}, 2.5f, 0.40f},
	{0x202a, {0.7f, 0.75f, 1.0f}, 2.5f, 0.30f},
	{0x202b, {0.65f, 0.4f, 1.0f}, 2.5f, 0.30f},
	{0x202c, {0.85f, 0.4f, 0.75f}, 2.5f, 0.30f},
	{0x202d, {1.0f, 0.75f, 0.4f}, 2.5f, 0.30f},
	{0x202e, {0.48f, 0.40f, 1.0f}, 2.5f, 0.40f},
	{0x2043, {1.0f, 0.75f, 0.4f}, 2.0f, 0.20f},
	{0x2044, {0.7f, 0.75f, 1.0f}, 1.8f, 0.12f},
	{0x2045, {1.0f, 0.4f, 0.3f}, 1.8f, 0.12f},
	{0x2046, {0.4f, 1.0f, 0.55f}, 1.8f, 0.12f},
	{0x2048, {0.48f, 0.4f, 1.0f}, 2.0f, 0.16f},
	{0x2049, {0.65f, 0.4f, 1.0f}, 1.8f, 0.12f},
	{0x204a, {0.3f, 0.45f, 1.0f}, 1.8f, 0.16f},
	{0x204b, {1.0f, 0.4f, 0.25f}, 1.8f, 0.16f},
	{0x204c, {0.6f, 0.65f, 1.0f}, 1.8f, 0.12f},
	// CL-548 (the EID3D renderer's particle lamps): a script's fire (zone and Arena scripts) lit nothing round it;
	// spells carry their own lights (UEISpellSubsystem) and map campfires (0x2001) the map's fire lights.
	{0x2003, {1.0f, 0.55f, 0.22f}, 3.0f, 0.5f},
};
}  // namespace

const SpellProfile* spellProfile(uint32_t type) {
	for (const SpellProfile& p : Profiles)
		if (p.type == type) return &p;
	return nullptr;
}

SpellSample sampleSpell(const SpellProfile& profile, const std::vector<SpellParticle>& parts, float fraction) {
	SpellSample out;
	const int size = int(parts.size());
	const int count = std::min(SpellSamples, size);
	double px = 0, py = 0, pz = 0, weight = 0;
	for (int i = 0; i < count; ++i) {
		const SpellParticle& p = parts[std::size_t(i * size / count)];
		const double alpha = (double(p.alphaPrevious) + (double(p.alphaCurrent) - double(p.alphaPrevious)) * fraction) / 255.0;
		if (alpha <= 0.0 || p.size <= 0.0f) continue;
		px += (p.previous.x + (p.current.x - p.previous.x) * fraction) * alpha;
		py += (p.previous.y + (p.current.y - p.previous.y) * fraction) * alpha;
		pz += (p.previous.z + (p.current.z - p.previous.z) * fraction) * alpha;
		weight += alpha;
	}
	if (weight <= 0.001) return out;
	// Density saturates quickly; alpha supplies the natural end fade.
	const double density = std::min(1.0, double(size) / 8.0) * weight / std::max(count, 1);
	out.valid = true;
	out.position = {float(px / weight), float(py / weight), float(pz / weight)};
	out.color = profile.color;
	out.radius = profile.radius;
	out.energy = float(double(profile.energy) * density);
	return out;
}

void limitSpellLights(std::vector<SpellSample>& rows, Vec3 eye) {
	rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const SpellSample& r) {
		return !r.valid || distanceSquared(r.position, eye) > SpellDistance * SpellDistance;
	}), rows.end());
	if (int(rows.size()) <= SpellLimit) return;
	std::stable_sort(rows.begin(), rows.end(), [&](const SpellSample& a, const SpellSample& b) {
		return a.energy / (1.0f + distanceSquared(a.position, eye)) > b.energy / (1.0f + distanceSquared(b.position, eye));
	});
	rows.resize(SpellLimit);
}

// ---- lava

bool exposedLava(const LavaField& f, int x, int y) {
	if (x < 0 || y < 0 || x >= f.width || y >= f.height) return false;
	const std::size_t i = std::size_t(y) * std::size_t(f.width) + std::size_t(x);
	if (i >= f.liquidGround.size() || i >= f.water.size() || f.liquidGround[i] != LavaGround || !std::isfinite(f.water[i]))
		return false;
	const float ground = f.heightAt ? f.heightAt(float(x) + 0.5f, float(y) + 0.5f) : 0.0f;
	return f.water[i] > ground + 0.04f;
}

bool inView(const std::vector<Plane>& frustum, Vec3 p, float radius) {
	for (const Plane& pl : frustum)
		if (pl.normal.x * p.x + pl.normal.y * p.y + pl.normal.z * p.z - pl.d > radius) return false;
	return true;
}

std::vector<LavaCandidate> chooseLava(const LavaField& f, Vec3 camera, const std::vector<Plane>& frustum, Vec3 focus,
	const std::vector<int>& previous) {
	const float cx = focus.x, cy = -focus.z;
	const int x0 = std::max(0, int(std::floor((cx - LavaScanRadius) * 0.5f)) * 2);
	const int y0 = std::max(0, int(std::floor((cy - LavaScanRadius) * 0.5f)) * 2);
	const int x1 = std::min(f.width, int(std::ceil(cx + LavaScanRadius)));
	const int y1 = std::min(f.height, int(std::ceil(cy + LavaScanRadius)));
	std::vector<LavaCandidate> candidates;
	for (int y = y0; y < y1; y += LavaCellStep) {
		for (int x = x0; x < x1; x += LavaCellStep) {
			if (!exposedLava(f, x, y)) continue;
			const int cell = y * f.width + x;
			const Vec3 p = {float(x) + 0.5f, f.water[std::size_t(cell)] + 0.5f, -(float(y) + 0.5f)};
			if (distanceSquared(p, focus) > LavaScanRadius * LavaScanRadius
				|| distanceSquared(p, camera) > LavaCameraDistance * LavaCameraDistance || !inView(frustum, p, LavaRadius))
				continue;
			// Interior lava lights nothing new; keep the banks.
			if (exposedLava(f, x - 2, y) && exposedLava(f, x + 2, y) && exposedLava(f, x, y - 2) && exposedLava(f, x, y + 2))
				continue;
			float score = distanceSquared(p, focus);
			if (contains(previous, cell)) score *= 0.8f;  // retain a bank while panning
			candidates.push_back({cell, p, score});
		}
	}
	std::stable_sort(candidates.begin(), candidates.end(),
		[](const LavaCandidate& a, const LavaCandidate& b) { return a.score < b.score; });
	std::vector<LavaCandidate> chosen;
	for (const LavaCandidate& c : candidates) {
		bool nearby = false;
		for (const LavaCandidate& old : chosen)
			if (distanceSquared(c.pos, old.pos) < LavaSpacing * LavaSpacing) {
				nearby = true;
				break;
			}
		if (nearby) continue;
		chosen.push_back(c);
		if (int(chosen.size()) == LavaLimit) break;
	}
	return chosen;
}

std::vector<std::size_t> syncLava(std::vector<LavaSlot>& pool, const std::vector<LavaCandidate>& chosen) {
	std::map<int, std::size_t> byCell;
	for (std::size_t i = 0; i < pool.size(); ++i) {
		pool[i].active = false;
		byCell[pool[i].cell] = i;
	}
	std::vector<const LavaCandidate*> pending;
	for (const LavaCandidate& c : chosen) {
		const auto it = byCell.find(c.cell);
		if (it != byCell.end()) {
			pool[it->second].active = true;
			pool[it->second].pos = c.pos;
		} else {
			pending.push_back(&c);
		}
	}
	std::vector<std::size_t> forget;
	for (const LavaCandidate* c : pending) {
		std::size_t slot = pool.size();
		for (std::size_t i = 0; i < pool.size(); ++i)
			if (!pool[i].active) {
				slot = i;
				break;
			}
		if (slot == pool.size()) pool.push_back({});  // _new_lava
		forget.push_back(slot);
		pool[slot].cell = c->cell;
		pool[slot].active = true;
		pool[slot].energy = 0.0f;
		pool[slot].pos = c->pos;
	}
	for (std::size_t i = 0; i < pool.size(); ++i)
		if (!pool[i].active) forget.push_back(i);
	return forget;
}

std::vector<std::size_t> syncLavaFading(std::vector<LavaSlot>& pool, const std::vector<LavaCandidate>& chosen, std::vector<LavaSlot>& fading) {
	fading.erase(std::remove_if(fading.begin(), fading.end(), [](const LavaSlot& s) { return s.energy <= 0.0f; }), fading.end());
	const std::vector<LavaSlot> before = pool;
	std::vector<std::size_t> moved = syncLava(pool, chosen);
	for (std::size_t i = 0; i < before.size() && i < pool.size(); ++i) {
		if (before[i].energy > 0.0f && pool[i].cell != before[i].cell) {
			LavaSlot old = before[i];
			old.active = false;
			fading.push_back(old);
		}
	}
	return moved;
}

void stepLava(std::vector<LavaSlot>& pool, float dt) {
	for (LavaSlot& s : pool) s.energy = moveToward(s.energy, s.active ? LavaEnergy : 0.0f, dt * LavaFadeRate);
}

float lavaLightEnergy(const LavaSlot& slot, double time) {
	return float(double(slot.energy) * (1.0 + 0.035 * std::sin(time * 2.1 + double(slot.cell) * 0.37)));
}

// ---- shadows

float shadowScore(Rgb c, float energy, float range, float distanceSquared, float opacity) {
	const Rgb lin = {srgbToLinear(c.r), srgbToLinear(c.g), srgbToLinear(c.b)};
	const float strength = std::max(0.0f, maxRgb(lin)) * std::max(energy, 0.0f) * std::max(opacity, 0.0f);
	if (range <= 0.0f || strength <= 0.0f || !std::isfinite(strength)) return Inf;
	return (1.0f + distanceSquared) / (range * range * strength);
}

float fireShadowDistanceSquared(Vec3 light, Vec3 focus, Vec3 camera) {
	return distanceSquared(light, focus) + distanceSquared(light, camera) * 0.15f;
}

bool shadowCandidate(Vec3 light, float range, Vec3 camera, const std::vector<Plane>& frustum, bool incumbent) {
	const float distance = ShadowDistance + (incumbent ? ShadowDistanceMargin : 0.0f);
	return distanceSquared(light, camera) < distance * distance && inView(frustum, light, range);
}

bool ShadowBudget::fading(uint64_t id) const {
	for (const ShadowFadeState& f : fades)
		if (f.id == id) return true;
	return false;
}

bool ShadowBudget::incumbent(uint64_t id, bool shadowEnabled) const {
	return shadowEnabled && (since.count(id) != 0 || fading(id));
}

std::vector<ShadowCandidate> selectShadows(std::vector<ShadowCandidate> candidates, int limit,
	std::map<uint64_t, double>& since, double time) {
	struct Ranked {
		ShadowCandidate c;
		bool held;
		float rank;
	};
	std::vector<Ranked> ranked;
	for (const ShadowCandidate& c : candidates) {
		if (!c.shadowEnabled) since.erase(c.id);
		const auto it = since.find(c.id);
		const bool incumbent = it != since.end() && c.shadowEnabled;
		const bool held = incumbent && time - it->second < ShadowHold;
		ranked.push_back({c, held, incumbent ? c.score / ShadowHysteresis : c.score});
	}
	std::sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) {
		if (a.held != b.held) return a.held;
		if (a.rank != b.rank) return a.rank < b.rank;
		return a.c.id < b.c.id;
	});
	std::vector<ShadowCandidate> out;
	for (int i = 0; i < std::min(limit, int(ranked.size())); ++i) out.push_back(ranked[std::size_t(i)].c);
	return out;
}

std::vector<ShadowCandidate> chooseShadows(const std::vector<ShadowCandidate>& fire,
	const std::vector<ShadowCandidate>& lava, ShadowBudget& budget, double time) {
	const int lavaCount = std::min(LavaShadowLimit, int(lava.size()));
	std::vector<ShadowCandidate> selected = selectShadows(lava, lavaCount, budget.since, time);
	const std::vector<ShadowCandidate> fires = selectShadows(fire, ShadowLimit - lavaCount, budget.since, time);
	selected.insert(selected.end(), fires.begin(), fires.end());
	return selected;
}

void commitShadows(ShadowBudget& budget, const std::vector<ShadowCandidate>& selected, double time) {
	std::map<uint64_t, double> since;
	for (const ShadowCandidate& c : selected) {
		const auto it = budget.since.find(c.id);
		since[c.id] = it != budget.since.end() ? it->second : time;
	}
	budget.since = since;
}

void releaseShadow(ShadowBudget& budget, uint64_t id) {
	budget.since.erase(id);
	budget.fades.erase(std::remove_if(budget.fades.begin(), budget.fades.end(),
		[&](const ShadowFadeState& f) { return f.id == id; }), budget.fades.end());
}

void forgetShadow(ShadowBudget& budget, uint64_t id) {
	budget.wanted.erase(std::remove_if(budget.wanted.begin(), budget.wanted.end(),
		[&](const ShadowWant& w) { return w.id == id; }), budget.wanted.end());
	releaseShadow(budget, id);
}

void setShadowTargets(ShadowBudget& budget, const std::vector<ShadowCandidate>& selected,
	const std::vector<uint64_t>& eligible, double time, const LightAlive& alive) {
	// Ineligibility is a hard release, not an outgoing fade.
	std::vector<uint64_t> ids;
	for (const ShadowFadeState& f : budget.fades) ids.push_back(f.id);
	for (uint64_t id : ids)
		if (std::find(eligible.begin(), eligible.end(), id) == eligible.end()) releaseShadow(budget, id);
	budget.wanted.clear();
	std::map<uint64_t, double> since;
	for (const ShadowCandidate& c : selected) {
		budget.wanted.push_back({c.id, c.lava, c.opacity});
		if (budget.fading(c.id)) {
			const auto it = budget.since.find(c.id);
			since[c.id] = it != budget.since.end() ? it->second : time;
		}
	}
	budget.since = since;
	advanceShadows(budget, 0.0f, time, alive);
}

void advanceShadows(ShadowBudget& budget, float dt, double time, const LightAlive& alive) {
	int lavaCount = 0;
	std::vector<uint64_t> ids;
	for (const ShadowFadeState& f : budget.fades) ids.push_back(f.id);
	for (uint64_t id : ids) {
		if (alive && !alive(id)) {
			forgetShadow(budget, id);
			continue;
		}
		bool wanted = false;
		for (const ShadowWant& w : budget.wanted) wanted = wanted || w.id == id;
		ShadowFadeState* state = nullptr;
		for (ShadowFadeState& f : budget.fades)
			if (f.id == id) state = &f;
		const float target = wanted ? 1.0f : 0.0f;
		state->strength = moveToward(state->strength, target, std::max(dt, 0.0f) / ShadowFade);
		if (target == 0.0f && zeroApprox(state->strength)) {
			releaseShadow(budget, id);
			continue;
		}
		lavaCount += state->lava ? 1 : 0;
	}
	// Insertion order gives desired lava reservations first.
	const std::vector<ShadowWant> wanted = budget.wanted;
	for (const ShadowWant& w : wanted) {
		if (budget.fading(w.id)) continue;
		if (alive && !alive(w.id)) {
			budget.wanted.erase(std::remove_if(budget.wanted.begin(), budget.wanted.end(),
				[&](const ShadowWant& x) { return x.id == w.id; }), budget.wanted.end());
			continue;
		}
		if (int(budget.fades.size()) >= ShadowLimit || (w.lava && lavaCount >= LavaShadowLimit)) continue;
		budget.fades.push_back({w.id, w.lava, w.opacity, 0.0f});
		budget.since[w.id] = time;
		lavaCount += w.lava ? 1 : 0;
	}
}

// ---- foliage

std::string foliageName(std::string_view texture) {
	std::string name(texture);
	for (char& ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
	if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".mmp") == 0) name.resize(name.size() - 4);
	return name;
}

bool foliageMasked(std::string_view name) {
	return oneOf(name, {"tree02", "tree03", "tree04", "oak00", "oak01", "bushset01", "bushset02", "bushset03", "bushset04",
		"bush03", "bush03a", "bush03d"}) || foliageLayout(name) != name;
}

std::string_view foliageLayout(std::string_view name) {
	// FOLIAGE_RECOLOURS: Lost in Astral's autumn trees recolour tree02.
	return oneOf(name, {"tree01", "tree05", "tree06"}) ? std::string_view("tree02") : name;
}

float leafRegion(std::string_view n, float u, float v) {
	if (oneOf(n, {"tree02", "tree03"})) {
		if (rect(u, v, 0.00f, 0.26f, 0.26f, 0.54f) || rect(u, v, 0.00f, 0.54f, 0.275f, 0.80f)
			|| rect(u, v, 0.24f, 0.40f, 0.35f, 0.54f) || rect(u, v, 0.32f, 0.31f, 0.63f, 0.555f)
			|| rect(u, v, 0.32f, 0.54f, 0.525f, 0.72f) || rect(u, v, 0.425f, 0.17f, 0.515f, 0.38f)
			|| rect(u, v, 0.63f, 0.405f, 0.86f, 0.49f) || rect(u, v, 0.00f, 0.81f, 0.395f, 1.00f)
			|| rect(u, v, 0.395f, 0.73f, 0.60f, 1.00f))
			return 1.0f;
	} else if (n == "tree04") {
		if (rect(u, v, 0.00f, 0.00f, 0.32f, 0.365f) || rect(u, v, 0.325f, 0.00f, 0.50f, 0.54f)
			|| rect(u, v, 0.00f, 0.38f, 0.465f, 1.00f) || rect(u, v, 0.75f, 0.00f, 0.94f, 0.195f)
			|| rect(u, v, 0.93f, 0.325f, 1.00f, 0.55f))
			return 1.0f;
	} else if (oneOf(n, {"oak00", "oak01"})) {
		return rect(u, v, 0.0f, 0.50f, 0.50f, 1.0f) ? 1.0f : 0.0f;
	} else if (n.substr(0, 7) == "bushset") {
		return 1.0f;
	} else if (oneOf(n, {"bush03", "bush03a", "bush03d"})) {
		return rect(u, v, 0.0f, 0.50f, 0.495f, 1.0f) ? 1.0f : 0.0f;
	}
	return 0.0f;
}

bool barkRegion(std::string_view n, float u, float v) {
	if (oneOf(n, {"tree02", "tree03"}))
		return rect(u, v, 0.285f, 0.095f, 0.335f, 0.31f) || rect(u, v, 0.60f, 0.02f, 0.85f, 0.15f)
			|| rect(u, v, 0.86f, 0.02f, 1.00f, 0.15f) || rect(u, v, 0.88f, 0.25f, 1.00f, 0.715f)
			|| rect(u, v, 0.615f, 0.815f, 1.00f, 1.00f);
	if (n == "tree04")
		return rect(u, v, 0.535f, 0.045f, 0.65f, 0.30f) || rect(u, v, 0.545f, 0.30f, 0.635f, 0.84f)
			|| rect(u, v, 0.895f, 0.625f, 1.00f, 1.00f);
	if (oneOf(n, {"oak00", "oak01"})) return v < 0.48f;
	return false;
}

bool sameCoverage(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
	if (a.size() != b.size()) return false;
	for (size_t i = 3; i < a.size(); i += 4)
		if ((a[i] > 127) != (b[i] > 127)) return false;
	return true;
}

FoliageTexel foliageTexel(std::string_view layout, float u, float v, uint8_t r8, uint8_t g8, uint8_t b8, uint8_t alpha, bool warm) {
	const float r = r8 / 255.0f, g = g8 / 255.0f, b = b8 / 255.0f;
	// Foliage pigment rejects brown twigs; low chroma rejects snow on tree03.
	float pigment = smoothstep(0.84f, 1.03f, g / std::max(r, 0.02f));
	// Autumn recolour without its donor: bright, saturated warm pixels are leaves.
	if (warm) pigment = smoothstep(0.30f, 0.42f, std::max(r, g));
	pigment *= smoothstep(warm ? 0.10f : 0.01f, warm ? 0.22f : 0.08f, std::max(r, g) - b);
	FoliageTexel t;
	t.leaf = uint8_t(std::lround(255.0 * leafRegion(layout, u, v) * pigment * alpha / 255.0));
	t.bark = uint8_t(barkRegion(layout, u, v) && alpha > 245 ? 255 : 0);
	return t;
}

float leafTransmission(Vec3 n, Vec3 l) { return std::pow(std::max(-(n.x * l.x + n.y * l.y + n.z * l.z), 0.0f), 1.5f); }

Rgb leafLight(Rgb albedo, Rgb lightColor, float transmission, float attenuation, float leaf) {
	const float k = transmission * attenuation * leaf * LeafGain / 3.14159265358979f;
	return {albedo.r * lightColor.r * k, albedo.g * lightColor.g * k, albedo.b * lightColor.b * k};
}

}  // namespace ei::lights
