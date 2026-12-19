// Synthetic regression cases for EIFormats_nav (no game data), and the comparison
// with Godot when the goldens from godot/nav_oracle.gd are present.
#ifdef _MSC_VER
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "../EIFormats_nav.h"
#include "../EIFormats_directstep.h"
#include "ei_test.h"
#include "nav_golden.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>

namespace {
using namespace ei;
using nav::CellPos;
using nav::Grid;
using nav::PathQuery;
using nav::PathResult;

constexpr double NavTestAltitude = 51.1;  // 10 height steps per metre

nav::CellSource NavFlat(int quads, float height = 0, int groundCost = 2) {
	nav::CellSource s;
	s.quadsX = s.quadsY = quads;
	s.vertexWidth = quads + 1;
	s.maxAltitude = NavTestAltitude;
	s.heights.assign(size_t(quads + 1) * (quads + 1), height);
	s.costOf.fill(groundCost);
	s.ground.assign(size_t(quads) * quads, 0);
	return s;
}
void NavSetQuad(nav::CellSource& s, int qx, int qy, int ground) { s.ground[size_t(qy) * s.quadsX + qx] = uint8_t(ground); }
// A vertical step of `height` metres from vertex column `column` on.
void NavStep(nav::CellSource& s, int column, float height) {
	for (int y = 0; y <= s.quadsY; ++y)
		for (int x = column; x <= s.quadsX; ++x) s.heights[size_t(y) * s.vertexWidth + x] = height;
}
int NavCount(const std::vector<uint8_t>& land, int width, int x0, int y0, int x1, int y1) {
	int count = 0;
	for (int y = y0; y < y1; ++y)
		for (int x = x0; x < x1; ++x) count += land[size_t(y) * width + x] != 0;
	return count;
}
Vec2 NavAt(int cx, int cy) { return nav::centerOf(CellPos{cx, cy}); }

std::shared_ptr<const FigModel> NavBox(const std::string& name, float half, float low, float high) {
	auto model = std::make_shared<FigModel>();
	FigModel::Part part;
	part.name = name;
	part.hasFig = true;
	part.fig.n = 1;
	part.fig.data.resize(80);
	std::vector<float> data(10, 0);
	data[3] = -half;
	data[4] = -half;
	data[5] = low;
	data[6] = half;
	data[7] = half;
	data[8] = high;
	std::memcpy(part.fig.data.data() + 40, data.data(), data.size() * sizeof(float));
	model->parts.push_back(std::move(part));
	return model;
}
// A deck whose height follows morph axis x, as a lever or lift would.
std::shared_ptr<const FigModel> NavLift(float half) {
	auto model = std::make_shared<FigModel>();
	FigModel::Part part;
	part.name = "body";
	part.hasFig = true;
	part.fig.n = 8;
	part.fig.data.resize(40 + 8 * 40);
	std::vector<float> data(80, 0);
	for (int k = 0; k < 8; ++k) {
		data[size_t(24 + k * 3)] = -half;
		data[size_t(25 + k * 3)] = -half;
		data[size_t(26 + k * 3)] = 0;
		data[size_t(48 + k * 3)] = half;
		data[size_t(49 + k * 3)] = half;
		data[size_t(50 + k * 3)] = (k & 2) ? 6.0f : 0.25f;
	}
	std::memcpy(part.fig.data.data() + 40, data.data(), data.size() * sizeof(float));
	part.bone.resize(24, 0);
	model->parts.push_back(std::move(part));
	return model;
}
// A tall block whose half-width follows morph axis x: `small` at rest, `big` when switched.
std::shared_ptr<const FigModel> NavGrow(float small, float big) {
	auto model = std::make_shared<FigModel>();
	FigModel::Part part;
	part.name = "body";
	part.hasFig = true;
	part.fig.n = 8;
	part.fig.data.resize(40 + 8 * 40);
	std::vector<float> data(80, 0);
	for (int k = 0; k < 8; ++k) {
		const float half = (k & 2) ? big : small;
		data[size_t(24 + k * 3)] = -half;
		data[size_t(25 + k * 3)] = -half;
		data[size_t(26 + k * 3)] = 0;
		data[size_t(48 + k * 3)] = half;
		data[size_t(49 + k * 3)] = half;
		data[size_t(50 + k * 3)] = 3.0f;
	}
	std::memcpy(part.fig.data.data() + 40, data.data(), data.size() * sizeof(float));
	part.bone.resize(24, 0);
	model->parts.push_back(std::move(part));
	return model;
}
MobObject NavObject(uint32_t nid, float x, float y, const std::string& kind = "OBJECT") {
	MobObject out;
	out.kind = kind;
	out.nid = nid;
	out.templ = "nav_test";
	out.position = {x, y, 0};
	return out;
}
PathQuery NavQuery(Vec2 from, Vec2 to, int cls = 3, double facing = std::numeric_limits<double>::quiet_NaN()) {
	PathQuery q;
	q.from = from;
	q.to = to;
	q.cls = cls;
	q.facing = facing;
	return q;
}
bool NavAdjacent(const std::vector<int32_t>& cells, int width) {
	for (size_t i = 1; i < cells.size(); ++i) {
		const int dx = std::abs(cells[i] % width - cells[i - 1] % width), dy = std::abs(cells[i] / width - cells[i - 1] / width);
		if (dx > 1 || dy > 1 || (dx == 0 && dy == 0)) return false;
	}
	return true;
}
}  // namespace

EI_TEST_CASE(testNavQuestRotations, "a side quest's own .mob gives its records their authored rotations") {
	// AUD-0c1192d: an active side quest dropped the authored-rotation recovery for every object. The quest's .mob gives
	// its merged records theirs (a raw 2,0,0,0 that Mob normalized to identity); the base file alone does not hold it.
	Mob merged;
	MobObject quest;
	quest.kind = "OBJECT";
	quest.templ = "questprop";
	quest.rotation = {1, 0, 0, 0};
	merged.objects.push_back(quest);
	const auto model = std::make_shared<FigModel>();
	model->parts.emplace_back();
	const auto lookup = [&](const std::string&) { return std::shared_ptr<const FigModel>(model); };
	const auto put = [](Bytes& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); };
	const auto putF = [&](Bytes& b, float f) { uint32_t v; std::memcpy(&v, &f, 4); put(b, v); };
	Bytes questFile, baseFile;
	put(questFile, 0xB00A); put(questFile, 24); putF(questFile, 2); putF(questFile, 0); putF(questFile, 0); putF(questFile, 0);
	put(baseFile, 0xB000); put(baseFile, 8);
	const auto without = nav::mapObjects(merged, lookup, &baseFile);
	const auto with = nav::mapObjects(merged, lookup, &baseFile, &questFile);
	CHECK(without.size() == 1 && without[0].record.rotation.w == 1.0f);
	CHECK(with.size() == 1 && with[0].record.rotation.w == 2.0f);
}

EI_TEST_CASE(testNavRounding, "nav rounding, stamps and movement bytes") {
	CHECK(nav::roundEven(0.5) == 0);
	CHECK(nav::roundEven(1.5) == 2);
	CHECK(nav::roundEven(2.5) == 2);
	CHECK(nav::roundEven(-0.5) == 0);
	CHECK(nav::roundAway(0.5) == 1);
	CHECK(nav::roundAway(-0.5) == -1);
	// Cell boundary ties alternate, as the original's FISTP does.
	CHECK(nav::cellOf({0.5f, 1.0f}) == (CellPos{0, 2}));
	CHECK(nav::cellOf({1.5f, 2.0f}) == (CellPos{2, 4}));
	CHECK(nav::cellOf({-0.01f, 0.25f}) == (CellPos{-1, 0}));
	CHECK(nav::centerOf(CellPos{3, 4}).x == 1.75f && nav::centerOf(CellPos{3, 4}).y == 2.25f);
	CHECK(nav::octileCells(10, 4) == 6 + ((4 * 0x5a8) >> 10));
	CHECK(nav::stampKey(0.2) == 0);
	CHECK(nav::stampKey(0.5) == 6);
	CHECK(nav::stampKey(0.45f) == 6 - 1 + 1);
	CHECK(nav::stampThreshold(0.5) == 24);
	CHECK(nav::stampThreshold(1.3) == 11);
	CHECK(nav::stampThreshold(3.0) == 0);
	CHECK(nav::stampValue(6, 0, 0) == 42);
	CHECK(nav::stampValue(6, 8, 0) == 0);
	CHECK(nav::stampValue(0, 0, 0) == 0);
	CHECK(nav::signedStamp(200) == -56);
	CHECK(nav::stampStepLayer(0, 30, 0, 0, 0.5) == 1);
	CHECK(nav::stampStepLayer(30, 30, 0, 0, 0.5) == 0);
	CHECK(nav::stampStepLayer(0, 0, 0, 30, 0.5) == 2);
	CHECK(nav::stampStepLayer(0, 20, 0, 20, 0.5) == 0);
	CHECK(nav::moveClassOf(0.5f, 0.3f) == 1);
	CHECK(nav::moveClassOf(0.5f, 1.0f) == 2);
	CHECK(nav::moveClassOf(0.5f, 1.8f) == 3);
	CHECK(nav::moveClassOf(0.5f, 2.0f) == 4);
	CHECK(nav::moveClassOf(1.0f, 1.0f) == 5);
	CHECK(nav::moveClassOf(1.0f, 2.0f) == 6);
	CHECK(nav::moveClassOf(2.0f, 2.0f) == 7);
	CHECK(nav::bodyRadius(0.45f, false, false) == 0.45f);
	CHECK(nav::bodyRadius(0.45f, true, false) == float(double(0.45f) + 0.20000000298023224));
	CHECK(nav::bodyRadius(1.95f, true, false) == 2.0f);
	CHECK(nav::bodyRadius(1.0f, false, true) == float(0.009999999776482582));
	CHECK(nav::movementByte(0.4, 127.5) == 51);
	CHECK(nav::movementByte(1.0, 25.5) == 26);  // 25.5 ties to even
	CHECK(near(float(nav::moveBase(0.4, 1.0, 1.0)), float(51 * 2.0 / 255.0 * 26 / 25.5)));
	CHECK(nav::headingIndex(0.0) == 7);
	CHECK(nav::headingIndex(3.14159265358979) == 3);
	CHECK(nav::turnEndCost({1.0f, 0.0f}) == 2048);
	CHECK(nav::turnEndCost({1.25f, 0.25f}) == 0);  // a quarter cell off both edges
	// PAR-10f8d59: the smaller of the two axes' offsets counts (min(2a, 2b)). A goal on a horizontal cell edge pays
	// the whole 2048 whatever its x (before: 0 here, from x alone).
	CHECK(nav::turnEndCost({1.25f, 1.0f}) == 2048);
	CHECK(nav::turnEndCost({1.0f, 1.25f}) == 2048);
	CHECK(nav::turnEndCost({1.25f, 1.25f}) == 0);
	CHECK(nav::turnEndCost({1.125f, 1.2f}) == int(std::nearbyint((1.0f - 0.5f) * 2048.0f)));  // a 0.25, b 0.4
}

EI_TEST_CASE(testNavClassShapes, "nav class dilation shapes, border and dry closures") {
	nav::CellSource s = NavFlat(32);
	s.costOf[5] = 100;  // over 70: closed when dry
	NavSetQuad(s, 16, 16, 5);
	Grid grid;
	CHECK(grid.build(s, {}));
	const int w = grid.width();
	CHECK(w == 64 && grid.height() == 64);
	// One quad is 2 x 2 cells: the class shape round it.
	CHECK(NavCount(grid.layer(3).land, w, 20, 20, 44, 44) == 4 + 8);
	CHECK(NavCount(grid.layer(0).land, w, 20, 20, 44, 44) == 4 + 8);
	CHECK(NavCount(grid.layer(5).land, w, 20, 20, 44, 44) == 4 + 8 + 12);
	CHECK(NavCount(grid.layer(6).land, w, 20, 20, 44, 44) == 4 + 8 + 12);
	CHECK(NavCount(grid.layer(7).land, w, 20, 20, 44, 44) == 36 + 8);
	CHECK(grid.layer(3).raw[size_t(32 * w + 32)] == 1);
	// The three border cells are closed to every class.
	for (int cls = 0; cls < 8; ++cls) {
		CHECK(NavCount(grid.layer(cls).land, w, 0, 0, 3, 64) == 3 * 64);
		CHECK(grid.layer(cls).land[size_t(10 * w + 3)] == 0);
	}
	// Step cost table: road 0x400, grass-like 0x800.
	CHECK(grid.layer(3).cost[size_t(10 * w + 10)] == 0x800);
	CHECK(grid.layer(0).cost[size_t(10 * w + 10)] == 1024);
	CHECK(grid.stepCost(10 * w + 10, 10 * w + 11, 3, false) == 0x800);
	CHECK(grid.stepCost(10 * w + 10, 11 * w + 11, 3, false) == 0x5a8 * 2);
	CHECK(grid.stepCost(10 * w + 10, 10 * w + 11, 3, true) == 0x400);
}

