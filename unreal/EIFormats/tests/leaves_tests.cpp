// The port's own leaves on flora (EIFormats_leaves.h): no remake or original counterpart, so the cases pin the rules
// the look rests on: where a leaf may grow, what it is made of, which way it faces and what colour it takes.
#include "../EIFormats_leaves.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace {
using ei::Vec2;
using ei::Vec3;

// A 100 x 100 atlas in tree02's layout. Its leaf region (0..0.26, 0.26..0.54) holds dark and lit leaf texels in
// alternate columns, a brown twig row and a cut-out block; an opaque green block lies outside every leaf region.
ei::Image atlas() {
	ei::Image image;
	image.width = image.height = 100;
	std::vector<uint8_t> px(100 * 100 * 4, 0);
	auto put = [&px](int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
		uint8_t* p = &px[(size_t(y) * 100 + size_t(x)) * 4];
		p[0] = r, p[1] = g, p[2] = b, p[3] = a;
	};
	for (int y = 28; y < 52; ++y) {
		for (int x = 2; x < 24; ++x) {
			if (y == 40) put(x, y, 90, 60, 40, 255);                    // a twig
			else if (x >= 18 && y >= 46) put(x, y, 40, 90, 20, 0);      // cut out
			else if (x % 2) put(x, y, 20, 40, 10, 255);                 // the art's own shade
			else put(x, y, 70, 150, 40, 255);                           // a lit leaf
		}
	}
	for (int y = 60; y < 70; ++y)
		for (int x = 88; x < 98; ++x) put(x, y, 70, 150, 40, 255);     // green bark-side texels: no leaf region
	image.mips.push_back(std::move(px));
	return image;
}

// One card of two triangles, 2 m x 2 m in the xz plane at y = 0, showing the atlas rectangle (u0, v0)..(u1, v1).
ei::FigMesh card(float u0, float v0, float u1, float v1) {
	ei::FigMesh m;
	m.positions = {{-1, 0, 3}, {1, 0, 3}, {1, 0, 5}, {-1, 0, 5}};
	m.normals.assign(4, Vec3{0, 0, 0});
	m.uv = {{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}};
	m.indices = {0, 1, 2, 0, 2, 3};
	return m;
}

Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float luma(const ei::Image& image, const Vec2& uv) {
	const uint8_t* p = &image.rgba()[(size_t(uv.y * 100.0f) * 100 + size_t(uv.x * 100.0f)) * 4];
	return 0.3f * p[0] + 0.59f * p[1] + 0.11f * p[2];
}
}  // namespace

EI_TEST_CASE(testLeavesTexel, "leaves grow from leaf texels only") {
	using namespace ei::leaves;
	const ei::Image image = atlas();
	Art art;
	art.albedo = &image;
	art.layout = "tree02";
	CHECK(leafTexel(art, 0.045f, 0.305f) && leafTexel(art, 0.055f, 0.305f));  // lit and shaded leaf texels
	CHECK(!leafTexel(art, 0.045f, 0.405f));  // the twig
	CHECK(!leafTexel(art, 0.205f, 0.485f));  // cut out
	CHECK(!leafTexel(art, 0.5f, 0.05f));     // nothing there
	CHECK(!leafTexel(art, 0.925f, 0.645f));  // green, but outside the layout's leaf regions
	Art none = art;
	none.layout = "rock01";
	CHECK(!leafTexel(none, 0.045f, 0.305f));
	// The winter atlas has the same layout and green needles between its snow: its trees stay as painted.
	Art winter = art;
	winter.layout = "tree03";
	CHECK(winterAtlas("tree03") && !winterAtlas("tree02") && !leafTexel(winter, 0.045f, 0.305f));
	CHECK(grow(card(0.02f, 0.28f, 0.24f, 0.52f), winter, Shape(), 7).positions.empty());
	CHECK(!grow(card(0.02f, 0.28f, 0.24f, 0.52f), art, Shape(), 7).positions.empty());
	Art warm = art;  // a recolour without its donor: bright, saturated warm texels are its leaves
	warm.warm = true;
	CHECK(leafTexel(warm, 0.045f, 0.305f) && !leafTexel(warm, 0.055f, 0.305f));
	CHECK(seedOf("a") == 0xE40C292Cu && seedOf("") == 2166136261u);
}

