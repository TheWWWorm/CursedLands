#include "EIFormats_grass.h"
#include "EIFormats_ambient.h"

#include <algorithm>
#include <cmath>

namespace ei {
namespace grass {
namespace {
constexpr float Tau = 6.28318531f;

float smooth(float a, float b, float x) {
	const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

float lerp(float a, float b, float t) { return a + (b - a) * t; }

uint32_t mix(uint32_t h) {
	h ^= h >> 16;
	h *= 0x7feb352du;
	h ^= h >> 15;
	h *= 0x846ca68bu;
	h ^= h >> 16;
	return h;
}

// A small deterministic stream (xorshift32) for one chunk.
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
	int irange(int a, int b) { return a + int(next() % uint32_t(b - a + 1)); }
};

// Value noise on the integer lattice, smooth interpolation, -1..1.
float value(uint32_t seed, float x, float y) {
	const float fx = std::floor(x), fy = std::floor(y);
	const int ix = int(fx), iy = int(fy);
	auto at = [seed](int i, int j) {
		return float(mix(seed ^ mix(uint32_t(i) * 0x9e3779b1u ^ mix(uint32_t(j) * 0x85ebca77u))) >> 8) * (2.0f / 16777216.0f) - 1.0f;
	};
	const float tx = x - fx, ty = y - fy;
	const float sx = tx * tx * (3.0f - 2.0f * tx), sy = ty * ty * (3.0f - 2.0f * ty);
	const float a = lerp(at(ix, iy), at(ix + 1, iy), sx);
	const float b = lerp(at(ix, iy + 1), at(ix + 1, iy + 1), sx);
	return lerp(a, b, sy);
}

Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 norm(const Vec3& a) {
	const float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
	return l > 0.0f ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{0, 0, 1};
}
}  // namespace

Vec3 cameraFocus(Vec3 eye, Vec3 ray, const std::function<float(float, float)>& groundAt) {
	const float height = std::max(eye.z - groundAt(eye.x, eye.y), 0.0f);
	const float t = std::clamp((height - 4.0f) / 12.0f, 0.0f, 1.0f);
	const float blend = t * t * (3.0f - 2.0f * t);
	const float limit = Range / std::max(std::sqrt(ray.x * ray.x + ray.y * ray.y), 0.001f);
	const float down = std::max(-ray.z, 0.05f);
	float travel = std::clamp(height / down, 0.0f, limit);
	const Vec3 hit{eye.x + ray.x * travel, eye.y + ray.y * travel, eye.z + ray.z * travel};
	travel = std::clamp(travel + (hit.z - groundAt(hit.x, hit.y)) / down, 0.0f, limit);
	return {eye.x + ray.x * travel * blend, eye.y + ray.y * travel * blend, eye.z + ray.z * travel * blend};
}

bool grassType(int type) { return type == 0 || type == 5 || type == 11; }

bool greenColour(float r, float g, float b) { return g > 0.075f && g > r * 1.035f + 0.008f && g > b * 1.10f + 0.008f; }

void ContactField::init(int extent) {
    // At most 16 MiB even on the largest maps. Integer texels per metre
    // keep the edges of independently rebuilt chunks on texel boundaries.
    density = extent > 0 ? std::min(4, 2048 / extent) : 0;
    side = density * extent;
    pixels.assign(size_t(side) * side * 4, 0);
}

ContactField::Rect ContactField::clear(int x, int y, int metres, bool far) {
    const auto at = [this](int m) { return std::clamp(m * density, 0, side); };
    const int left = at(x), top = at(y), right = at(x + metres), bottom = at(y + metres);
    for (int j = top; j < bottom; ++j)
        for (int i = left; i < right; ++i) {
            auto* p = &pixels[4 * (j * side + i)];
            if (far) p[1] = p[2] = 0;
            else p[0] = 0;
        }
    return {left, top, right - left, bottom - top};
}

void ContactField::stamp(Rect area, float x, float y, int channel) {
    // Bilinear splat followed by the GPU's bilinear reconstruction. Conserve
    // weight at a tile edge without writing into a neighbouring job's square.
    if (!area.w || !area.h) return;
    const float u = x * density - 0.5f, v = y * density - 0.5f;
    const int ix = int(std::floor(u)), iy = int(std::floor(v));
    for (int j = iy; j <= iy + 1; ++j)
        for (int i = ix; i <= ix + 1; ++i) {
            const int px = std::clamp(i, area.x, area.x + area.w - 1);
            const int py = std::clamp(j, area.y, area.y + area.h - 1);
            auto& p = pixels[4 * (py * side + px) + channel];
            const float weight = (1 - std::abs(u - i)) * (1 - std::abs(v - j));
            p = uint8_t(std::min(255, p + int(255 * weight + 0.5f)));
        }
}

static BladeMesh makeBlades(int count, int rows) {
	static constexpr float Heights[Blades] = {0.68f, 0.57f, 0.64f, 0.61f, 0.70f, 0.58f, 0.66f, 0.55f, 0.63f, 0.69f, 0.59f, 0.65f, 0.56f, 0.62f};
	BladeMesh m;
	for (int i = 0; i < count; ++i) {
		const int blade = count == Blades ? i : int(float(i) * Blades / float(count));
		const float turn = float(blade) * 2.39996f + std::sin(float(blade) * 2.1f) * 0.24f;
		const float c = std::cos(turn), s = std::sin(turn);
		// Godot Basis(UP, a) on (x, y, z): x' = x c + z s, z' = -x s + z c; EI = (x', -z', y).
		auto toEI = [c, s](float x, float y, float z) { return Vec3{x * c + z * s, -(-x * s + z * c), y}; };
		const uint32_t base = uint32_t(m.positions.size());
		const float height = Heights[blade];
		const float lean = 0.11f + 0.07f * (0.5f + 0.5f * std::sin(float(blade) * 1.7f));
		const float root = 0.025f + 0.045f * (0.5f + 0.5f * std::cos(float(blade) * 2.1f));
		for (int row = 0; row < rows; ++row) {
			const float t = float(row) / float(rows - 1);
			const float width = (0.025f + 0.007f * std::sin(float(blade) * 1.9f)) * std::pow(1.0f - t, 0.65f) * (0.75f + 0.30f * std::sin(t * 3.14159265f)) + 0.00025f;
			const float cy = height * (t - 0.075f * t * t * t), cz = root + lean * t * t;
			const Vec3 n = norm({0.0f, -2.0f * lean * t, height * (1.0f - 0.225f * t * t)});
			for (float side : {-1.0f, 1.0f}) {
				m.positions.push_back(toEI(side * width, cy, cz));
				m.normals.push_back(toEI(n.x, n.y, n.z));
				m.shade.push_back(0.88f + 0.12f * t);
				m.uv.push_back({float(blade), t});
			}
		}
		for (int row = 0; row < rows - 1; ++row) {
			const uint32_t a = base + uint32_t(row) * 2;
			for (uint32_t v : {a, a + 2, a + 1, a + 1, a + 2, a + 3}) m.indices.push_back(v);
		}
	}
	return m;
}

BladeMesh bladeMesh(bool detailed) {
	return makeBlades(detailed ? Blades : 6, detailed ? BladeRows : 4);
}

BladeMesh meadowMesh(bool detailed) {
	return makeBlades(Blades, detailed ? BladeRows : 3);
}

Field::Field(const Terrain& t) : terrain_(&t) {
	width_ = t.sectorsX * Terrain::SECTOR;
	height_ = t.sectorsY * Terrain::SECTOR;
	// Two passes over the land triangles: count per cell, then fill.
	std::vector<uint32_t> count(size_t(width_) * height_ + 1, 0);
	auto cells = [&](const MeshArrays& m, uint32_t first, auto&& visit) {
		const Vec3 &a = m.positions[m.indices[first]], &b = m.positions[m.indices[first + 1]], &c = m.positions[m.indices[first + 2]];
		const int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}))));
		const int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y}))));
		const int x1 = std::min(width_ - 1, int(std::floor(std::max({a.x, b.x, c.x}))));
		const int y1 = std::min(height_ - 1, int(std::floor(std::max({a.y, b.y, c.y}))));
		for (int y = y0; y <= y1; ++y)
			for (int x = x0; x <= x1; ++x) visit(size_t(y) * width_ + x);
	};
	for (const TerrainSector& s : t.sectors)
		for (uint32_t i = 0; i + 2 < s.land.indices.size(); i += 3) cells(s.land, i, [&](size_t cell) { ++count[cell]; });
	auto index = std::make_shared<Index>();
	std::vector<uint32_t>& start = index->start;
	std::vector<Tri>& tris = index->tris;
	start.assign(count.size(), 0);
	for (size_t i = 1; i < count.size(); ++i) start[i] = start[i - 1] + count[i - 1];
	tris.resize(start.back());
	std::vector<uint32_t> fill(start.begin(), start.end() - 1);
	for (uint32_t si = 0; si < t.sectors.size(); ++si) {
		const MeshArrays& m = t.sectors[si].land;
		for (uint32_t i = 0; i + 2 < m.indices.size(); i += 3) cells(m, i, [&](size_t cell) { tris[fill[cell]++] = {si, i}; });
	}
	index_ = std::move(index);
	water_ = std::make_shared<const std::vector<float>>(t.water);
}