EI_TEST_CASE(testNavSlopes, "nav slope closures per class and speed factors") {
	nav::CellSource s = NavFlat(32);
	NavStep(s, 16, 1.0f);  // cell heights 0, .25, .75, 1: a 45 degree step in the middle
	Grid grid;
	CHECK(grid.build(s, {}));
	const int w = grid.width();
	CHECK(grid.steep()[size_t(20 * w + 30)] == 1 && grid.steep()[size_t(20 * w + 31)] == 1);
	// NavGrid.max_step (the tornado's path): the biggest step between cells on the line.
	CHECK(std::fabs(grid.maxStep({5.0f, 10.0f}, {25.0f, 10.0f}) - 0.5) < 0.05);
	CHECK(grid.maxStep({2.0f, 10.0f}, {12.0f, 10.0f}) == 0.0 && grid.maxStep({5.0f, 5.0f}, {5.0f, 5.0f}) == 1.0);
	CHECK(grid.maxStep({5.0f, 5.0f}, {-5.0f, 5.0f}) == 100.0);
	CHECK(grid.layer(3).land[size_t(20 * w + 30)] == 1);
	CHECK(grid.layer(3).land[size_t(20 * w + 29)] == 0);
	CHECK(grid.layer(0).land[size_t(20 * w + 30)] == 0);
	// PAR-a549e05: each 40-60 degree cell takes the one two to +x from class 5, so 30 and 31 take 32 and 33.
	CHECK(grid.layer(5).land[size_t(20 * w + 29)] == 0);
	CHECK(grid.layer(5).land[size_t(20 * w + 32)] == 1 && grid.layer(5).land[size_t(20 * w + 33)] == 1);
	CHECK(grid.layer(5).land[size_t(20 * w + 34)] == 0);
	CHECK(grid.layer(7).land[size_t(20 * w + 28)] == 1);
	CHECK(grid.layer(7).land[size_t(20 * w + 27)] == 0);
	// Class 3 cannot cross; class 0 can.
	const PathResult walker = grid.findPath(NavQuery(NavAt(20, 20), NavAt(40, 20), 3));
	CHECK(walker.empty() || nav::cellOf(walker.end).x < 30);
	const PathResult flyer = grid.findPath(NavQuery(NavAt(20, 20), NavAt(40, 20), 0));
	CHECK(!flyer.empty() && nav::cellOf(flyer.end) == (CellPos{40, 20}));
	// The slope tables: level 1024, up over and down under, closed past 40 / 60 degrees.
	CHECK(grid.slopeTable(3)[nav::SlopeMid] == 1024);
	CHECK(grid.slopeTable(3)[size_t(nav::SlopeMid + 2)] > 1024);
	CHECK(grid.slopeTable(3)[size_t(nav::SlopeMid - 2)] < 1024);
	CHECK(grid.slopeTable(3)[size_t(nav::SlopeMid + 5)] < 0);
	CHECK(grid.slopeTable(0)[size_t(nav::SlopeMid + 5)] == 1024);
	CHECK(grid.slopeTable(0)[size_t(nav::SlopeMid + 9)] < 0);
	// Per-cell speed: same ground and level is 1, uphill is slower.
	CHECK(grid.stepFactor(NavAt(10, 10), NavAt(11, 10), 3) == 1.0);
	CHECK(grid.stepFactor(NavAt(10, 10), NavAt(10, 10), 3) == 1.0);
	nav::CellSource gentle = NavFlat(32);
	NavStep(gentle, 16, 0.3f);
	Grid slope;
	CHECK(slope.build(gentle, {}));
	const double up = slope.stepFactor(NavAt(30, 20), NavAt(31, 20), 3), down = slope.stepFactor(NavAt(31, 20), NavAt(30, 20), 3);
	CHECK(up < 1.0);
	CHECK(down > 1.0);
	// Class 0 ignores the slope's slowdown.
	CHECK(slope.stepFactor(NavAt(30, 20), NavAt(31, 20), 0) == 1.0);
}

EI_TEST_CASE(testNavWater, "nav water depth, wading and class closures") {
	nav::CellSource s = NavFlat(32);
	s.water.assign(size_t(32) * 32, -std::numeric_limits<float>::infinity());
	s.waterMaterial.assign(s.water.size(), 255);
	s.liquidGround.assign(s.water.size(), 255);
	const auto level = [&](int qx, int qy, float z) { s.water[size_t(qy) * 32 + qx] = z; };
	level(10, 10, 0.5f);   // dq 5
	level(14, 10, 0.9f);   // dq 9
	level(18, 10, 8.0f);   // dq 63: deep
	level(22, 10, 0.5f);   // a type 3 liquid brings its ground type
	s.waterMaterial[size_t(10) * 32 + 22] = 3;
	s.liquidGround[size_t(10) * 32 + 22] = 9;
	s.liquidApplies[3] = 1;
	s.costOf[9] = 35;
	Grid grid;
	CHECK(grid.build(s, {}));
	const int w = grid.width();
	const int shallow = 20 * w + 20, wade = 20 * w + 28, deep = 20 * w + 36, liquid = 20 * w + 44;
	CHECK(grid.depth()[size_t(shallow)] > 0.49f);
	CHECK(grid.cellWet(NavAt(20, 20)));
	CHECK(!grid.cellWet(NavAt(4, 4)));
	CHECK(grid.cellValue(shallow, 1) == 0);    // any water closes class 1
	CHECK(grid.cellValue(shallow, 3) != 0);
	CHECK(grid.cellValue(wade, 2) == 0);       // 9 >= 10 - 1
	CHECK(grid.cellValue(wade, 3) != 0);
	CHECK(grid.cellValue(wade, 3) != grid.cellValue(shallow, 3));  // wading: cost + 30, speed 800
	CHECK(grid.cellValue(deep, 3) == 0);
	CHECK(grid.cellValue(deep, 7) == 0);
	CHECK(grid.cellValue(deep, 0) != 0);       // class 0 ignores water
	CHECK(grid.liquidType()[size_t(liquid)] == 9);
	CHECK(grid.groundCost()[size_t(liquid)] == 35);
	CHECK(grid.cellGround(NavAt(44, 20)) == 9);
	// Shallow water slows: speed 880, then the table's 921.
	CHECK(near(float(grid.stepFactor(NavAt(19, 20), NavAt(20, 20), 3)), float((921 << 9) / 1024) / 512.0f));
	CHECK(grid.stepFactor(NavAt(19, 20), NavAt(20, 20), 0) == 1.0);
	// Godot keeps the build's depths; this is the deliberate, opt-in divergence.
	std::vector<float> dry(size_t(32) * 32, -std::numeric_limits<float>::infinity());
	grid.setWaterLevels(dry);
	CHECK(!grid.cellWet(NavAt(20, 20)));
	CHECK(grid.cellValue(shallow, 1) != 0 || grid.layer(1).land[size_t(shallow)] == 0);
}

EI_TEST_CASE(testNavWaterLevelsMatchABuild, "AUD-53b0729: a water level change gives the cells a fresh build's liquid type and cost") {
	nav::CellSource s = NavFlat(32);
	s.water.assign(size_t(32) * 32, -std::numeric_limits<float>::infinity());
	s.waterMaterial.assign(s.water.size(), 255);
	s.liquidGround.assign(s.water.size(), 255);
	const size_t q = size_t(10) * 32 + 22;
	s.waterMaterial[q] = 3;
	s.liquidGround[q] = 9;
	s.liquidApplies[3] = 1;
	s.costOf[9] = 35;
	const auto levels = [](float z) {
		std::vector<float> w(size_t(32) * 32, -std::numeric_limits<float>::infinity());
		w[size_t(10) * 32 + 22] = z;
		return w;
	};
	const auto built = [&](float z) {
		nav::CellSource at = s;
		at.water = levels(z);
		auto g = std::make_unique<Grid>();
		g->build(at, {});
		return g;
	};
	s.water = levels(0.7f);
	Grid grid;
	CHECK(grid.build(s, {}));
	const int w = grid.width();
	const size_t cell = size_t(20) * w + 44;
	CHECK(grid.liquidType()[cell] == 9 && grid.groundCost()[cell] == 35);
	for (const float z : {-100.0f, 0.7f, -100.0f, 0.5f}) {
		grid.setWaterLevels(levels(z));
		const auto fresh = built(z);
		// Drained: dry ground, ground 0 and cost 2 (before: liquid 9 and cost 35 stayed); flooded again: the liquid's.
		CHECK(grid.liquidType()[cell] == fresh->liquidType()[cell]);
		CHECK(grid.groundCost()[cell] == fresh->groundCost()[cell]);
		CHECK(grid.cellGround(NavAt(44, 20)) == fresh->cellGround(NavAt(44, 20)));
		CHECK(grid.cellWet(NavAt(44, 20)) == fresh->cellWet(NavAt(44, 20)));
		CHECK(grid.cellValue(int(cell), 3) == fresh->cellValue(int(cell), 3));
	}
}

EI_TEST_CASE(testNavObjects, "nav object spans, crowns and floors") {
	const nav::CellSource s = NavFlat(32);
	std::vector<nav::ObjectSource> objects;
	objects.push_back({NavObject(1, 8, 8), NavBox("body", 1.0f, 0.0f, 3.0f)});
	objects.push_back({NavObject(2, 16, 8), NavBox("crown_top", 1.0f, 0.0f, 3.0f)});
	objects.push_back({NavObject(3, 24, 8), NavBox("empty_marker", 1.0f, 0.0f, 3.0f)});
	objects.push_back({NavObject(4, 8, 16), NavBox("base_deck", 1.0f, 0.0f, 1.0f)});
	objects.push_back({NavObject(5, 16, 16), NavBox("body", 1.0f, 4.0f, 6.0f)});  // over a class 3 body
	Grid grid;
	CHECK(grid.build(s, objects));
	CHECK(grid.footprints() == 5);
	const int w = grid.width();
	const auto idx = [w](float x, float y) { return int(y * 2) * w + int(x * 2); };
	CHECK(grid.spansAt(idx(8, 8)) != nullptr);
	CHECK(grid.layer(3).raw[size_t(idx(8, 8))] == 1);
	CHECK(grid.layer(3).land[size_t(idx(8, 8))] == 1);
	CHECK(grid.spansAt(idx(16, 8)) != nullptr && (*grid.spansAt(idx(16, 8)))[0].kind == 2);
	CHECK(grid.layer(3).land[size_t(idx(16, 8))] == 0);
	CHECK(grid.spansAt(idx(24, 8)) == nullptr);
	CHECK(grid.layer(3).land[size_t(idx(24, 8))] == 0);
	// The floor: height rises to its top, the ground becomes road.
	CHECK(grid.floorCells() > 0);
	CHECK(grid.heightSteps()[size_t(idx(8, 16))] == 10);
	CHECK(grid.groundCost()[size_t(idx(8, 16))] == s.costOf[nav::FloorGround]);
	CHECK(grid.cellGround({8, 16}) == nav::FloorGround);
	CHECK(near(float(grid.quantizedCellHeight({8, 16})), 1.0f));
	// A span over the body costs nothing; class 7 (6 m) still hits it.
	CHECK(grid.spansAt(idx(16, 16)) != nullptr);
	CHECK(grid.layer(3).land[size_t(idx(16, 16))] == 0);
	CHECK(grid.layer(7).raw[size_t(idx(16, 16))] == 1);
	// NavGrid.ray: clear over flat ground, stopped by a body, 0.99 through a crown, off the map 0.
	CHECK(grid.ray({2, 2}, 1.5, {6, 2}, 1.5) == 1.0);
	CHECK(grid.ray({5, 8}, 1.5, {11, 8}, 1.5) == 0.0001);
	CHECK(grid.ray({5, 8}, 3.5, {11, 8}, 3.5) == 1.0);
	const double crown = grid.ray({13, 8}, 1.5, {19, 8}, 1.5);
	CHECK(crown > 0.8 && crown < 0.99);
	CHECK(grid.ray({2, 2}, -0.5, {6, 2}, -0.5) == 0.0);  // at or below the ground
	CHECK(grid.ray({2, 2}, 1.5, {2000, 2}, 1.5) == 0.0);
	CHECK(grid.ray({2, 2}, 1.5, {2, 2}, 1.5) == 1.0);
	// Radius: half diagonal of the part's box.
	CHECK(near(float(grid.objectRadius(1)), std::sqrt(1.0f + 1.0f + 1.5f * 1.5f)));
	CHECK(std::isnan(grid.objectRadius(77)));
}

EI_TEST_CASE(testNavTurnOriginal, "nav turn pass costs captured from the original") {
	// tools/tests/nav_turn_native.gd: captured from the original x86 turn pass.
	Grid grid;
	CHECK(grid.build(NavFlat(16), {}));
	const int w = grid.width();
	const auto flat = [w](std::initializer_list<CellPos> cells) {
		std::vector<int32_t> out;
		for (const CellPos& c : cells) out.push_back(c.y * w + c.x);
		return out;
	};
	const PathQuery none;
	CHECK(grid.cellsCost(flat({{3, 6}, {4, 6}, {5, 6}, {6, 6}}), 0.0, nav::centerOf(CellPos{6, 6}), 3, false, none) == 6144);
	CHECK(grid.cellsCost(flat({{3, 6}, {4, 6}, {4, 7}, {5, 7}}), 0.0, nav::centerOf(CellPos{5, 7}), 3, false, none) == 4338);
	CHECK(grid.cellsCost(flat({{3, 6}, {4, 6}, {5, 7}, {6, 7}, {7, 8}, {8, 8}}), 0.0, nav::centerOf(CellPos{8, 8}), 3, false, none) == 10966);
}

// Port audit AUD-b50ee82: an edit renumbers the components, so the cached bounds of one small
// component must not be used for another that later takes its number.
EI_TEST_CASE(testNavRelocationBoundsAfterEdit, "nav relocation bounds are renewed with the components") {
	nav::CellSource s = NavFlat(64);
	s.costOf[5] = 100;
	const auto ring = [&](int lo, int hi) {
		for (int q = lo; q <= hi; ++q) {
			NavSetQuad(s, q, lo, 5);
			NavSetQuad(s, q, hi, 5);
			NavSetQuad(s, lo, q, 5);
			NavSetQuad(s, hi, q, 5);
		}
	};
	ring(2, 12);   // room A, far from the goal
	ring(40, 50);  // room B, next to it
	const PathQuery fromA = NavQuery(NavAt(14, 14), NavAt(60, 14));
	const PathQuery fromB = NavQuery(NavAt(90, 90), NavAt(112, 112));
	const MobObject edit = NavObject(11, 60.0f, 8.0f);
	const auto box = NavBox("body", 0.75f, 0.0f, 3.0f);

	Grid warm;
	CHECK(warm.build(s, {}));
	const nav::GoalRelocation first = warm.relocateGoal(fromA, true);
	CHECK(first.ok && first.cell.x < 25 && first.cell.y < 25);
	CHECK(warm.addObject(edit, box) == 11);
	const nav::GoalRelocation warmB = warm.relocateGoal(fromB, true);

	Grid fresh;
	CHECK(fresh.build(s, {}));
	CHECK(fresh.addObject(edit, box) == 11);
	const nav::GoalRelocation freshB = fresh.relocateGoal(fromB, true);
	CHECK(freshB.ok && freshB.cell.x >= 82 && freshB.cell.x < 100 && freshB.cell.y >= 82 && freshB.cell.y < 100);
	CHECK(warmB.ok == freshB.ok && warmB.cell == freshB.cell && warmB.point.x == freshB.point.x && warmB.point.y == freshB.point.y);
}

