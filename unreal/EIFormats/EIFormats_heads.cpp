#include "EIFormats_heads.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <tuple>

namespace ei {
namespace heads {
namespace {
constexpr float Pi = 3.14159265358979f;
Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 mul(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float dist2(Vec3 a, Vec3 b) { return dot(sub(a, b), sub(a, b)); }
// EI <-> Godot (x, z, -y).
Vec3 godot(Vec3 e) { return {e.x, e.z, -e.y}; }
Vec3 ei(Vec3 g) { return {g.x, -g.z, g.y}; }
// Basis(RIGHT, a) as a similarity with no offset.
Similarity pitch(float a, float scale = 1.0f) {
	const float c = std::cos(a), s = std::sin(a);
	Similarity r;
	r.c0 = {scale, 0, 0};
	r.c1 = {0, c * scale, s * scale};
	r.c2 = {0, -s * scale, c * scale};
	return r;
}
Box boxOf(const std::vector<Vec3>& p, const Similarity& xf) {
	Box b;
	for (const Vec3& v : p) b.add(xf.apply(v));
	return b;
}
Vec3 centre(const Box& b) { return mul(add(b.lo, b.hi), 0.5f); }
Vec3 size(const Box& b) { return sub(b.hi, b.lo); }
size_t nearest(Vec3 p, const std::vector<Vec3>& q) {
	size_t best = 0;
	float bd = INFINITY;
	for (size_t i = 0; i < q.size(); ++i) {
		const float d = dist2(p, q[i]);
		if (d < bd) {
			bd = d;
			best = i;
		}
	}
	return best;
}
// _horn: the rotation is the dominant eigenvector of Horn's 4 x 4 matrix
// (power iteration on a shifted, positive matrix), reduced to its pitch.
Similarity horn(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
	const size_t n = a.size();
	Vec3 ca, cb;
	for (size_t i = 0; i < n; ++i) {
		ca = add(ca, a[i]);
		cb = add(cb, b[i]);
	}
	ca = mul(ca, 1.0f / float(n));
	cb = mul(cb, 1.0f / float(n));
	double S[3][3] = {}, spread = 0;
	for (size_t i = 0; i < n; ++i) {
		const Vec3 p = sub(a[i], ca), q = sub(b[i], cb);
		const double pv[3] = {p.x, p.y, p.z}, qv[3] = {q.x, q.y, q.z};
		for (int r = 0; r < 3; ++r)
			for (int c = 0; c < 3; ++c) S[r][c] += pv[r] * qv[c];
		spread += dot(p, p);
	}
	const double sxx = S[0][0], sxy = S[0][1], sxz = S[0][2], syx = S[1][0], syy = S[1][1], syz = S[1][2], szx = S[2][0], szy = S[2][1], szz = S[2][2];
	double m[4][4] = {{sxx + syy + szz, syz - szy, szx - sxz, sxy - syx}, {syz - szy, sxx - syy - szz, sxy + syx, szx + sxz},
		{szx - sxz, sxy + syx, -sxx + syy - szz, syz + szy}, {sxy - syx, szx + sxz, syz + szy, -sxx - syy + szz}};
	double shift = 0;
	for (auto& row : m)
		for (double v : row) shift += std::fabs(v);
	for (int r = 0; r < 4; ++r) m[r][r] += shift;
	double v[4] = {1, 0, 0, 0};
	for (int it = 0; it < 100; ++it) {
		double w[4] = {0, 0, 0, 0}, len = 0;
		for (int r = 0; r < 4; ++r) {
			for (int c = 0; c < 4; ++c) w[r] += m[r][c] * v[c];
			len += w[r] * w[r];
		}
		len = std::sqrt(len);
		for (int r = 0; r < 4; ++r) v[r] = w[r] / len;
	}
	// The quaternion (w, x, y, z) = v; Basis.get_euler (YXZ) keeps x = asin(-m12).
	const double ql = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3]);
	const double w = v[0] / ql, x = v[1] / ql, y = v[2] / ql, z = v[3] / ql;
	const double m12 = 2.0 * (y * z - w * x);
	const float angle = float(std::asin(-std::clamp(m12, -1.0, 1.0)));
	const Similarity rot = pitch(angle);
	double num = 0;
	for (size_t i = 0; i < n; ++i) num += dot(sub(b[i], cb), rot.apply(sub(a[i], ca)));
	const float s = spread > 0 ? float(num / spread) : 1.0f;
	Similarity out = pitch(angle, s);
	out.origin = sub(cb, out.apply(ca));
	return out;
}
}  // namespace

Vec3 Similarity::apply(Vec3 p) const { return add(add(add(mul(c0, p.x), mul(c1, p.y)), mul(c2, p.z)), origin); }

Vec3 Similarity::turn(Vec3 n) const {
	const Vec3 r = add(add(mul(c0, n.x), mul(c1, n.y)), mul(c2, n.z));
	const float l = std::sqrt(dot(r, r));
	return l > 1e-12f ? mul(r, 1.0f / l) : Vec3{0, 0, 1};
}

Similarity Similarity::then(const Similarity& outer) const {
	Similarity r;
	r.c0 = outer.apply(c0);
	r.c1 = outer.apply(c1);
	r.c2 = outer.apply(c2);
	const Vec3 o = outer.origin;
	r.c0 = sub(r.c0, o);
	r.c1 = sub(r.c1, o);
	r.c2 = sub(r.c2, o);
	r.origin = outer.apply(origin);
	return r;
}

FaceNames faceNames(const std::string& raceModel, Vec3 c, int hair, int skin) {
	FaceNames out;
	std::string model = raceModel;
	for (char& ch : model) ch = char(std::tolower(static_cast<unsigned char>(ch)));
	const char* sex = model == "unhuma" ? "m" : model == "unhufe" ? "f" : nullptr;
	if (!sex) return out;
	const char* build = c.x < 0.2f ? "th" : (c.x > 0.8f ? "fa" : "me");
	char buf[96];
	std::snprintf(buf, sizeof buf, "infa%s%s%dface", model.c_str(), build, hair + 1);
	out.figure = buf;
	std::snprintf(buf, sizeof buf, "face%s%02d", sex, skin);
	out.texture = buf;
	return out;
}

bool interfaceFace(const FigModel& face, bool commander) {
	if (face.parts.empty()) return false;
	for (const FigModel::Part& p : face.parts)
		if (p.hasFig && p.fig.textureGroup != 8 && !commander) return false;
	return true;
}

std::vector<Vec3> distinct(const std::vector<Vec3>& points) {
	std::set<std::tuple<long long, long long, long long>> seen;
	std::vector<Vec3> out;
	for (const Vec3& p : points) {
		const auto key = std::make_tuple(std::llround(double(p.x) * 1e5), std::llround(double(p.y) * 1e5), std::llround(double(p.z) * 1e5));
		if (seen.insert(key).second) out.push_back(p);
	}
	return out;
}

Similarity fit(const std::vector<Vec3>& faceEI, const std::vector<Vec3>& headEI) {
	std::vector<Vec3> src, dst;
	for (const Vec3& p : faceEI) src.push_back(godot(p));
	for (const Vec3& p : headEI) dst.push_back(godot(p));
	Similarity xf;
	if (src.size() >= 4 && dst.size() >= 4) {
		// The face turned upright (it looks along its +Y, the body along +Z) and tipped 5 degrees forward.
		const Similarity r0 = pitch(-5.0f * Pi / 180.0f), up = pitch(Pi * 0.5f);
		const Similarity start = up.then(r0);
		const Box bs = boxOf(src, start), bd = boxOf(dst, {});
		const Vec3 ss = size(bs), sd = size(bd);
		const float s0 = (sd.x / ss.x + sd.y / ss.y + sd.z / ss.z) / 3.0f;
		xf = start;
		xf.c0 = mul(xf.c0, s0);
		xf.c1 = mul(xf.c1, s0);
		xf.c2 = mul(xf.c2, s0);
		xf.origin = sub(centre(bd), mul(centre(bs), s0));
		std::vector<Vec3> cur(src.size()), a, b;
		std::vector<float> d;
		for (int step = 0; step < IcpSteps; ++step) {
			for (size_t i = 0; i < src.size(); ++i) cur[i] = xf.apply(src[i]);
			a.clear();
			b.clear();
			d.clear();
			for (size_t i = 0; i < cur.size(); ++i) {
				const size_t j = nearest(cur[i], dst);
				a.push_back(src[i]);
				b.push_back(dst[j]);
				d.push_back(dist2(cur[i], dst[j]));
			}
			for (size_t j = 0; j < dst.size(); ++j) {
				const size_t i = nearest(dst[j], cur);
				a.push_back(src[i]);
				b.push_back(dst[j]);
				d.push_back(dist2(cur[i], dst[j]));
			}
			std::vector<float> sorted = d;
			std::sort(sorted.begin(), sorted.end());
			const float limit = sorted[std::min(sorted.size() - 1, size_t(float(sorted.size()) * Trim))];
			std::vector<Vec3> fa, fb;
			for (size_t i = 0; i < a.size(); ++i)
				if (d[i] <= limit) {
					fa.push_back(a[i]);
					fb.push_back(b[i]);
				}
			xf = horn(fa, fb);
		}
	}
	// Back to EI: p_ei -> ei(xf(godot(p_ei))).
	Similarity out;
	out.c0 = ei(sub(xf.apply(godot({1, 0, 0})), xf.origin));
	out.c1 = ei(sub(xf.apply(godot({0, 1, 0})), xf.origin));
	out.c2 = ei(sub(xf.apply(godot({0, 0, 1})), xf.origin));
	out.origin = ei(xf.origin);
	return out;
}

void Box::add(Vec3 p) {
	lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
	hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
}

Box bounds(const std::vector<Vec3>& points) {
	Box b;
	for (const Vec3& p : points) b.add(p);
	return b;
}

Similarity stretch(const Box& fitted, const Box& unit, bool uniform) {
	Similarity s;
	if (!fitted.valid() || !unit.valid()) return s;
	const Vec3 f = size(fitted), u = size(unit);
	Vec3 k{u.x / f.x, u.y / f.y, u.z / f.z};
	if (uniform) {
		const float c = std::cbrt(k.x * k.y * k.z);
		k = {c, c, c};
	}
	s.c0 = {k.x, 0, 0};
	s.c1 = {0, k.y, 0};
	s.c2 = {0, 0, k.z};
	const Vec3 fc = centre(fitted);
	s.origin = sub(centre(unit), Vec3{fc.x * k.x, fc.y * k.y, fc.z * k.z});
	return s;
}

Vec2 faceUV(Vec2 uv) { return {uv.x * 2.0f, uv.y * 2.0f - 1.0f}; }
}  // namespace heads
}  // namespace ei
