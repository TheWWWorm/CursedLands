#include "EIFormats_leaves.h"

#include "EIFormats_lights.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace ei::leaves {
namespace {
Vec3 add3(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub3(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 mul3(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot3(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross3(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 unit3(const Vec3& a, const Vec3& fallback) {
	const float len = std::sqrt(dot3(a, a));
	return len > 1e-6f ? mul3(a, 1.0f / len) : fallback;
}

// PCG output of a counter: the same leaves on every machine.
uint32_t hash(uint32_t v) {
	v = v * 747796405u + 2891336453u;
	const uint32_t w = ((v >> ((v >> 28) + 4)) ^ v) * 277803737u;
	return (w >> 22) ^ w;
}
struct Random {
	uint32_t state;
	float next() {  // [0, 1)
		state = hash(state);
		return float(state >> 8) * (1.0f / 16777216.0f);
	}
	Vec3 direction() {  // uniform on the sphere
		const float z = 2.0f * next() - 1.0f, a = 6.2831853f * next(), r = std::sqrt(std::max(0.0f, 1.0f - z * z));
		return {r * std::cos(a), r * std::sin(a), z};
	}
};

struct Texel {
	int x = 0, y = 0;
	const uint8_t* albedo = nullptr;
	const uint8_t* pigment = nullptr;
};
bool texelAt(const Art& art, float u, float v, Texel& out) {
	if (!art.albedo || !art.albedo->valid()) return false;
	const int w = art.albedo->width, h = art.albedo->height;
	const std::vector<uint8_t>& px = art.albedo->rgba();
	if (px.size() < size_t(w) * size_t(h) * 4) return false;
	u -= std::floor(u);
	v -= std::floor(v);
	out.x = std::min(int(u * float(w)), w - 1);
	out.y = std::min(int(v * float(h)), h - 1);
	const size_t i = (size_t(out.y) * size_t(w) + size_t(out.x)) * 4;
	out.albedo = &px[i];
	out.pigment = art.pigment && art.pigment->size() == px.size() ? &(*art.pigment)[i] : out.albedo;
	return true;
}
float luma(const uint8_t* c) { return 0.3f * float(c[0]) + 0.59f * float(c[1]) + 0.11f * float(c[2]); }
bool leafColour(const Texel& t, bool warm) {
	const float r = t.pigment[0] / 255.0f, g = t.pigment[1] / 255.0f, b = t.pigment[2] / 255.0f;
	const float high = std::max(r, g);
	if (warm) return high > 0.36f && high - b > 0.16f;
	// Leaf green: not a brown twig, and not the snow of a winter atlas (a bare tree under snow grows no leaves).
	return g >= 0.94f * r && high - b > 0.04f;
}
}  // namespace

bool leafTexel(const Art& art, float u, float v) {
	Texel t;
	if (winterAtlas(art.layout) || !texelAt(art, u, v, t) || t.albedo[3] < 128) return false;
	u -= std::floor(u);
	v -= std::floor(v);
	return lights::leafRegion(art.layout, u, v) > 0.0f && leafColour(t, art.warm);
}

uint32_t seedOf(std::string_view name) {
	uint32_t h = 2166136261u;
	for (const char c : name) h = (h ^ uint8_t(c)) * 16777619u;
	return h;
}

void add(FigMesh& into, const FigMesh& source) {
	const uint32_t base = uint32_t(into.positions.size());
	into.positions.insert(into.positions.end(), source.positions.begin(), source.positions.end());
	into.normals.insert(into.normals.end(), source.normals.begin(), source.normals.end());
	into.uv.insert(into.uv.end(), source.uv.begin(), source.uv.end());
	for (const uint32_t i : source.indices) into.indices.push_back(base + i);
}

FigMesh grow(const FigMesh& part, const Art& art, const Shape& shape, uint32_t seed) {
	FigMesh out;
	if (!art.albedo || !art.albedo->valid() || winterAtlas(art.layout) || part.positions.empty() || shape.perSquareMetre <= 0.0f || shape.length <= 0.0f) return out;
	const size_t count = std::min(part.positions.size(), part.uv.size());
	Vec3 low = part.positions[0], high = part.positions[0];
	for (const Vec3& p : part.positions) {
		low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
		high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
	}
	const Vec3 centre = mul3(add3(low, high), 0.5f);
	const Vec3 up{0, 0, 1};
	const float w = float(art.albedo->width), h = float(art.albedo->height);
	for (size_t t = 0; t + 2 < part.indices.size(); t += 3) {
		const uint32_t ia = part.indices[t], ib = part.indices[t + 1], ic = part.indices[t + 2];
		if (ia >= count || ib >= count || ic >= count) continue;
		const Vec3& a = part.positions[ia], &b = part.positions[ib], &c = part.positions[ic];
		const float area = 0.5f * std::sqrt(dot3(cross3(sub3(b, a), sub3(c, a)), cross3(sub3(b, a), sub3(c, a))));
		Random random{hash(seed ^ hash(uint32_t(t / 3) + 0x9e3779b9u))};
		const float wanted = area * shape.perSquareMetre;
		const int places = int(wanted) + (random.next() < wanted - std::floor(wanted) ? 1 : 0);
		for (int k = 0; k < places; ++k) {
			float s = random.next(), q = random.next();
			if (s + q > 1.0f) {
				s = 1.0f - s;
				q = 1.0f - q;
			}
			const float p = 1.0f - s - q;
			// Off its place, to the upper side: under its own card a leaf has the card's shade.
			Vec3 jitter = random.direction();
			jitter.z = std::fabs(jitter.z);
			const Vec3 turn = random.direction();
			const Vec3 lean = random.direction();
			const float size = 0.7f + 0.6f * random.next(), reach = random.next();
			const float u = part.uv[ia].x * p + part.uv[ib].x * s + part.uv[ic].x * q;
			const float v = part.uv[ia].y * p + part.uv[ib].y * s + part.uv[ic].y * q;
			Texel texel;
			if (!leafTexel(art, u, v) || !texelAt(art, u, v, texel)) continue;
			// The art shades its leaves itself: half of a sprite's leaf texels are its shadows and outlines. A leaf of
			// its own takes a lit colour: one of the brighter leaf texels round its place.
			{
				const int iw = art.albedo->width, ih = art.albedo->height;
				Texel found[49];
				int n = 0;
				for (int dy = -3; dy <= 3; ++dy) {
					for (int dx = -3; dx <= 3; ++dx) {
						const int x = texel.x + dx, y = texel.y + dy;
						if (x < 0 || y < 0 || x >= iw || y >= ih) continue;
						const float nu = (float(x) + 0.5f) / w, nv = (float(y) + 0.5f) / h;
						Texel beside;
						if (leafTexel(art, nu, nv) && texelAt(art, nu, nv, beside)) found[n++] = beside;
					}
				}
				std::sort(found, found + n, [](const Texel& l, const Texel& r) {
					const float a = luma(l.albedo), b = luma(r.albedo);
					return a != b ? a < b : (l.y != r.y ? l.y < r.y : l.x < r.x);
				});
				if (n > 0) texel = found[std::min(n - 1, int(float(n) * (shape.lit + (0.97f - shape.lit) * random.next())))];
			}
			const Vec3 at = add3(add3(add3(mul3(a, p), mul3(b, s)), mul3(c, q)), mul3(jitter, shape.lift * reach));
			// Out of the crown, never down: a leaf under the crown's middle still turns its upper side to the sky.
			Vec3 away = sub3(at, centre);
			away.z = std::max(away.z, 0.0f);
			const Vec3 out3 = unit3(away, up);
			// The upper side: up and out of the crown, each leaf a little its own way.
			Vec3 normal = unit3(add3(add3(mul3(out3, 0.7f), mul3(up, 0.5f)), mul3(lean, 0.8f)), up);
			// The midrib: any way round in the leaf's plane, or out of the crown and down.
			const Vec3 down = unit3(add3(mul3(Vec3{out3.x, out3.y, 0.0f}, 0.8f), Vec3{0, 0, -0.5f}), Vec3{1, 0, 0});
			Vec3 along = add3(mul3(turn, 1.0f - shape.droop), mul3(down, shape.droop));
			along = unit3(sub3(along, mul3(normal, dot3(along, normal))), unit3(cross3(normal, Vec3{1, 0, 0}), Vec3{0, 1, 0}));
			const Vec3 side = cross3(normal, along);
			const float length = shape.length * size, half = 0.5f * length * shape.width, rise = length * shape.fold;
			const Vec3 base = sub3(at, mul3(along, 0.5f * length)), tip = add3(at, mul3(along, 0.5f * length));
			// An ovate outline: widest below the middle, the sides folded up from the midrib.
			const Vec3 lower = add3(sub3(at, mul3(along, 0.22f * length)), mul3(normal, 0.9f * rise));
			const Vec3 upper = add3(add3(at, mul3(along, 0.2f * length)), mul3(normal, 0.7f * rise));
			const Vec3 left = add3(lower, mul3(side, 0.9f * half)), right = sub3(lower, mul3(side, 0.9f * half));
			const Vec3 left2 = add3(upper, mul3(side, 0.7f * half)), right2 = sub3(upper, mul3(side, 0.7f * half));
			// Shaded as a part of the crown more than as a plate of its own: a crown of plates sparkles.
			const Vec3 shade = unit3(add3(add3(mul3(normal, 0.5f), mul3(out3, 0.6f)), mul3(up, 0.5f)), up);
			const uint32_t first = uint32_t(out.positions.size());
			const Vec3 shadeLeft = unit3(add3(shade, mul3(side, 0.25f)), shade), shadeRight = unit3(sub3(shade, mul3(side, 0.25f)), shade);
			out.positions.insert(out.positions.end(), {base, left, left2, tip, right2, right});
			out.normals.insert(out.normals.end(), {shade, shadeLeft, shadeLeft, shade, shadeRight, shadeRight});
			const Vec2 pinned{(float(texel.x) + 0.5f) / w, (float(texel.y) + 0.5f) / h};
			out.uv.insert(out.uv.end(), size_t(VerticesPerLeaf), pinned);
			// Front is -(u x v) of (a, b, c): a fan round the base, turned so that the upper side is the front.
			const bool front = dot3(cross3(sub3(tip, base), sub3(left, base)), normal) < 0.0f;
			static const uint32_t fan[4][3] = {{0, 2, 1}, {0, 3, 2}, {0, 4, 3}, {0, 5, 4}};
			for (const auto& f : fan) {
				if (front) {
					out.indices.insert(out.indices.end(), {first + f[0], first + f[1], first + f[2]});
				} else {
					out.indices.insert(out.indices.end(), {first + f[0], first + f[2], first + f[1]});
				}
			}
		}
	}
	return out;
}

FigMesh thin(const FigMesh& leaves, float keep, uint32_t seed) {
	if (keep >= 1.0f) return leaves;
	FigMesh out;
	if (keep <= 0.0f) return out;
	const float scale = std::min(1.0f / std::sqrt(keep), 1.25f);
	const size_t per = size_t(VerticesPerLeaf), count = leaves.positions.size() / per;
	for (size_t k = 0; k < count; ++k) {
		if (float(hash(seed ^ hash(uint32_t(k) + 0x51ed270bu)) >> 8) * (1.0f / 16777216.0f) >= keep) continue;
		Vec3 centre{0, 0, 0};
		for (size_t i = 0; i < per; ++i) centre = add3(centre, leaves.positions[k * per + i]);
		centre = mul3(centre, 1.0f / float(per));
		const uint32_t first = uint32_t(out.positions.size());
		for (size_t i = 0; i < per; ++i) {
			out.positions.push_back(add3(centre, mul3(sub3(leaves.positions[k * per + i], centre), scale)));
			out.normals.push_back(leaves.normals[k * per + i]);
			out.uv.push_back(leaves.uv[k * per + i]);
		}
		// The leaf's own triangles, in their order (grow's fan, either way round).
		for (size_t i = 0; i < 12; ++i) out.indices.push_back(first + (leaves.indices[k * 12 + i] - uint32_t(k * per)));
	}
	return out;
}

bool growsOn(std::string_view templ) {
	std::string name(templ);
	for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
	static constexpr std::string_view Leafy[] = {"naflbu6", "naflbu9", "nafltr56", "nafltr57", "nafltr68", "nafltr69",
		"nafltr75", "nafltr76", "nafltr82"};
	for (std::string_view leafy : Leafy)
		if (name == leafy) return true;
	return false;
}

Shape shapeFor(std::string_view templ, const Shape& base) {
	Shape shape = base;
	std::string name(templ);
	for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
	if (name == "nafltr59") {  // the conifer: needles hang out of the crown and down
		shape.droop = 0.8f;
		shape.width *= 0.6f;
		shape.length *= 1.2f;
	}
	return shape;
}

uint32_t seedFor(std::string_view templ, std::string_view part) {
	std::string name(templ);
	for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
	name += '|';
	name += part;
	return seedOf(name);
}
}  // namespace ei::leaves