EI_TEST_CASE(testLeavesGrow, "leaves are folded ovals facing up and out") {
	using namespace ei::leaves;
	const ei::Image image = atlas();
	Art art;
	art.albedo = &image;
	art.layout = "tree02";
	Shape shape;
	const ei::FigMesh part = card(0.02f, 0.28f, 0.24f, 0.52f);
	const ei::FigMesh leaves = grow(part, art, shape, 7);
	const size_t count = leaves.positions.size() / VerticesPerLeaf;
	// 4 m2 of card: at most a leaf a place, and most places of this card are leaf texels.
	CHECK(count > size_t(4.0f * shape.perSquareMetre * 0.5f) && count <= size_t(4.0f * shape.perSquareMetre) + 2);
	CHECK(leaves.positions.size() == count * VerticesPerLeaf && leaves.normals.size() == leaves.positions.size() && leaves.uv.size() == leaves.positions.size());
	CHECK(leaves.indices.size() == count * 12);
	int badFront = 0, badTexel = 0, badReach = 0, badIndex = 0, down = 0;
	for (size_t k = 0; k < count; ++k) {
		const size_t first = k * VerticesPerLeaf;
		for (size_t t = 0; t < 12; t += 3) {
			const uint32_t a = leaves.indices[k * 12 + t], b = leaves.indices[k * 12 + t + 1], c = leaves.indices[k * 12 + t + 2];
			if (a < first || a >= first + VerticesPerLeaf || b < first || b >= first + VerticesPerLeaf || c < first || c >= first + VerticesPerLeaf) {
				++badIndex;
				continue;
			}
			// ei::gfx::alignNormals' outward side, -(u x v), is the side of the leaf's normal.
			const Vec3 face = cross(sub(leaves.positions[b], leaves.positions[a]), sub(leaves.positions[c], leaves.positions[a]));
			if (-dot(face, leaves.normals[first]) <= 0.0f) ++badFront;
		}
		for (size_t i = 0; i < size_t(VerticesPerLeaf); ++i) {
			const Vec2& uv = leaves.uv[first + i];
			// One texel's centre for the whole leaf, and that texel is a leaf.
			if (!near(uv.x, leaves.uv[first].x) || !near(uv.y, leaves.uv[first].y) || !leafTexel(art, uv.x, uv.y)
				|| !near(uv.x * 100.0f - std::floor(uv.x * 100.0f), 0.5f, 1e-3f) || !near(uv.y * 100.0f - std::floor(uv.y * 100.0f), 0.5f, 1e-3f)) ++badTexel;
			const Vec3& p = leaves.positions[first + i];
			const float reach = shape.lift + shape.length * 1.3f;
			if (std::fabs(p.y) > reach || p.x < -1.0f - reach || p.x > 1.0f + reach || p.z < 3.0f - reach || p.z > 5.0f + reach) ++badReach;
			if (!near(dot(leaves.normals[first + i], leaves.normals[first + i]), 1.0f, 1e-3f)) ++badFront;
		}
		down += leaves.normals[first].z < 0.0f;
	}
	CHECK(badIndex == 0 && badFront == 0 && badTexel == 0 && badReach == 0);
	CHECK(down * 10 < int(count));  // a crown seen from above shows upper sides
	// The same leaves every time; other leaves from another seed.
	const ei::FigMesh again = grow(part, art, shape, 7), other = grow(part, art, shape, 8);
	bool same = again.positions.size() == leaves.positions.size();
	for (size_t i = 0; same && i < leaves.positions.size(); ++i) same = again.positions[i].x == leaves.positions[i].x && again.positions[i].z == leaves.positions[i].z;
	CHECK(same && (other.positions.size() != leaves.positions.size() || other.positions[0].x != leaves.positions[0].x));
	// No leaf from bark, a cut-out or a card of another figure's art; none without the atlas.
	CHECK(grow(card(0.88f, 0.60f, 0.98f, 0.70f), art, shape, 7).positions.empty());
	CHECK(grow(card(0.5f, 0.02f, 0.6f, 0.12f), art, shape, 7).positions.empty());
	CHECK(grow(part, Art(), shape, 7).positions.empty());
}

EI_TEST_CASE(testLeavesColour, "a leaf takes a lit colour of the art") {
	using namespace ei::leaves;
	const ei::Image image = atlas();
	Art art;
	art.albedo = &image;
	art.layout = "tree02";
	const ei::FigMesh part = card(0.02f, 0.28f, 0.24f, 0.52f);
	auto meanLuma = [&](float lit) {
		Shape shape;
		shape.lit = lit;
		const ei::FigMesh leaves = grow(part, art, shape, 3);
		float sum = 0;
		for (size_t i = 0; i < leaves.uv.size(); i += VerticesPerLeaf) sum += luma(image, leaves.uv[i]);
		return leaves.uv.empty() ? 0.0f : sum * float(VerticesPerLeaf) / float(leaves.uv.size());
	};
	// Half of the card's leaf texels are the art's shade (luma 30.7 against 113.9).
	const float any = meanLuma(0.0f), lit = meanLuma(0.6f);
	CHECK(any > 55.0f && any < 95.0f);
	CHECK(lit > 110.0f);
}