Field::Field(const Field& base, std::vector<float> water)
	: terrain_(base.terrain_), width_(base.width_), height_(base.height_), index_(base.index_),
	  water_(std::make_shared<const std::vector<float>>(std::move(water))) {}

float Field::waterAt(float x, float y) const {
	const int cx = int(std::floor(x)), cy = int(std::floor(y));
	if (!water_ || water_->empty() || cx < 0 || cy < 0 || cx >= width_ || cy >= height_) return -std::numeric_limits<float>::infinity();
	const size_t at = size_t(cy) * size_t(width_) + size_t(cx);
	return at < water_->size() ? (*water_)[at] : -std::numeric_limits<float>::infinity();
}

Surface Field::sample(float x, float y) const {
	Surface out;
	if (x < 0.0f || y < 0.0f || x >= float(width_) || y >= float(height_)) return out;
	const size_t cell = size_t(int(y)) * width_ + size_t(int(x));
	const std::vector<uint32_t>& start = index_->start;
	const std::vector<Tri>& tris = index_->tris;
	for (uint32_t k = start[cell]; k < start[cell + 1]; ++k) {
		const MeshArrays& m = terrain_->sectors[tris[k].sector].land;
		const uint32_t ia = m.indices[tris[k].first], ib = m.indices[tris[k].first + 1], ic = m.indices[tris[k].first + 2];
		const Vec3 &a = m.positions[ia], &b = m.positions[ib], &c = m.positions[ic];
		const float det = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
		if (std::fabs(det) < 1e-7f) continue;
		const float u = ((x - a.x) * (c.y - a.y) - (y - a.y) * (c.x - a.x)) / det;
		const float v = ((b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x)) / det;
		if (u < -1e-5f || v < -1e-5f || u + v > 1.00001f) continue;
		const float w = 1.0f - u - v;
		out.valid = true;
		out.atlas = m.atlas.empty() ? 0 : m.atlas[ia];
		out.uv = {m.uv[ia].x * w + m.uv[ib].x * u + m.uv[ic].x * v, m.uv[ia].y * w + m.uv[ib].y * u + m.uv[ic].y * v};
		out.height = a.z * w + b.z * u + c.z * v;
		Vec3 n = norm(cross(sub(b, a), sub(c, a)));
		if (n.z < 0.0f) n = {-n.x, -n.y, -n.z};
		out.normal = n;
		return out;
	}
	return out;
}

