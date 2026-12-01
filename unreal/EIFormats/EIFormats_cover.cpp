#include "EIFormats_cover.h"

#include "EIFormats_grass.h"
#include "EIFormats_transitions.h"
#include "EIFormats_water.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>

namespace ei {
namespace cover {
const float Radii[Kinds] = {0.22f, 0.30f, 0.16f, 0.22f, 0.38f, 0.14f, 0.44f, 0.38f, 0.30f, 0.32f, 0.15f, 0.24f, 0.35f, 0.15f};

namespace {
constexpr float Tau = 6.2831853071795864f, Pi = 3.14159265358979f;
enum Salt : uint32_t { Flowers = 0x464c4f57u, Banks = 0x42414e4bu, CoverStream = 0x434f5652u, BankStream = 0x42435652u, RegionStream = 0x52474e43u, SeaStream = 0x53454143u, MoundStream = 0x4d4f554eu, CaveMoundStream = 0x434d4f55u };
uint32_t fmix(uint32_t h) {
	h ^= h >> 16;
	h *= 0x85ebca6bu;
	h ^= h >> 13;
	h *= 0xc2b2ae35u;
	h ^= h >> 16;
	return h;
}
uint32_t hash4(uint32_t seed, uint32_t salt, int x, int y) {
	return fmix(fmix(seed ^ (salt * 0x9e3779b1u)) ^ fmix(uint32_t(x) * 0x85ebca77u ^ fmix(uint32_t(y) * 0xc2b2ae3du)));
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
float smooth(float e0, float e1, float x) {
	const float t = std::min(1.0f, std::max(0.0f, (x - e0) / (e1 - e0)));
	return t * t * (3.0f - 2.0f * t);
}
float dist(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
template <typename T, size_t N>
bool in(int v, const T (&list)[N]) {
	return std::find(std::begin(list), std::end(list), v) != std::end(list);
}
bool woods(const std::string& b) { return b == "gipat" || b == "ingos" || b == "dead_city"; }
bool litter(int kind) { return kind == Leaf || kind == Needles || kind == Twig || kind == Stone || kind == Wrack || kind == Shell || kind >= RegionFirst; }
}  // namespace

bool green(const std::array<float, 4>& c) { return grass::greenColour(c[0], c[1], c[2]); }

bool beachSand(const Land& hit) { return hit.type == 3 || (hit.mask & 0xf0) != 0; }

std::vector<uint8_t> familyMasks(const Image& atlas) {
	if (!atlas.valid() || atlas.width != 512 || atlas.height != 512 || atlas.rgba().size() != size_t(512) * 512 * 4) return {};
	const auto d = transitions::sha256(atlas.rgba().data(), atlas.rgba().size());
	static const char* digits = "0123456789abcdef";
	std::string hex;
	for (uint8_t b : d) {
		hex += digits[b >> 4];
		hex += digits[b & 15];
	}
	return familyIdentity(hex);
}

int slotOf(Vec2 uv) {
	const int x = std::clamp(int(std::floor(uv.x * 8.0f)), 0, 7), y = std::clamp(int(std::floor((1.0f - uv.y) * 8.0f)), 0, 7);
	return y * 8 + x;
}

float bareShare(int mask, Vec2 uv) {
	mask &= 15;
	if (mask == 0) return 0.0f;
	if (mask == 15) return 1.0f;
	const int slot = slotOf(uv);
	const float px = std::clamp((uv.x * 512.0f - float(slot % 8) * 64.0f - 8.0f) / 48.0f, 0.0f, 1.0f);
	const float py = std::clamp(((1.0f - uv.y) * 512.0f - float(slot / 8) * 64.0f - 8.0f) / 48.0f, 0.0f, 1.0f);
	auto bit = [mask](int i) { return float((mask >> i) & 1); };
	const float top = bit(0) + (bit(1) - bit(0)) * px, bottom = bit(3) + (bit(2) - bit(3)) * px;
	return top + (bottom - top) * py;
}

void Shores::add(Vec2 p, float level, int channel) {
	const int x0 = int(std::floor((p.x - ShoreRange) / Chunk)), x1 = int(std::floor((p.x + ShoreRange) / Chunk));
	const int y0 = int(std::floor((p.y - ShoreRange) / Chunk)), y1 = int(std::floor((p.y + ShoreRange) / Chunk));
	for (int y = y0; y <= y1; ++y)
		for (int x = x0; x <= x1; ++x) buckets_[{x, y}].push_back({p, level, channel});
	++count_;
	if (channel >= 1 && channel <= 3) ++channels_[channel - 1];
}

Vec3 Shores::nearest(Vec2 p) const {
	Vec3 result{INFINITY, 0, 0};
	const auto it = buckets_.find({int(std::floor(p.x / Chunk)), int(std::floor(p.y / Chunk))});
	if (it == buckets_.end()) return result;
	float closest = INFINITY;
	for (const Point& q : it->second) {
		const float d = dist(p, q.p);
		if (d < closest) {
			closest = d;
			result = {std::max(d - 1.0f, 0.0f), q.level, float(q.channel)};
		}
	}
	return result;
}

Shores Shores::of(const Terrain& terrain, const grass::Field& field, const std::string& biome) {
	Shores out;
	if (biome == "cave" || biome == "unknown") return out;
	const int w = terrain.sectorsX * Terrain::SECTOR;
	for (const TerrainSector& sector : terrain.sectors) {
		const MeshArrays& a = sector.water;
		if (a.material.size() != a.positions.size()) continue;
		for (size_t first = 0; first + 9 <= a.positions.size(); first += 9) {
			const int m = a.material[first + 4] % 64;
			bool same = true;
			for (size_t i = 0; i < 9 && same; ++i) same = a.material[first + i] % 64 == m;
			if (!same || m >= int(terrain.materials.size()) || terrain.materials[m].selfIllum > 0.0f) continue;
			const int tx = int(std::lround(a.positions[first].x / 2.0f)), ty = int(std::lround(a.positions[first].y / 2.0f));
			const size_t cell = size_t(ty * 2) * w + size_t(tx * 2);
			if (tx < 0 || ty < 0 || cell >= terrain.liquidGround.size()) continue;
			const int type = terrain.liquidGround[cell];
			if (type != 6 && type != 14) continue;
			const Vec3 centre = a.positions[first + 4];
			const Vec2 p{centre.x, centre.y};
			const grass::Surface hit = field.sample(p.x, p.y);
			if (!hit.valid || centre.z <= hit.height + 0.10f || terrain.heightAt(p.x, p.y) > centre.z) continue;
			out.add(p, centre.z, type == 14 ? 2 : (water::seaMaterial(terrain.prefix, m) ? 3 : 1));
		}
	}
	return out;
}

int treeKind(const std::string& templateName, bool sways) {
	std::string m = templateName;
	for (char& c : m) c = char(std::tolower(static_cast<unsigned char>(c)));
	static const char* const wood[] = {"nafltr20", "nafltr21", "nafltr22", "nafltr23", "nafltr68", "nafltr69", "nafltr70", "nafltr74", "nafltr83", "nafltr86"};
	static const char* const broad[] = {"nafltr56", "nafltr57", "nafltr75", "nafltr76", "nafltr59"};
	for (const char* w : wood)
		if (m == w) return 3;
	for (const char* b : broad)
		if (m == b) return !sways ? 3 : (m == "nafltr59" ? 2 : 1);
	return 0;
}

void Trees::add(Vec2 p, int kind) {add(nextKey_--,p,kind);}

void Trees::add(int64_t nid,Vec2 p,int kind) {
	erase(nid);
	if (kind < 1 || kind > 3) return;
	const int x0 = int(std::floor((p.x - TreeRange) / Chunk)), x1 = int(std::floor((p.x + TreeRange) / Chunk));
	const int y0 = int(std::floor((p.y - TreeRange) / Chunk)), y1 = int(std::floor((p.y + TreeRange) / Chunk));
	for (int y = y0; y <= y1; ++y)
		for (int x = x0; x <= x1; ++x) buckets_[{x, y}].push_back({p, kind,nid});
	++count_;
	++kinds_[kind - 1];
	owners_[nid]={p,kind,nid};
}

void Trees::erase(int64_t nid){
 const auto found=owners_.find(nid);if(found==owners_.end())return;const Tree tree=found->second;const auto p=tree.p;
 const int x0=int(std::floor((p.x-TreeRange)/Chunk)),x1=int(std::floor((p.x+TreeRange)/Chunk));
 const int y0=int(std::floor((p.y-TreeRange)/Chunk)),y1=int(std::floor((p.y+TreeRange)/Chunk));
 for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x){auto at=buckets_.find({x,y});if(at==buckets_.end())continue;auto& list=at->second;list.erase(std::remove_if(list.begin(),list.end(),[nid](const Tree& value){return value.nid==nid;}),list.end());if(list.empty())buckets_.erase(at);}
 --count_;--kinds_[tree.kind-1];owners_.erase(found);
}

Vec3 Trees::influence(Vec2 p) const {
	float r[3] = {0, 0, 0};
	const auto it = buckets_.find({int(std::floor(p.x / Chunk)), int(std::floor(p.y / Chunk))});
	if (it != buckets_.end())
		for (const Tree& t : it->second) r[t.kind - 1] = std::max(r[t.kind - 1], 1.0f - smooth(1.0f, TreeRange, dist(p, t.p)));
	return {r[0], r[1], r[2]};
}

Land dry(const grass::Field& field, const grass::ColourAt& colour, Vec2 p, const MaskAt& mask) {
	Land out;
	const Terrain& t = field.terrain();
	const int w = t.sectorsX * Terrain::SECTOR;
	if (p.x < 0 || p.y < 0 || p.x >= float(w) || p.y >= float(t.sectorsY * Terrain::SECTOR)) return out;
	const grass::Surface s = field.sample(p.x, p.y);
	if (!s.valid || std::fabs(s.normal.z) < 0.90f) return out;
	if (t.heightAt(p.x, p.y) > s.height + 0.08f || field.waterAt(p.x, p.y) > s.height - 0.06f) return out;
	out.type = t.ground.empty() ? 0 : t.ground[size_t(int(p.y)) * w + int(p.x)];
	out.colour = colour ? colour(s.atlas, s.uv) : std::array<float, 4>{};
	if (out.colour[3] < 0.5f) return out;
	out.valid = true;
	out.height = s.height;
	out.normal = s.normal;
	if (mask) {
		out.mask = mask(s.atlas, slotOf(s.uv));
		out.bare = bareShare(out.mask, s.uv);
	}
	return out;
}

std::array<float, DryKinds> weights(const std::string& biome, const Land& hit, Vec3 influence, Vec3 flowers) {
	std::array<float, DryKinds> out{};
	const int type = hit.type;
	static const int decorated[] = {0, 1, 2, 3, 4, 5, 9, 11, 12};
	if (!in(type, decorated)) return out;
	const bool snow = type == 9 || type == 12;
	static const int rocky[] = {1, 2, 4, 5, 11};
	out[Stone] = snow ? 0.0125f : (in(type, rocky) ? 0.06f : 0.0125f);
	if (biome == "cave" || biome == "unknown") return out;
	const bool g = green(hit.colour);
	if (type == 0 && g) out[Flower] = 0.85f * flowers.x * (1.0f - std::max(influence.x, influence.y) * 0.8f);
	if ((type == 5 || type == 11) && !g) out[Dry] = 0.8f;
	if (type == 3) out[Dry] = 0.12f;
	if (snow && biome == "ingos") out[Dry] = 0.22f * flowers.x;
	if (woods(biome)) {
		if (!snow) out[Leaf] = influence.x * (biome == "ingos" ? 0.25f : 0.9f);
		out[Needles] = influence.y * (snow ? 0.12f : 0.6f);
		out[Twig] = std::max(influence.x, std::max(influence.y, influence.z)) * (!snow ? 0.035f : 0.012f);
	}
	if (type == 1 || type == 5 || type == 11) out[Bush] = 0.008f;
	if (biome == "dead_city") {
		if (in(type, rocky) && !g) out[Dry] = 0.65f;
		if (!snow) out[Leaf] = std::max(influence.x, influence.z) * ((type == 3 || type == 5 || type == 11) ? 0.35f : 1.05f);
		if (in(type, rocky)) out[Bush] = 0.022f;
	}
	if (type == 0 || type == 5 || type == 11) {
		// Meadow / dry tufts fade toward verified soil, rock and paving corners.
		const float meadow = 1.0f - smooth(0.30f, 0.75f, hit.bare);
		out[Flower] *= meadow;
		if (biome != "dead_city") out[Dry] *= meadow;
	}
	return out;
}

Vec3 patch(uint32_t seed, Vec2 p) {
	const int kx = int(std::floor(p.x / Chunk)), ky = int(std::floor(p.y / Chunk));
	const uint32_t h = hash4(seed, Flowers, kx, ky);
	const Vec2 centre{float(kx) * Chunk + 2.0f + float(h & 255u) / 255.0f * 4.0f, float(ky) * Chunk + 2.0f + float((h >> 8) & 255u) / 255.0f * 4.0f};
	return {1.0f - smooth(0.8f, 1.6f, dist(p, centre)), float((h >> 16) & 1u), float((h >> 17) & 255u) / 255.0f};
}

std::array<float, 4> bankWeights(const std::string& biome, uint32_t seed, Vec2 p, const Land& hit, Vec3 nearby) {
	std::array<float, 4> out{};
	static const int banks[] = {0, 1, 3, 5, 11};
	if (biome == "cave" || biome == "unknown" || !in(hit.type, banks)) return out;
	const float above = hit.height - nearby.y;
	if (!(above >= 0.06f && above <= 0.8f)) return out;  // no reeds on cliffs above water
	const int kx = int(std::floor(p.x / 4.0f)), ky = int(std::floor(p.y / 4.0f));
	const uint32_t h = hash4(seed, Banks, kx, ky);
	const Vec2 centre{float(kx) * 4.0f + 1.0f + float(h & 255u) / 255.0f * 2.0f, float(ky) * 4.0f + 1.0f + float((h >> 8) & 255u) / 255.0f * 2.0f};
	const float near = 1.0f - smooth(0.5f, 1.8f, dist(p, centre));
	const int channel = int(nearby.z + 0.5f);
	if (channel == 2) {
		out[0] = (1.0f - smooth(1.0f, 3.0f, nearby.x)) * near * 0.95f;
		out[1] = (1.0f - smooth(0.7f, 2.2f, nearby.x)) * near * 0.30f;
	} else if (channel == 1) {
		out[0] = (1.0f - smooth(0.4f, 1.6f, nearby.x)) * near * 0.55f;
	} else if (channel == 3 && beachSand(hit) && std::fabs(hit.normal.z) >= 0.94f) {
		out[2] = smooth(0.1f, 0.4f, nearby.x) * (1.0f - smooth(1.0f, 2.0f, nearby.x)) * near * 0.80f;
		out[3] = (1.0f - smooth(2.0f, 5.0f, nearby.x)) * 0.12f;
	}
	return out;
}

bool footprint(const DryAt& dry, Vec2 p, const Land& hit, int kind, float radius) {
	static const Vec2 offsets[4] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
	static const int closed[] = {6, 7, 8, 10, 13, 14, 15};
	for (const Vec2& o : offsets) {
		const Land edge = dry({p.x + o.x * radius, p.y + o.y * radius});
		if (!edge.valid || std::fabs(edge.height - hit.height) > 0.12f) return false;
		if (litter(kind)) {
			// The root's plane at the edge point.
			const float plane = hit.height - (hit.normal.x * o.x + hit.normal.y * o.y) * radius / hit.normal.z;
			if (std::fabs(edge.height - plane) > 0.025f) return false;
		}
		if (in(edge.type, closed)) return false;
		if (kind == Flower && (edge.type != 0 || !green(edge.colour) || edge.bare > 0.75f)) return false;
		if ((kind == Wrack || kind == Shell) && !beachSand(edge)) return false;
	}
	return true;
}

std::vector<Record> records(uint32_t seed, const std::string& biome, int kx, int ky, const DryAt& dry, const InfluenceAt& trees,
	const Blocked& blocked, const Shores* shores, BankCounts* counts) {
	std::vector<Record> out;
	const Vec2 origin{float(kx) * Chunk, float(ky) * Chunk};
	Rng rng{hash4(seed, CoverStream, kx, ky) | 1u};
	for (int y = 0; y < Lattice; ++y)
		for (int x = 0; x < Lattice; ++x) {
			const Vec2 p{origin.x + (float(x) + rng.range(0.15f, 0.85f)) * Spacing, origin.y + (float(y) + rng.range(0.15f, 0.85f)) * Spacing};
			// Every root draws all of its variation, accepted or not.
			float rolls[DryKinds];
			for (float& r : rolls) r = rng.unit();
			const float angle = rng.unit() * Tau, scale = rng.range(0.80f, 1.15f), s = rng.unit();
			const Land hit = dry(p);
			if (!hit.valid) continue;
			if (blocked && blocked(p, hit.height - 0.025f, hit.height + SceneryHeight)) continue;
			const Vec3 flowers = patch(seed, p);
			const std::array<float, DryKinds> density = weights(biome, hit, trees ? trees(p) : Vec3{}, flowers);
			// A solid stone reserves its root: no tuft, flower or bush inside it.
			const bool stone = rolls[Stone] < density[Stone] * Spacing * Spacing && footprint(dry, p, hit, Stone, Radii[Stone] * scale);
			for (int kind = 0; kind < DryKinds; ++kind) {
				const float fitted = biome == "dead_city" && kind == Bush ? scale / 3.0f : scale;
				if (kind == Stone) {
					if (!stone) continue;
				} else {
					if (stone && (kind == Flower || kind == Dry || kind == Bush)) continue;
					if (rolls[kind] >= density[kind] * Spacing * Spacing || !footprint(dry, p, hit, kind, Radii[kind] * fitted)) continue;
				}
				Record r;
				r.kind = kind;
				r.p = p;
				r.height = hit.height;
				r.normal = hit.normal;
				r.colour = hit.colour;
				r.angle = angle;
				r.scale = fitted;
				r.seed = s;
				r.snow = hit.type == 9 || hit.type == 12;
				r.flower = flowers.y;
				r.cold = biome == "ingos";
				r.deadCity = biome == "dead_city";
				out.push_back(r);
			}
		}
	if (!shores || !shores->has(kx, ky)) return out;
	Rng bank{hash4(seed, BankStream, kx, ky) | 1u};
	for (int y = 0; y < Lattice; ++y)
		for (int x = 0; x < Lattice; ++x) {
			const Vec2 p{origin.x + (float(x) + bank.range(0.15f, 0.85f)) * Spacing, origin.y + (float(y) + bank.range(0.15f, 0.85f)) * Spacing};
			float rolls[4];
			for (float& r : rolls) r = bank.unit();
			const float angle = bank.unit() * Tau, scale = bank.range(0.80f, 1.15f), s = bank.unit();
			if (counts) ++counts->roots;
			const Land hit = dry(p);
			if (!hit.valid) continue;
			const Vec3 nearby = shores->nearest(p);
			if (counts) {
				++counts->land;
				counts->shore += std::isfinite(nearby.x) && nearby.x < ShoreRange;
				counts->sea += nearby.z == 3.0f;
				counts->family += hit.mask != 0;
				counts->sand += beachSand(hit);
				counts->seaSand += nearby.z == 3.0f && beachSand(hit);
			}
			const std::array<float, 4> density = bankWeights(biome, seed, p, hit, nearby);
			if (density[0] <= 0 && density[1] <= 0 && density[2] <= 0 && density[3] <= 0) continue;
			if (counts) ++counts->weighted;
			if (blocked && blocked(p, hit.height - 0.025f, hit.height + BankHeight)) continue;
			for (int i = 0; i < 4; ++i) {
				const int kind = DryKinds + i;
				if (rolls[i] >= density[i] || !footprint(dry, p, hit, kind, Radii[kind] * scale)) continue;
				Record r;
				r.kind = kind;
				r.p = p;
				r.height = hit.height;
				r.normal = hit.normal;
				r.colour = hit.colour;
				r.angle = angle;
				r.scale = scale;
				r.seed = s;
				r.cold = biome == "ingos";
				out.push_back(r);
			}
		}
	return out;
}

namespace {
// Godot space (y up) as the remake builds it; EI is (x, -z, y).
struct V {
	float x = 0, y = 0, z = 0;
};
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator-(V a) { return {-a.x, -a.y, -a.z}; }
V operator*(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V normalized(V a) {
	const float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
	return l > 1e-12f ? a * (1.0f / l) : V{0, 1, 0};
}
// Basis(UP, a) * v.
V turn(float a, V v) {
	const float c = std::cos(a), s = std::sin(a);
	return {v.x * c + v.z * s, v.y, -v.x * s + v.z * c};
}
struct M3 {
	V c0{1, 0, 0}, c1{0, 1, 0}, c2{0, 0, 1};  // columns
	V operator*(V v) const { return c0 * v.x + c1 * v.y + c2 * v.z; }
	M3 operator*(const M3& o) const { return {(*this) * o.c0, (*this) * o.c1, (*this) * o.c2}; }
};
M3 basis(float a, float scale) {
	return {turn(a, {1, 0, 0}) * scale, turn(a, {0, 1, 0}) * scale, turn(a, {0, 0, 1}) * scale};
}
// Basis(Quaternion(UP, n)): the shortest arc from up to n (Rodrigues,
// v = up x n, R = I + [v]x + [v]x^2 / (1 + up.n)).
M3 tilt(V n) {
	n = normalized(n);
	const float vx = n.z, vz = -n.x, k = 1.0f / (1.0f + n.y), vv = vx * vx + vz * vz;
	// [v]x^2 = v v^T - |v|^2 I with v = (vx, 0, vz).
	return {{1.0f + (vx * vx - vv) * k, vz, vx * vz * k}, {-vz, 1.0f - vv * k, vx}, {vx * vz * k, -vx, 1.0f + (vz * vz - vv) * k}};
}
struct C {
	float r = 0, g = 0, b = 0;
};
C operator*(C a, float k) { return {a.r * k, a.g * k, a.b * k}; }
C operator*(C a, C b) { return {a.r * b.r, a.g * b.g, a.b * b.b}; }
C mix(C a, C b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }

struct Builder {
	Mesh& m;
	M3 transform;
	V root;
	Vec3 rootEI;
	float seed = 0, mobile = 0;

	Vec3 ei(V p) const { return {p.x, -p.z, p.y}; }
	// transform.basis.get_scale().length() / sqrt(3).
	float scale() const {
		const auto sq = [](V v) { return v.x * v.x + v.y * v.y + v.z * v.z; };
		return std::sqrt(sq(transform.c0) + sq(transform.c1) + sq(transform.c2)) / std::sqrt(3.0f);
	}
	void triangle(V a, V b, V c, C colour) {
		const V n = normalized(transform * normalized(cross(b - a, c - a)));
		const V corners[3] = {a, b, c};
		const uint32_t at = uint32_t(m.positions.size());
		m.farIndices.insert(m.farIndices.end(), {at, at + 1, at + 2});
		for (const V& p : corners) {
			m.indices.push_back(uint32_t(m.positions.size()));
			m.positions.push_back(ei(transform * p + root));
			m.normals.push_back(ei(n));
			m.colours.push_back({colour.r, colour.g, colour.b, mobile});
			m.roots.push_back(rootEI);
			m.seeds.push_back(seed);
		}
	}
	void ribbon(V a, V b, float width, C colour) {
		const V side = normalized(cross(b - a, {0.3f, 0.0f, 1.0f})) * width;
		triangle(a - side, b - side, a + side, colour);
		triangle(a + side, b - side, b + side, colour);
	}
	// bent_ribbon: the far mesh joins the original end vertices.
	void bent(V a, V b, V c, float ab, float bc, C first, C last) {
		const uint32_t at = uint32_t(m.positions.size());
		const size_t begin = m.farIndices.size();
		ribbon(a, b, ab, first);
		ribbon(b, c, bc, last);
		m.farIndices.resize(begin);
		m.farIndices.insert(m.farIndices.end(), {at, at + 7, at + 2, at + 2, at + 7, at + 11});
		const V ca = c - a, ba = b - a;
		const float t = std::clamp((ba.x * ca.x + ba.y * ca.y + ba.z * ca.z) / std::max(ca.x * ca.x + ca.y * ca.y + ca.z * ca.z, 1e-12f), 0.0f, 1.0f);
		const V chord = b - (a + ca * t);
		// The chord deviation, the ribbon width and the small wind curvature.
		m.lodError = std::max(m.lodError, (std::sqrt(chord.x * chord.x + chord.y * chord.y + chord.z * chord.z) + std::max(ab, bc)) * scale() + 0.01f * mobile);
	}
	void leaf(V centre, float length, float width, float angle, C colour) {
		const V a = centre + turn(angle, {0, 0, -length * 0.5f}), b = centre + turn(angle, {-width, 0, 0});
		const V c = centre + V{0, 0.012f, 0}, d = centre + turn(angle, {width, 0, 0}), e = centre + turn(angle, {0, 0, length * 0.5f});
		const uint32_t at = uint32_t(m.positions.size());
		const size_t begin = m.farIndices.size();
		triangle(a, c, b, colour * 0.9f);
		triangle(a, d, c, colour);
		triangle(b, c, e, colour);
		triangle(c, d, e, colour * 1.05f);
		m.farIndices.resize(begin);
		m.farIndices.insert(m.farIndices.end(), {at, at + 4, at + 2, at + 2, at + 4, at + 8});
		m.lodError = std::max(m.lodError, 0.035f * scale() + 0.01f * mobile);
	}
	void tuft(C colour, bool shortBlades) {
		for (int i = 0; i < 5; ++i) {
			const float angle = float(i) * 2.39996f + seed * 2.0f;
			const V direction{std::sin(angle), 0, std::cos(angle)};
			const float h = (0.37f + 0.12f * std::sin(float(i) * 1.3f + seed)) * (shortBlades ? 0.45f : 1.0f);
			const V bend = direction * (0.11f + 0.05f * std::cos(float(i)));
			bent(direction * 0.025f, V{0, h * 0.55f, 0} + bend * 0.3f, V{0, h, 0} + bend, 0.013f, 0.008f, colour * 0.85f, colour);
		}
	}
	void reed(C colour, bool cattail) {
		const V top{0.07f, 1.25f, 0.03f};
		ribbon({}, top, 0.012f, colour * 0.85f);
		for (int i = 0; i < 4; ++i) {
			const float a = float(i) * 2.39996f + seed;
			const V base{0, 0.12f + float(i) * 0.11f, 0};
			bent(base, base + turn(a, {0, 0.45f, 0.16f}), base + turn(a, {0, 0.58f, 0.30f}), 0.025f, 0.010f, colour * 0.85f, colour);
		}
		if (cattail) {
			const C brown{0.30f, 0.21f, 0.12f};
			const V bottom = top - V{0, 0.14f, 0}, cap = top + V{0, 0.13f, 0};
			for (int i = 0; i < 6; ++i) {
				const V a = V{std::sin(float(i) * Tau / 6.0f), 0, std::cos(float(i) * Tau / 6.0f)} * 0.043f;
				const V b = V{std::sin(float(i + 1) * Tau / 6.0f), 0, std::cos(float(i + 1) * Tau / 6.0f)} * 0.043f;
				triangle(bottom + a, cap + a, bottom + b, brown);
				triangle(bottom + b, cap + a, cap + b, brown);
				triangle(cap, cap + b, cap + a, brown * 0.8f);
			}
		} else {
			for (int i = 0; i < 5; ++i)
				ribbon(top - V{0, 0.16f - float(i) * 0.025f, 0}, top + turn(float(i) * 2.39996f, {0, 0.08f, 0.08f}), 0.016f, mix(colour, {0.58f, 0.48f, 0.28f}, 0.7f));
		}
	}
	// sea_grass: five bent blades, twice as tall and wider for kelp.
	void seaGrass(C colour, bool tall) {
		for (int i = 0; i < 5; ++i) {
			const float a = float(i) * 2.39996f + seed;
			const float height = (0.52f + 0.035f * float(i)) * (tall ? 2.0f : 1.0f);
			const float spread = tall ? 0.24f : 0.15f;
			const V p0 = turn(a, {0, 0, 0.015f}), p1 = turn(a, {0.025f, height * 0.45f, spread * 0.3f});
			const V p2 = turn(a, {-0.025f, height * 0.78f, spread * 0.7f}), p3 = turn(a, {0, height, spread});
			ribbon(p0, p1, 0.025f, colour * 0.85f);
			bent(p1, p2, p3, 0.025f, 0.013f, colour, colour * 1.05f);
		}
	}
	void shell(C colour) {
		const V hinge{0, 0.015f, -0.075f};
		for (int i = 0; i < 6; ++i) {
			const float a = -1.2f + float(i) * 0.4f, b = a + 0.4f;
			const V ridge = hinge + V{std::sin((a + b) * 0.5f) * 0.055f, 0.035f, std::cos((a + b) * 0.5f) * 0.09f};
			const V left = hinge + V{std::sin(a) * 0.10f, 0, std::cos(a) * 0.16f};
			const V right = hinge + V{std::sin(b) * 0.10f, 0, std::cos(b) * 0.16f};
			const uint32_t at = uint32_t(m.positions.size());
			const size_t begin = m.farIndices.size();
			triangle(hinge, ridge, left, colour * 0.85f);
			triangle(hinge, right, ridge, colour);
			triangle(left, ridge, right, colour * 0.95f);
			m.farIndices.resize(begin);
			m.farIndices.insert(m.farIndices.end(), {at, at + 4, at + 2});
		}
		m.lodError = std::max(m.lodError, 0.035f * scale());
	}
	// biome_cover_mesh.gd pebble: the authored stone of variant min(seed x 4, 3),
	// indexed, with its smooth normals.
	void pebble(C colour) {
		const int variant = std::min(int(seed * 4.0f), 3);
		pebbleMesh(pebbleModel(variant), colour, m.indices);
		pebbleMesh(pebbleFarModel(variant), colour, m.farIndices);
		m.lodError = std::max(m.lodError, 0.012f * scale());
	}
	// _pebble_mesh: the model's vertices, its triangles into `into`.
	void pebbleMesh(const PebbleModel& model, C colour, std::vector<uint32_t>& into) {
		const uint32_t at = uint32_t(m.positions.size());
		for (size_t i = 0; i < model.positions.size(); ++i) {
			const Vec3& p = model.positions[i];
			const Vec3& n = model.normals[i];
			const C c = colour * C{PebbleTintR, PebbleTintG, PebbleTintB} * model.shade[i];
			m.positions.push_back(ei(transform * V{p.x, p.y, p.z} + root));
			m.normals.push_back(ei(normalized(transform * V{n.x, n.y, n.z})));
			m.colours.push_back({c.r, c.g, c.b, mobile});
			m.roots.push_back(rootEI);
			m.seeds.push_back(seed);
		}
		for (uint32_t index : model.indices) into.push_back(at + index);
	}
	// biome_cover_region_mesh.gd shapes (local, y up).
	static V ringAt(float angle, float radius, float y) { return {std::sin(angle) * radius, y, std::cos(angle) * radius}; }
	void cylinder(V a, V b, float radius, C colour, int sides = 5) {
		const V axis = normalized(b - a);
		const V side = normalized(cross(axis, std::fabs(axis.x) < 0.8f ? V{1, 0, 0} : V{0, 1, 0})) * radius;
		const V other = cross(axis, side);
		for (int i = 0; i < sides; ++i) {
			const V pp = side * std::cos(float(i) * Tau / float(sides)) + other * std::sin(float(i) * Tau / float(sides));
			const V q = side * std::cos(float(i + 1) * Tau / float(sides)) + other * std::sin(float(i + 1) * Tau / float(sides));
			triangle(a + pp, b + pp, a + q, colour);
			triangle(a + q, b + pp, b + q, colour);
			triangle(b, b + q, b + pp, colour * 1.05f);
			triangle(a, a + pp, a + q, colour * 0.9f);
		}
	}
	void ellipsoid(V centre, V scale, C colour) {
		auto at = [&](float lon, float lat) {
			const V r = ringAt(lon, std::sin(lat), std::cos(lat));
			return centre + V{r.x * scale.x, r.y * scale.y, r.z * scale.z};
		};
		for (int y = 0; y < 4; ++y) {
			const float a = float(y) * Pi / 4.0f, b = float(y + 1) * Pi / 4.0f;
			for (int x = 0; x < 6; ++x) {
				const float left = float(x) * Tau / 6.0f, right = float(x + 1) * Tau / 6.0f;
				const V pp = at(left, a), q = at(right, a), r = at(left, b), t = at(right, b);
				if (y > 0) triangle(pp, q, r, colour);
				if (y < 3) triangle(q, t, r, colour);
			}
		}
	}
	void patch(C colour) {
		for (int i = 0; i < 12; ++i) {
			const float a = float(i) * Tau / 12.0f, b = float(i + 1) * Tau / 12.0f;
			const V pp = ringAt(a, 0.42f + 0.06f * std::sin(float(i) * 2.8f + seed), 0.005f);
			const V q = ringAt(b, 0.42f + 0.06f * std::sin(float(i + 1) * 2.8f + seed), 0.005f);
			triangle(pp, {0, 0.025f, 0}, q, colour * (0.94f + 0.06f * std::sin(float(i))));
		}
	}
	void slab(C colour, bool shard, float radius = 0.45f) {
		const int sides = shard ? 5 : 6;
		const V top{0.02f, shard ? 0.30f : 0.09f, 0.025f};
		for (int i = 0; i < sides; ++i) {
			const V a = ringAt(float(i) * Tau / float(sides), radius * (0.85f + 0.1f * std::sin(float(i) * 3.0f + seed)), 0);
			const V b = ringAt(float(i + 1) * Tau / float(sides), radius * (0.85f + 0.1f * std::sin(float(i + 1) * 3.0f + seed)), 0);
			triangle(a, top, b, colour * (0.88f + 0.1f * std::cos(float(i))));
		}
	}
	void region(int kind, C ground) {
		switch (kind) {
		case Ash: patch(ground * C{0.68f, 0.68f, 0.66f}); break;
		case Scoria: slab(ground * C{0.58f, 0.55f, 0.5f}, false, 0.11f); break;
		case Obsidian: slab(ground * C{0.28f, 0.30f, 0.34f}, true, 0.14f); break;
		case Crust: slab(ground * C{0.48f, 0.43f, 0.39f}, false); break;
		case Moss: patch(mix(ground, {0.25f, 0.38f, 0.15f}, 0.65f)); break;
		case Lichen: patch(mix(ground, {0.52f, 0.56f, 0.35f}, 0.50f)); break;
		case Wet: patch(ground); break;
		case Slab: slab(ground, false); break;
		case Rubble: slab(ground, true, 0.17f); break;
		case Fern: {
			const C c = mix(ground, {0.21f, 0.38f, 0.16f}, 0.75f);
			for (int i = 0; i < 7; ++i) {
				const float t0 = float(i) * Tau / 7.0f + seed;
				bent({}, turn(t0, {0, 0.22f, 0.13f}), turn(t0, {0, 0.23f, 0.38f}), 0.006f, 0.003f, c * 0.8f, c);
				for (int j = 1; j < 6; ++j) {
					const float t = float(j) / 6.0f;
					const V at{0, std::sin(t * 2.0f) * 0.25f, t * 0.38f};
					const float length = 0.09f * (1.0f - t) + 0.015f;
					for (const float sign : {-1.0f, 1.0f})
						triangle(turn(t0, at + V{0, 0, -0.018f}), turn(t0, at + V{sign * length, 0.01f, 0.035f}), turn(t0, at + V{0, 0, 0.02f}), c);
				}
			}
			break;
		}
		case Roots: {
			const C c = mix(ground, {0.26f, 0.21f, 0.14f}, 0.7f);
			for (int i = 0; i < 6; ++i) {
				const float t0 = float(i) * Tau / 6.0f + seed;
				const V a = turn(t0, {0, 0.65f + 0.1f * std::sin(float(i)), 0.03f}), b = turn(t0, {0.02f, 0.18f, 0.16f}), e = turn(t0, {0.04f, 0.01f, 0.43f});
				cylinder(a, b, 0.012f, c);
				cylinder(b, e, 0.007f, c);
			}
			break;
		}
		case Mushroom:
			for (int i = 0; i < 3; ++i) {
				const V base = ringAt(float(i) * 2.4f, 0.10f, 0.0f), top = base + V{0, 0.16f + 0.025f * float(i), 0};
				cylinder(base, top, 0.016f, {0.39f, 0.48f, 0.31f});
				ellipsoid(top, {0.085f, 0.04f, 0.085f}, {0.40f, 0.62f, 0.30f});
			}
			break;
		case Bones: {
			const C ivory{0.70f, 0.65f, 0.50f};
			for (int i = 0; i < 4; ++i) {
				const float t0 = float(i) * 2.4f + seed;
				const V a = turn(t0, {-0.15f + float(i) * 0.008f, 0.028f, -0.08f}), b = turn(t0, {0.20f + float(i) * 0.025f, 0.036f, -0.04f});
				cylinder(a, b, 0.012f, ivory);
				ellipsoid(a, {0.021f, 0.021f, 0.021f}, ivory);
				ellipsoid(b, {0.021f, 0.021f, 0.021f}, ivory);
			}
			break;
		}
		case Skull: {
			const C ivory{0.72f, 0.67f, 0.53f};
			ellipsoid({0, 0.105f, 0}, {0.105f, 0.10f, 0.12f}, ivory);
			ellipsoid({0, 0.036f, 0.065f}, {0.075f, 0.025f, 0.07f}, ivory * 0.85f);
			for (const float sign : {-1.0f, 1.0f}) ellipsoid({sign * 0.044f, 0.11f, 0.106f}, {0.028f, 0.033f, 0.012f}, {0.13f, 0.12f, 0.10f});
			break;
		}
		case Web: {
			const C silk{0.58f, 0.59f, 0.56f};
			for (int i = 0; i < 8; ++i) {
				ribbon({0, 0.2f, 0}, ringAt(float(i) * Tau / 8.0f, 0.46f, 0.01f), 0.003f, silk);
				for (int j = 1; j < 5; ++j) {
					const float t = float(j) / 4.0f;
					ribbon(ringAt(float(i) * Tau / 8.0f, 0.46f * t, 0.2f - 0.19f * t), ringAt(float(i + 1) * Tau / 8.0f, 0.46f * t, 0.2f - 0.19f * t), 0.002f, silk * 0.9f);
				}
			}
			break;
		}
		case Crystal:
			for (int i = 0; i < 4; ++i) {
				const V base = ringAt(float(i) * 2.4f, 0.065f, 0), top = base + V{0.02f, 0.22f + 0.035f * float(i), 0.01f};
				for (int j = 0; j < 6; ++j)
					triangle(base + ringAt(float(j) * Tau / 6.0f, 0.05f, 0), top, base + ringAt(float(j + 1) * Tau / 6.0f, 0.05f, 0),
						C{0.40f, 0.47f, 0.45f} * (0.8f + 0.1f * float(j % 3)));
			}
			break;
		default:
			break;
		}
	}
};
}  // namespace


// ------------------------------------------------------- regional sets ---
const float RegionRadii[RegionCount] = {0.50f, 0.12f, 0.18f, 0.50f, 0.50f, 0.50f, 0.45f, 0.50f, 0.30f, 0.50f, 0.50f, 0.20f, 0.42f, 0.18f, 0.50f, 0.24f};
const Vec2 RegionScales[RegionCount] = {{0.24f, 0.64f}, {0.3f, 0.6f}, {0.5f, 0.9f}, {0.36f, 0.8f}, {0.36f, 1.0f}, {0.2f, 0.64f}, {0.4f, 0.8f},
	{0.4f, 0.9f}, {0.4f, 0.8f}, {0.44f, 1.2f}, {0.2f, 0.5f}, {0.3f, 0.6f}, {0.4f, 0.8f}, {0.6f, 0.9f}, {0.5f, 1.3f}, {0.3f, 0.7f}};

bool undead(const std::string& model) {
	std::string m;
	for (char c : model) {
		if (c == 0) break;
		if (static_cast<unsigned char>(c) > 127) return false;
		m += char(std::tolower(static_cast<unsigned char>(c)));
	}
	if (m == "unhusk" || m == "unhuzm" || m == "unhuzf") return true;
	const std::string head = m.substr(0, 6);
	return head == "unmoba" || head == "unmosh" || head == "unmosk" || head == "unmozo" || head == "unmocu";
}

int regionMaterial(int kind) {
	if (kind == Mushroom) return 3;
	if (kind == Wet) return 5;
	if (kind == Ash || kind == Moss || kind == Lichen) return 4;
	if (kind == Scoria || kind == Obsidian || kind == Crust || kind == Slab || kind == Rubble) return 1;
	return 0;
}

void Regions::addSite(Vec2 p) {
	const int x0 = int(std::floor((p.x - SiteRange) / Chunk)), x1 = int(std::floor((p.x + SiteRange) / Chunk));
	const int y0 = int(std::floor((p.y - SiteRange) / Chunk)), y1 = int(std::floor((p.y + SiteRange) / Chunk));
	for (int y = y0; y <= y1; ++y)
		for (int x = x0; x <= x1; ++x) sites_[{x, y}].push_back(p);
	++siteCount_;
}

void Regions::addLiquid(Vec2 p, float level, bool lava) {
	const int x0 = int(std::floor((p.x - RegionRange) / Chunk)), x1 = int(std::floor((p.x + RegionRange) / Chunk));
	const int y0 = int(std::floor((p.y - RegionRange) / Chunk)), y1 = int(std::floor((p.y + RegionRange) / Chunk));
	for (int y = y0; y <= y1; ++y)
		for (int x = x0; x <= x1; ++x) liquids_[{x, y}].push_back({p, level, lava});
	++liquidCount_;
}

Vec2 Regions::wall(Vec2 p, float height, const HeightAt& land, const Blocked& solid) const {
	float distance = 5.0f, corner = 0.0f;
	Vec2 first{};
	bool any = false;
	for (int i = 0; i < 8; ++i) {
		const float a = float(i) * Tau / 8.0f;
		const Vec2 d{std::cos(a), std::sin(a)};
		for (const float r : {0.5f, 1.0f, 2.0f, 4.0f}) {
			const Vec2 q{p.x + d.x * r, p.y + d.y * r};
			const float h = land ? land(q) : std::numeric_limits<float>::quiet_NaN();
			bool hit = std::isfinite(h) && h > height + r * 0.8f;
			if (!hit && solid) hit = solid(q, height + 0.2f, height + std::max(1.0f, r * 0.8f));
			if (!hit) continue;
			distance = std::min(distance, r);
			if (!any) {
				first = d;
				any = true;
			} else if (std::fabs(first.x * d.x + first.y * d.y) < 0.3f) {
				corner = 1.0f;
			}
			break;
		}
	}
	return {distance, corner};
}

std::array<float, 4> Regions::habitat(Vec2 p, const Land& hit, const HeightAt& land, const Blocked& solid) const {
	const std::pair<int, int> key{int(std::floor(p.x / Chunk)), int(std::floor(p.y / Chunk))};
	float site = 0.0f;
	if (const auto it = sites_.find(key); it != sites_.end())
		for (const Vec2& q : it->second) site = std::max(site, 1.0f - std::hypot(p.x - q.x, p.y - q.y) / SiteRange);
	const float inf = std::numeric_limits<float>::infinity();
	if (!cave) return {inf, 5.0f, 0.0f, std::max(site, 0.0f)};
	float lava = inf, water = inf;
	if (const auto it = liquids_.find(key); it != liquids_.end())
		for (const Liquid& q : it->second) {
			// Lava sits 1.5 to 3 m under walkable lips; water plants need the damp band.
			if (std::fabs(hit.height - q.level) > (q.lava ? 3.0f : 1.2f)) continue;
			const float d = std::max(std::hypot(p.x - q.p.x, p.y - q.p.y) - 1.0f, 0.0f);
			if (q.lava) lava = std::min(lava, d);
			else water = std::min(water, d);
		}
	const Vec2 edge = wall(p, hit.height, land, solid);
	const float dark = 1.0f - std::clamp(hit.colour[0] * 0.2126f + hit.colour[1] * 0.7152f + hit.colour[2] * 0.0722f, 0.0f, 1.0f);
	float damp = std::max(1.0f - smooth(0.0f, 5.0f, water), (1.0f - smooth(0.0f, 3.0f, edge.x)) * (0.35f + 0.65f * dark));
	damp = std::max(damp, std::clamp((hit.colour[1] - std::max(hit.colour[0], hit.colour[2])) * 8.0f, 0.0f, 1.0f));
	if (lava < 2.0f) damp = 0.0f;
	return {lava, edge.y > 0 ? -edge.x : edge.x, damp, std::max(site, 0.0f)};
}

std::array<float, RegionCount> regionWeights(const Regions& regions, const Land& hit, const std::array<float, 4>& habitat, float patchValue) {
	std::array<float, RegionCount> out{};
	const int type = hit.type;
	const bool bare = type == 1 || type == 2 || type == 4, dryGround = type == 5 || type == 11;
	auto at = [&](int kind) -> float& { return out[size_t(kind - RegionFirst)]; };
	if ((regions.cave || regions.deadCity) && (bare || dryGround)) {
		at(Bones) = 0.025f * habitat[3];
		at(Skull) = 0.009f * habitat[3];
	}
	if (!regions.cave) return out;
	const float wallDistance = std::fabs(habitat[1]), damp = habitat[2];
	if (bare || dryGround) {
		at(Ash) = 0.65f * (1.0f - smooth(0, 4, habitat[0]));
		at(Scoria) = 0.5f * (1.0f - smooth(0, 5, habitat[0]));
		at(Obsidian) = 0.12f * (1.0f - smooth(0, 3, habitat[0]));
		at(Crust) = 0.35f * (1.0f - smooth(0, 1.8f, habitat[0]));
	}
	if (bare || type == 0 || type == 3) {
		at(Moss) = 1.2f * damp * patchValue;
		at(Fern) = 0.24f * damp;
		at(Roots) = 0.04f * (1.0f - smooth(0.15f, 1.2f, wallDistance));
		at(Mushroom) = 0.14f * damp;
	}
	if (bare) {
		at(Wet) = 0.045f * damp;
		at(Web) = habitat[1] < 0 ? 0.018f * (1.0f - smooth(0, 2, wallDistance)) : 0.0f;
	}
	if (type == 2 || type == 4) {
		at(Lichen) = 0.18f * (1.0f - smooth(0, 2, wallDistance));
		at(Slab) = 0.08f;
		at(Rubble) = 0.2f;
		at(Crystal) = 0.065f;
	}
	return out;
}

Regions Regions::of(const Terrain& terrain, const grass::Field& field, const std::string& biome, const std::vector<std::pair<std::string, Vec2>>& units) {
	Regions out;
	out.cave = biome == "cave";
	out.deadCity = biome == "dead_city";
	if (!out.cave && !out.deadCity) return out;
	const float w = float(terrain.sectorsX * Terrain::SECTOR), h = float(terrain.sectorsY * Terrain::SECTOR);
	for (const auto& [model, p] : units)
		if (undead(model) && p.x >= 0 && p.y >= 0 && p.x < w && p.y < h) out.addSite(p);
	if (!out.cave) return out;
	const int gw = terrain.sectorsX * Terrain::SECTOR;
	for (const TerrainSector& sector : terrain.sectors) {
		const MeshArrays& a = sector.water;
		if (a.material.size() != a.positions.size()) continue;
		for (size_t first = 0; first + 9 <= a.positions.size(); first += 9) {
			const int m = a.material[first + 4] % 64;
			bool same = true;
			for (size_t i = 0; i < 9 && same; ++i) same = a.material[first + i] % 64 == m;
			if (!same || m >= int(terrain.materials.size())) continue;
			const int tx = int(std::lround(a.positions[first].x / 2.0f)), ty = int(std::lround(a.positions[first].y / 2.0f));
			const size_t cell = size_t(ty * 2) * gw + size_t(tx * 2);
			if (tx < 0 || ty < 0 || cell >= terrain.liquidGround.size()) continue;
			const int type = terrain.liquidGround[cell];
			if (type != 6 && type != 13 && type != 14) continue;
			const Vec3 centre = a.positions[first + 4];
			const grass::Surface hit = field.sample(centre.x, centre.y);
			if (!hit.valid || centre.z <= hit.height + 0.10f || terrain.heightAt(centre.x, centre.y) > centre.z) continue;
			out.addLiquid({centre.x, centre.y}, centre.z, type == 13 || terrain.materials[size_t(m)].selfIllum > 0.0f);
		}
	}
	return out;
}

void regionalRecords(uint32_t seed, const Regions& regions, int kx, int ky, const DryAt& dry, const Blocked& blocked, const HeightAt& land,
		std::vector<Record>& out) {
	if (!regions.cave && !regions.deadCity) return;
	const Vec2 origin{float(kx) * Chunk, float(ky) * Chunk};
	Rng rng{hash4(seed, RegionStream, kx, ky) | 1u};
	for (int y = 0; y < Lattice; ++y)
		for (int x = 0; x < Lattice; ++x) {
			const Vec2 p{origin.x + (float(x) + rng.range(0.15f, 0.85f)) * Spacing, origin.y + (float(y) + rng.range(0.15f, 0.85f)) * Spacing};
			float rolls[RegionCount];
			for (float& r : rolls) r = rng.unit();
			const float angle = rng.unit() * Tau, sizeRoll = rng.unit(), s = rng.unit();
			const Land hit = dry(p);
			if (!hit.valid || !(hit.type == 0 || hit.type == 1 || hit.type == 2 || hit.type == 3 || hit.type == 4 || hit.type == 5 || hit.type == 11)) continue;
			if (blocked && blocked(p, hit.height - 0.025f, hit.height + 0.9f)) continue;
			const std::array<float, 4> habitat = regions.habitat(p, hit, land, blocked);
			const float patchValue = 0.2f + 0.8f * (0.5f + 0.5f * std::sin(p.x * 1.7f + std::sin(p.y * 0.7f)));
			const std::array<float, RegionCount> density = regionWeights(regions, hit, habitat, patchValue);
			for (int i = 0; i < RegionCount; ++i) {
				if (rolls[i] >= density[size_t(i)] * Spacing * Spacing) continue;
				const int kind = RegionFirst + i;
				// CL-157 (owner: 'disable those piles'): the flat ground-art patches (ash, moss, lichen, wet; Godot's
				// materials 4 and 5) have no ground-art material here and drew as bare pale discs by walls and barrels.
				// The draws above stay, so every other kind keeps its place.
				if (regionMaterial(kind) >= 4) continue;
				const float scale = RegionScales[i].x + (RegionScales[i].y - RegionScales[i].x) * sizeRoll;
				const float radius = RegionRadii[i] * scale;
				if (!footprint(dry, p, hit, kind, radius)) continue;
				bool clear = true;
				for (int j = 0; j < 8 && clear; ++j) {
					const float a = float(j) * Tau / 8.0f;
					const Vec2 q{p.x + std::cos(a) * radius, p.y + std::sin(a) * radius};
					if (!dry(q).valid) clear = false;
					else if (regions.cave && radius > 0.5f && blocked && blocked(q, hit.height - 0.025f, hit.height + 0.9f)) clear = false;
				}
				if (!clear) continue;
				Record r;
				r.kind = kind;
				r.p = p;
				r.height = hit.height;
				r.normal = hit.normal;
				r.colour = hit.colour;
				r.angle = angle;
				r.scale = scale;
				r.seed = s;
				out.push_back(r);
			}
		}
}

// ------------------------------------------------------------ sea bed ---
namespace {
// BiomeCoverWater.plane in EI (z up): height = x * [0] + y * [1] + [2].
std::array<float, 4> seaPlane(Vec3 a, Vec3 b, Vec3 c, float coefficient) {
	const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z}, v{c.x - a.x, c.y - a.y, c.z - a.z};
	const Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
	if (std::fabs(n.z) < 0.000001f) return {};
	return {-n.x / n.z, -n.y / n.z, a.z + (n.x * a.x + n.y * a.y) / n.z, coefficient};
}
float cross2(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
}  // namespace

void Sea::add(int tx, int ty, const Vec3* positions, int owner, const TerrainMaterial& material, float offset) {
	Tile t;
	t.owner = owner;
	float low = std::numeric_limits<float>::infinity();
	Vec2 first{low, low}, last{-low, -low};
	for (int i = 0; i < 9; ++i) {
		Vec3 q = positions[i];
		q.z += offset;
		t.points[size_t(i)] = q;
		first = {std::min(first.x, q.x), std::min(first.y, q.y)};
		last = {std::max(last.x, q.x), std::max(last.y, q.y)};
		t.regular = t.regular && std::fabs(q.x - float(tx * 2 + i % 3)) < 0.0001f && std::fabs(q.y - float(ty * 2 + i / 3)) < 0.0001f;
		low = std::min(low, q.z);
	}
	jittered_ = jittered_ || !t.regular;
	for (int y = int(std::floor(first.y / Chunk)); y <= int(std::floor(last.y / Chunk)); ++y)
		for (int x = int(std::floor(first.x / Chunk)); x <= int(std::floor(last.x / Chunk)); ++x) chunks_[{x, y}] = true;
	const float wave = std::fabs(material.wave) * water::WaveAmplitude;
	const bool shore = material.type == 4;
	t.low = low - (shore ? 0.0f : wave * 0.25f);
	t.reach = shore ? 128.0f / 252.0f + wave : wave * 3.0f;
	t.coefficient = 1.0f / (15.0f * std::max(1.0f - material.color.a, 0.001f));
	tiles_[{tx, ty}] = t;
}

std::array<float, 4> Sea::sample(Vec2 p) const {
	const int kx = int(std::floor(p.x / 2.0f)), ky = int(std::floor(p.y / 2.0f));
	const auto it = tiles_.find({kx, ky});
	if (!jittered_ && it != tiles_.end() && it->second.regular) {
		const Tile& t = it->second;
		const float qx = p.x - float(kx) * 2.0f, qy = p.y - float(ky) * 2.0f;
		const int x = std::clamp(int(std::floor(qx)), 0, 1), y = std::clamp(int(std::floor(qy)), 0, 1);
		const size_t at = size_t(y * 3 + x);
		if (qx - float(x) + qy - float(y) <= 1.0f) return seaPlane(t.points[at + 3], t.points[at + 1], t.points[at], t.coefficient);
		return seaPlane(t.points[at + 1], t.points[at + 3], t.points[at + 4], t.coefficient);
	}
	if (!jittered_) return {};
	// Type-4 liquid vertices can follow authored land XY: exact containment.
	std::array<float, 4> best{};
	float height = -std::numeric_limits<float>::infinity();
	for (int dy = -1; dy <= 1; ++dy)
		for (int dx = -1; dx <= 1; ++dx) {
			const auto other = tiles_.find({kx + dx, ky + dy});
			if (other == tiles_.end()) continue;
			const Tile& t = other->second;
			for (int y = 0; y < 2; ++y)
				for (int x = 0; x < 2; ++x) {
					const size_t at = size_t(y * 3 + x);
					const size_t ids[2][3] = {{at + 3, at + 1, at}, {at + 1, at + 3, at + 4}};
					for (const auto& id : ids) {
						const Vec2 a{t.points[id[0]].x, t.points[id[0]].y}, b{t.points[id[1]].x, t.points[id[1]].y}, c{t.points[id[2]].x, t.points[id[2]].y};
						const Vec2 ab{b.x - a.x, b.y - a.y}, ac{c.x - a.x, c.y - a.y}, ap{p.x - a.x, p.y - a.y};
						const float det = cross2(ab, ac);
						if (std::fabs(det) < 0.000001f) continue;
						const float u = cross2(ap, ac) / det, v = cross2(ab, ap) / det;
						if (u < -0.000001f || v < -0.000001f || u + v > 1.000001f) continue;
						const std::array<float, 4> found = seaPlane(t.points[id[0]], t.points[id[1]], t.points[id[2]], t.coefficient);
						const float h = found[0] * p.x + found[1] * p.y + found[2];
						if (h > height) {
							height = h;
							best = found;
						}
					}
				}
		}
	return best;
}

float Sea::ceiling(Vec2 p, float radius) const {
	const float none = -std::numeric_limits<float>::infinity();
	const auto it = tiles_.find({int(std::floor(p.x / 2.0f)), int(std::floor(p.y / 2.0f))});
	if (it == tiles_.end()) return none;
	// The whole footprint after the widest wave displacement: every enclosed
	// tile's lowest vertex less its vertical wave drop.
	const float reach = radius + it->second.reach;
	const int x0 = int(std::floor((p.x - reach) / 2.0f)), x1 = int(std::floor((p.x + reach) / 2.0f));
	const int y0 = int(std::floor((p.y - reach) / 2.0f)), y1 = int(std::floor((p.y + reach) / 2.0f));
	float low = std::numeric_limits<float>::infinity();
	for (int y = y0; y <= y1; ++y)
		for (int x = x0; x <= x1; ++x) {
			const auto other = tiles_.find({x, y});
			if (other == tiles_.end() || other->second.owner != it->second.owner) return none;
			low = std::min(low, other->second.low);
		}
	return low;
}

Sea Sea::of(const Terrain& terrain, const std::string& biome) {
	Sea out;
	if (biome == "cave" || biome == "unknown") return out;
	const int w = terrain.sectorsX * Terrain::SECTOR;
	for (const TerrainSector& sector : terrain.sectors) {
		const MeshArrays& a = sector.water;
		if (a.material.size() != a.positions.size()) continue;
		for (size_t first = 0; first + 9 <= a.positions.size(); first += 9) {
			const int m = a.material[first + 4] % 64;
			bool same = true;
			for (size_t i = 0; i < 9 && same; ++i) same = a.material[first + i] % 64 == m;
			if (!same || m >= int(terrain.materials.size()) || terrain.materials[size_t(m)].selfIllum > 0.0f) continue;
			const int tx = int(std::lround(a.positions[first].x / 2.0f)), ty = int(std::lround(a.positions[first].y / 2.0f));
			const size_t cell = size_t(ty * 2) * w + size_t(tx * 2);
			if (tx < 0 || ty < 0 || cell >= terrain.liquidGround.size() || terrain.liquidGround[cell] != 6) continue;
			if (!water::seaMaterial(terrain.prefix, m)) continue;
			out.add(tx, ty, &a.positions[first], m, terrain.materials[size_t(m)]);
		}
	}
	return out;
}

Land seaSurface(const Sea& sea, const grass::Field& field, const grass::ColourAt& colour, Vec2 p) {
	Land out;
	const std::array<float, 4> plane = sea.sample(p);
	if (plane[3] <= 0.0f) return out;
	const Terrain& t = field.terrain();
	const int w = t.sectorsX * Terrain::SECTOR;
	if (p.x < 0 || p.y < 0 || p.x >= float(w) || p.y >= float(t.sectorsY * Terrain::SECTOR)) return out;
	const grass::Surface s = field.sample(p.x, p.y);
	if (!s.valid || std::fabs(s.normal.z) < 0.90f || t.heightAt(p.x, p.y) > s.height + 0.08f) return out;
	out.type = t.ground.empty() ? 0 : t.ground[size_t(int(p.y)) * w + int(p.x)];
	static const int decorated[] = {0, 1, 2, 3, 4, 5, 9, 11, 12};
	if (!in(out.type, decorated)) return out;
	out.colour = colour ? colour(s.atlas, s.uv) : std::array<float, 4>{};
	out.depth = plane[0] * p.x + plane[1] * p.y + plane[2] - s.height;
	if (out.colour[3] < 0.5f || out.depth < 0.12f) return out;
	out.valid = true;
	out.height = s.height;
	out.normal = s.normal;
	return out;
}

void seaRecords(uint32_t seed, const Sea& sea, int kx, int ky, const DryAt& seaAt, const Blocked& blocked, std::vector<Record>& out) {
	if (!sea.has(kx, ky)) return;
	const Vec2 origin{float(kx) * Chunk, float(ky) * Chunk};
	Rng rng{hash4(seed, SeaStream, kx, ky) | 1u};
	static const float plantHeight[3] = {0.70f, 1.40f, 0.13f};
	static const Vec2 offsets[4] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
	for (int y = 0; y < Lattice; ++y)
		for (int x = 0; x < Lattice; ++x) {
			const Vec2 p{origin.x + (float(x) + rng.range(0.15f, 0.85f)) * Spacing, origin.y + (float(y) + rng.range(0.15f, 0.85f)) * Spacing};
			float rolls[3];
			for (float& r : rolls) r = rng.unit();
			const float angle = rng.unit() * Tau, scale = rng.range(0.80f, 1.15f), s = rng.unit();
			const Land hit = seaAt(p);
			if (!hit.valid) continue;
			const float d = hit.depth, patchValue = 0.25f + 0.75f * patch(seed, p).x;
			const float density[3] = {smooth(0.4f, 0.7f, d) * (1.0f - smooth(2.5f, 3.5f, d)) * 0.85f * patchValue,
				smooth(1.5f, 2.0f, d) * (1.0f - smooth(5.5f, 6.5f, d)) * 0.18f * patchValue, (1.0f - smooth(1.0f, 2.0f, d)) * 0.08f};
			for (int i = 0; i < 3; ++i) {
				if (rolls[i] >= density[i]) continue;
				const int kind = Seagrass + i;
				const float radius = Radii[kind] * scale;
				// Size plants below the worst-wave surface.
				const float fitted = std::min(scale, (sea.ceiling(p, radius + 0.04f) - hit.height - 0.03f) / plantHeight[i]);
				if (!(fitted >= 0.25f)) continue;
				bool clear = true;
				for (const Vec2& o : offsets) {
					const Land edge = seaAt({p.x + o.x * radius, p.y + o.y * radius});
					if (!edge.valid || std::fabs(edge.height - hit.height) > 0.12f) {
						clear = false;
						break;
					}
					if (kind == SeaShell) {
						const float plane = hit.height - (hit.normal.x * o.x + hit.normal.y * o.y) * radius / hit.normal.z;
						if (std::fabs(edge.height - plane) > 0.025f) {
							clear = false;
							break;
						}
					}
				}
				if (!clear || (blocked && blocked(p, hit.height - 0.025f, hit.height + BankHeight))) continue;
				Record r;
				r.kind = kind;
				r.p = p;
				r.height = hit.height;
				r.normal = hit.normal;
				r.colour = hit.colour;
				r.angle = angle;
				r.scale = fitted;
				r.seed = s;
				out.push_back(r);
			}
		}
}

namespace {
float latticeHash(int i, int j, int k) {
	uint32_t h = uint32_t(i) * 73856093u ^ uint32_t(j) * 19349663u ^ uint32_t(k) * 83492791u;
	h = (h ^ (h >> 13)) * 0x5bd1e995u;
	return float((h ^ (h >> 15)) & 0xffffu) / 65535.0f;
}
// Trilinear lattice noise in [0, 1] on a unit direction scaled by s.
float latticeNoise(V q, float s, int salt) {
	const float fx = q.x * s + 7.0f, fy = q.y * s + 7.0f, fz = q.z * s + 7.0f;
	const int ix = int(std::floor(fx)), iy = int(std::floor(fy)), iz = int(std::floor(fz));
	const float u = fx - float(ix), v = fy - float(iy), w = fz - float(iz);
	float acc = 0.0f;
	for (int c = 0; c < 8; ++c) {
		const int dx = c & 1, dy = (c >> 1) & 1, dz = c >> 2;
		acc += latticeHash(ix + dx + salt * 31, iy + dy, iz + dz) * (dx ? u : 1.0f - u) * (dy ? v : 1.0f - v) * (dz ? w : 1.0f - w);
	}
	return acc;
}

PebbleModel makePebble(int variant, int splits) {
	// Blender's primitive_ico_sphere_add(subdivisions=3): the icosahedron split twice.
	const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
	std::vector<V> points = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
		{0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
	for (V& p : points) p = normalized(p);
	std::vector<std::array<uint32_t, 3>> faces = {{0, 11, 5}, {0, 5, 1}, {0, 1, 7}, {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
		{11, 10, 2}, {10, 7, 6}, {7, 1, 8}, {3, 9, 4}, {3, 4, 2}, {3, 2, 6}, {3, 6, 8}, {3, 8, 9}, {4, 9, 5}, {2, 4, 11},
		{6, 2, 10}, {8, 6, 7}, {9, 8, 1}};
	for (int pass = 0; pass < splits; ++pass) {
		std::map<std::pair<uint32_t, uint32_t>, uint32_t> middle;
		auto mid = [&](uint32_t a, uint32_t b) {
			const std::pair<uint32_t, uint32_t> key{std::min(a, b), std::max(a, b)};
			const auto it = middle.find(key);
			if (it != middle.end()) return it->second;
			points.push_back(normalized(points[a] + points[b]));
			return middle[key] = uint32_t(points.size() - 1);
		};
		std::vector<std::array<uint32_t, 3>> split;
		for (const auto& f : faces) {
			const uint32_t ab = mid(f[0], f[1]), bc = mid(f[1], f[2]), ca = mid(f[2], f[0]);
			split.push_back({f[0], ab, ca});
			split.push_back({f[1], bc, ab});
			split.push_back({f[2], ca, bc});
			split.push_back({ab, bc, ca});
		}
		faces.swap(split);
	}
	// The script's erosion in Blender space (x, y, z up), exported as (x, z, -y).
	static constexpr float Axes[4][3] = {{0.100f, 0.073f, 0.047f}, {0.084f, 0.075f, 0.042f}, {0.111f, 0.064f, 0.047f}, {0.092f, 0.080f, 0.052f}};
	const float* ax = Axes[variant];
	PebbleModel out;
	for (const V& q : points) {
		// q is (x, y up, z) on the unit sphere: Blender's (x, y, z) = (q.x, -q.z, q.y).
		const float x = q.x, y = -q.z, z = q.y;
		const float theta = std::atan2(y, x);
		const float radius = 1.0f + 0.055f * std::sin(theta * 3.0f + float(variant) * 1.7f) * (1.0f - z * z) + 0.025f * x * z;
		const float bx = x * ax[0] * radius + 0.007f * z * z, by = y * ax[1] * radius + 0.006f * x * z;
		const float bz = z * ax[2] + 0.024f + 0.004f * x - 0.003f * y * x;
		out.positions.push_back({bx, bz, -by});
		out.shade.push_back(0.9f + 0.13f * latticeNoise(q, 2.5f, variant) + 0.07f * latticeNoise(q, 6.0f, variant + 4));
	}
	out.normals.assign(out.positions.size(), {0, 0, 0});
	for (const auto& f : faces) {
		const Vec3 p[3] = {out.positions[f[0]], out.positions[f[1]], out.positions[f[2]]};
		V n = normalized(cross(V{p[1].x - p[0].x, p[1].y - p[0].y, p[1].z - p[0].z}, V{p[2].x - p[0].x, p[2].y - p[0].y, p[2].z - p[0].z}));
		// Outward: away from the stone's middle (0, 0.024, 0).
		const V centre{(p[0].x + p[1].x + p[2].x) / 3.0f, (p[0].y + p[1].y + p[2].y) / 3.0f - 0.024f, (p[0].z + p[1].z + p[2].z) / 3.0f};
		const bool inward = n.x * centre.x + n.y * centre.y + n.z * centre.z < 0.0f;
		if (inward) n = n * -1.0f;
		for (int c = 0; c < 3; ++c) {
			const Vec3& a = p[c];
			const Vec3& b = p[(c + 1) % 3];
			const Vec3& d = p[(c + 2) % 3];
			const V u = normalized(V{b.x - a.x, b.y - a.y, b.z - a.z}), w = normalized(V{d.x - a.x, d.y - a.y, d.z - a.z});
			const float angle = std::acos(std::clamp(u.x * w.x + u.y * w.y + u.z * w.z, -1.0f, 1.0f));
			Vec3& acc = out.normals[f[c]];
			acc = {acc.x + n.x * angle, acc.y + n.y * angle, acc.z + n.z * angle};
		}
		// One consistent outward winding (the remake's export flips Blender's to Godot's).
		if (inward) out.indices.insert(out.indices.end(), {f[0], f[2], f[1]});
		else out.indices.insert(out.indices.end(), {f[0], f[1], f[2]});
	}
	for (Vec3& n : out.normals) {
		const V u = normalized(V{n.x, n.y, n.z});
		n = {u.x, u.y, u.z};
	}
	return out;
}
}  // namespace

const PebbleModel& pebbleModel(int variant) {
	static const std::array<PebbleModel, 4> Models = {makePebble(0, 2), makePebble(1, 2), makePebble(2, 2), makePebble(3, 2)};
	return Models[size_t(std::clamp(variant, 0, 3))];
}

const PebbleModel& pebbleFarModel(int variant) {
	static const std::array<PebbleModel, 4> Models = {makePebble(0, 1), makePebble(1, 1), makePebble(2, 1), makePebble(3, 1)};
	return Models[size_t(std::clamp(variant, 0, 3))];
}

Mesh build(const std::vector<Record>& records) {
	Mesh m;
	for (const Record& r : records) {
		Builder b{m};
		b.root = {r.p.x, r.height + 0.008f, -r.p.y};
		b.rootEI = {r.p.x, r.p.y, r.height + 0.008f};
		b.seed = r.seed;
		b.transform = basis(r.angle, r.scale);
		if ((litter(r.kind) && r.kind != Fern) || r.kind == SeaShell) {
			V n{r.normal.x, r.normal.z, -r.normal.y};  // EI -> Godot
			if (n.y < 0) n = -n;
			b.transform = tilt(n) * b.transform;
		}
		const C c{r.colour[0], r.colour[1], r.colour[2]};
		b.mobile = (r.kind == Flower || r.kind == Dry || r.kind == Reed || r.kind == Cattail || r.kind == Seagrass || r.kind == Kelp || r.kind == Fern) ? 1.0f : 0.0f;
		switch (r.kind) {
		case Flower: {
			// Green stem and a small five-petal head, two patch colours.
			const V top{0.04f, 0.49f, 0.02f};
			b.ribbon({}, top, 0.009f, c * C{0.9f, 1.12f, 0.82f});
			b.leaf({0, 0.16f, 0}, 0.17f, 0.03f, 0.8f, c);
			b.leaf({0.02f, 0.28f, 0}, 0.14f, 0.025f, 2.4f, c);
			const C petal = r.flower < 0.5f ? C{0.78f, 0.70f, 0.36f} : C{0.69f, 0.61f, 0.77f};
			for (int i = 0; i < 5; ++i) {
				const float a = float(i) * Tau / 5.0f;
				b.triangle(top, top + turn(a, {-0.035f, 0.012f, 0.07f}), top + turn(a, {0.035f, 0.012f, 0.07f}), petal);
			}
			break;
		}
		case Dry:
			b.tuft(r.deadCity ? C{0.56f, 0.50f, 0.32f} : (!r.snow ? mix(c, {0.55f, 0.46f, 0.28f}, 0.55f) : C{0.70f, 0.65f, 0.48f}), r.snow);
			break;
		case Leaf: {
			const C autumn = !r.cold ? C{0.40f, 0.29f, 0.14f} : C{0.28f, 0.24f, 0.19f};
			b.leaf({0, 0.01f, 0}, 0.22f, 0.07f, 0.0f, r.deadCity ? C{0.66f, 0.53f, 0.20f} : mix(c, autumn, 0.7f));
			break;
		}
		case Needles: {
			const C tint = mix(mix(c, {0.23f, 0.22f, 0.13f}, 0.65f), {0.65f, 0.67f, 0.65f}, r.snow ? 0.45f : 0.0f);
			for (int i = 0; i < 5; ++i) b.ribbon({-0.07f + float(i) * 0.028f, 0.018f, -0.10f}, {-0.02f + float(i) * 0.024f, 0.022f, 0.11f}, 0.005f, tint);
			break;
		}
		case Twig: {
			const C bark = mix(c, {0.26f, 0.21f, 0.15f}, 0.7f);
			b.ribbon({-0.28f, 0.025f, 0}, {0.28f, 0.05f, 0.05f}, 0.025f, bark);
			b.ribbon({0, 0.04f, 0.025f}, {0.16f, 0.06f, -0.17f}, 0.015f, bark * 0.9f);
			break;
		}
		case Stone:
			b.pebble(mix({0.93f, 0.94f, 0.94f}, c, 0.16f) * (0.88f + r.seed * 0.22f));
			break;
		case Bush: {
			const C bark = mix(c, {0.30f, 0.24f, 0.15f}, 0.55f);
			for (int i = 0; i < 4; ++i) {
				const V dir{std::sin(float(i) * 2.4f), 0, std::cos(float(i) * 2.4f)};
				b.bent({}, V{0, 0.25f, 0} + dir * 0.15f, V{0, 0.55f, 0} + dir * 0.3f, 0.018f, 0.008f, bark, bark);
			}
			break;
		}
		case Reed:
		case Cattail:
			b.reed(mix(c, {0.28f, 0.34f, 0.13f}, 0.65f), r.kind == Cattail);
			break;
		case Wrack: {
			const C kelp = mix(c, {0.22f, 0.25f, 0.10f}, 0.80f);
			for (int i = 0; i < 4; ++i) {
				const float a = float(i) * 1.9f + r.seed;
				b.bent({0, 0.008f, 0}, turn(a, {0.02f, 0.035f, 0.10f}), turn(a, {0.05f, 0.012f, 0.23f}), 0.025f, 0.032f, kelp * 0.9f, kelp);
			}
			break;
		}
		case Shell:
		case SeaShell:
			b.shell(mix(c, {0.76f, 0.70f, 0.55f}, 0.65f));
			break;
		case Seagrass:
		case Kelp:
			b.seaGrass(mix(c, {0.16f, 0.30f, 0.19f}, 0.80f), r.kind == Kelp);
			break;
		default:
			if (r.kind >= RegionFirst && r.kind < RegionEnd) b.region(r.kind, c);
			break;
		}
	}
	return m;
}

ContactMesh contacts(const std::vector<Record>& records, const HeightAt& land) {
	ContactMesh m;
	for (const Record& r : records) {
		if (r.kind != Stone) continue;
		const float radius = ContactRadius * r.scale;
		const float centre = land ? land(r.p) : r.height;
		if (!std::isfinite(centre)) continue;
		const uint32_t first = uint32_t(m.positions.size());
		m.positions.push_back({r.p.x, r.p.y, centre + ContactLift});
		m.uv.push_back({0, 0});
		m.seeds.push_back(r.seed);
		bool lost = false;
		for (int ring = 1; ring <= ContactRings && !lost; ++ring) {
			const float t = float(ring) / float(ContactRings);
			for (int i = 0; i < ContactSectors; ++i) {
				const float a = float(i) * Tau / float(ContactSectors);
				const Vec2 uv{std::cos(a) * t, std::sin(a) * t};
				const Vec2 q{r.p.x + uv.x * radius, r.p.y + uv.y * radius};
				const float z = land ? land(q) : r.height;
				if (!std::isfinite(z)) {
					lost = true;
					break;
				}
				m.positions.push_back({q.x, q.y, z + ContactLift});
				m.uv.push_back(uv);
				m.seeds.push_back(r.seed);
			}
		}
		if (lost) {
			m.positions.resize(first);
			m.uv.resize(first);
			m.seeds.resize(first);
			continue;
		}
		const uint32_t n = ContactSectors;
		for (uint32_t i = 0; i < n; ++i) {
			const uint32_t j = (i + 1) % n;
			m.indices.insert(m.indices.end(), {first, first + 1 + i, first + 1 + j});
			for (uint32_t ring = 1; ring < ContactRings; ++ring) {
				const uint32_t in0 = first + 1 + (ring - 1) * n + i, in1 = first + 1 + (ring - 1) * n + j;
				const uint32_t out0 = in0 + n, out1 = in1 + n;
				m.indices.insert(m.indices.end(), {in0, out0, out1, in0, out1, in1});
			}
		}
		++m.discs;
	}
	return m;
}

// ------------------------------------------------------------ mounds ---
namespace mounds {
namespace {
float cross2(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
float segmentDistance2(Vec2 p, Vec2 a, Vec2 b) {
	const Vec2 ab{b.x - a.x, b.y - a.y}, ap{p.x - a.x, p.y - a.y};
	const float l = ab.x * ab.x + ab.y * ab.y;
	const float t = l > 0.0f ? std::clamp((ap.x * ab.x + ap.y * ab.y) / l, 0.0f, 1.0f) : 0.0f;
	const float dx = ap.x - ab.x * t, dy = ap.y - ab.y * t;
	return dx * dx + dy * dy;
}
bool touches(Vec2 p, float radius, Vec2 a, Vec2 b, Vec2 c) {
	const float d0 = cross2({b.x - a.x, b.y - a.y}, {p.x - a.x, p.y - a.y}), d1 = cross2({c.x - b.x, c.y - b.y}, {p.x - b.x, p.y - b.y}),
				d2 = cross2({a.x - c.x, a.y - c.y}, {p.x - c.x, p.y - c.y});
	if ((d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0)) return true;
	const float r2 = radius * radius;
	return segmentDistance2(p, a, b) <= r2 || segmentDistance2(p, b, c) <= r2 || segmentDistance2(p, c, a) <= r2;
}
Vec3 gridPoint(const transitions::LandGrid& g, int x, int y) {
	const size_t at = size_t(y) * g.gridW() + x;
	return {g.xy[at].x, g.xy[at].y, g.heights[at]};
}
}  // namespace

bool snowBiome(std::string_view biome) {
	return biome == "ingos" || biome == "cave";
}

std::vector<uint8_t> kinds(const transitions::LandGrid& grid, const std::vector<int32_t>& tileTypes, std::string_view biome) {
	std::vector<uint8_t> out(grid.codes.size(), None);
	if (!snowBiome(biome)) return out;
	for (size_t i = 0; i < grid.codes.size(); ++i) {
		const int code = grid.codes[i] & 0x3fff;
		const int type = code < int(tileTypes.size()) ? tileTypes[size_t(code)] : -1;
		if (type == 9 || type == 12) out[i] = Snow;
	}
	return out;
}

int kindAt(const transitions::LandGrid& grid, const std::vector<uint8_t>& kinds, int cx, int cy) {
	if (cx < 0 || cy < 0 || cx >= grid.width * 2 || cy >= grid.height * 2) return None;
	const size_t at = size_t(cy / 2) * grid.width + size_t(cx / 2);
	return at < kinds.size() ? kinds[at] : None;
}

std::vector<Triangle> footprint(const transitions::LandGrid& grid, const std::vector<uint8_t>& kinds, Vec2 p, float radius,
		const WaterAt& water, const BoxBlocked& blocked) {
	// The full circular envelope, including the authored cell jitter.
	const int x0 = int(std::floor(p.x - radius - 1.0f)), y0 = int(std::floor(p.y - radius - 1.0f));
	const int x1 = int(std::ceil(p.x + radius + 1.0f)), y1 = int(std::ceil(p.y + radius + 1.0f));
	if (x0 < 0 || y0 < 0 || x1 >= grid.width * 2 || y1 >= grid.height * 2 || grid.xy.empty()) return {};
	std::vector<Triangle> out;
	float low = std::numeric_limits<float>::infinity(), high = -low;
	for (int y = y0; y <= y1; ++y)
		for (int x = x0; x <= x1; ++x)
			for (int side = 0; side < 2; ++side) {
				Triangle t;
				t.cx = x;
				t.cy = y;
				t.side = side;
				t.grid = side == 0 ? std::array<std::array<int, 2>, 3>{{{x, y + 1}, {x + 1, y}, {x, y}}}
								   : std::array<std::array<int, 2>, 3>{{{x + 1, y}, {x, y + 1}, {x + 1, y + 1}}};
				for (int k = 0; k < 3; ++k) t.vertices[size_t(k)] = gridPoint(grid, t.grid[size_t(k)][0], t.grid[size_t(k)][1]);
				const Vec3 &a = t.vertices[0], &b = t.vertices[1], &c = t.vertices[2];
				if (!touches(p, radius, {a.x, a.y}, {b.x, b.y}, {c.x, c.y})) continue;
				// Reject folded or steep source triangles instead of the wrong layer.
				const Vec3 u{c.x - a.x, c.y - a.y, c.z - a.z}, v{b.x - a.x, b.y - a.y, b.z - a.z};
				const Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
				const float l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
				if (!(l > 0.0f) || n.z / l < 0.90f || kindAt(grid, kinds, x, y) != Snow) return {};
				for (const Vec3& q : t.vertices) {
					low = std::min(low, q.z);
					high = std::max(high, q.z);
				}
				out.push_back(t);
			}
	if (out.empty() || high - low > 0.65f) return {};
	for (int y = int(std::floor(p.y - radius)); y <= int(std::floor(p.y + radius)); ++y)
		for (int x = int(std::floor(p.x - radius)); x <= int(std::floor(p.x + radius)); ++x)
			if (water && water(x, y) > low - 0.06f) return {};
	if (blocked && blocked(p, low - 0.04f, high + 0.61f, radius)) return {};
	return out;
}

float rise(Vec2 delta, float radius, float height, float phase) {
	const float a = std::atan2(delta.y, delta.x);
	const float wobble = 1.0f + 0.11f * std::sin(2.0f * a + phase) + 0.06f * std::sin(3.0f * a - phase);
	const float r = std::hypot(delta.x, delta.y) / (radius * wobble);
	const float fall = std::max(0.0f, 1.0f - r * r);
	return height * fall * fall * (1.0f + 0.22f * r * std::cos(a) + 0.10f * r * r * std::sin(2.0f * a - phase));
}

std::vector<Mound> records(uint32_t seed, bool cave, int kx, int ky, const transitions::LandGrid& grid, const std::vector<uint8_t>& kinds,
		const WaterAt& water, const BoxBlocked& blocked) {
	std::vector<Mound> out;
	if (std::find_if(kinds.begin(), kinds.end(), [](uint8_t k) { return k != None; }) == kinds.end()) return out;
	Rng rng{hash4(seed, cave ? CaveMoundStream : MoundStream, kx, ky) | 1u};
	// Cave snow lies in narrow pockets: a metre lattice at 0.04 a candidate.
	for (int i = 0; i < (cave ? 64 : 4); ++i) {
		const float rx = rng.range(-0.45f, 0.45f), ry = rng.range(-0.45f, 0.45f);
		Vec2 p{float(kx) * Chunk + 2.0f + float(i % 2) * 4.0f + rx, float(ky) * Chunk + 2.0f + float(i / 2) * 4.0f + ry};
		if (cave) p = {float(kx) * Chunk + float(i % 8) + 0.5f + rx * 0.4f, float(ky) * Chunk + float(i / 8) + 0.5f + ry * 0.4f};
		const float sizeRoll = rng.unit(), heightRoll = rng.unit(), phase = rng.unit() * Tau, chance = rng.unit();
		const int kind = kindAt(grid, kinds, int(std::floor(p.x)), int(std::floor(p.y)));
		if (kind != Snow || chance > (cave ? 0.04f : 0.60f)) continue;
		Mound m;
		m.p = p;
		m.radius = 0.55f + 0.35f * sizeRoll;
		m.height = 0.14f + 0.09f * heightRoll;
		m.phase = phase;
		m.triangles = footprint(grid, kinds, p, m.radius * 1.17f + 0.10f, water, blocked);
		if (m.triangles.empty()) continue;
		out.push_back(std::move(m));
		if (int(out.size()) == MaxMounds) break;
	}
	return out;
}

MoundMesh build(const std::vector<Mound>& placed, const transitions::LandGrid& grid, const TileArtAt& art) {
	MoundMesh out;
	MeshArrays& a = out.arrays;
	const int gw = grid.gridW();
	for (const Mound& m : placed) {
		const size_t first = a.positions.size(), firstIndex = a.indices.size();
		for (const Triangle& t : m.triangles) {
			const int tx = t.cx / 2, ty = t.cy / 2;
			TileArt tile;
			if (!art || !art(tx, ty, tile)) continue;
			// The lattice's points and rises, shared by the sub-triangles.
			const int n = Subdiv;
			auto slot = [n](int x, int y) { return size_t(y * (n + 1) + x); };
			std::vector<Vec3> samples(size_t((n + 1) * (n + 1)));
			std::vector<float> rises(samples.size(), 0.0f);
			std::vector<int32_t> ids(samples.size(), -1);
			for (int y = 0; y <= n; ++y)
				for (int x = 0; x <= n - y; ++x) {
					const float w0 = 1.0f - float(x + y) / float(n), w1 = float(x) / float(n), w2 = float(y) / float(n);
					const Vec3 &p0 = t.vertices[0], &p1 = t.vertices[1], &p2 = t.vertices[2];
					const Vec3 q{p0.x * w0 + p1.x * w1 + p2.x * w2, p0.y * w0 + p1.y * w1 + p2.y * w2, p0.z * w0 + p1.z * w1 + p2.z * w2};
					samples[slot(x, y)] = q;
					rises[slot(x, y)] = rise({q.x - m.p.x, q.y - m.p.y}, m.radius, m.height, m.phase);
				}
			auto vertex = [&](int x, int y) -> uint32_t {
				int32_t& id = ids[slot(x, y)];
				if (id >= 0) return uint32_t(id);
				id = int32_t(a.positions.size());
				const float w[3] = {1.0f - float(x + y) / float(n), float(x) / float(n), float(y) / float(n)};
				Vec2 uv{0, 0};
				Color colour{0, 0, 0, 0};
				Vec3 land{0, 0, 0};
				for (int k = 0; k < 3; ++k) {
					const int lx = t.grid[size_t(k)][0] - tx * 2, ly = t.grid[size_t(k)][1] - ty * 2;
					const size_t at = size_t(ly * 3 + lx);
					uv = {uv.x + tile.uv[at].x * w[k], uv.y + tile.uv[at].y * w[k]};
					const Color& c = tile.colours[at];
					colour = {colour.r + c.r * w[k], colour.g + c.g * w[k], colour.b + c.b * w[k], colour.a + c.a * w[k]};
					if (!grid.normals.empty()) {
						const Vec3& gn = grid.normals[size_t(t.grid[size_t(k)][1]) * gw + t.grid[size_t(k)][0]];
						land = {land.x + gn.x * w[k], land.y + gn.y * w[k], land.z + gn.z * w[k]};
					}
				}
				float l = std::sqrt(land.x * land.x + land.y * land.y + land.z * land.z);
				land = l > 0.1f ? Vec3{land.x / l, land.y / l, land.z / l} : Vec3{0, 0, 1};
				// The dome's slope over the land's, eased in over the first 0.035 m.
				const Vec3& q = samples[slot(x, y)];
				const float r = rises[slot(x, y)], e = 0.01f;
				const float gx = (rise({q.x + e - m.p.x, q.y - m.p.y}, m.radius, m.height, m.phase) - rise({q.x - e - m.p.x, q.y - m.p.y}, m.radius, m.height, m.phase)) / (2 * e);
				const float gy = (rise({q.x - m.p.x, q.y + e - m.p.y}, m.radius, m.height, m.phase) - rise({q.x - m.p.x, q.y - e - m.p.y}, m.radius, m.height, m.phase)) / (2 * e);
				const float lz = std::max(land.z, 0.1f);
				Vec3 shaped{-(gx - land.x / lz), -(gy - land.y / lz), 1.0f};
				l = std::sqrt(shaped.x * shaped.x + shaped.y * shaped.y + 1.0f);
				shaped = {shaped.x / l, shaped.y / l, shaped.z / l};
				const float s = smooth(0.0f, 0.035f, r);
				Vec3 normal{land.x + (shaped.x - land.x) * s, land.y + (shaped.y - land.y) * s, land.z + (shaped.z - land.z) * s};
				l = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
				a.positions.push_back({q.x, q.y, q.z + r - 0.005f});
				a.normals.push_back({normal.x / l, normal.y / l, normal.z / l});
				a.uv.push_back(uv);
				a.atlas.push_back(uint16_t(tile.atlas));
				a.colors.push_back(colour);
				out.tiles.push_back({float(tx), float(ty)});
				out.rises.push_back(r);
				return uint32_t(id);
			};
			for (int y = 0; y < n; ++y)
				for (int x = 0; x < n - y; ++x) {
					const int cells[2][3][2] = {{{x, y}, {x + 1, y}, {x, y + 1}}, {{x + 1, y}, {x + 1, y + 1}, {x, y + 1}}};
					for (int k = 0; k < (x + y < n - 1 ? 2 : 1); ++k) {
						const auto& cell = cells[k];
						if (std::max({rises[slot(cell[0][0], cell[0][1])], rises[slot(cell[1][0], cell[1][1])], rises[slot(cell[2][0], cell[2][1])]}) <= 0.0001f) continue;
						for (const auto& q : cell) a.indices.push_back(vertex(q[0], q[1]));
					}
				}
		}
		if (a.positions.size() > size_t(MaxVertices)) {
			a.positions.resize(first);
			a.normals.resize(first);
			a.uv.resize(first);
			a.atlas.resize(first);
			a.colors.resize(first);
			out.tiles.resize(first);
			out.rises.resize(first);
			a.indices.resize(firstIndex);
			break;
		}
		++out.count;
	}
	return out;
}
}  // namespace mounds
}  // namespace cover
}  // namespace ei