EI_TEST_CASE(testLeavesBudget, "leaves thin to a budget") {
	using namespace ei::leaves;
	const ei::Image image = atlas();
	Art art;
	art.albedo = &image;
	art.layout = "tree02";
	Shape shape;
	shape.perSquareMetre = 300.0f;
	const ei::FigMesh leaves = grow(card(0.02f, 0.28f, 0.24f, 0.52f), art, shape, 11);
	const size_t count = leaves.positions.size() / VerticesPerLeaf;
	const ei::FigMesh all = thin(leaves, 1.0f, 5), quarter = thin(leaves, 0.25f, 5), none = thin(leaves, 0.0f, 5);
	CHECK(all.positions.size() == leaves.positions.size() && all.indices == leaves.indices && none.positions.empty());
	const size_t kept = quarter.positions.size() / VerticesPerLeaf;
	CHECK(kept > count * 18 / 100 && kept < count * 32 / 100 && quarter.indices.size() == kept * 12);
	// A kept leaf is 1 / sqrt(keep) larger, 1.25 at most: larger leaves read as shards.
	auto length = [](const ei::FigMesh& m, size_t leaf) {
		const Vec3 d = sub(m.positions[leaf * VerticesPerLeaf + 3], m.positions[leaf * VerticesPerLeaf]);
		return std::sqrt(dot(d, d));
	};
	float sumAll = 0, sumKept = 0;
	for (size_t k = 0; k < count; ++k) sumAll += length(leaves, k);
	for (size_t k = 0; k < kept; ++k) sumKept += length(quarter, k);
	CHECK(near(sumKept / float(kept) / (sumAll / float(count)), 1.25f, 0.06f));
	CHECK(near(length(thin(leaves, 0.81f, 5), 0) / length(leaves, 0), 1.11f, 0.2f));
	uint32_t top = 0;
	for (const uint32_t i : quarter.indices) top = std::max(top, i);
	CHECK(top + 1 == quarter.positions.size());
	// A map's budget: all of them under it, the share over it, no limit without one.
	CHECK(keepFor(300000, MapBudget) == 1.0f && near(keepFor(4800000, MapBudget), 0.25f) && keepFor(4800000, 0) == 1.0f && MapBudget == 1200000);
	// add: indices follow the vertices.
	ei::FigMesh tree = card(0.02f, 0.28f, 0.24f, 0.52f);
	add(tree, card(0.88f, 0.60f, 0.98f, 0.70f));
	CHECK(tree.positions.size() == 8 && tree.indices.size() == 12 && tree.indices[6] == 4 && tree.indices[11] == 7);
	// The conifer's needles; every other template has the base shape. A kind's seed ignores the template's case.
	const Shape base, needles = shapeFor("NaFlTr59", base), leaf = shapeFor("nafltr56", base);
	CHECK(needles.droop > 0.5f && needles.width < base.width && needles.length > base.length);
	CHECK(leaf.droop == base.droop && leaf.width == base.width && leaf.length == base.length);
	// GitHub #203: the conifer grows none (its painted needles stay); the broad-leaved trees and bushes do.
	CHECK(!growsOn("NaFlTr59") && !growsOn("nafltr59"));
	CHECK(growsOn("nafltr56") && growsOn("nafltr57") && growsOn("nafltr75") && growsOn("naflbu6"));
	CHECK(growsOn("NAFLBU9") && growsOn("nafltr68") && growsOn("nafltr69") && growsOn("nafltr76") && growsOn("nafltr82"));
	// GitHub #271: reeds, grass / flower tufts, dry desert bushes, the palm, cacti, mushrooms and stumps grow none.
	for (const char* bare : {"naflbu7", "naflbu8", "naflbu13", "naflbu14", "naflbu16", "naflbu17", "naflbu21", "nafltr73",
			"nafltr71", "nafltr72", "nafltr77", "nafltr78", "nafltr21", "nafltr20", "naflbu60", "nafltr5"})
		CHECK(!growsOn(bare));
	CHECK(seedFor("NAFLTR56", "crown") == seedFor("nafltr56", "crown") && seedFor("nafltr56", "crown") != seedFor("nafltr57", "crown")
		&& seedFor("nafltr56", "crown") == seedOf("nafltr56|crown"));
}
