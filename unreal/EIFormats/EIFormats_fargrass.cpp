#include "EIFormats_fargrass.h"

#include <algorithm>
#include <cmath>

namespace ei {
namespace fargrass {
namespace {
constexpr float Tau = 6.2831853071795864f;
uint32_t fmix(uint32_t h) {
	h ^= h >> 16;
	h *= 0x85ebca6bu;
	h ^= h >> 13;
	h *= 0xc2b2ae35u;
	h ^= h >> 16;
	return h;
}
uint32_t hash4(uint32_t seed, int level, int x, int y) {
	return fmix(fmix(seed ^ (uint32_t(level) * 0x9e3779b1u)) ^ fmix(uint32_t(x) * 0x85ebca77u ^ fmix(uint32_t(y) * 0xc2b2ae3du)));
}
struct Rng {
	uint32_t s;
	uint32_t next() {
		s ^= s << 13;
		s ^= s >> 17;
		s ^= s << 5;
		return s;
	}
	float unit() { return float(next() >> 8) * (1.0f / 16777216.0f); }
	float range(float a, float b) { return a + (b - a) * unit(); }
};
float lerp(float a, float b, float t) { return a + (b - a) * t; }
float smooth(float e0, float e1, float x) {
	const float t = std::min(1.0f, std::max(0.0f, (x - e0) / (e1 - e0)));
	return t * t * (3.0f - 2.0f * t);
}
}  // namespace

bool contains(const Key& outer, const Key& inner) {
	if (outer.z < inner.z) return false;
	const int shift = outer.z - inner.z;
	return (inner.x >> shift) == outer.x && (inner.y >> shift) == outer.y;
}

int choice(uint32_t seed, int level, int cx, int cy) { return int(hash4(seed, level, cx, cy) & 3u); }

std::array<int, 2> rootCell(uint32_t seed, const Key& key, int lx, int ly) {
	int cx = key.x * Cells + lx, cy = key.y * Cells + ly;
	for (int level = key.z; level > 0; --level) {
		const int c = choice(seed, level, cx, cy);
		cx = cx * 2 + (c & 1);
		cy = cy * 2 + ((c >> 1) & 1);
	}
	return {cx, cy};
}

int membership(uint32_t seed, int cx, int cy) {
	for (int level = 1; level <= MaxLevel; ++level) {
		const int px = cx >> 1, py = cy >> 1;
		const int c = choice(seed, level, px, py);
		if (cx != px * 2 + (c & 1) || cy != py * 2 + ((c >> 1) & 1)) return level - 1;
		cx = px;
		cy = py;
	}
	return MaxLevel;
}

bool patch(const grass::Field& field, const grass::ColourAt& colour, const Blocked& blocked, Vec2 p, grass::Surface& out, std::array<float, 4>& rgb) {
	if (!std::isfinite(p.x) || !std::isfinite(p.y) || !grass::allowed(field, colour, p.x, p.y)) return false;
	const grass::Surface hit = field.sample(p.x, p.y);
	static const Vec2 ring[8] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-0.707107f, -0.707107f}, {0.707107f, -0.707107f}, {-0.707107f, 0.707107f}, {0.707107f, 0.707107f}};
	for (const Vec2& o : ring) {
		const float ex = p.x + o.x * Footprint, ey = p.y + o.y * Footprint;
		if (!grass::allowed(field, colour, ex, ey)) return false;
		const grass::Surface edge = field.sample(ex, ey);
		// The root's plane at the ring point.
		const float expected = hit.height - (hit.normal.x * o.x + hit.normal.y * o.y) * Footprint / hit.normal.z;
		if (std::fabs(edge.height - expected) > 0.10f) return false;
	}
	if (blocked && blocked(p, hit.height - 0.025f, hit.height + SceneryHeight)) return false;
	out = hit;
	rgb = colour(hit.atlas, hit.uv);
	return true;
}

std::vector<Patch> tile(const grass::Field& field, const grass::ColourAt& colour, const Blocked& blocked, uint32_t seed, const Key& key, int* attempted) {
	std::vector<Patch> out;
	for (int i = 0; i < Cells * Cells; ++i) {
		const std::array<int, 2> cell = rootCell(seed, key, i % Cells, i / Cells);
		if (attempted) ++*attempted;
		// Every root draws all of its variation, accepted or not.
		Rng rng{hash4(seed, 0x100, cell[0], cell[1]) | 1u};
		const Vec2 p{(float(cell[0]) + rng.range(0.08f, 0.92f)) * Spacing, (float(cell[1]) + rng.range(0.08f, 0.92f)) * Spacing};
		const float lush = grass::growth(seed, p.x, p.y);
		const bool present = rng.unit() <= lerp(0.78f, 1.0f, lush);
		const float scale = rng.range(0.96f, 1.14f);
		const float turn = rng.unit() * Tau;
		const float tall = rng.range(0.88f, 1.12f) * lerp(0.80f, 1.05f, lush);
		const float s = rng.unit();
		if (!present) continue;
		grass::Surface hit;
		std::array<float, 4> c{};
		if (!patch(field, colour, blocked, p, hit, c)) continue;
		Patch q;
		q.root = {p.x, p.y, hit.height - 0.008f};
		q.yaw = turn;
		q.tall = tall;
		q.r = std::min(c[0] * lerp(1.20f, 0.97f, lush) * scale, 0.75f);
		q.g = std::min(c[1] * lerp(1.02f, 1.14f, lush) * scale, 0.80f);
		q.b = std::min(c[2] * 0.94f * scale, 0.60f);
		q.seed = s;
		q.member = membership(seed, cell[0], cell[1]);
		out.push_back(q);
	}
	return out;
}

