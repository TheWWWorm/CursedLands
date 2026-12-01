#pragma once

// The AI's sight ray through object spans (game/nav_grid.gd NavGrid.ray and
// the object footprints of _footprint_of / _raster_box). The port keeps
// Unreal's collision traces for the ground and solid scenery; this covers what
// those cannot: objects with tree crowns, whose crowns let sight through at
// 0.99 a half-metre step while the column round the trunk blocks it.

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "EIFormats.h"

namespace ei {
namespace sight {

constexpr float Cell = 0.5f;  // NavGrid.CELL
// Part kinds (part flags >> 3 & 7): 0 ordinary, 2 "CROWN*" (flags 0x95).
constexpr int KindSolid = 0, KindCrown = 2;

// FigureGeometry.from_figure: a part's box at a complexion (the .fig's
// centre / min / max, blended over the 8 morph variants; read as stored with
// fewer); `valid` false for a figure without them.
struct Box {
	Vec3 centre, min, max;
	bool valid = false;
	float radius = 0;  // authored FIG radius, independent of box extents
};
Box figBox(const Fig& f, const Vec3& complexion);

// One part of an object for its footprint: its box corners in object space
// (the part's offset + centre + min / max) and its kind.
struct PartBox {
	Vec3 lo, hi;
	int kind = KindSolid;
};

// An object's span in a cell (metres): the lowest bottom / side sample to the
// highest top-face sample, its kind the lowest of the top-face parts.
struct Span {
	float bottom = 0, top = 0;
	int kind = KindSolid;
};

class Spans {
public:
	void addObject(int64_t nid,const std::vector<PartBox>& parts,const Quat& rotation,const Vec3& base);
	void eraseObject(int64_t nid);
	// _footprint_of's spans: each part box turned by `rotation` (EI) and moved
	// to `base` (the object's origin on the ground), its six faces sampled
	// (round(3 x each horizontal edge) + 2 samples a side, at the sample
	// centres); an upward face sets its cell's top (and lowers the kind), the
	// others the bottom; the cells with bottom < top keep one span.
	void addObject(const std::vector<PartBox>& parts, const Quat& rotation, const Vec3& base);
	// NavGrid.ray over these spans alone (the ground is the caller's trace):
	// round(|b - a| / 0.5) steps of 1 / d along the segment (3D length);
	// each span of the step's cell holding the step's height multiplies the
	// result by 0.99 (a crown) or 0 (anything else); below 0.0001 it is
	// 0.0001. 1 for a = b.
	float ray(const Vec3& a, const Vec3& b) const;
	const std::vector<Span>* at(int cx, int cy) const;
	size_t cells() const { return cells_.size(); }
	size_t objects() const { return objects_; }

private:
	static uint64_t key(int cx, int cy) { return (uint64_t(uint32_t(cx)) << 32) | uint32_t(cy); }
	std::unordered_map<uint64_t, std::vector<Span>> cells_;
	std::unordered_map<uint64_t,std::vector<int64_t>> owners_;
	std::unordered_map<int64_t,std::vector<uint64_t>> keys_;
	int64_t nextKey_=-1;
	size_t objects_ = 0;
};

}  // namespace sight
}  // namespace ei