float growth(uint32_t seed, float x, float y) {
	// Two octaves (gain 0.5, lacunarity 2), normalized by their amplitude sum.
	const float n = (value(seed, x * 0.10f, y * 0.10f) + 0.5f * value(seed ^ 0x51ed27u, x * 0.20f, y * 0.20f)) / 1.5f;
	return smooth(-0.45f, 0.55f, n);
}

uint32_t mapSeed(const std::string& name) {
	uint32_t h = 0x811c9dc5u;
	for (unsigned char c : name) h = (h ^ c) * 0x01000193u;
	return h;
}

bool allowed(const Field& field, const ColourAt& colour, float x, float y) {
	const Terrain& t = field.terrain();
	const int cx = int(x), cy = int(y);
	if (x < 0.0f || y < 0.0f || cx >= t.sectorsX * Terrain::SECTOR || cy >= t.sectorsY * Terrain::SECTOR) return false;
	const int type = t.ground.empty() ? 0 : t.ground[size_t(cy) * t.sectorsX * Terrain::SECTOR + cx];
	if (!grassType(type)) return false;
	const Surface s = field.sample(x, y);
	if (!s.valid || std::fabs(s.normal.z) < 0.80f) return false;
	if (t.heightAt(x, y) > s.height + 0.08f || field.waterAt(x, y) > s.height - 0.035f) return false;
	if (!colour) return false;
	const std::array<float, 4> c = colour(s.atlas, s.uv);
	return c[3] > 0.0f && greenColour(c[0], c[1], c[2]);
}