namespace {
float nearest(Vec2 f, const Key& k) {
	const float side = Tile * float(1 << k.z);
	const float x0 = float(k.x) * side, y0 = float(k.y) * side;
	const float dx = std::max({x0 - f.x, 0.0f, f.x - (x0 + side)});
	const float dy = std::max({y0 - f.y, 0.0f, f.y - (y0 + side)});
	return std::sqrt(dx * dx + dy * dy);
}
void collect(Vec2 f, int sx, int sy, float range, const Key& k, int bias, std::vector<Key>& out) {
	const float side = Tile * float(1 << k.z);
	if (float(k.x) * side >= float(sx) || float(k.y) * side >= float(sy)) return;
	const float d = nearest(f, k);
	if (d > range) return;
	const int target = bias + (d >= CoarseDepth ? 1 : 0);
	if (k.z <= target) {
		out.push_back(k);
		return;
	}
	for (int y = 0; y < 2; ++y)
		for (int x = 0; x < 2; ++x) collect(f, sx, sy, range, {k.x * 2 + x, k.y * 2 + y, k.z - 1}, bias, out);
}
}  // namespace

Publication publish(const std::vector<Key>& plan, const std::map<Key, bool>& built) {
	Publication out;
	std::map<Key, bool> state = built;  // shown, as this frame's decisions leave it
	std::map<Key, bool> retired;
	const auto planned = [&plan](const Key& k) { return std::find(plan.begin(), plan.end(), k) != plan.end(); };
	const auto shown = [&](const Key& k) {
		const auto it = state.find(k);
		return it != state.end() && it->second && !retired.count(k);
	};
	const auto retire = [&](const Key& k) {
		if (retired.count(k)) return;
		retired[k] = true;
		out.retire.push_back(k);
	};
	for (const Key& k : plan) {
		const auto b = state.find(k);
		if (b == state.end() || b->second) continue;
		const Key* ancestor = nullptr;
		for (const auto& [s, on] : state)
			if (on && !retired.count(s) && !planned(s) && !(s == k) && contains(s, k)) {
				ancestor = &s;
				break;
			}
		if (ancestor) {
			const Key a = *ancestor;
			bool ready = true;
			for (const Key& g : plan)
				if (contains(a, g) && !state.count(g)) ready = false;
			if (!ready) continue;
			for (const Key& g : plan)
				if (contains(a, g) && !shown(g)) {
					state[g] = true;
					out.show.push_back(g);
				}
			retire(a);
		} else {
			state[k] = true;
			out.show.push_back(k);
			for (const auto& [s, on] : state)
				if (on && !(s == k) && !planned(s) && contains(k, s)) retire(s);
		}
	}
	for (const auto& [s, on] : state) {
		if (planned(s) || retired.count(s)) continue;
		bool waits = false;
		for (const Key& g : plan)
			if ((contains(s, g) || contains(g, s)) && !shown(g)) waits = true;
		if (!on || !waits) retire(s);
	}
	return out;
}

Plan plan(Vec2 focus, int sizeX, int sizeY, float range, int limit) {
	Plan p;
	while (Tile * float(1 << p.root) < float(std::max(sizeX, sizeY))) ++p.root;
	for (;;) {
		p.tiles.clear();
		collect(focus, sizeX, sizeY, range, {0, 0, p.root}, p.bias, p.tiles);
		if (int(p.tiles.size()) <= limit || p.bias >= p.root) break;
		++p.bias;
	}
	std::stable_sort(p.tiles.begin(), p.tiles.end(), [&](const Key& a, const Key& b) { return nearest(focus, a) < nearest(focus, b); });
	return p;
}

Mesh mesh() {
	Mesh m;
	static const float heights[CoreBlades] = {0.66f, 0.55f, 0.62f, 0.69f, 0.59f, 0.65f};
	for (int i = 0; i < Triangles; ++i) {
		const float a = float(i) * 2.39996f, c = std::cos(a), s = std::sin(a);
		// A distant cell spans four near cells. Fill its outer part too,
		// keeping the same roots, clearance checks and shadow footprint.
		const bool outer = i >= CoreBlades;
		const float h = heights[i % CoreBlades];
		const float root = outer ? 0.10f : 0.045f;
		const float width = outer ? 0.045f : 0.065f;
		const float tip = outer ? 0.29f : 0.26f;
		const float lean = tip - root;
		// Stagger outer blades laterally so they do not form a radial fan.
		const float offset = outer ? (i % 2 ? 0.14f : -0.14f) : 0.0f;
		// Godot Basis(UP, a) on (x, y, z), then EI (x, -z, y).
		auto turn = [&](float x, float y, float z) {
			const float gx = x * c + z * s, gz = -x * s + z * c;
			return Vec3{gx, -gz, y};
		};
		const float nl = std::sqrt(lean * lean + h * h);
		const Vec3 n = turn(0.0f, -lean / nl, h / nl);
		const Vec3 v[3] = {turn(offset - width, 0.0f, root), turn(offset + width, 0.0f, root), turn(offset, h, tip)};
		for (int k = 0; k < 3; ++k) {
			m.indices.push_back(uint32_t(m.positions.size()));
			m.positions.push_back(v[k]);
			m.normals.push_back(n);
			m.uv.push_back({float(i), k == 2 ? 1.0f : 0.0f});
		}
	}
	return m;
}

float fade(float focusDistance, float depth, int member, float fogStart, float fogEnd) {
	float f = std::sqrt(smooth(NearFadeStart, NearFadeEnd, focusDistance));
	if (member < 1) f *= std::sqrt(1.0f - smooth(FineFadeStart, FineFadeEnd, focusDistance));
	return f * (1.0f - smooth(std::max(fogStart, fogEnd - 16.0f), fogEnd, depth));
}
}  // namespace fargrass
}  // namespace ei
