#pragma once
// gfx_detailed_heads ("Portrait heads", ei/detailed_head.gd DetailedHead): a
// character with an interface face portrait wears that face model on its
// world figure in place of the race model's "hd" part and hair. The HUD face
// "infa<race model><th|me|fa><hair + 1>face" (one static part, head and hair
// in one mesh, about 5.7 x the body head, looking along Godot +Y) is fitted
// once per face model, race model and hair to the body's hd + hair at
// complexion FIT_C by iterative closest points with a similarity transform
// (scale, pitch, offset; Horn's closed form), then stretched per axis from
// the fitted head box to the unit's. Units without a face (creatures, orcs,
// most women) and any worn helmet keep the original head. The fit runs in
// Godot space (x, y up, z = -EI y) as the remake does; the results are EI.
#include "EIFormats.h"

#include <string>
#include <vector>

namespace ei {
namespace heads {
constexpr int IcpSteps = 12;
constexpr float Trim = 0.8f;  // correspondences beyond this share of the worst are dropped
const Vec3 FitComplexion{0.5f, 0.5f, 0.5f};

// face_names: the interface face figure and its 128 px texture for a race
// model (unhuma / unhufe only), complexion and hair; empty for others.
struct FaceNames {
	std::string figure, texture;
	bool empty() const { return figure.empty(); }
};
FaceNames faceNames(const std::string& raceModel, Vec3 complexion, int hair, int skin);
// The base campaign fits only its original interface heads (texture group 8). An Arena LiA commander's face
// (texture groups 1 and 4) is fitted against LiA bodies and paintings and is taken too (detailed_head.gd
// face_names, AUD-180158f).
bool interfaceFace(const FigModel& face, bool commander = false);

// A similarity transform: p -> basis * p + origin (columns c0..c2).
struct Similarity {
	Vec3 c0{1, 0, 0}, c1{0, 1, 0}, c2{0, 0, 1}, origin;
	Vec3 apply(Vec3 p) const;
	Vec3 turn(Vec3 n) const;  // the basis alone, normalized (normals)
	Similarity then(const Similarity& outer) const;  // outer after this
};
// _points: the distinct positions (snapped to 1e-5 m), first occurrence order.
std::vector<Vec3> distinct(const std::vector<Vec3>& points);
// _icp: the face points onto the head + hair points (EI space).
Similarity fit(const std::vector<Vec3>& face, const std::vector<Vec3>& head);
// attach's stretch: the fitted build's head box to this unit's, per axis
// (uniform, the cube root of the volume ratio, for the protagonist).
struct Box {
	Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
	void add(Vec3 p);
	bool valid() const { return hi.x > lo.x && hi.y > lo.y && hi.z > lo.z; }
};
Box bounds(const std::vector<Vec3>& points);
Similarity stretch(const Box& fitted, const Box& unit, bool uniform = false);
// _mesh: the face texture is the 256 px atlas cell from V 0.5: (u x 2, v x 2 - 1).
Vec2 faceUV(Vec2 uv);
}  // namespace heads
}  // namespace ei
