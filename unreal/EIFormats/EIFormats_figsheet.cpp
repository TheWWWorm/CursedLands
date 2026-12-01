#include "EIFormats_figsheet.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <set>

namespace ei::fig {

bool hasBackSheet(const FigMesh& m) {
	// A triangle's corners at fixed-point positions, rotated so the smallest corner comes first: two triangles on
	// the same three points then share the first corner and have the same or the swapped order of the other two.
	using Point = std::array<int64_t, 3>;
	auto point = [&](uint32_t i) {
		const Vec3& p = m.positions[i];
		return Point{std::llround(double(p.x) * 1e5), std::llround(double(p.y) * 1e5), std::llround(double(p.z) * 1e5)};
	};
	std::set<std::array<Point, 3>> seen;  // the corners in winding order
	for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
		if (m.indices[t] >= m.positions.size() || m.indices[t + 1] >= m.positions.size() || m.indices[t + 2] >= m.positions.size())
			continue;
		std::array<Point, 3> c{point(m.indices[t]), point(m.indices[t + 1]), point(m.indices[t + 2])};
		if (c[0] == c[1] || c[1] == c[2] || c[0] == c[2]) continue;  // degenerate: no side to cull
		std::rotate(c.begin(), std::min_element(c.begin(), c.end()), c.end());
		if (seen.count({c[0], c[2], c[1]})) return true;  // the same points wound the other way
		seen.insert(c);
	}
	return false;
}

}  // namespace ei::fig