EI_TEST_CASE(testNavSearch, "nav direct window, block route, relocation and limits") {
	nav::CellSource s = NavFlat(128);
	Grid open;
	CHECK(open.build(s, {}));
	const int w = open.width();
	// Straight: every cell, the real end kept, and the turn pass's cost.
	const PathResult straight = open.findPath(NavQuery(NavAt(20, 20), {14.3f, 10.25f}, 3, 0.0));
	CHECK(straight.cells.size() == 9);
	CHECK(straight.path.back().x == 14.3f);
	CHECK(straight.blocks == 0);
	CHECK(straight.turnCost == 8 * 0x800);
	CHECK(NavAdjacent(straight.cells, w));
	// A far goal goes by the block route.
	const PathResult far = open.findPath(NavQuery(NavAt(20, 20), NavAt(180, 150), 3, 0.0));
	CHECK(!far.empty());
	CHECK(far.blocks > 8);
	CHECK(NavAdjacent(far.cells, w));
	CHECK(far.cells.front() == 20 * w + 20);
	CHECK(far.cells.back() == 150 * w + 180);
	// The carrier refuses more blocks than the limit's cells.
	PathQuery limited = NavQuery(NavAt(20, 20), NavAt(180, 150), 3, 0.0);
	limited.limit = 5.0;
	CHECK(open.findPath(limited).empty());
	CHECK(Grid::pathFits(far, 1e6));
	CHECK(!Grid::pathFits(far, 5.0));
	// No path to where the unit already is.
	CHECK(open.findPath(NavQuery(NavAt(20, 20), NavAt(20, 20))).empty());

	// A wall with one gap: the route takes the gap and enters no closed cell.
	s.costOf[5] = 100;
	for (int qy = 0; qy < 128; ++qy)
		if (qy < 39 || qy > 41) NavSetQuad(s, 30, qy, 5);
	Grid walled;
	CHECK(walled.build(s, {}));
	const PathResult around = walled.findPath(NavQuery(NavAt(20, 20), NavAt(100, 20), 3, 0.0));
	CHECK(!around.empty());
	CHECK(NavAdjacent(around.cells, w));
	bool throughGap = false;
	for (int32_t c : around.cells) {
		CHECK(walled.layer(3).land[size_t(c)] == 0);
		if (c % w >= 60 && c % w <= 61 && c / w >= 78 && c / w <= 83) throughGap = true;
	}
	CHECK(throughGap);

	// A goal cut off from the mover relocates to the mover's side.
	for (int qy = 0; qy < 128; ++qy) NavSetQuad(s, 30, qy, 5);
	Grid sealed;
	CHECK(sealed.build(s, {}));
	const PathResult relocated = sealed.findPath(NavQuery(NavAt(20, 20), NavAt(100, 20), 3, 0.0));
	CHECK(!relocated.empty());
	CHECK(nav::cellOf(relocated.end).x < 60);
	// A closed goal cell: moved along the rays, the end inside the new cell towards the goal.
	const PathResult moved = sealed.findPath(NavQuery(NavAt(50, 20), NavAt(61, 20), 3, 0.0));
	CHECK(!moved.empty());
	CHECK(nav::cellOf(moved.end).x < 60);

	// The public relocation: an open goal stays, a closed one moves towards the mover.
	const nav::GoalRelocation same = sealed.relocateGoal(NavQuery(NavAt(50, 20), NavAt(55, 20)));
	CHECK(same.ok && same.cell == (CellPos{55, 20}) && same.point.x == NavAt(55, 20).x * 2.0f);
	// The rays take the nearest open cell, on either side of the wall ...
	const nav::GoalRelocation shifted = sealed.relocateGoal(NavQuery(NavAt(50, 20), NavAt(61, 20)));
	CHECK(shifted.ok && shifted.cell == (CellPos{63, 20}));
	CHECK(shifted.point.x == float(63.5 - 0.49));
	// ... and the second attempt only the mover's own component.
	const nav::GoalRelocation connected = sealed.relocateGoal(NavQuery(NavAt(50, 20), NavAt(61, 20)), true);
	CHECK(connected.ok && connected.cell.x < 59);
	CHECK(connected.point.x == float(double(float(connected.cell.x) + 0.5f) + 0.49));
	CHECK(!sealed.relocateGoal(NavQuery({-5, -5}, NavAt(61, 20))).ok);
	// Terrain cost steers, the flat table does not.
	nav::CellSource swamp = NavFlat(64);
	swamp.costOf[6] = 35;
	for (int qy = 0; qy < 10; ++qy)
		for (int qx = 14; qx < 18; ++qx) NavSetQuad(swamp, qx, qy, 6);
	Grid marsh;
	CHECK(marsh.build(swamp, {}));
	PathQuery wet = NavQuery(NavAt(16, 14), NavAt(40, 14), 3, 0.0);
	const PathResult dry = marsh.findPath(wet);
	wet.flat = true;
	const PathResult waded = marsh.findPath(wet);
	CHECK(!dry.empty() && !waded.empty());
	const auto highest = [&marsh](const std::vector<int32_t>& cells) {
		int y = 0;
		for (int32_t c : cells) y = std::max(y, c / marsh.width());
		return y;
	};
	CHECK(highest(dry.cells) >= 20);    // round the marsh
	CHECK(highest(waded.cells) < 20);   // through it
}

// GitHub #137: a unit standing in the nearer of two gaps. Without the block-route retry the carrier gives up
// within 15 cells of the start (no path: the order ends on the spot); with it the route takes the far gap.
// A party unit's fresh order retries once (native +0x6f), its later replans do not (+0x6e: no controller).
EI_TEST_CASE(testNavFreshOrderRetry, "nav fresh order retries a blocked block route") {
	nav::CellSource s = NavFlat(128);
	s.costOf[5] = 100;
	for (int qy = 0; qy < 128; ++qy)
		if (qy != 22 && qy != 23 && qy != 100 && qy != 101) NavSetQuad(s, 30, qy, 5);
	Grid grid;
	CHECK(grid.build(s, {}));
	nav::UnitInit stander;
	stander.pos = NavAt(61, 46);
	stander.radius = 1.0f;
	grid.trackUnit(grid.addUnit(stander));
	PathQuery q = NavQuery(NavAt(52, 46), NavAt(200, 46), 3, 0.0);
	q.moverRadius = 0.45;
	CHECK(grid.findPath(q).empty());
	q.retry = true;
	const PathResult far = grid.findPath(q);
	CHECK(!far.empty());
	int farthest = 0;
	for (int32_t c : far.cells) farthest = std::max(farthest, int(c / grid.width()));
	CHECK(farthest >= 200);
	// The hero's mover: no retry on a replan, the retry on a fresh order's first plan only.
	nav::UnitInit init;
	init.pos = NavAt(52, 46);
	init.radius = 0.45f;
	const int hero = grid.addUnit(init);
	grid.trackUnit(hero);
	nav::Mover mover(grid, hero);
	mover.partyUnit = true;
	CHECK(!mover.pathTo(NavAt(200, 46)));
	mover.freshOrder = true;
	CHECK(mover.pathTo(NavAt(200, 46)));
	CHECK(!mover.freshOrder);
	CHECK(!mover.pathTo(NavAt(200, 46)));
}

// AUD-1627236: the stick's move order (unit.gd order.line). A clear straight way is walked as one straight line at
// the unit's speed, the facing turning at its turn rate; a shut way, or a replan round a blocker, takes the search.
EI_TEST_CASE(testNavStickLineWalk, "nav the stick's move walks the clear straight line and searches otherwise") {
	nav::CellSource s = NavFlat(64);
	for (int qy = 30; qy < 40; ++qy) NavSetQuad(s, 40, qy, 5);  // a wall north-east of the hero
	s.costOf[5] = 100;
	Grid grid;
	CHECK(grid.build(s, {}));
	nav::UnitInit init;
	init.pos = NavAt(20, 40);
	init.radius = 0.45f;
	const int hero = grid.addUnit(init);
	grid.trackUnit(hero);
	nav::Mover mover(grid, hero);
	mover.partyUnit = true;
	mover.base = 0.4;    // a running hero: 0.2 m a tick
	mover.turn = 0.004 * nav::RotateSpeedMult;
	mover.facing = 3.14159265358979;  // facing away from the goal
	const Vec2 start = NavAt(20, 40), goal = NavAt(50, 52);  // an oblique open line, south of the wall
	CHECK(grid.directLine(hero, goal));
	// Without the flag the order searches and walks the cell spline.
	CHECK(mover.pathTo(goal) && !mover.walkingLine());
	mover.clear();
	mover.line = true;
	CHECK(mover.pathTo(goal));
	CHECK(mover.walkingLine() && mover.path.size() == 1 && mover.hasMotion());
	if (!mover.path.empty()) CHECK(mover.path[0].x == goal.x && mover.path[0].y == goal.y);
	const double dx = double(goal.x - start.x), dy = double(goal.y - start.y), length = std::sqrt(dx * dx + dy * dy);
	// future_pos on the line: speed * ticks toward the goal.
	const Vec2 ahead = mover.future(5).p;
	CHECK(std::abs(std::hypot(double(ahead.x - start.x), double(ahead.y - start.y)) - 1.0) < 0.001);
	int ticks = 0;
	double previousFacing = mover.facing;
	bool turnedGradually = true;
	nav::Mover::Step step;
	while (ticks < 200) {
		mover.moving = false;
		step = mover.stepAlongPath(1.0);
		++ticks;
		CHECK(!step.blocked && !step.vetoed);
		const Vec2 at = grid.unit(hero).pos;
		// Every step lies on the straight line from the start (cross product ~0).
		CHECK(std::abs((double(at.x - start.x) * dy - double(at.y - start.y) * dx) / length) < 0.001);
		const double change = std::abs(std::remainder(mover.facing - previousFacing, 2 * 3.14159265358979));
		turnedGradually = turnedGradually && change <= mover.turn + 1e-9;
		previousFacing = mover.facing;
		if (step.arrived) break;
		CHECK(std::abs(mover.moveSpeed - 0.4 * nav::SpeedScale) < 1e-9);
	}
	CHECK(turnedGradually);
	CHECK(step.arrived && !mover.walkingLine());
	CHECK(ticks == int(std::ceil(length / 0.2)));
	CHECK(grid.unit(hero).pos.x == goal.x && grid.unit(hero).pos.y == goal.y);
	CHECK(std::abs(std::remainder(mover.facing - std::atan2(dy, dx), 2 * 3.14159265358979)) < 1e-6);
	// A unit standing on the line stops the walk; the replan round it (hasAvoidAt) searches.
	nav::UnitInit standerInit;
	standerInit.pos = NavAt(35, 46);
	standerInit.radius = 0.5f;
	grid.setUnitPos(hero, start);
	grid.trackUnit(hero);
	mover.clear();
	CHECK(mover.pathTo(goal) && mover.walkingLine());
	const int stander = grid.addUnit(standerInit);
	grid.trackUnit(stander);
	for (int i = 0; i < 200 && !step.blocked; ++i) step = mover.stepAlongPath(1.0);
	CHECK(step.blocked && step.blocker.unit == stander);
	mover.hasAvoidAt = true;
	mover.avoidAt = step.blockedAt;
	CHECK(mover.pathTo(goal) && !mover.walkingLine());
	// A way the wall shuts is searched even with the flag.
	mover.hasAvoidAt = false;
	grid.removeUnit(stander);
	grid.setUnitPos(hero, start);
	grid.trackUnit(hero);
	const Vec2 pastWall = NavAt(100, 70);
	CHECK(!grid.directLine(hero, pastWall));
	mover.clear();
	CHECK(mover.pathTo(pastWall) && !mover.walkingLine() && mover.path.size() > 1);
}

EI_TEST_CASE(testNavPartialRouteGoesOn, "nav a partial route far from the start is marked, and planned on from its end") {
	// GitHub #137, 5b9c90 / 5bb900: a unit stands in the only gap 41 cells out. The carrier's window fails past 15
	// cells, so the route stops short (partial, no retry); the walk then plans on toward the goal from that end.
	nav::CellSource s = NavFlat(128);
	s.costOf[5] = 100;
	for (int qy = 0; qy < 128; ++qy)
		if (qy != 22 && qy != 23) NavSetQuad(s, 30, qy, 5);
	Grid grid;
	CHECK(grid.build(s, {}));
	nav::UnitInit stander;
	stander.pos = NavAt(61, 46);
	stander.radius = 1.0f;
	const int blocker = grid.addUnit(stander);
	grid.trackUnit(blocker);
	nav::UnitInit init;
	init.pos = NavAt(20, 46);
	init.radius = 0.45f;
	const int hero = grid.addUnit(init);
	grid.trackUnit(hero);
	nav::Mover mover(grid, hero);
	mover.partyUnit = true;
	const PathResult part = mover.plan(NavAt(200, 46));
	CHECK(!part.empty() && part.partial && mover.incomplete);
	if (!part.empty()) CHECK(part.end.x < NavAt(61, 46).x);
	// The way opens; the plan from the partial end reaches the goal and is not partial.
	grid.removeUnit(blocker);
	if (!part.empty()) grid.setUnitPos(hero, part.end);
	grid.trackUnit(hero);
	const PathResult on = mover.plan(NavAt(200, 46));
	CHECK(!on.empty() && !on.partial && !mover.incomplete);
	if (!on.empty()) CHECK(std::abs(on.end.x - NavAt(200, 46).x) < 1.0f && std::abs(on.end.y - NavAt(200, 46).y) < 1.0f);
}

