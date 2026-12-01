// gfx_detailed_heads (ei/detailed_head.gd): the interface face names, the
// ICP similarity fit of a face onto a head, the head-box stretch and the
// face texture's UV cell.
#include "../EIFormats_heads.h"
#include "ei_test.h"

#include <cmath>

using namespace ei::heads;
using ei::Vec2;
using ei::Vec3;

namespace {
// A head-like cloud, mirror-symmetric about x = 0, in Godot space (y up,
// looking along +z): an ellipsoid with a nose and a chin.
std::vector<Vec3> headCloud() {
	std::vector<Vec3> out;
	for (int i = 0; i < 12; ++i)
		for (int j = 0; j <= 8; ++j) {
			const float th = float(i) / 12.0f * 6.2831853f, ph = float(j) / 8.0f * 3.14159265f;
			out.push_back({0.075f * std::sin(ph) * std::cos(th), 1.60f + 0.13f * std::cos(ph), 0.09f * std::sin(ph) * std::sin(th)});
		}
	for (int k = 0; k < 6; ++k) out.push_back({0.0f, 1.60f - 0.01f * float(k), 0.09f + 0.006f * float(k)});  // nose
	out.push_back({0.02f, 1.50f, 0.08f});
	out.push_back({-0.02f, 1.50f, 0.08f});
	return out;
}
Vec3 toEI(Vec3 g) { return {g.x, -g.z, g.y}; }
}  // namespace

EI_TEST_CASE(testHeadsNames, "portrait heads names and stretch") {
	FaceNames f = faceNames("UNHUMA", {0.5f, 0.3f, 0.9f}, 0, 3);
	CHECK(f.figure == "infaunhumame1face" && f.texture == "facem03");
	f = faceNames("unhufe", {0.1f, 0, 0}, 2, 12);
	CHECK(f.figure == "infaunhufeth3face" && f.texture == "facef12");
	CHECK(faceNames("unhufe", {0.9f, 0, 0}, 0, 0).figure == "infaunhufefa1face" && faceNames("unmoor", {0.5f, 0, 0}, 0, 0).empty());
	ei::FigModel model;
	CHECK(!interfaceFace(model));
	model.parts.push_back({});
	model.parts[0].hasFig = true;
	model.parts[0].fig.textureGroup = 8;
	CHECK(interfaceFace(model));
	model.parts[0].fig.textureGroup = 1;
	CHECK(!interfaceFace(model));
	// AUD-180158f: an Arena LiA commander's group-1 and group-4 faces are taken; other figures' are not.
	CHECK(interfaceFace(model, true));
	model.parts[0].fig.textureGroup = 4;
	CHECK(interfaceFace(model, true) && !interfaceFace(model, false));
	CHECK(!interfaceFace(ei::FigModel{}, true));
	// The face texture's cell: V 0.5..1 of the atlas -> 0..1.
	const Vec2 uv = faceUV({0.25f, 0.75f});
	CHECK(near(uv.x, 0.5f) && near(uv.y, 0.5f));
	CHECK(distinct({{0, 0, 0}, {0.000001f, 0, 0}, {1, 0, 0}, {0, 0, 0}}).size() == 2);
	// The stretch maps the fitted head box onto the unit's, per axis or uniformly.
	const Box fitted = bounds({{-1, -1, 0}, {1, 1, 2}}), unit = bounds({{-2, -1, 1}, {2, 1, 2}});
	const Similarity s = stretch(fitted, unit);
	const Vec3 lo = s.apply({-1, -1, 0}), hi = s.apply({1, 1, 2});
	CHECK(near(lo.x, -2) && near(lo.y, -1) && near(lo.z, 1) && near(hi.x, 2) && near(hi.y, 1) && near(hi.z, 2));
	const Similarity u = stretch(fitted, unit, true);
	CHECK(near(u.c0.x, 1.0f, 1e-3f) && near(u.c1.y, 1.0f, 1e-3f) && near(u.c2.z, 1.0f, 1e-3f));
	CHECK(stretch(fitted, Box()).c0.x == 1.0f);
	// Composition: outer after inner.
	const Similarity both = s.then(u);
	const Vec3 p = both.apply({0.3f, -0.2f, 1.1f}), q = u.apply(s.apply({0.3f, -0.2f, 1.1f}));
	CHECK(near(p.x, q.x) && near(p.y, q.y) && near(p.z, q.z));
}

EI_TEST_CASE(testHeadsFit, "portrait heads ICP fit") {
	// The face: the head scaled 5.7 x larger, looking up (+y) and pitched 5
	// degrees short of the start guess; the fit recovers the head. (Only the
	// YXZ Euler x of Horn's rotation is kept, as the remake's get_euler().x:
	// a pitch past 90 degrees would fold back to 180 - pitch.)
	const std::vector<Vec3> headG = headCloud();
	const float a = (90.0f - 5.0f - 5.0f) * 3.14159265f / 180.0f, s = 1.0f / 5.7f;
	const Vec3 o{0.0f, 0.03f, 0.01f};
	std::vector<Vec3> faceEI, headEI;
	for (const Vec3& h : headG) {
		// head = RotX(a) * s * face + o  =>  face = RotX(-a) (head - o) / s
		const Vec3 d{(h.x - o.x) / s, (h.y - o.y) / s, (h.z - o.z) / s};
		const float c = std::cos(-a), sn = std::sin(-a);
		faceEI.push_back(toEI({d.x, d.y * c - d.z * sn, d.y * sn + d.z * c}));
		headEI.push_back(toEI(h));
	}
	const Similarity f = fit(faceEI, headEI);
	float worst = 0;
	for (size_t i = 0; i < faceEI.size(); ++i) {
		const Vec3 p = f.apply(faceEI[i]);
		worst = std::max(worst, std::hypot(std::hypot(p.x - headEI[i].x, p.y - headEI[i].y), p.z - headEI[i].z));
	}
	CHECK(worst < 0.004f);
	// Uniform scale 1 / 5.7 and a pure pitch about EI x (x stays x).
	CHECK(near(f.c0.x, s, 0.002f) && near(f.c0.y, 0.0f, 1e-4f) && near(f.c0.z, 0.0f, 1e-4f));
	CHECK(near(std::hypot(f.c1.y, f.c1.z), s, 0.002f) && near(f.c1.x, 0.0f, 1e-4f));
	// Too few points: identity.
	CHECK(fit({{0, 0, 0}}, headEI).c0.x == 1.0f);
}