std::vector<Tuft> chunk(const Field& field, const ColourAt& colour, uint32_t seed, int kx, int ky) {
	std::vector<Tuft> out;
	Rng rng{mix(seed ^ mix(uint32_t(kx) * 0x27d4eb2du ^ mix(uint32_t(ky) * 0x165667b1u))) | 1u};
	const float fx = float(kx) * Chunk, fy = float(ky) * Chunk;
	const int n = int(std::ceil(Chunk / Spacing));
	for (int y = 0; y < n; ++y)
		for (int x = 0; x < n; ++x) {
			const float px = fx + (float(x) + rng.range(0.08f, 0.92f)) * Spacing;
			const float py = fy + (float(y) + rng.range(0.08f, 0.92f)) * Spacing;
			const float lush = growth(seed, px, py);
			if (rng.unit() > lerp(0.78f, 1.0f, lush)) continue;
			// Every tuft draws all of its variation, accepted or not, so a
			// changed point never rearranges the rest of the meadow.
			const float tint = rng.range(0.96f, 1.14f);
			Tuft t;
			t.yaw = rng.unit() * Tau;
			t.width = rng.range(0.86f, 1.22f);
			t.height = rng.range(0.88f, 1.12f) * lerp(0.80f, 1.05f, lush);
			t.shape = {rng.unit(), float(rng.irange(10, Blades)), rng.range(0.04f, 0.11f), rng.range(0.85f, 1.15f)};
			if (px >= fx + Chunk || py >= fy + Chunk || !allowed(field, colour, px, py)) continue;
			const Surface s = field.sample(px, py);
			const std::array<float, 4> c = colour(s.atlas, s.uv);
			// The atlas supplies the palette; ripeness warms it gently.
			t.r = std::min(c[0] * lerp(1.20f, 0.97f, lush) * tint, 0.75f);
			t.g = std::min(c[1] * lerp(1.02f, 1.14f, lush) * tint, 0.80f);
			t.b = std::min(c[2] * 0.94f * tint, 0.60f);
			t.root = {px, py, s.height - 0.008f};
			out.push_back(t);
		}
	return out;
}

std::vector<Tuft> chunk(const Field& field, const ColourAt& colour, uint32_t seed, int kx, int ky, const ambient::Clearance& scenery, int* under) {
	std::vector<Tuft> out = chunk(field, colour, seed, kx, ky);
	if (scenery.size() == 0) return out;
	const size_t before = out.size();
	// The root sits 0.008 m under the ground; the segment is measured from the ground (GrassChunkJob.clear).
	out.erase(std::remove_if(out.begin(), out.end(), [&scenery](const Tuft& t) {
		const float ground = t.root.z + 0.008f;
		return !scenery.clear({t.root.x, t.root.y}, ground - SceneryUnder, ground + SceneryHeight);
	}), out.end());
	if (under) *under += int(before - out.size());
	return out;
}

std::vector<int> atlases(const Terrain& terrain) {
	std::vector<int> out;
	for (const TerrainSector& s : terrain.sectors) {
		if (s.land.atlas.empty() && !s.land.indices.empty()) out.push_back(0);
		for (const uint16_t a : s.land.atlas) out.push_back(int(a));
		std::sort(out.begin(), out.end());
		out.erase(std::unique(out.begin(), out.end()), out.end());  // per sector: a large map stays small
	}
	return out;
}