// GitHub #260: on smooth hills (a valley and saddle field like gz8g's) the original's block graph, one
// representative per 8-cell block and an edge only where two meet within a 25-cell window both ways, cuts ground the
// cells walk: the planner moved this goal (the cells reach it) to the start's side of the cut, 47 m short. A fresh
// order now looks over every cell and arrives; a replan keeps the native planner's answer.
EI_TEST_CASE(testNavCutBlockGraph, "nav fresh order reaches a goal past a cut in the block graph") {
	const auto D2 = [](Vec2 a, Vec2 b) { return double(a.x - b.x) * (a.x - b.x) + double(a.y - b.y) * (a.y - b.y); };
	const int quads = 160;
	nav::CellSource s = NavFlat(quads);
	const float amp = 6.0f;
	for (int y = 0; y <= quads; ++y)
		for (int x = 0; x <= quads; ++x)
			s.heights[size_t(y) * (quads + 1) + x] = amp * (std::sin(x / 6.0f) * std::cos(y / 7.5f) + 0.5f * std::sin((x + y) / 4.3f)) + amp * 2;
	Grid grid;
	CHECK(grid.build(s, {}));
	const Vec2 from = NavAt(29, 184), to = NavAt(138, 208);
	PathQuery q = NavQuery(from, to, 3, 1.0);
	const PathResult native = grid.findPath(q);
	CHECK(!native.empty() && !native.cellSearch);
	CHECK(D2(native.end, to) > 10.0 * 10.0);  // the native planner stops on the start's side
	// An AI plan (retry, set for every AI search) keeps the native answer: no cell search.
	q.retry = true;
	const PathResult ai = grid.findPath(q);
	CHECK(grid.cellSearches == 0 && !ai.cellSearch && D2(ai.end, to) > 10.0 * 10.0);
	q.reachGoal = true;
	const int searches = grid.cellSearches;
	const PathResult fresh = grid.findPath(q);
	CHECK(grid.cellSearches == searches + 1);
	CHECK(fresh.cellSearch && !fresh.empty());
	CHECK(D2(fresh.end, to) < 0.01);
	CHECK(NavAdjacent(fresh.cells, grid.width()));
	CHECK(fresh.cells.front() == int32_t(grid.width() * 184 + 29) && fresh.cells.back() == int32_t(grid.width() * 208 + 138));
	for (size_t i = 1; i < fresh.cells.size(); ++i) CHECK(grid.stepCost(fresh.cells[i - 1], fresh.cells[i], 3, false) >= 0);
	CHECK(fresh.turnCost >= 0 && fresh.turnCost < nav::NoRoute);
	// A goal the native planner reaches does not search the cells.
	PathQuery near = NavQuery(from, NavAt(40, 184), 3, 1.0);
	near.reachGoal = true;
	const int before = grid.cellSearches;
	const PathResult direct = grid.findPath(near);
	CHECK(!direct.empty() && !direct.cellSearch && grid.cellSearches == before);
	// Through the movers: the party unit's fresh order arrives, its replan and an AI unit's plan do not search.
	nav::UnitInit init;
	init.pos = from;
	init.radius = 0.45f;
	const int hero = grid.addUnit(init);
	grid.trackUnit(hero);
	nav::Mover mover(grid, hero);
	mover.partyUnit = true;
	mover.freshOrder = true;
	const int beforeHero = grid.cellSearches;
	CHECK(mover.pathTo(to));
	CHECK(grid.cellSearches == beforeHero + 1 && D2(mover.path.back(), to) < 0.01);
	CHECK(mover.pathTo(to) && grid.cellSearches == beforeHero + 1);  // the replan: native, short of the goal
	nav::Mover monster(grid, hero);
	CHECK(monster.pathTo(to) && grid.cellSearches == beforeHero + 1);
	// An open 256-quad map, the goal walled off: the search floods the start's whole side once.
	nav::CellSource open = NavFlat(256);
	open.costOf[5] = 100;
	for (int qy = 0; qy < 256; ++qy) NavSetQuad(open, 250, qy, 5);
	Grid wide;
	CHECK(wide.build(open, {}));
	const auto began = std::chrono::steady_clock::now();
	CHECK(wide.cellRoute(nav::cellOf(NavAt(4, 4)), nav::cellOf(NavAt(508, 500)), 3, false).empty());
	const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
	// The rest of a group ordered there: their starts lie in that flood, so they fail without another.
	CHECK(wide.cellRoute(nav::cellOf(NavAt(6, 5)), nav::cellOf(NavAt(508, 500)), 3, false).empty());
	CHECK(wide.cellRoute(nav::cellOf(NavAt(300, 200)), nav::cellOf(NavAt(508, 500)), 3, false).empty());
	CHECK(wide.cellSearchMemoHits == 2);
	// Another goal, or any edit of the grid, searches again.
	CHECK(!wide.cellRoute(nav::cellOf(NavAt(6, 5)), nav::cellOf(NavAt(400, 400)), 3, false).empty());
	wide.updateRegion({0, 0, 4, 4});
	CHECK(wide.cellRoute(nav::cellOf(NavAt(6, 5)), nav::cellOf(NavAt(508, 500)), 3, false).empty());
	CHECK(wide.cellSearchMemoHits == 2);
	std::printf("  cut block graph: native end %.1f m short, fresh order %zu cells; walled-off search %.1f ms\n",
		std::sqrt(D2(native.end, to)), fresh.cells.size(), ms);
}

