// FirstPersonBody's closed collar (EIFormats_firstperson.h, ei/first_person_body.gd).
#include "../EIFormats_firstperson.h"
#include "ei_test.h"

using namespace ei;
using namespace ei::firstperson;

namespace {
// An open four-sided neck tube on a closed-off base, plus a far-away open hem.
FigMesh neckTube() {
	FigMesh m;
	const float low = 1.0f, high = 1.4f, r = 0.05f;
	const Vec3 ring[4] = {{-r, -r, 0}, {r, -r, 0}, {r, r, 0}, {-r, r, 0}};
	for (const Vec3& v : ring) {
		m.positions.push_back({v.x, v.y, low});
		m.positions.push_back({v.x, v.y, high});
		m.normals.push_back({0, 0, 1});
		m.normals.push_back({0, 0, 1});
		m.uv.push_back({v.x, 0});
		m.uv.push_back({v.x, 1});
	}
	for (uint32_t i = 0; i < 4; ++i) {
		const uint32_t a = i * 2, b = a + 1, c = (i + 1) % 4 * 2, d = c + 1;
		m.indices.insert(m.indices.end(), {a, c, d, a, d, b});
	}
	return m;
}
}

EI_TEST_CASE(testFirstPersonNeck, "first person collar from the bones") {
	const Neck n = neckFrom({0, 0, 1.6f}, {-0.3f, 0, 1.2f}, {0.3f, 0, 1.25f});
	CHECK(n.valid);
	CHECK(std::fabs(n.collar - (1.25f + 0.35f * 0.42f)) < 1e-5f);
	CHECK(std::fabs(n.radius - 0.6f * 0.35f) < 1e-5f);
	// A figure without a raised head has no neck to close.
	CHECK(!neckFrom({0, 0, 1.0f}, {-0.3f, 0, 1.2f}, {0.3f, 0, 1.2f}).valid);
}

EI_TEST_CASE(testFirstPersonClose, "first person neck lowered and capped") {
	FigMesh m = neckTube();
	const size_t vertices = m.positions.size(), indices = m.indices.size();
	Neck n;
	n.center = {0, 0, 1.6f};
	n.collar = 1.2f;
	n.radius = 0.2f;
	n.valid = true;
	const std::vector<Vec3> moved = closeNeck(m, n);
	// The four top vertices came down to the collar; nothing above it remains.
	CHECK(moved.size() == 4);
	for (const Vec3& v : m.positions) CHECK(v.z <= 1.2f + 1e-5f);
	// The base stayed where it was.
	CHECK(m.positions[0].z == 1.0f);
	// One capped rim: four triangles more, sharing the rim edges reversed.
	CHECK(m.indices.size() == indices + 4 * 3);
	CHECK(m.positions.size() == vertices + 4 * 3);
	CHECK(m.normals.size() == m.positions.size());
	CHECK(m.uv.size() == m.positions.size());
	// The cap's fill is one texel, from the front (EI -y) of the neck.
	CHECK(m.uv[1].x == m.uv[vertices].x && m.uv[1].y == m.uv[vertices].y);
	// Watertight at the top: no open edge is left on the collar.
	std::map<std::pair<long, long>, int> balance;
	const auto id = [](const Vec3& v) { return std::lround(v.x * 1000) * 100000 + std::lround(v.y * 1000); };
	for (size_t t = 0; t + 2 < m.indices.size(); t += 3)
		for (int j = 0; j < 3; ++j) {
			const Vec3& a = m.positions[m.indices[t + j]];
			const Vec3& b = m.positions[m.indices[t + (j + 1) % 3]];
			if (a.z > 1.1f && b.z > 1.1f && std::fabs(a.x) + std::fabs(a.y) > 0.01f && std::fabs(b.x) + std::fabs(b.y) > 0.01f) {
				balance[{id(a), id(b)}] += 1;
				balance[{id(b), id(a)}] -= 1;
			}
		}
	for (const auto& [edge, count] : balance) CHECK(count == 0);
}

EI_TEST_CASE(testFirstPersonOpenHem, "first person keeps unrelated open edges") {
	// An open hem outside the neck column is neither lowered nor capped.
	FigMesh m = neckTube();
	const size_t base = m.positions.size();
	for (const Vec3& v : {Vec3{1, 1, 1.5f}, Vec3{1.2f, 1, 1.5f}, Vec3{1.1f, 1.2f, 1.5f}}) {
		m.positions.push_back(v);
		m.normals.push_back({0, 0, 1});
		m.uv.push_back({0, 0});
	}
	m.indices.insert(m.indices.end(), {uint32_t(base), uint32_t(base + 1), uint32_t(base + 2)});
	Neck n;
	n.center = {0, 0, 1.6f};
	n.collar = 1.2f;
	n.radius = 0.2f;
	n.valid = true;
	closeNeck(m, n);
	CHECK(m.positions[base].z == 1.5f);
	CHECK(m.indices.size() == 8 * 3 + 3 + 4 * 3);
}