float reach(int kx, int ky, Vec2 p) {
	const float dx = std::max({float(kx) * Chunk - p.x, 0.0f, p.x - float(kx + 1) * Chunk});
	const float dy = std::max({float(ky) * Chunk - p.y, 0.0f, p.y - float(ky + 1) * Chunk});
	return std::sqrt(dx * dx + dy * dy);
}

Vec2 lead(Vec2 velocity) {
	Vec2 l{velocity.x * LeadSeconds, velocity.y * LeadSeconds};
	const float d = std::sqrt(l.x * l.x + l.y * l.y);
	if (!(d > 1e-3f)) return {0.0f, 0.0f};
	if (d > MaxLead) l = {l.x * MaxLead / d, l.y * MaxLead / d};
	return l;
}

std::vector<std::pair<int, int>> buildOrder(Vec2 focus, Vec2 lead, float width, float height, float radius) {
	struct Entry {
		int x, y;
		float rank, gap;
	};
	std::vector<Entry> wanted;
	const int r = int(std::ceil(radius / Chunk)) + 1;
	const int kx = int(std::floor(focus.x / Chunk)), ky = int(std::floor(focus.y / Chunk));
	const Vec2 ahead{focus.x + lead.x, focus.y + lead.y};
	for (int y = ky - r; y <= ky + r; ++y)
		for (int x = kx - r; x <= kx + r; ++x) {
			if (x < 0 || y < 0 || (width > 0.0f && float(x) * Chunk >= width) || (height > 0.0f && float(y) * Chunk >= height)) continue;
			const float gap = reach(x, y, focus);
			if (gap > radius) continue;
			wanted.push_back({x, y, std::min(gap, reach(x, y, ahead)), gap});
		}
	std::sort(wanted.begin(), wanted.end(), [](const Entry& a, const Entry& b) {
		if (a.rank != b.rank) return a.rank < b.rank;
		if (a.gap != b.gap) return a.gap < b.gap;
		return a.y != b.y ? a.y < b.y : a.x < b.x;
	});
	if (wanted.size() > size_t(MaxChunks)) wanted.resize(size_t(MaxChunks));
	std::vector<std::pair<int, int>> out;
	out.reserve(wanted.size());
	for (const Entry& e : wanted) out.push_back({e.x, e.y});
	return out;
}

Pressure::Pressure() : pixels_(size_t(Side) * Side * 4, 0) {
	for (size_t i = 0; i < size_t(Side) * Side; ++i) pixels_[i * 4] = pixels_[i * 4 + 1] = 128;
}