// The unit stamps of a big fight: 160 units of mixed radii, a quarter of them moving, and 240
// searches through them with the movers' own radii, lifted targets, moving windows, retries and
// facings. The routes and turn costs hash to what the per-cell stamp painter gave; paintStamps
// now bounds each unit's 16 x 16 stamp to the window and its clip once (the 2x big-fight profile
// spent two thirds of every search painting), and the routes must not move by a cell.
EI_TEST_CASE(testNavCrowdStampsGolden, "nav crowd stamps keep the per-cell painter's routes") {
	nav::CellSource s = NavFlat(96);
	s.costOf[5] = 100;
	for (int qy = 10; qy < 86; ++qy)
		if (qy % 11 != 0) NavSetQuad(s, 48, qy, 5);  // a wall with gaps
	Grid grid;
	CHECK(grid.build(s, {}));
	uint32_t seed = 12345;
	const auto next = [&] { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
	// A point drawn as the golden was: y first, then x. NavAt(next(), next()) left the order to the compiler
	// (MSVC evaluates arguments right to left, clang left to right), so clang swapped every point (CL-999).
	const auto nextPoint = [&] {
		const int y = int(next() % 176) + 8;
		const int x = int(next() % 176) + 8;
		return NavAt(x, y);
	};
	std::vector<int> units;
	for (int i = 0; i < 160; ++i) {
		nav::UnitInit init;
		init.pos = nextPoint();
		init.radius = 0.25f + float(next() % 100) / 100.0f;
		init.moving = next() % 4 == 0;
		const int u = grid.addUnit(init);
		grid.trackUnit(u);
		units.push_back(u);
	}
	uint64_t hash = 1469598103934665603ull;
	const auto mix = [&](uint64_t v) { hash = (hash ^ v) * 1099511628211ull; };
	int found = 0;
	for (int q = 0; q < 240; ++q) {
		const int mover = units[size_t(next() % units.size())];
		const Vec2 to = nextPoint();
		const double facing = q % 3 == 0 ? std::numeric_limits<double>::quiet_NaN() : double(next() % 628) / 100.0;
		PathQuery query = NavQuery(grid.unit(mover).pos, to, 3, facing);
		query.moverRadius = grid.unit(mover).radius;
		query.lifted.push_back(mover);
		if (q % 4 == 1) query.lifted.push_back(units[size_t(next() % units.size())]);
		if (q % 5 == 2) {
			query.hasMovingAt = true;
			query.movingAt = grid.unit(units[size_t(next() % units.size())]).pos;
		}
		query.retry = q % 2 == 0;
		query.flat = q % 7 == 3;
		const PathResult r = grid.findPath(query);
		found += !r.empty();
		mix(r.cells.size());
		for (int32_t c : r.cells) mix(uint64_t(uint32_t(c)));
		mix(uint64_t(uint32_t(r.turnCost)));
	}
	std::printf("  crowd golden %d routes hash %016llx\n", found, (unsigned long long)hash);
	CHECK(found > 120);
	CHECK(hash == 0x8243cc52b4fce3bbull);  // crowd golden
}

EI_TEST_CASE(testNavStamps, "nav unit stamps, lifting and the moving window") {
	Grid grid;
	CHECK(grid.build(NavFlat(32), {}));
	const int w = grid.width();
	nav::UnitInit init;
	init.pos = NavAt(30, 20);
	init.radius = 0.45f;
	const int blocker = grid.addUnit(init);
	grid.trackUnit(blocker);
	CHECK(grid.unit(blocker).occupied == (CellPos{30, 20}));
	CHECK(!grid.walkable(NavAt(30, 20)));
	CHECK(grid.walkable(NavAt(40, 20)));
	// A straight route bends round the stamp.
	PathQuery q = NavQuery(NavAt(20, 20), NavAt(40, 20), 3, 0.0);
	q.moverRadius = 0.45;
	const PathResult around = grid.findPath(q);
	CHECK(!around.empty());
	const int threshold = nav::stampThreshold(0.45);
	for (int32_t c : around.cells) {
		const int dx = c % w - 30, dy = c / w - 20;
		CHECK(nav::stampValue(nav::stampKey(0.45f), dx, dy) <= threshold);
	}
	const auto onRow = [w](const std::vector<int32_t>& cells) {
		for (int32_t c : cells)
			if (c / w != 20) return false;
		return true;
	};
	CHECK(!onRow(around.cells));
	// Lifted (an attack's target) the same route is straight.
	q.lifted = {blocker};
	const PathResult straight = grid.findPath(q);
	CHECK(straight.cells.size() == 21);
	CHECK(onRow(straight.cells));
	q.lifted.clear();
	// A goal on the stamp relocates; the end is inside the new cell, towards the goal.
	PathQuery onUnit = NavQuery(NavAt(20, 20), NavAt(30, 20), 3, 0.0);
	onUnit.moverRadius = 0.45;
	const PathResult beside = grid.findPath(onUnit);
	CHECK(!beside.empty());
	CHECK(nav::cellOf(beside.end) != (CellPos{30, 20}));
	const Vec2 unsnapped = nav::centerOf(nav::cellOf(beside.end));
	CHECK(beside.end.x != unsnapped.x);
	// Moving units stamp only inside the moving window round the blocked point.
	grid.setUnitMoving(blocker, true);
	grid.trackUnit(blocker);
	CHECK(grid.unit(blocker).occupied.x == -1);
	CHECK(grid.walkable(NavAt(30, 20)));
	PathQuery pass = NavQuery(NavAt(20, 20), NavAt(40, 20), 3, 0.0);
	pass.moverRadius = 0.45;
	CHECK(onRow(grid.findPath(pass).cells));
	pass.hasMovingAt = true;
	pass.movingAt = NavAt(30, 20);
	CHECK(!onRow(grid.findPath(pass).cells));
	// nearest_walkable lifts a mover's own stamp.
	grid.setUnitMoving(blocker, false);
	grid.trackUnit(blocker);
	const Vec2 own = grid.nearestWalkableFor(blocker, NavAt(30, 20), 6.0, 3);
	CHECK(own.x == NavAt(30, 20).x);
	CHECK(grid.nearestWalkable(NavAt(30, 20), 6.0, 3).x != NavAt(30, 20).x);
	// A unit under the placement stamp is placed in the ordered nearest cell.
	const nav::Placement placed = grid.placeUnit(NavAt(20, 20), NavAt(30, 20), 3, 0.45);
	CHECK(placed.ok);
	CHECK(placed.point.x != NavAt(30, 20).x || placed.point.y != NavAt(30, 20).y);
	// removeUnit clears the occupancy.
	grid.removeUnit(blocker);
	CHECK(grid.walkable(NavAt(30, 20)));
	CHECK(grid.unitsAround(NavAt(30, 20), 2.0).empty());
}

EI_TEST_CASE(testNavStepBlocker, "nav step blocker: same cell, stamps, separating overlap") {
	Grid grid;
	CHECK(grid.build(NavFlat(32), {}));
	nav::UnitInit a;
	a.pos = NavAt(30, 20);
	a.radius = 0.45f;
	const int mover = grid.addUnit(a);
	nav::UnitInit b = a;
	b.pos = {a.pos.x + 0.9f, a.pos.y};
	const int other = grid.addUnit(b);
	grid.trackUnit(mover);
	grid.trackUnit(other);
	// The own cell is always free.
	CHECK(!grid.stepBlocker(mover, {a.pos.x + 0.02f, a.pos.y}));
	// Into the other unit: blocked by the standing layer.
	const nav::BlockHit head = grid.stepBlocker(mover, {a.pos.x + 0.5f, a.pos.y});
	CHECK(head.unit == other && head.standing);
	// Away from it: the stamp falls.
	CHECK(!grid.stepBlocker(mover, {a.pos.x - 0.5f, a.pos.y}));
	// The moving layer reports not standing.
	grid.setUnitMoving(other, true);
	const nav::BlockHit moving = grid.stepBlocker(mover, {a.pos.x + 0.5f, a.pos.y});
	CHECK(moving.unit == other && !moving.standing);
	grid.setUnitMoving(other, false);
	// Overlapping bodies may separate even when the quantized stamp rises.
	grid.setUnitPos(other, {a.pos.x + 0.2f, a.pos.y});
	grid.trackUnit(other);
	CHECK(!grid.stepBlocker(mover, {a.pos.x - 0.6f, a.pos.y}));
	// A dead unit stamps nothing.
	grid.setUnitDead(other, true);
	CHECK(!grid.stepBlocker(mover, {a.pos.x + 0.5f, a.pos.y}));
	grid.setUnitDead(other, false);
	// Direct control's sweep.
	grid.setUnitPos(other, {a.pos.x + 2.0f, a.pos.y});
	CHECK(grid.steeringBlocker(mover, {a.pos.x + 3.0f, a.pos.y}) == other);
	CHECK(grid.steeringBlocker(mover, {a.pos.x - 1.0f, a.pos.y}) == -1);
}

EI_TEST_CASE(testNavBlockedDecisions, "nav wait, replan and queue decisions") {
	nav::BlockInput in;
	in.self = 0;
	in.blocker = 1;
	std::vector<int> waits{-1, -1};
	in.waitingFor = [&waits](int who) { return waits[size_t(who)]; };
	// A standing blocker: plan round it, not through the moving layer.
	in.standing = true;
	nav::BlockDecision d = nav::decideBlocked(in);
	CHECK(d.action == nav::BlockDecision::Replan && !d.hasMovingAt);
	// A moving, equally fast one: wait.
	in.standing = false;
	d = nav::decideBlocked(in);
	CHECK(d.action == nav::BlockDecision::Idle);
	// Faster: plan round its spot.
	in.speed = 2;
	in.blockerSpeed = 1;
	d = nav::decideBlocked(in);
	CHECK(d.action == nav::BlockDecision::Replan && d.hasMovingAt);
	in.speed = 1;
	// Head on, the larger uid replans.
	in.headOn = true;
	in.uid = 5;
	in.blockerUid = 4;
	CHECK(nav::decideBlocked(in).action == nav::BlockDecision::Replan);
	in.uid = 3;
	CHECK(nav::decideBlocked(in).action == nav::BlockDecision::Idle);
	in.headOn = false;
	// Two attackers of one far target queue.
	in.hasAttackTarget = true;
	in.blockerSharesTarget = true;
	in.distanceToTarget = 8.0;
	in.standing = true;
	CHECK(nav::decideBlocked(in).action == nav::BlockDecision::Queue);
	// A swing in progress or a near target does not queue.
	in.blockerSwinging = true;
	CHECK(nav::decideBlocked(in).action == nav::BlockDecision::Replan);
	in.blockerSwinging = false;
	in.distanceToTarget = 7.0;
	CHECK(nav::decideBlocked(in).action == nav::BlockDecision::Replan);
	in.distanceToTarget = 8.0;
	// A queue cycle cancels both waits and plans round the moving layer.
	waits[1] = 0;
	d = nav::decideBlocked(in);
	CHECK(d.action == nav::BlockDecision::Replan && d.cancelWaits && d.hasMovingAt);
	waits[1] = -1;
	// Already queued behind this blocker, or a fresh leader of its follower: hold.
	waits[0] = 1;
	CHECK(nav::decideBlocked(in).action == nav::BlockDecision::Idle);
	waits[0] = -1;
	in.freshLeaderOfBlocker = true;
	CHECK(nav::decideBlocked(in).action == nav::BlockDecision::Idle);
	// Head-on test geometry.
	CHECK(nav::headOn(true, {1, 0}, {0, 0}, true, {1, 0}, {2, 0}));
	CHECK(!nav::headOn(true, {1, 0}, {0, 0}, true, {3, 0}, {2, 0}));
	CHECK(!nav::headOn(false, {1, 0}, {0, 0}, true, {1, 0}, {2, 0}));
	// The group retry window.
	nav::GroupRetry retry;
	CHECK(!retry.retry(10.0, false, true));
	CHECK(!retry.retry(10.0, true, false));
	CHECK(retry.retry(10.0, true, true));
	CHECK(near(float(retry.nextAt), 10.2f));
	CHECK(retry.retry(11.9, true, true));
	CHECK(!retry.retry(12.0, true, true));
	retry.reset();
	CHECK(retry.retry(12.0, true, true));
}

EI_TEST_CASE(testNavSpline, "nav spline nodes, initial turn and sampling") {
	const std::vector<CellPos> cells{{10, 10}, {11, 10}, {12, 10}, {13, 10}};
	const std::vector<int> values{512, 512, 512, 512};
	nav::Spline spline;
	spline.build(nav::centerOf(cells[0]), nav::centerOf(cells[3]), cells.data(), cells.size(), values.data(), values.size(), 0.5, 50.0, 0.0);
	// Facing along the line: no turn, one straight control run.
	CHECK(spline.initialTurn() == 0.0);
	CHECK(near(float(spline.duration()), 6.0f, 0.001f));
	CHECK(spline.nodes().size() == 4);
	const nav::SplineSample mid = spline.sample(3.0);
	CHECK(mid.active && !mid.turning);
	CHECK(near(mid.p.x, 6.0f, 0.001f));
	CHECK(near(mid.p.y, 5.25f, 0.001f));
	const nav::SplineSample end = spline.sample(100.0);
	CHECK(!end.active);
	CHECK(end.p.x == nav::centerOf(cells[3]).x);
	// Facing away: it turns on the spot first, at turn rate, without moving.
	nav::Spline back;
	back.build(nav::centerOf(cells[0]), nav::centerOf(cells[3]), cells.data(), cells.size(), values.data(), values.size(), 0.5, 1.0, 3.0);
	CHECK(std::abs(back.initialTurn()) > 2.9);
	const nav::SplineSample turning = back.sample(1.0);
	CHECK(turning.turning && turning.active);
	CHECK(turning.p.x == nav::centerOf(cells[0]).x);
	CHECK(near(float(back.duration()), float(std::abs(back.initialTurn()) + 6.0), 0.01f));
	// A right angle bend adds control points and slows through the node.
	const std::vector<CellPos> bent{{10, 10}, {11, 10}, {11, 11}, {11, 12}};
	nav::Spline corner;
	corner.build(nav::centerOf(bent[0]), nav::centerOf(bent[3]), bent.data(), bent.size(), values.data(), values.size(), 0.5, 0.3, 0.0);
	CHECK(corner.controls().size() > 2);
	double lowest = 1e9;
	for (const nav::Spline::Node& node : corner.nodes()) lowest = std::min(lowest, node.v);
	CHECK(lowest < 0.5);
	// Values scale node speed: a slow cell halves it.
	const std::vector<int> slow{256, 512, 512, 512};
	nav::Spline slower;
	slower.build(nav::centerOf(cells[0]), nav::centerOf(cells[3]), cells.data(), cells.size(), slow.data(), slow.size(), 0.5, 50.0, 0.0);
	CHECK(slower.nodes()[0].v == 0.25);
	CHECK(slower.duration() > spline.duration());
	// Empty.
	nav::Spline empty;
	empty.build({1, 1}, {2, 2}, nullptr, 0, nullptr, 0, 0.5, 1.0, 0.5);
	CHECK(!empty.sample(1.0).active);
	CHECK(empty.duration() == 0.0);
}

EI_TEST_CASE(testNavMover, "nav mover batching, arrival, blocking and rebuild") {
	Grid grid;
	CHECK(grid.build(NavFlat(64), {}));
	nav::UnitInit init;
	init.pos = NavAt(20, 20);
	init.radius = 0.45f;
	const int unit = grid.addUnit(init);
	grid.trackUnit(unit);
	nav::Mover mover(grid, unit);
	mover.base = nav::moveBase(0.4, 1.0, 1.0);
	mover.turn = mover.base * nav::RotateSpeedMult;
	const Vec2 goal{55.3f, 10.25f};
	CHECK(mover.pathTo(goal));
	CHECK(mover.pathLimit == 1e6);
	const size_t total = mover.path.size();
	CHECK(total > nav::SplineBatch * 2);
	Vec2 last = init.pos;
	int ticks = 0, batches = 0;
	int lastOffset = 0;
	bool arrived = false;
	while (!arrived && ticks < 5000) {
		grid.setUnitMoving(unit, false);
		mover.moving = false;
		mover.moveSpeed = 0;
		const nav::Mover::Step step = mover.stepAlongPath(1.0);
		grid.trackUnit(unit);
		CHECK(!step.blocked);
		arrived = step.arrived;
		++ticks;
		const Vec2 now = grid.unit(unit).pos;
		CHECK(now.x >= last.x - 0.001f);
		last = now;
		if (!arrived) {
			CHECK(mover.hasMotion());
			CHECK(mover.motionCount() <= nav::SplineBatch);
			if (mover.motionOffset() != lastOffset) {
				// Batches overlap by one cell.
				CHECK((mover.motionOffset() - lastOffset) % (nav::SplineBatch - 1) == 0);
				lastOffset = mover.motionOffset();
				++batches;
			}
			CHECK(mover.moveSpeed > 0);
			CHECK(mover.path.size() <= total);
		}
	}
	CHECK(arrived);
	CHECK(batches >= 2);
	CHECK(mover.path.empty());
	CHECK(!mover.hasMotion());
	CHECK(grid.unit(unit).pos.x == goal.x && grid.unit(unit).pos.y == goal.y);
	// future(): a standing unit predicts its own spot, a walking one its path.
	CHECK(mover.future(10).p.x == goal.x);
	CHECK(mover.pathTo(NavAt(40, 20)));
	grid.setUnitMoving(unit, false);
	mover.stepAlongPath(1.0);
	const nav::SplineSample ahead = mover.future(5);
	// future_pos past the path's end: the end, where it will have stopped, marked inactive.
	const nav::SplineSample beyond = mover.future(100000);
	CHECK(!beyond.active);
	CHECK(std::abs(beyond.p.x - NavAt(40, 20).x) < 0.5f && std::abs(beyond.p.y - NavAt(40, 20).y) < 0.5f);
	CHECK(ahead.active);
	// Speed changes rebuild from where the unit stands, without a search.
	const Vec2 before = grid.unit(unit).pos;
	mover.base *= 0.5;
	grid.setUnitMoving(unit, false);
	mover.stepAlongPath(1.0);
	CHECK(grid.unit(unit).pos.x != before.x || grid.unit(unit).pos.y != before.y);
	CHECK(mover.motionTick() <= 1.0 + 1e-9);
	// A standing unit on the path reports a block at the point it refused.
	Grid blocked;
	CHECK(blocked.build(NavFlat(32), {}));
	init.pos = NavAt(20, 20);
	const int walker = blocked.addUnit(init);
	blocked.trackUnit(walker);
	nav::Mover stepper(blocked, walker);
	stepper.base = 0.5;
	stepper.turn = 50;
	stepper.facing = 0;
	CHECK(stepper.pathTo(NavAt(30, 20)));
	nav::UnitInit wall = init;
	wall.pos = NavAt(22, 20);
	const int other = blocked.addUnit(wall);
	blocked.trackUnit(other);
	bool seen = false;
	for (int i = 0; i < 20 && !seen; ++i) {
		blocked.setUnitMoving(walker, false);
		const nav::Mover::Step step = stepper.stepAlongPath(1.0);
		blocked.trackUnit(walker);
		if (step.blocked) {
			seen = true;
			CHECK(step.blocker.unit == other);
			CHECK(step.blocker.standing);
		}
	}
	CHECK(seen);
	// A vetoed point fails the order at once.
	Grid veto;
	CHECK(veto.build(NavFlat(32), {}));
	init.pos = NavAt(20, 20);
	const int vetoed = veto.addUnit(init);
	nav::Mover limited(veto, vetoed);
	limited.base = 0.5;
	limited.turn = 50;
	CHECK(limited.pathTo(NavAt(30, 20)));
	const nav::Mover::Step refused = limited.stepAlongPath(1.0, [](Vec2) { return false; });
	CHECK(refused.vetoed && refused.arrived);
}

EI_TEST_CASE(testNavMoverTopology, "nav cached mover refuses a newly closed lift footprint") {
	const auto lift = NavObject(10, 16, 16, "LEVER");
	const auto model = NavLift(2.0f);
	const Vec2 goal = NavAt(58, 32);
	Grid grid, control;
	CHECK(grid.build(NavFlat(32), {{lift, model}}));
	CHECK(control.build(NavFlat(32), {{lift, model}}));
	const auto add = [](Grid& g, Vec2 pos) {
		nav::UnitInit init;
		init.pos = pos;
		init.radius = 0.45f;
		init.moveClass = 3;
		const int unit = g.addUnit(init);
		g.trackUnit(unit);
		return unit;
	};
	const int crossing = add(grid, NavAt(20, 32));
	const int adjacent = add(grid, NavAt(20, 39));
	const int unchanged = add(control, NavAt(20, 39));
	nav::Mover mover(grid, crossing), nearby(grid, adjacent), expected(control, unchanged);
	for (nav::Mover* m : {&mover, &nearby, &expected}) {
		m->base = nav::moveBase(0.4, 1.0, 1.0);
		m->turn = 1.0;
		m->facing = 3.141592653589793;
	}
	CHECK(mover.pathTo(goal));
	CHECK(nearby.pathTo(NavAt(44, 39)));
	CHECK(expected.pathTo(NavAt(44, 39)));
	const Vec2 start = grid.unit(crossing).pos;
	mover.stepAlongPath(1.0);
	CHECK(grid.unit(crossing).pos.x == start.x && grid.unit(crossing).pos.y == start.y);
	grid.setObjectMorph(10, 1.0f);
	CHECK(!grid.cellOpen(NavAt(32, 32), 3));
	const double turnTick = mover.motionTick();
	int calls = 0;
	const auto turn = mover.stepAlongPath(1.0, [&](Vec2) { ++calls; return true; });
	CHECK(calls == 1 && !turn.blocked && !turn.arrived);
	CHECK(mover.motionTick() > turnTick);
	CHECK(grid.unit(crossing).pos.x == start.x && grid.unit(crossing).pos.y == start.y);
	bool stopped = false, besideArrived = false;
	for (int i = 0; i < 500 && (!stopped || !besideArrived); ++i) {
		if (!stopped) {
			const double tick = mover.motionTick();
			const auto step = mover.stepAlongPath(1.0);
			grid.trackUnit(crossing);
			if (!grid.cellOpen(grid.unit(crossing).pos, 3)) {
				CHECK(grid.cellOpen(grid.unit(crossing).pos, 3));
				break;
			}
			CHECK(!step.blocked && !step.arrived);
			stopped = mover.motionTick() == tick;
		}
		if (!besideArrived) {
			const auto beside = nearby.stepAlongPath(1.0);
			const auto baseline = expected.stepAlongPath(1.0);
			grid.trackUnit(adjacent);
			control.trackUnit(unchanged);
			CHECK(beside.arrived == baseline.arrived && beside.blocked == baseline.blocked);
			CHECK(nearby.motionTick() == expected.motionTick() && nearby.facing == expected.facing
				&& nearby.moveSpeed == expected.moveSpeed && nearby.path.size() == expected.path.size());
			CHECK(grid.unit(adjacent).pos.x == control.unit(unchanged).pos.x && grid.unit(adjacent).pos.y == control.unit(unchanged).pos.y);
			besideArrived = beside.arrived;
		}
	}
	CHECK(stopped && besideArrived);
	if (stopped) {
		CHECK(mover.pathTo(goal));
		mover.stepAlongPath(0.0);
		bool arrived = false, crossedBatch = false;
		for (int i = 0; i < 500 && !arrived; ++i) {
			const auto forecast = mover.future(1.0);
			const auto step = mover.stepAlongPath(1.0);
			grid.trackUnit(crossing);
			const Vec2 at = grid.unit(crossing).pos;
			CHECK(grid.cellOpen(at, 3));
			CHECK(!step.blocked);
			CHECK(near(at.x, forecast.p.x) && near(at.y, forecast.p.y));
			crossedBatch = crossedBatch || mover.motionOffset() > 0;
			arrived = step.arrived;
		}
		CHECK(crossedBatch);
		CHECK(arrived && grid.unit(crossing).pos.x == goal.x && grid.unit(crossing).pos.y == goal.y);
	}

	// Both the high-speed logic step and the batched step can have open
	// endpoints on opposite sides of the closed lift.
	for (const double ticks : {1.0, 100.0}) {
		Grid batched;
		CHECK(batched.build(NavFlat(32), {{lift, model}}));
		const int runner = add(batched, start);
		nav::Mover fast(batched, runner);
		fast.base = ticks == 1.0 ? nav::moveBase(2.0, 10.0, 1.0) : 0.5;
		fast.turn = 50;
		CHECK(fast.pathTo(NavAt(44, 32)));
		fast.stepAlongPath(0.0);
		const Vec2 unchecked = fast.future(ticks).p;
		batched.setObjectMorph(10, 1.0f);
		CHECK(unchecked.x > 19.0f && batched.cellOpen(unchecked, 3));
		CHECK(batched.cellOpen(start, 3));
		const auto skipped = fast.stepAlongPath(ticks);
		CHECK(!skipped.arrived && !skipped.blocked);
		CHECK(batched.unit(runner).pos.x == start.x && batched.unit(runner).pos.y == start.y);
	}
}

EI_TEST_CASE(testNavMoverLiftedTopology, "nav cached object route preserves its lifted target exception") {
	const auto model = NavLift(2.0f);
	const Vec2 goal = NavAt(32, 32);
	for (const uint32_t nid : {10u, 0u}) {
		const auto lift = NavObject(nid, 16, 16, "LEVER");
		for (bool obstructed : {false, true}) {
			Grid grid;
			CHECK(grid.build(NavFlat(32), {}));
			const int64_t key = grid.addObject(lift, model);
			CHECK((key < 0) == (nid == 0));
			grid.setObjectMorph(key, 1.0f);
			nav::UnitInit init;
			init.pos = NavAt(20, 32);
			init.radius = 0.45f;
			init.moveClass = 3;
			const int walker = grid.addUnit(init);
			grid.trackUnit(walker);
			nav::Mover mover(grid, walker);
			mover.base = 0.5;
			mover.turn = 50;
			mover.path = mover.planToObject(goal, key).path;
			CHECK(!mover.path.empty() && !grid.cellOpen(goal, 3));
			// A different search lifts and restores the footprint without a real edit.
			auto unrelated = grid.findObjectPath(NavQuery(NavAt(20, 40), NavAt(32, 40)), key);
			CHECK(!unrelated.path.empty());
			if (obstructed) {
				// Even with the target lifted, this new solid overlaps its old closed cells.
				grid.addObject(NavObject(11, 16, 16), NavBox("body", 0.75f, 0.0f, 3.0f));
			} else {
				// Reclosing the target itself must not revoke its exception.
				grid.setObjectMorph(key, 0.0f);
				grid.setObjectMorph(key, 1.0f);
			}
			bool arrived = false, stopped = false;
			for (int i = 0; i < 500 && !arrived && !stopped; ++i) {
				const double tick = mover.motionTick();
				const auto step = mover.stepAlongPath(1.0);
				grid.trackUnit(walker);
				CHECK(!step.blocked);
				arrived = step.arrived;
				stopped = !arrived && mover.motionTick() == tick;
			}
			if (obstructed) CHECK(stopped && !arrived);
			else CHECK(arrived && grid.unit(walker).pos.x == goal.x && grid.unit(walker).pos.y == goal.y);
		}
	}
}


EI_TEST_CASE(testNavGrowingMorph, "a widening mechanism relocates the units its new footprint encloses") {
	// AUD-3656874: the unit stands only inside the switched stamp, beyond the resting radius + 0.5 m.
	const nav::CellSource s = NavFlat(32);
	Grid grid;
	CHECK(grid.build(s, {{NavObject(10, 16, 16, "LEVER"), NavGrow(1.0f, 6.0f)}}));
	grid.buildLayers({0, 3, 5, 7});
	const nav::UnitInit inside{Vec2{20.25f, 16.25f}, 0.45f}, away{Vec2{28.25f, 28.25f}, 0.45f};
	const int inner = grid.addUnit(inside), outer = grid.addUnit(away);
	grid.trackUnit(inner);
	grid.trackUnit(outer);
	const auto openAt = [&](int u) {
		const auto& row = grid.unit(u);
		return grid.layer(row.moveClass).land[size_t(grid.indexOf(nav::cellOf(row.pos)))] == 0;
	};
	const Vec2 outerAt = grid.unit(outer).pos;
	CHECK(openAt(inner) && openAt(outer));
	const auto grown = grid.setObjectMorph(10, 1.0f);
	CHECK(grown.size() == 1);
	if (!grown.empty()) CHECK(grown[0].unit == inner && grown[0].ok);
	CHECK(openAt(inner));
	CHECK(grid.unit(outer).pos.x == outerAt.x && grid.unit(outer).pos.y == outerAt.y);
	// Shrinking back encloses nobody.
	CHECK(grid.setObjectMorph(10, 0.0f).empty());
	CHECK(openAt(inner) && openAt(outer));
}

EI_TEST_CASE(testNavSetCPPlacesCoveredUnit, "SetCP's object move places a unit it covers; a bare move does not") {
	// AUD-d0aea87, 0x4b6760 case 0x8e: CanLeaveCell fails for a unit under the moved object, which is placed beside it.
	const nav::CellSource s = NavFlat(32);
	Grid grid;
	CHECK(grid.build(s, {{NavObject(11, 8, 8), NavBox("body", 1.5f, 0.0f, 3.0f)}}));
	grid.buildLayers({0, 3, 5, 7});
	const nav::UnitInit under{Vec2{16.25f, 16.25f}, 0.45f}, away{Vec2{28.25f, 28.25f}, 0.45f};
	const int u = grid.addUnit(under), far = grid.addUnit(away);
	grid.trackUnit(u);
	grid.trackUnit(far);
	const auto openAt = [&](int unit) {
		const auto& r = grid.unit(unit);
		return grid.layer(r.moveClass).land[size_t(grid.indexOf(nav::cellOf(r.pos)))] == 0;
	};
	CHECK(openAt(u));
	CHECK(grid.moveObject(11, {16.25f, 16.25f, 0}));
	CHECK(!openAt(u));  // SetCPFast leaves it there
	const Vec2 farAt = grid.unit(far).pos;
	const auto placed = grid.placeUnitsAtObject(11);
	CHECK(placed.size() == 1);
	if (!placed.empty()) CHECK(placed[0].unit == u && placed[0].ok);
	CHECK(openAt(u));
	CHECK(grid.unit(far).pos.x == farAt.x && grid.unit(far).pos.y == farAt.y);
	CHECK(grid.placeUnitsAtObject(11).empty());
	CHECK(grid.placeUnitsAtObject(99).empty());
}

EI_TEST_CASE(testNavRegions, "nav region updates match a fresh build") {
	const nav::CellSource s = NavFlat(32);
	const auto deck = NavLift(2.0f);
	const auto box = NavBox("body", 1.5f, 0.0f, 3.0f);
	MobObject lift = NavObject(10, 16, 16, "LEVER");
	MobObject pillar = NavObject(11, 8, 8);
	Grid grid;
	CHECK(grid.build(s, {{lift, deck}, {pillar, box}}));
	grid.buildLayers({0, 3, 5, 7});
	const auto compareFresh = [&](const std::vector<nav::ObjectSource>& objects, const char* label, float morph) {
		Grid fresh;
		CHECK(fresh.build(s, objects));
		if (morph >= 0) fresh.setObjectMorph(10, morph);
		const bool heights = grid.heightSteps() == fresh.heightSteps();
		const bool steep = grid.steep() == fresh.steep();
		if (!heights || !steep) std::printf("  region %s: heights %d steep %d\n", label, heights, steep);
		CHECK(heights);
		CHECK(steep);
		for (int cls : {0, 3, 5, 7}) {
			CHECK(grid.layer(cls).land == fresh.layer(cls).land);
			CHECK(grid.layer(cls).raw == fresh.layer(cls).raw);
			for (size_t i = 0; i < grid.layer(cls).land.size(); ++i)
				if (!grid.layer(cls).land[i] && grid.layer(cls).cost[i] != fresh.layer(cls).cost[i]) {
					CHECK(false);
					break;
				}
		}
	};
	const std::vector<nav::ObjectSource> both{{lift, deck}, {pillar, box}};
	const int revision = grid.revision();
	// The target state closes the lift's cells for a 6 m tall span.
	const nav::UnitInit standing{NavAt(32, 32), 0.45f};
	const int bystander = grid.addUnit(standing);
	grid.trackUnit(bystander);
	CHECK(grid.layer(3).land[size_t(32 * grid.width() + 32)] == 0);
	const auto displaced = grid.setObjectMorph(10, 1.0f);
	CHECK(grid.revision() > revision);
	CHECK(grid.layer(3).land[size_t(32 * grid.width() + 32)] == 1);
	CHECK(displaced.size() == 1);
	if (!displaced.empty()) {
		CHECK(displaced[0].unit == bystander);
		CHECK(displaced[0].ok);
		CHECK(grid.layer(3).land[size_t(grid.indexOf(nav::cellOf(displaced[0].pos)))] == 0);
		CHECK(grid.unit(bystander).pos.x == displaced[0].pos.x);
		CHECK(grid.unit(bystander).occupied == nav::cellOf(displaced[0].pos));
	}
	grid.removeUnit(bystander);
	compareFresh(both, "morph1", 1.0f);
	// Routes see the change; a state equal to the current one is no update.
	const int steady = grid.revision();
	grid.setObjectMorph(10, 1.0f);
	CHECK(grid.revision() == steady);
	const PathResult around = grid.findPath(NavQuery(NavAt(20, 32), NavAt(44, 32), 3, 0.0));
	CHECK(!around.empty());
	for (int32_t c : around.cells) CHECK(grid.layer(3).land[size_t(c)] == 0);
	grid.setObjectMorph(10, 0.0f);
	compareFresh(both, "morph0", 0.0f);
	// Move, remove, add: footprints follow and the graph's windows renew.
	CHECK(grid.moveObject(11, {12, 12, 0}));
	MobObject movedPillar = pillar;
	movedPillar.position = {12, 12, 0};
	compareFresh({{lift, deck}, {movedPillar, box}}, "move", 0.0f);
	CHECK(grid.removeObject(11));
	CHECK(!grid.removeObject(11));
	compareFresh({{lift, deck}}, "remove", 0.0f);
	CHECK(grid.addObject(pillar, box) == 11);
	compareFresh(both, "add", 0.0f);
	// AUD-551213c: a switched mechanism keeps its state through a move, an identical-position one included.
	grid.setObjectMorph(10, 1.0f);
	CHECK(grid.moveObject(10, lift.position));
	CHECK(grid.layer(3).land[size_t(32 * grid.width() + 32)] == 1);
	compareFresh(both, "move morph1", 1.0f);
	MobObject movedLift = lift;
	movedLift.position = {lift.position.x + 1.0f, lift.position.y, lift.position.z};
	CHECK(grid.moveObject(10, movedLift.position));
	compareFresh({{movedLift, deck}, {pillar, box}}, "moved morph1", 1.0f);
	CHECK(grid.moveObject(10, lift.position));
	compareFresh(both, "returned morph1", 1.0f);
	// find_object_path lifts only the object's footprint.
	grid.setObjectMorph(10, 1.0f);
	PathQuery use = NavQuery(NavAt(20, 32), NavAt(32, 32), 3, 0.0);
	const PathResult lifted = grid.findObjectPath(use, 10);
	CHECK(!lifted.empty());
	CHECK(nav::cellOf(lifted.end) == (CellPos{32, 32}));
	CHECK(grid.layer(3).land[size_t(32 * grid.width() + 32)] == 1);
}

EI_TEST_CASE(testNavThreads, "nav loading lanes match lazy construction") {
	nav::CellSource s = NavFlat(64);
	s.costOf[5] = 100;
	for (int qy = 0; qy < 64; ++qy)
		if (qy % 11 != 3) NavSetQuad(s, 30, qy, 5);
	std::vector<nav::ObjectSource> objects;
	for (uint32_t i = 0; i < 40; ++i) objects.push_back({NavObject(i + 1, 10.0f + float(i % 8) * 6.0f, 10.0f + float(i / 8) * 6.0f), NavBox("body", 0.8f, 0.0f, 3.0f)});
	Grid serial, lanes;
	CHECK(serial.build(s, objects, 1));
	CHECK(lanes.build(s, objects, 8));
	lanes.buildLayers({0, 1, 2, 3, 4, 5, 6, 7}, 8);
	CHECK(serial.heightSteps() == lanes.heightSteps());
	for (int cls = 0; cls < 8; ++cls) {
		CHECK(serial.layer(cls).land == lanes.layer(cls).land);
		CHECK(serial.layer(cls).cost == lanes.layer(cls).cost);
	}
	nav::UnitInit a;
	a.pos = NavAt(30, 30);
	a.moveClass = 3;
	a.standingClass = 5;
	serial.addUnit(a);
	const int unit = lanes.addUnit(a);
	lanes.trackUnit(unit);
	serial.trackUnit(0);
	lanes.prepareStaticNavigation(8);
	const PathQuery q = NavQuery(NavAt(30, 30), NavAt(110, 100), 3, 0.0);
	const PathResult prepared = lanes.findPath(q), lazy = serial.findPath(q);
	CHECK(!prepared.empty());
	CHECK(prepared.cells == lazy.cells);
	CHECK(prepared.blocks == lazy.blocks);
	CHECK(prepared.turnCost == lazy.turnCost);
}

EI_TEST_CASE(testNavPrepareEdgeLanes, "nav static preparation's block edges in lanes match one lane") {
	// A walled field with gaps and costly strips: many blocks and components, two classes.
	nav::CellSource s = NavFlat(96);
	s.costOf[5] = 100;
	for (int qy = 0; qy < 96; ++qy) {
		if (qy % 13 != 4) NavSetQuad(s, 40, qy, 5);
		if (qy % 17 > 2) NavSetQuad(s, 70, qy, 5);
	}
	std::vector<nav::ObjectSource> objects;
	for (uint32_t i = 0; i < 60; ++i) objects.push_back({NavObject(i + 1, 8.0f + float(i % 10) * 8.5f, 8.0f + float(i / 10) * 13.0f), NavBox("body", 0.9f, 0.0f, 3.0f)});
	Grid one, many;
	CHECK(one.build(s, objects, 1));
	CHECK(many.build(s, objects, 1));
	for (Grid* g : {&one, &many}) {
		for (const auto at : {NavAt(20, 20), NavAt(150, 30), NavAt(100, 170)}) {
			nav::UnitInit u;
			u.pos = at;
			u.moveClass = 3;
			u.standingClass = 1;
			g->trackUnit(g->addUnit(u));
		}
	}
	one.prepareStaticNavigation(1);
	many.prepareStaticNavigation(8);
	CHECK(one.preparedEdgeLanes() == 1);
	// Two classes share the eight cores: four lanes each, over the same blocks.
	CHECK(many.preparedEdgeLanes() == 4);
	CHECK(many.preparedEdgeBlocks() == one.preparedEdgeBlocks());
	CHECK(one.preparedEdgeBlocks() > 100);
	int compared = 0;
	for (int fy = 10; fy < 190; fy += 30)
		for (int tx = 15; tx < 190; tx += 35)
			for (const int cls : {1, 3}) {
				const PathQuery q = NavQuery(NavAt(12, fy), NavAt(tx, 180 - fy / 2), cls, 0.0);
				const PathResult a = one.findPath(q), b = many.findPath(q);
				CHECK(a.cells == b.cells);
				CHECK(a.blocks == b.blocks);
				CHECK(a.turnCost == b.turnCost);
				compared += a.empty() ? 0 : 1;
			}
	CHECK(compared > 20);
}

EI_TEST_CASE(testNavLargeSteepOriginal, "nav: the original's one-cell steep closing for classes 5 and 6") {
	// PAR-a549e05: game.exe LimitSteepCells takes levels 5 and 6 from one cell per steep cell. A 45 degree step
	// (testNavSlopes' ramp: steep cells at x 30 and 31) closes the cell two to +x under the original, which a grid
	// follows unless told otherwise; Godot closes the four neighbours.
	nav::CellSource s = NavFlat(32);
	NavStep(s, 16, 1.0f);
	Grid standard, original;
	standard.useOriginalSteepClosing(false);
	CHECK(standard.build(s, {}) && original.build(s, {}));
	const int w = standard.width();
	CHECK(original.steep()[size_t(20 * w + 30)] == 1 && original.steep()[size_t(20 * w + 31)] == 1);
	CHECK(original.originalSteepClosed(20 * w + 30) == 20 * w + 32);
	CHECK(standard.layer(5).land[size_t(20 * w + 29)] == 1);   // Godot: the -x neighbour too
	CHECK(original.layer(5).land[size_t(20 * w + 29)] == 0);   // the original leaves it
	CHECK(original.layer(5).land[size_t(20 * w + 32)] == 1);   // and takes the cell two to +x
	CHECK(original.layer(5).land[size_t(20 * w + 30)] == 1);   // the steep cells stay closed
	CHECK(original.layer(6).land[size_t(20 * w + 29)] == 0);   // class 6 is the same group
	CHECK(original.layer(3).land == standard.layer(3).land);    // other classes are untouched
	CHECK(original.layer(7).land == standard.layer(7).land);
	// A large unit's order onto the cell the original leaves open is carried out there; Godot's rule moves the goal.
	const PathResult onto = original.findPath(NavQuery(NavAt(20, 20), NavAt(29, 20), 5));
	CHECK(!onto.empty() && nav::cellOf(onto.end) == (CellPos{29, 20}));
	const PathResult moved = standard.findPath(NavQuery(NavAt(20, 20), NavAt(29, 20), 5));
	CHECK(moved.empty() || nav::cellOf(moved.end).x < 29);
	// A map edit beside the slope recomputes those cells by the same rule (closedAt agrees with fixedSet).
	const auto sameAfterEdit = [](Grid& g, int at) {
		const std::vector<uint8_t> five = g.layer(5).land, six = g.layer(6).land;
		g.updateRegion({at - 6, 16, 14, 10});
		return g.layer(5).land == five && g.layer(6).land == six;
	};
	CHECK(sameAfterEdit(original, 30));
	// Over 60 degrees: the first neighbour past the climb, in the scan's order (+x first).
	nav::CellSource cliff = NavFlat(32);
	NavStep(cliff, 16, 6.0f);
	Grid c;
	CHECK(c.build(cliff, {}));
	const int cw = c.width();
	int over = -1;
	for (int x = 0; x < cw && over < 0; ++x)
		if (c.steep()[size_t(20 * cw + x)] == 2) over = x;
	CHECK(over > 0);
	CHECK(c.originalSteepClosed(20 * cw + over) == 20 * cw + over + 1);
	CHECK(sameAfterEdit(c, over));
}

// PAR-a549e05, owner Q-175: the measurement before the change. EI_NAV_STEEP_MEASURE=map,map,... (with EI_GAME) prints,
// per map and for class 5, the cells each rule closes that the other leaves open, how many of the newly opened ones
// touch a cliff (a cell over 60 degrees), the cells cut off from the largest open area, and the map's units whose cell
// changes. Without the variable it does nothing.
EI_TEST_CASE(testNavLargeSteepMeasure, "nav: measure the original's steep closing on shipped maps (EI_NAV_STEEP_MEASURE)") {
	const char* maps = std::getenv("EI_NAV_STEEP_MEASURE");
	const char* env = std::getenv("EI_GAME");
	if (!maps || !*maps) return;
	ei::GameData game;
	if (!game.open(env ? env : "")) {
		std::printf("  SKIP no game data\n");
		return;
	}
	std::string list = maps;
	size_t at = 0;
	while (at <= list.size()) {
		const size_t end = std::min(list.find(',', at), list.size());
		const std::string map = list.substr(at, end - at);
		at = end + 1;
		if (map.empty()) continue;
		const auto archive = ResArchive::open(game.findFile("maps/" + map + ".mpr"));
		const auto terrain = archive ? Terrain::load(*archive, map, false) : nullptr;
		if (!terrain) {
			std::printf("  %s: no terrain\n", map.c_str());
			continue;
		}
		const Bytes mobFile = game.readFile("maps/" + map + ".mob");
		const Mob mob = Mob::load(mobFile);
		const auto objects = nav::mapObjects(mob, [&game](const std::string& templ) {
			return std::make_shared<const FigModel>(game.model(templ));
		}, &mobFile);
		Grid standard, original;
		standard.useOriginalSteepClosing(false);
		if (!standard.build(nav::cellSource(*terrain, game.tiledesc), objects) || !original.build(nav::cellSource(*terrain, game.tiledesc), objects)) continue;
		const int w = standard.width(), h = standard.height();
		const auto& a = standard.layer(5).land;
		const auto& b = original.layer(5).land;
		long opened = 0, closed = 0, cliffSide = 0, steepCells = 0;
		for (int i = 0; i < w * h; ++i) {
			steepCells += standard.steep()[size_t(i)] != 0;
			if (a[size_t(i)] && !b[size_t(i)]) {
				++opened;
				const int x = i % w, y = i / w;
				bool cliff = false;
				for (const auto& d : std::vector<std::pair<int, int>>{{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
					if (x + d.first >= 0 && y + d.second >= 0 && x + d.first < w && y + d.second < h && standard.steep()[size_t((y + d.second) * w + x + d.first)] == 2) cliff = true;
				cliffSide += cliff;
			}
			if (!a[size_t(i)] && b[size_t(i)]) ++closed;
		}
		// The largest 8-connected open area under each rule, and the cells open under both that fall out of it.
		const auto largest = [w, h](const std::vector<uint8_t>& land) {
			std::vector<int> comp(land.size(), -1), sizes;
			std::vector<int> stack;
			for (int s0 = 0; s0 < w * h; ++s0) {
				if (land[size_t(s0)] || comp[size_t(s0)] >= 0) continue;
				const int id = int(sizes.size());
				int n = 0;
				stack.assign(1, s0);
				comp[size_t(s0)] = id;
				while (!stack.empty()) {
					const int c = stack.back();
					stack.pop_back();
					++n;
					const int cx = c % w, cy = c / w;
					for (int dy = -1; dy <= 1; ++dy)
						for (int dx = -1; dx <= 1; ++dx) {
							const int qx = cx + dx, qy = cy + dy;
							if ((dx || dy) && qx >= 0 && qy >= 0 && qx < w && qy < h) {
								const int q = qy * w + qx;
								if (!land[size_t(q)] && comp[size_t(q)] < 0) { comp[size_t(q)] = id; stack.push_back(q); }
							}
						}
				}
				sizes.push_back(n);
			}
			const int best = sizes.empty() ? -1 : int(std::max_element(sizes.begin(), sizes.end()) - sizes.begin());
			std::vector<uint8_t> in(land.size(), 0);
			for (size_t i = 0; i < land.size(); ++i) in[i] = comp[i] == best;
			return in;
		};
		const auto mainA = largest(a), mainB = largest(b);
		long lost = 0, joined = 0;
		for (int i = 0; i < w * h; ++i) {
			lost += mainA[size_t(i)] && !b[size_t(i)] && !mainB[size_t(i)] ? 1 : 0;
			joined += !mainA[size_t(i)] && mainB[size_t(i)] ? 1 : 0;
		}
		long units = 0, unitsShut = 0, unitsFreed = 0;
		for (const MobObject& o : mob.objects) {
			if (o.kind != "UNIT") continue;
			++units;
			const CellPos cell = nav::cellOf({o.position.x, o.position.y});
			if (!standard.in(cell)) continue;
			const size_t i = size_t(standard.indexOf(cell));
			unitsShut += !a[i] && b[i];
			unitsFreed += a[i] && !b[i];
		}
		std::printf("  MEASURE %s cells=%d steep=%ld opened=%ld (beside a cliff %ld) closed=%ld main_lost=%ld main_joined=%ld units=%ld shut=%ld freed=%ld\n",
			map.c_str(), w * h, steepCells, opened, cliffSide, closed, lost, joined, units, unitsShut, unitsFreed);
		// EI_NAV_STEEP_IMAGE=DIR: a picture per map (one pixel per cell) and a line per large unit (classes 5 and 6).
		if (const char* dir = std::getenv("EI_NAV_STEEP_IMAGE"); dir && *dir && game.db) {
			std::vector<uint8_t> rgb(size_t(w) * size_t(h) * 3);
			for (int i = 0; i < w * h; ++i) {
				const int x = i % w, y = i / w;
				const uint8_t st = standard.steep()[size_t(i)];
				bool cliff = false;
				for (const auto& d : std::vector<std::pair<int, int>>{{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
					if (x + d.first >= 0 && y + d.second >= 0 && x + d.first < w && y + d.second < h && standard.steep()[size_t((y + d.second) * w + x + d.first)] == 2) cliff = true;
				uint8_t r = 200, g = 210, bl = 190;                                   // open to both
				if (st == 2) { r = 60; g = 40; bl = 30; }                             // cliff (over 60 degrees)
				else if (st) { r = 140; g = 100; bl = 70; }                           // 40-60 degrees
				else if (a[size_t(i)] && b[size_t(i)]) { r = 90; g = 90; bl = 90; }  // closed to both
				else if (a[size_t(i)] && !b[size_t(i)]) { r = cliff ? 230 : 250; g = cliff ? 30 : 160; bl = cliff ? 30 : 40; }  // opened by the original
				else if (!a[size_t(i)] && b[size_t(i)]) { r = 40; g = 80; bl = 230; }  // closed by the original
				const size_t o = size_t((h - 1 - y) * w + x) * 3;
				rgb[o] = r; rgb[o + 1] = g; rgb[o + 2] = bl;
			}
			int large = 0, largeShut = 0, largeFreed = 0, largeLeftMain = 0, largeJoinedMain = 0;
			for (const MobObject& o : mob.objects) {
				if (o.kind != "UNIT") continue;
				const CellPos cell = nav::cellOf({o.position.x, o.position.y});
				if (!standard.in(cell)) continue;
				const FigModel model = game.model(o.templ);
				const UnitRig rig = buildUnitRig(game, model, o.templ, o.complexion, o.parts);
				const play::UnitStats stats = play::unitStats(*game.db, o.prototype);
				const int cls = play::postureClasses(model, rig, o.complexion, stats, o.templ)[2];
				if (cls != 5 && cls != 6) continue;
				++large;
				const size_t i = size_t(standard.indexOf(cell));
				const bool openA = !a[i], openB = !b[i];
				largeShut += openA && !openB;
				largeFreed += !openA && openB;
				largeLeftMain += mainA[i] && !mainB[i];
				largeJoinedMain += !mainA[i] && mainB[i];
				std::printf("  LARGE %s %s (%s) nid=%u pos=%.1f,%.1f class=%d cell=%d,%d open=%d->%d main=%d->%d\n", map.c_str(), o.name.c_str(), o.prototype.c_str(), o.nid, o.position.x, o.position.y, cls,
					cell.x, cell.y, int(openA), int(openB), int(mainA[i]), int(mainB[i]));
				const bool same = openA == openB && mainA[i] == mainB[i];
				const uint8_t mr = same ? 255 : 255, mg = same ? 230 : 0, mb = same ? 0 : 255;
				for (int dy = -2; dy <= 2; ++dy)
					for (int dx = -2; dx <= 2; ++dx) {
						const int px = cell.x + dx, py = cell.y + dy;
						if (px < 0 || py < 0 || px >= w || py >= h || (std::abs(dx) < 2 && std::abs(dy) < 2)) continue;
						const size_t q = size_t((h - 1 - py) * w + px) * 3;
						rgb[q] = mr; rgb[q + 1] = mg; rgb[q + 2] = mb;
					}
			}
			std::printf("  LARGEMAP %s large=%d shut=%d freed=%d left_main=%d joined_main=%d\n", map.c_str(), large, largeShut, largeFreed, largeLeftMain, largeJoinedMain);
			if (FILE* f = std::fopen((std::string(dir) + "/" + map + ".ppm").c_str(), "wb")) {
				std::fprintf(f, "P6\n%d %d\n255\n", w, h);
				std::fwrite(rgb.data(), 1, rgb.size(), f);
				std::fclose(f);
			}
		}
	}
}

EI_TEST_CASE(testNavGolden, "nav golden comparison with godot when present") {
	// Skips when absent: the goldens derive from original game data.
	const char* envGoldens = std::getenv("EI_NAV_GOLDENS");
	const char* envGame = std::getenv("EI_NAV_GAME");
	const std::string goldens = envGoldens ? envGoldens : "C:/projects/local/validation/ue-nav-goldens-20261105";
	const std::string root = envGame ? envGame : "C:/projects/local/runtime/reference/evil-islands-en-native";
	GameData game;
	if (!game.open(root)) {
		std::printf("  SKIP game data absent at %s\n", root.c_str());
		return;
	}
	// Region routes depend on the cache state left by preceding footprint edits. Replay each whole dump in order.
	for (const char* map : {"zone1", "zone15", "zone18"}) {
		if (!std::ifstream(goldens + "/" + map + "/rows.txt")) {
			std::printf("  SKIP %s nav goldens absent at %s\n", map, goldens.c_str());
			continue;
		}
		ei_nav_golden::Report report;
		CHECK(ei_nav_golden::compareMapFromGame(goldens, game, map, {}, report));
		std::printf("  %s: %lld checks, %lld failures\n", map, report.checks(), report.failures());
		for (const std::string& line : report.first) std::printf("  %s\n", line.c_str());
		CHECK(report.failures() == 0);
		CHECK(report.checks() > 500);
		CHECK(report.tally["region.route.cells"].first > 0);
		CHECK(report.tally["region.objectRoute"].first > 0);
		CHECK(report.tally["region.relocated"].first > 0);
	}
}

EI_TEST_CASE(testDirectGridStep, "a steered hero slides along a wall on the grid (unit.gd _do_direct_move)") {
	// A cliff three metres high from x = 16 m. The hero stands just short of it and steers diagonally into it.
	// The port's old rule moved only when the straight line was clear, so the hero stood still: in the
	// starting ruins it could not leave. Godot steps along the grid: the wall-side axis is refused and the
	// other axis carries the hero along the wall.
	nav::CellSource s = NavFlat(32);
	NavStep(s, 16, 3.0f);
	Grid grid;
	CHECK(grid.build(s, {}));
	nav::UnitInit init;
	init.pos = NavAt(27, 20);
	init.radius = 0.45f;
	const int hero = grid.addUnit(init);
	grid.trackUnit(hero);
	const Vec2 start = grid.unit(hero).pos;
	const Vec2 diagonal{0.70710678f, 0.70710678f};
	CHECK(!grid.directLine(hero, {start.x + 2.0f, start.y + 2.0f}, false));  // the straight way is shut
	direct::TerrainGuide guide;
	const auto inside = [](Vec2) { return false; };
	for (int tick = 0; tick < 30; ++tick) {
		const Vec2 next = direct::gridStep(grid, hero, diagonal, 3.0, nav::TickSeconds, nav::WalkClass, 0.45, 0.785, guide, inside);
		grid.setUnitPos(hero, next);
		grid.trackUnit(hero);
	}
	const Vec2 end = grid.unit(hero).pos;
	CHECK(end.y - start.y > 1.5f);  // along the wall
	CHECK(end.x < 16.0f);           // never into the cliff
	// Open ground: the plain diagonal step at the unit's speed.
	Grid open;
	CHECK(open.build(NavFlat(32), {}));
	const int walker = open.addUnit(init);
	open.trackUnit(walker);
	direct::TerrainGuide none;
	const Vec2 step = direct::gridStep(open, walker, diagonal, 3.0, nav::TickSeconds, nav::WalkClass, 0.45, 0.785, none, inside);
	CHECK(std::fabs((step.x - init.pos.x) - 3.0 * nav::TickSeconds * 0.70710678) < 1e-3);
	CHECK(std::fabs((step.y - init.pos.y) - 3.0 * nav::TickSeconds * 0.70710678) < 1e-3);
	// A step that would leave a village's circle is refused on that axis alone.
	const auto noX = [&](Vec2 q) { return q.x > init.pos.x + 1e-4f; };
	direct::TerrainGuide village;
	const Vec2 kept = direct::gridStep(open, walker, diagonal, 3.0, nav::TickSeconds, nav::WalkClass, 0.45, 0.785, village, noX);
	CHECK(kept.x <= init.pos.x + 1e-4f && kept.y > init.pos.y);
}

EI_TEST_CASE(testNavTiledBoards, "tiled boards keep each copy's cells and objects, and a seam ring closes every copy") {
	nav::CellSource board = NavFlat(16);
	NavSetQuad(board, 8, 8, 1);
	std::vector<nav::ObjectSource> objects;
	objects.push_back({NavObject(1, 5, 5), NavBox("body", 1.0f, 0.0f, 3.0f)});
	nav::CellSource cells;
	std::vector<nav::ObjectSource> placed;
	CHECK(nav::tiledSources(board, objects, 3, 2, cells, placed));
	CHECK(cells.quadsX == 48 && cells.quadsY == 32 && cells.vertexWidth == 49 && cells.ground.size() == size_t(48 * 32));
	CHECK(cells.ground[size_t(8 * 48 + 8)] == 1 && cells.ground[size_t((16 + 8) * 48 + 32 + 8)] == 1);
	CHECK(cells.ground[size_t(8 * 48 + 16)] == 31 && cells.ground[size_t(8 * 48 + 15)] == 31 && cells.costOf[31] < 0 && cells.costOf[0] == 2);
	CHECK(placed.size() == 6 && placed[1].record.position.x == 21 && placed[5].record.position.x == 37 && placed[5].record.position.y == 21);
	Grid grid;
	CHECK(grid.build(cells, placed));
	CHECK(grid.footprints() == 6);
	const PathResult inside = grid.findPath(NavQuery(NavAt(10, 20), NavAt(22, 20), 3));
	CHECK(!inside.empty() && nav::cellOf(inside.end) == (CellPos{22, 20}));
	const PathResult across = grid.findPath(NavQuery(NavAt(16, 20), NavAt(48, 20), 3));
	CHECK(across.empty() || nav::cellOf(across.end).x < 30);
	const PathResult flyer = grid.findPath(NavQuery(NavAt(16, 20), NavAt(48, 20), 0));
	CHECK(flyer.empty() || nav::cellOf(flyer.end).x < 30);
	CHECK(!grid.cellOpen(NavAt(32, 20), 0) && !grid.cellOpen(NavAt(31, 20), 3) && grid.cellOpen(NavAt(48, 16), 3));
	const nav::CellSource none;
	CHECK(!nav::tiledSources(none, objects, 3, 3, cells, placed));
	nav::CellSource full = board;
	for (int g = 0; g < 32; ++g) NavSetQuad(full, g % 16, g / 16, g);
	CHECK(!nav::tiledSources(full, objects, 2, 2, cells, placed));
}

// PAR-c087c61: a lever with Levers.ldb use spots is used only from a reachable spot, so a spot the grid closes would
// refuse every use of that gate or door. Every stock lever with spots, in both campaigns, on its zone's real grid.
EI_TEST_CASE(testStockLeverSpotsOpen, "every stock lever keeps a use: an open spot or the reach fallback (PAR-c087c61)") {
	struct Root { const char* env; const char* fallback; };
	int levers = 0, spots = 0, closed = 0, roots = 0, fallbacks = 0;
	for (const Root& r : {Root{"EI_GAME", "C:/projects/local/runtime/reference/evil-islands-en-native"},
	                      Root{"EI_GAME_LIA", "C:/projects/local/runtime/reference/lia-1.02-native"}}) {
		const char* env = std::getenv(r.env);
		const std::string root = env && *env ? env : r.fallback;
		GameData game;
		if (!game.open(root) || !game.db) {
			std::printf("  SKIP game data absent at %s\n", root.c_str());
			continue;
		}
		++roots;
		const auto campaign = daylight::parseCampaign(game.text("map.txt"));
		std::vector<std::string> seen;
		for (const daylight::Zone& zone : campaign.zones) {
			if (zone.mob.empty() || std::find(seen.begin(), seen.end(), zone.mob) != seen.end()) continue;
			seen.push_back(zone.mob);
			const Bytes mobFile = game.readFile("maps/" + zone.mob + ".mob");
			if (mobFile.empty()) continue;
			const Mob mob = Mob::load(mobFile);
			std::vector<std::pair<const MobObject*, play::LeverRow>> withSpots;
			for (const MobObject& o : mob.objects)
				if (o.kind == "LEVER") {
					play::LeverRow row = play::leverRow(game.db.get(), o.templ);
					if (row.spotCount > 0) withSpots.push_back({&o, row});
				}
			if (withSpots.empty()) continue;
			auto mpr = ResArchive::open(game.findFile("maps/" + zone.mpr + ".mpr"));
			auto terrain = mpr ? Terrain::load(*mpr, zone.mpr, false) : nullptr;
			if (!terrain) continue;
			std::map<std::string, std::shared_ptr<const FigModel>> models;
			const auto objects = nav::mapObjects(mob, [&](const std::string& t) {
				auto& m = models[t];
				if (!m) m = std::make_shared<FigModel>(game.model(t));
				return m;
			}, &mobFile);
			nav::Grid grid;
			if (!grid.build(nav::cellSource(*terrain, game.tiledesc), objects)) continue;
			for (const auto& [o, row] : withSpots) {
				++levers;
				const Vec3 at{o->position.x, o->position.y, 0};
				const auto all = play::leverUseSpots(row, at, o->rotation, o->complexion.z, 0.55f);
				int openHere = 0;
				for (const Vec3& s : all) openHere += grid.walkable({s.x, s.y}, nav::WalkClass) ? 1 : 0;
				if (play::useSpotsFallBack(int(all.size()), openHere)) ++fallbacks;
				for (const Vec3& s : all) {
					++spots;
					const bool open = grid.walkable({s.x, s.y}, nav::WalkClass);
					if (!open) ++closed;
					std::printf("  %s %s %s#%u phase %.2f spot (%.2f, %.2f)%s\n", root.c_str() + root.size() - 10,
						zone.id.c_str(), o->templ.c_str(), unsigned(o->nid), o->complexion.z, s.x, s.y, open ? "" : " CLOSED");
				}
			}
		}
	}
	if (roots == 0) return;
	std::printf("  %d levers with spots, %d spots, %d closed, %d levers on the reach fallback\n", levers, spots, closed,
		fallbacks);
	// The data was read; every lever keeps a use (an open spot, or the fallback for the few the grid closes). More
	// fallbacks than the 7 known means the grid or the spot rule moved: look at the CLOSED lines.
	CHECK(levers > 500 && spots > levers);
	CHECK(fallbacks <= 7);
}

// PAR-e2b513d: the ground level of every cell follows game.exe's float arithmetic (ei-rebuild ai_map_load.cpp:185-198,
// 218-231, 256): vertex = altitude x maxZ x 32769 / 2^31, cell = own x 0.5 + beside x 0.25, level =
// RoundEven(height x 511 / maxZ). Before, the port took 1 / 65535 in double and rounded half away from zero, so cells
// near a rounding boundary stood one level off.
EI_TEST_CASE(testNavGroundLevelsOriginal, "every cell's ground level is game.exe's float rule (PAR-e2b513d)") {
	struct Root { const char* env; const char* fallback; const char* map; };
	int roots = 0;
	for (const Root& r : {Root{"EI_GAME", "C:/projects/local/runtime/reference/evil-islands-en-native", "zone1"},
	                      Root{"EI_GAME_LIA", "C:/projects/local/runtime/reference/lia-1.02-native", "zone3"}}) {
		const char* env = std::getenv(r.env);
		GameData game;
		if (!game.open(env ? env : r.fallback)) continue;
		const auto archive = ResArchive::open(game.findFile(std::string("maps/") + r.map + ".mpr"));
		const auto terrain = archive ? Terrain::load(*archive, r.map, false) : nullptr;
		if (!terrain || terrain->heightSamples.size() != terrain->heights.size()) continue;
		++roots;
		const nav::CellSource s = nav::cellSource(*terrain, game.tiledesc);
		Grid grid;
		CHECK(grid.build(s, {}));
		const float maxZ = float(terrain->maxAltitude);
		const int gw = s.vertexWidth;
		std::vector<float> v(terrain->heightSamples.size());
		for (size_t i = 0; i < v.size(); ++i) v[i] = nav::navVertexHeight(terrain->heightSamples[i], maxZ);
		long long cells = 0, wrong = 0, oldDiffers = 0;
		const double oldScale = double(terrain->maxAltitude) / 65535.0, oldLevels = 511.0 / double(terrain->maxAltitude);
		for (int cy = 0; cy < grid.height(); ++cy)
			for (int cx = 0; cx < grid.width(); ++cx) {
				const int qx = cx >> 1, qy = cy >> 1, nx = cx & 1, ny = (cy & 1) ? gw : 0;
				const size_t vi = size_t(qy) * gw + qx;
				const size_t a = vi + ny + nx, b1 = vi + ny + 1 - nx, b2 = vi + gw - ny + nx;
				const int want = nav::navHeightUnits(nav::navCellHeight(v[a], v[b1], v[b2]), maxZ);
				const double have = grid.quantizedCellHeight({(float(cx) + 0.5f) * 0.5f, (float(cy) + 0.5f) * 0.5f}) * oldLevels;
				wrong += std::llround(have) != want ? 1 : 0;
				// The old rule, for the count of cells this changes.
				const auto h = [&](size_t k) { return double(terrain->heightSamples[k]) * oldScale; };
				const double gz = double(float(h(a))) * 0.5 + (double(float(h(b1))) + double(float(h(b2)))) * 0.25;
				oldDiffers += int(std::round(gz * oldLevels)) != want ? 1 : 0;
				++cells;
			}
		std::printf("  %s %s: %lld cells, %lld off the original's level (the old rule: %lld)\n", r.env, r.map, cells, wrong, oldDiffers);
		CHECK(cells > 10000 && wrong == 0);
	}
	if (!roots) std::printf("  SKIP game data absent\n");
}
