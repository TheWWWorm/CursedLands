#include "EIFormats_sight.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace ei {
namespace sight {

Box figBox(const Fig& f, const Vec3& c) {
	Box b;
	const size_t need = 40 + size_t(std::max(f.n, 0)) * 40;
	if (f.n < 1 || f.data.size() < need) return b;
	std::vector<float> a(size_t(f.n) * 10);
	std::memcpy(a.data(), f.data.data() + 40, a.size() * 4);
	auto v = [&a](size_t p) { return Vec3{a[p], a[p + 1], a[p + 2]}; };
	if (f.n != 8) {
		b.centre = v(0), b.min = v(3), b.max = v(6);
		b.radius = a[9];
	} else {
		auto blend3 = [&a, &c](size_t p) {
			return Vec3{fig::blend(a.data(), p, 3, c), fig::blend(a.data(), p + 1, 3, c), fig::blend(a.data(), p + 2, 3, c)};
		};
		b.centre = blend3(0), b.min = blend3(24), b.max = blend3(48);
		b.radius = fig::blend(a.data(), 72, 1, c);
	}
	b.valid = true;
	return b;
}

namespace {
// nav_grid.gd BOX_CORNERS (0 = lo, 1 = hi per axis) and FACE_NORMAL: face k
// has corner k + 1 as origin and the edges to corners k and k + 2.
constexpr int Corners[8][3] = {{1, 0, 0}, {0, 0, 0}, {0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 0, 1}, {1, 0, 0}, {0, 0, 0}};
constexpr float Normals[6][3] = {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0}, {0, -1, 0}};

struct Building {
	float bottom, top;
	int kind;
};

void rasterBox(const PartBox& box, const Quat& q, const Vec3& base, std::unordered_map<uint64_t, Building>& list,
	uint64_t (*key)(int, int)) {
	Vec3 p[8];
	for (int k = 0; k < 8; ++k) {
		const Vec3 r = rotate(q, {Corners[k][0] ? box.hi.x : box.lo.x, Corners[k][1] ? box.hi.y : box.lo.y, Corners[k][2] ? box.hi.z : box.lo.z});
		p[k] = {r.x + base.x, r.y + base.y, r.z + base.z};
	}
	for (int k = 0; k < 6; ++k) {
		const bool top = rotate(q, {Normals[k][0], Normals[k][1], Normals[k][2]}).z > 0.0f;
		const Vec3 o = p[k + 1];
		const Vec3 a{p[k].x - o.x, p[k].y - o.y, p[k].z - o.z};
		const Vec3 b{p[k + 2].x - o.x, p[k + 2].y - o.y, p[k + 2].z - o.z};
		const int na = int(std::lround(std::sqrt(a.x * a.x + a.y * a.y) * 3.0f)) + 2;
		const int nb = int(std::lround(std::sqrt(b.x * b.x + b.y * b.y) * 3.0f)) + 2;
		const Vec3 da{a.x / na, a.y / na, a.z / na}, db{b.x / nb, b.y / nb, b.z / nb};
		for (int ia = 0; ia < na; ++ia) {
			const Vec3 pa{o.x + da.x * (ia + 0.5f) + db.x * 0.5f, o.y + da.y * (ia + 0.5f) + db.y * 0.5f, o.z + da.z * (ia + 0.5f) + db.z * 0.5f};
			for (int ib = 0; ib < nb; ++ib) {
				const float px = pa.x + db.x * ib, py = pa.y + db.y * ib;
				const float h = std::max(0.0f, pa.z + db.z * ib);
				const uint64_t i = key(int(std::floor(px / Cell)), int(std::floor(py / Cell)));
				auto [it, made] = list.try_emplace(i, top ? Building{std::numeric_limits<float>::max(), h, box.kind} : Building{h, 0.0f, box.kind});
				if (made) continue;
				Building& s = it->second;
				if (top) {
					s.top = std::max(s.top, h);
					s.kind = std::min(s.kind, box.kind);
				} else {
					s.bottom = std::min(s.bottom, h);
				}
			}
		}
	}
}
}  // namespace

void Spans::addObject(const std::vector<PartBox>& parts, const Quat& rotation, const Vec3& base) {addObject(nextKey_--,parts,rotation,base);}

void Spans::addObject(int64_t nid,const std::vector<PartBox>& parts,const Quat& rotation,const Vec3& base) {
	eraseObject(nid);auto& keys=keys_[nid];
	std::unordered_map<uint64_t, Building> list;
	for (const PartBox& b : parts) {
		if (b.lo.x > b.hi.x || b.lo.y > b.hi.y || b.lo.z > b.hi.z) continue;
		rasterBox(b, rotation, base, list, &Spans::key);
	}
	for (const auto& [i, s] : list)
		if (s.bottom < s.top) {cells_[i].push_back({s.bottom, s.top, s.kind});owners_[i].push_back(nid);keys.push_back(i);}
	++objects_;
}

void Spans::eraseObject(int64_t nid){
 const auto found=keys_.find(nid);if(found==keys_.end())return;
 for(uint64_t key:found->second){auto spans=cells_.find(key);auto owners=owners_.find(key);if(spans==cells_.end()||owners==owners_.end())continue;
  const auto at=std::find(owners->second.begin(),owners->second.end(),nid);if(at==owners->second.end())continue;
  spans->second.erase(spans->second.begin()+(at-owners->second.begin()));owners->second.erase(at);
  if(spans->second.empty()){cells_.erase(spans);owners_.erase(owners);}
 }keys_.erase(found);--objects_;
}

const std::vector<Span>* Spans::at(int cx, int cy) const {
	const auto it = cells_.find(key(cx, cy));
	return it == cells_.end() ? nullptr : &it->second;
}

float Spans::ray(const Vec3& a, const Vec3& b) const {
	const float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
	const float d = std::sqrt(dx * dx + dy * dy + dz * dz) / Cell;
	if (d == 0.0f || cells_.empty()) return 1.0f;
	const int n = int(std::lround(d));
	float f = 1.0f;
	for (int k = 1; k <= n; ++k) {
		const float x = a.x + dx / d * k, y = a.y + dy / d * k, h = a.z + dz / d * k;
		const std::vector<Span>* spans = at(int(std::floor(x / Cell)), int(std::floor(y / Cell)));
		if (!spans) continue;
		for (const Span& s : *spans) {
			if (h <= s.top && s.bottom <= h) {
				f *= s.kind == KindCrown ? 0.99f : 0.0f;
				if (f < 0.0001f) return 0.0001f;
			}
		}
	}
	return f;
}

}  // namespace sight
}  // namespace ei