void Pressure::write(int x, int y, const Vec3& v) {
	const size_t at = (size_t((y % Side + Side) % Side) * Side + size_t((x % Side + Side) % Side)) * 4;
	pixels_[at] = uint8_t(std::lround(std::clamp(v.x * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f));
	pixels_[at + 1] = uint8_t(std::lround(std::clamp(v.y * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f));
	pixels_[at + 2] = uint8_t(std::lround(std::clamp(v.z, 0.0f, 1.0f) * 255.0f));
}

void Pressure::clear() {
	for (const auto& [cell, value] : cells_) write(cell.first, cell.second, {});
	cells_.clear();
	previous_.clear();
	++updates;
}

void Pressure::advance(const std::vector<Contact>& inputs, Vec2 centre, float dt) {
	if (!(dt > 0.0f) || !std::isfinite(dt)) return;
	focus = centre;
	lastContacts = int(std::min<size_t>(MaxUnits, inputs.size()));
	if (cells_.empty() && inputs.empty()) return;
	const float decay = std::exp(-dt / Relax);
	for (auto it = cells_.begin(); it != cells_.end();) {
		const Vec3 v{it->second.x * decay, it->second.y * decay, it->second.z * decay};
		const float ox = std::fabs(float(it->first.first) * Cell + Cell * 0.5f - focus.x);
		const float oy = std::fabs(float(it->first.second) * Cell + Cell * 0.5f - focus.y);
		if (v.z < 1.0f / 255.0f || std::max(ox, oy) >= Width * 0.5f - 1.0f) {
			write(it->first.first, it->first.second, {});
			it = cells_.erase(it);
		} else {
			it->second = v;
			write(it->first.first, it->first.second, v);
			++it;
		}
	}
	std::map<uint64_t, Previous> current;
	for (size_t i = 0; i < size_t(lastContacts); ++i) {
		const Contact& in = inputs[i];
		auto found = previous_.find(in.id);
		Previous prev = found != previous_.end() ? found->second : Previous{in.p, 0.0f};
		float distance = std::hypot(in.p.x - prev.p.x, in.p.y - prev.p.y);
		if (distance > 2.0f) {
			prev = {in.p, 0.0f};
			distance = 0.0f;
		}
		const float presence = std::min(prev.presence + dt / 0.2f, 1.0f);
		const int samples = std::max(1, int(std::ceil(distance / (Cell * 0.5f))));
		for (int k = 0; k < samples; ++k) {
			const float t = float(k + 1) / float(samples);
			stamp({lerp(prev.p.x, in.p.x, t), lerp(prev.p.y, in.p.y, t)}, in.extent, in.angle, presence);
		}
		current[in.id] = {in.p, presence};
	}
	previous_ = std::move(current);
	++updates;
}

void Pressure::stamp(Vec2 p, Vec2 extent, float angle, float presence) {
	const float radius = std::max(extent.x, extent.y) + Cell;
	const int x0 = int(std::floor((p.x - radius) / Cell)), y0 = int(std::floor((p.y - radius) / Cell));
	const int x1 = int(std::floor((p.x + radius) / Cell)), y1 = int(std::floor((p.y + radius) / Cell));
	// Into the footprint's frame: x along the facing.
	const float c = std::cos(-angle), s = std::sin(-angle);
	const float sx = extent.x + Cell * 0.5f, sy = extent.y + Cell * 0.5f;
	for (int y = y0; y <= y1; ++y)
		for (int x = x0; x <= x1; ++x) {
			const float lx = (float(x) + 0.5f) * Cell, ly = (float(y) + 0.5f) * Cell;
			if (std::max(std::fabs(lx - focus.x), std::fabs(ly - focus.y)) >= Width * 0.5f - 1.0f) continue;
			const float dx = lx - p.x, dy = ly - p.y;
			const float qx = (c * dx - s * dy) / sx, qy = (s * dx + c * dy) / sy;
			// Half a texel of support: smooth sub-cell motion after linear filtering.
			const float weight = (1.0f - smooth(0.15f, 1.0f, std::sqrt(qx * qx + qy * qy))) * presence;
			if (weight <= 1.0f / 255.0f) continue;
			const auto key = std::make_pair(x, y);
			auto old = cells_.find(key);
			if (old != cells_.end() && weight <= old->second.z) continue;
			if (old == cells_.end() && cells_.size() >= size_t(MaxCells)) continue;
			const float l = std::sqrt(dx * dx + dy * dy);
			const float ux = l * l > 0.00001f ? dx / l : std::cos(angle + 1.5707963f);
			const float uy = l * l > 0.00001f ? dy / l : std::sin(angle + 1.5707963f);
			const Vec3 v{ux * weight, uy * weight, weight};
			cells_[key] = v;
			write(x, y, v);
		}
}

bool contactExtent(float figureRadius, bool crawling, float boxLongSide, float boxBottom, float boxTop, float ground, Vec2& extent) {
	if (boxBottom > ground + 0.22f || boxTop < ground) return false;
	const float radius = std::clamp(figureRadius * 0.7f, 0.18f, 0.8f);
	extent = {crawling ? std::clamp(boxLongSide * 0.45f, radius, 1.2f) : radius, radius};
	return true;
}
bool onLip(const Field& field, Vec3 root) {
	// Eight directions at LipReach: one that lies LipDrop below the root is the drop the blades' shadow would run down.
	for (int i = 0; i < 8; ++i) {
		const float a = float(i) * 0.785398163f;
		const Surface s = field.sample(root.x + LipReach * std::cos(a), root.y + LipReach * std::sin(a));
		if (s.valid && root.z - s.height > LipDrop) return true;
	}
	return false;
}
}  // namespace grass
}  // namespace ei
