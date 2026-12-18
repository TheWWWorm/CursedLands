// Port of nav_grid.gd, nav_blocks.gd, nav_turn.gd, nav_spline.gd and the movement
// parts of unit.gd, following the native kernels where both exist. See
// EIFormats_nav.h and unreal/handoff/records/nav-port.md.
#include "EIFormats_nav.h"
#include "EIFormats_activity.h"
#include "EIFormats_sight.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <queue>
#include <set>
#include <thread>
#include <tuple>

namespace ei {
namespace nav {
namespace {

constexpr double NavPi = 3.14159265358979323846;
constexpr int DirX[9] = {0, 0, -1, -1, -1, 0, 1, 1, 1};
constexpr int DirY[9] = {0, -1, -1, 0, 1, 1, 1, 0, -1};
constexpr int CellOrder[8] = {4, 5, 6, 7, 3, 2, 1, 8};
constexpr uint8_t ValueTable[80] = {
	0, 0, 1, 1, 1, 1, 4, 7, 11, 12, 14, 14, 15, 15, 15, 15,
	0, 0, 1, 1, 1, 1, 4, 7, 11, 12, 13, 13, 13, 13, 13, 13,
	0, 0, 1, 1, 1, 1, 4, 7, 8, 9, 10, 10, 10, 10, 10, 10,
	0, 0, 1, 1, 1, 1, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6,
	0, 0, 1, 1, 1, 1, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3};
constexpr int ObjectCost[3] = {290, 20, 0};
constexpr int ObjectSlow[3] = {7, 2, 0};
constexpr int BoxCorners[8][3] = {{1, 0, 0}, {0, 0, 0}, {0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 0, 1}, {1, 0, 0}, {0, 0, 0}};
constexpr float BoxNormals[6][3] = {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0}, {0, -1, 0}};
constexpr double BucketMetres = 4.0;
// NavBlocks.NEAR_OFFSETS: the original's ordered nearest-cell offsets.
constexpr int NearOffsets[] = {
	0,0,1,0,1,1,0,1,-1,1,-1,0,1,-1,0,-1,-1,-1,-2,0,2,0,-2,1,2,1,1,2,0,2,-1,2,
	0,-2,-1,-2,2,-1,-2,-1,1,-2,2,-2,-2,2,2,2,-2,-2,3,0,-1,3,-3,-1,3,-1,-3,0,-3,1,3,1,
	-1,-3,0,3,1,3,1,-3,0,-3,2,-3,-3,-2,-3,2,3,-2,2,3,3,2,-2,-3,-2,3,-3,3,3,-3,-3,-3,
	3,3,-1,4,0,4,1,-4,4,0,1,4,-1,-4,-4,0,-4,1,-4,-1,0,-4,4,1,4,-1,2,4,-2,4,-4,2,
	-2,-4,4,2,-4,-2,2,-4,4,-2,3,4,-3,-4,4,-3,-4,-3,3,-4,-3,4,4,3,-4,3,5,1,-1,-5,-1,5,
	5,0,-5,-1,5,-1,-5,0,1,-5,0,5,0,-5,-5,1,1,5,-2,5,5,-2,2,-5,5,2,2,5,-5,2,-5,-2,
	-2,-5,-4,-4,-4,4,4,-4,4,4,-3,-5,5,-3,3,-5,-3,5,-5,3,3,5,5,3,-5,-3,1,6,-6,1,0,6,
	6,-1,-6,0,6,1,0,-6,-4,5,-4,-5,1,-6,4,-5,5,4,-5,4,6,0,-1,6,-1,-6,-6,-1,4,5,5,-4,
	-5,-4,6,-2,-6,2,-2,-6,-6,-2,2,-6,-2,6,6,2,2,6,3,6,-3,-6,3,-6,-6,3,-3,6,-6,-3,6,3,
	6,-3,-5,5,-5,-5,5,-5,5,5,-4,-6,4,6,4,-6,-4,6,6,-4,-6,-4,-6,4,6,4,0,-7,-1,-7,1,-7,
	0,7,-7,-1,1,7,7,-1,-7,1,-1,7,7,0,-7,0,7,1,-2,-7,7,-2,7,2,-7,2,2,-7,2,7,-7,-2,
	-2,7,3,-7,3,7,-3,7,7,-3,-7,-3,-3,-7,7,3,-7,3,-5,-6,-6,-5,6,-5,5,-6,-5,6,-6,5,6,5,
	5,6,7,4,-7,4,7,-4,-4,7,-7,-4,-4,-7,4,7,4,-7,-8,-1,-1,-8,8,-1,8,1,0,-8,1,8,-8,0,
	1,-8,8,0,-1,8,0,8,-8,1,-8,2,-2,-8,8,2,2,-8,2,8,-6,-6,6,6,-8,-2,8,-2,-6,6,-2,8,
	6,-6,7,5,5,7,5,-7,-7,5,-7,-5,-5,7,-5,-7,7,-5,-8,3,8,3,8,-3,-3,-8,3,8,-8,-3,-3,8,
	3,-8,-4,-8,-4,8,4,-8,-8,-4,8,-4,8,4,-8,4,4,8,7,-6,-6,7,6,7,7,6,-7,-6,6,-7,-7,6,
	-6,-7,-1,-9,0,-9,-9,1,9,1,-9,0,1,-9,-9,-1,-1,9,9,0,0,9,1,9,9,-1,2,-9,9,2,-2,-9,
	2,9,-8,5,-9,-2,-2,9,-5,-8,5,8,9,-2,-5,8,8,5,-9,2,5,-8,8,-5,-8,-5,-9,3,9,3,3,9,
	3,-9,-3,9,-3,-9,-9,-3,9,-3,-7,-7,-7,7,7,-7,7,7,-4,9,9,-4,4,-9,-9,4,-9,-4,-4,-9,9,4,
	4,9,8,-6,-8,6,6,-8,-6,8,-6,-8,6,8,8,6,-8,-6,-5,9,9,-5,5,-9,-9,5,9,5,-9,-5,5,9,
	-5,-9,1,-10,-10,1,-10,-1,0,-10,-10,0,10,1,-1,-10,10,-1,10,0,-1,10,0,10,1,10,-2,10,10,-2,-2,-10,
	-10,-2,10,2,2,-10,2,10,-10,2,3,-10,-3,10,3,10,-10,3,8,-7,10,3,-8,-7,8,7,7,8,10,-3,7,-8,
	-10,-3,-7,8,-3,-10,-7,-8,-8,7,6,-9,-9,6,9,6,-9,-6,6,9,9,-6,-6,9,-6,-9,-10,4,4,-10,10,4,
	4,10,-4,-10,-4,10,10,-4,-10,-4,10,-5,-5,-10,5,-10,10,5,5,10,-10,-5,-5,10,-10,5,-8,8,-8,-8,8,-8,
	8,8,9,7,-9,7,7,-9,9,-7,-7,-9,-7,9,-9,-7,7,9,-6,10,10,6,-10,-6,-6,-10,10,-6,6,10,-10,6,
	6,-10,-8,-9,-8,9,9,8,9,-8,8,9,-9,8,-9,-8,8,-9,7,-10,10,-7,-10,-7,10,7,7,10,-10,7,-7,-10,
	-7,10,9,9,9,-9,-9,-9,-9,9,-8,10,10,-8,10,8,8,10,-10,8,-10,-8,-8,-10,8,-10,-9,10,10,9,10,-9,
	-10,-9,-10,9,9,-10,-9,-10,9,10,10,-10,-10,-10,10,10,-10,10};

// Vector2 keeps its float32 stores: every operation here matches Godot's real_t.
Vec2 addV(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 subV(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 scaleV(Vec2 a, float s) { return {a.x * s, a.y * s}; }
float lengthV(Vec2 a) { return std::sqrt(a.x * a.x + a.y * a.y); }
float distanceV(Vec2 a, Vec2 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }
double distance2V(Vec2 a, Vec2 b) { return double((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }
Vec2 lerpV(Vec2 a, Vec2 b, float w) { return {a.x + (b.x - a.x) * w, a.y + (b.y - a.y) * w}; }
// Godot's kernel gets these from its C library's float functions; the binary64
// result narrowed agrees with them, where MSVC's sinf / cosf / atan2f do not.
float angleV(Vec2 a) { return float(std::atan2(double(a.y), double(a.x))); }
Vec2 fromAngle(float a) { return {float(std::cos(double(a))), float(std::sin(double(a)))}; }
bool sameV(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }
bool finiteV(Vec2 a) { return std::isfinite(a.x) && std::isfinite(a.y); }
Vec2 normalizedV(Vec2 a) {
	const float l = a.x * a.x + a.y * a.y;
	if (l == 0) return {0, 0};
	const float r = std::sqrt(l);
	return {a.x / r, a.y / r};
}

bool equalApprox(double a, double b) {
	if (a == b) return true;
	double tolerance = 0.00001 * std::abs(a);
	if (tolerance < 0.00001) tolerance = 0.00001;
	return std::abs(a - b) < tolerance;
}
double wrapAngle(double value, double low, double high) {
	const double range = high - low;
	if (std::abs(range) < 0.00001) return low;
	const double result = value - range * std::floor((value - low) / range);
	return equalApprox(result, high) ? low : result;
}

// The dilation shape of a movement class.
struct ShapeOffset { int x, y; };
const std::vector<ShapeOffset>& classShape(int cls) {
	static const std::vector<ShapeOffset> cross = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
	static const std::vector<ShapeOffset> diamond = {{0, 2}, {-1, 1}, {0, 1}, {1, 1}, {-2, 0}, {-1, 0}, {0, 0}, {1, 0}, {2, 0},
		{-1, -1}, {0, -1}, {1, -1}, {0, -2}};
	static const std::vector<ShapeOffset> square = [] {
		std::vector<ShapeOffset> out;
		for (int y = -2; y <= 2; ++y)
			for (int x = -2; x <= 2; ++x) out.push_back({x, y});
		out.push_back({3, 0});
		out.push_back({-3, 0});
		out.push_back({0, 3});
		out.push_back({0, -3});
		return out;
	}();
	return cls == 5 || cls == 6 ? diamond : (cls == 7 ? square : cross);
}
const std::vector<ShapeOffset>& steepNeighbours(int group) {
	static const std::vector<ShapeOffset> none;
	static const std::vector<ShapeOffset> four = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
	return group == 5 ? four : (group == 7 ? classShape(5) : none);
}
int classGroup(int cls) { return cls == 0 ? 0 : (cls == 5 || cls == 6 ? 5 : (cls == 7 ? 7 : 1)); }

int valueOf(int64_t cost, int64_t speed, bool doubled = false) {
	if (cost < 0 || cost > 70 || speed < 0) return 0;
	if (doubled) cost *= 2;  // a spell area (kind-3 occluder): doubled after the impassable test
	const int row = cost < 3 ? (cost > 1 ? 1 : 0) : (cost < 10 ? 2 : (cost < 35 ? 3 : 4));
	return ValueTable[row * 16 + int(std::min<int64_t>(15, (speed + 50) / 102))];
}

int slopeDivide(int dh, int cls, double altitude) {
	const double th = std::atan((std::abs(double(dh)) / altitude) / CellMetres) * (180.0 / NavPi);
	if (cls == 0) return th > 60.0 ? -1 : 1024;
	if (th > 40.0) return -1;
	const double s2 = std::pow(std::sin(th * (NavPi / 180.0)), 2.0);
	return int(dh >= 0 ? roundAway(1024.0 * std::pow(1.0 + s2, 2.0)) : roundAway(1024.0 / (1.0 + s2)));
}

// Stamp bytes per quantized radius: built once, read from any thread.
const uint8_t* stampTable(int key) {
	static const std::vector<std::array<uint8_t, 256>> tables = [] {
		std::vector<std::array<uint8_t, 256>> out(64);
		for (int k = 0; k < 64; ++k) {
			const double radius = float(double(k) * 0.1);
			for (int y = -8; y < 8; ++y)
				for (int x = -8; x < 8; ++x) {
					const int64_t value = roundEven(float((radius + 2.0 - std::sqrt(double(x * x + y * y)) * 0.5) * 16.0));
					out[size_t(k)][size_t((y + 8) * 16 + x + 8)] = value > 0 ? uint8_t(value & 255) : uint8_t(0);
				}
		}
		return out;
	}();
	return key >= 0 && key < 64 ? tables[size_t(key)].data() : nullptr;
}

void runLanes(size_t count, unsigned threads, const std::function<void(size_t)>& lane) {
	unsigned wanted = threads ? threads : std::max(1u, std::thread::hardware_concurrency());
	if (count < 2 || wanted < 2) {
		for (size_t i = 0; i < count; ++i) lane(i);
		return;
	}
	wanted = unsigned(std::min<size_t>(wanted, count));
	std::atomic<size_t> next{0};
	std::vector<std::thread> workers;
	workers.reserve(wanted);
	for (unsigned t = 0; t < wanted; ++t)
		workers.emplace_back([&] {
			for (size_t i = next.fetch_add(1); i < count; i = next.fetch_add(1)) lane(i);
		});
	for (std::thread& worker : workers) worker.join();
}

// ------------------------------------------------- turn pass templates ----
struct EdgeTemplate { int x, y, z, w; };
struct TurnTemplate { std::vector<int> copy, cross, within; };

int dirOf(int dx, int dy) {
	for (int k = 1; k < 9; ++k)
		if (DirX[k] == dx && DirY[k] == dy) return k;
	return 0;
}
std::vector<EdgeTemplate> templateMoves(int dir, bool finish) {
	std::vector<EdgeTemplate> out;
	if (dir == 0) {
		for (int k = 1; k < 9; ++k)
			out.push_back(finish ? EdgeTemplate{-DirX[k], -DirY[k], 0, 0} : EdgeTemplate{0, 0, DirX[k], DirY[k]});
		return out;
	}
	const CellPos d{DirX[dir], DirY[dir]};
	static const CellPos side[9] = {{0, 0}, {1, 0}, {0, -1}, {0, -1}, {-1, 0}, {-1, 0}, {0, 1}, {0, 1}, {1, 0}};
	const CellPos p = side[dir];
	const auto edge = [](int ax, int ay, int bx, int by) { return EdgeTemplate{ax, ay, bx, by}; };
	if (dir & 1) {
		out = {edge(0, 0, d.x, d.y), edge(-p.x, -p.y, d.x - p.x, d.y - p.y), edge(p.x, p.y, d.x + p.x, d.y + p.y),
			edge(-p.x, -p.y, d.x, d.y), edge(0, 0, d.x + p.x, d.y + p.y), edge(p.x, p.y, d.x, d.y),
			edge(0, 0, d.x - p.x, d.y - p.y)};
	} else {
		const CellPos q{d.x - p.x, d.y - p.y};
		out = {edge(0, 0, d.x, d.y), edge(p.x, p.y, d.x + p.x, d.y + p.y), edge(p.x - d.x, p.y - d.y, p.x, p.y),
			edge(q.x, q.y, d.x + q.x, d.y + q.y), edge(q.x - d.x, q.y - d.y, q.x, q.y), edge(0, 0, p.x, p.y),
			edge(0, 0, q.x, q.y), edge(p.x, p.y, d.x, d.y), edge(q.x, q.y, d.x, d.y)};
	}
	return out;
}
void appendTransition(std::vector<int>& out, const EdgeTemplate& a, const EdgeTemplate& b, int i, int j) {
	const int before = dirOf(a.z - a.x, a.w - a.y);
	const int after = dirOf(b.z - b.x, b.w - b.y);
	int k = std::abs(before - after);
	k = std::min(k, 8 - k);
	int length = 0;
	if (k == 0) length = (before & 1) == 0 ? 0x5a8 : 0x400;
	else if (k == 1) length = 0x479;
	else if (k == 2) length = (before & 1) == 0 ? 0x648 : 0x46e;
	else if (k == 3) length = 0x200;
	const int reverse = ((after + 3) % 8 + 8) % 8 + 1;
	const int row[9] = {i, j, b.x, b.y, b.z - b.x, b.w - b.y, std::max(0, k - 1), length, reverse};
	out.insert(out.end(), row, row + 9);
}
const std::array<TurnTemplate, 81>& turnTemplates() {
	static const std::array<TurnTemplate, 81> built = [] {
		std::array<TurnTemplate, 81> out;
		for (int prev = 0; prev < 9; ++prev)
			for (int next = 0; next < 9; ++next) {
				std::vector<EdgeTemplate> a = templateMoves(prev, false);
				const std::vector<EdgeTemplate> b = templateMoves(next, true);
				for (EdgeTemplate& e : a) {
					e.x -= DirX[prev];
					e.y -= DirY[prev];
					e.z -= DirX[prev];
					e.w -= DirY[prev];
				}
				TurnTemplate& t = out[size_t(prev * 9 + next)];
				for (size_t i = 0; i < a.size(); ++i)
					for (size_t j = 0; j < b.size(); ++j)
						if (a[i].x == b[j].x && a[i].y == b[j].y && a[i].z == b[j].z && a[i].w == b[j].w) {
							t.copy.push_back(int(i));
							t.copy.push_back(int(j));
						}
				for (size_t i = 0; i < a.size(); ++i)
					for (size_t j = 0; j < b.size(); ++j)
						if (a[i].z == b[j].x && a[i].w == b[j].y) appendTransition(t.cross, a[i], b[j], int(i), int(j));
				for (size_t i = 0; i < b.size(); ++i)
					for (size_t j = 0; j < b.size(); ++j)
						if (b[i].z == b[j].x && b[i].w == b[j].y) appendTransition(t.within, b[i], b[j], int(i), int(j));
			}
		return out;
	}();
	return built;
}

// ------------------------------------------------- the moving frontier ----
// TerrainWindowFrontier: four sorted lists keyed by x & 3. Equal costs go before
// older entries and the first list wins equal fronts.
struct Frontier {
	CellRect rect;
	std::vector<int> costs, parents;
	std::vector<uint8_t> closed;
	std::array<std::vector<int>, 4> queues;
	std::vector<int> stamp;
	bool reverse = false, flat = false;
	int threshold = 0;
	void insert(int i, int x) {
		std::vector<int>& q = queues[size_t(x & 3)];
		const auto old = std::find(q.begin(), q.end(), i);
		if (old != q.end()) q.erase(old);
		q.insert(std::lower_bound(q.begin(), q.end(), costs[size_t(i)],
			[this](int entry, int cost) { return costs[size_t(entry)] < cost; }), i);
	}
	int front() const {
		int best = NoRoute, result = -1;
		for (const std::vector<int>& q : queues)
			if (!q.empty() && costs[size_t(q.front())] < best) {
				result = q.front();
				best = costs[size_t(result)];
			}
		return result;
	}
	int indexOf(CellPos p) const { return (p.y - rect.y) * rect.w + p.x - rect.x; }
	int costAt(CellPos p) const { return rect.hasPoint(p) ? costs[size_t(indexOf(p))] : NoRoute; }
	int settledAt(CellPos p) const {
		if (!rect.hasPoint(p)) return NoRoute;
		const size_t i = size_t(indexOf(p));
		return closed[i] ? costs[i] : NoRoute;
	}
};

struct SeedCost { CellPos block; int cost; };

struct CarrierResult {
	bool ok = false, partial = false;
	std::vector<int32_t> cells;
	CellPos end;
	int blocks = 0;
};

uint64_t pointKey(CellPos p) { return (uint64_t(uint32_t(p.x)) << 32) | uint32_t(p.y); }

}  // namespace

CellRect CellRect::intersection(const CellRect& o) const {
	if (!o.intersects(*this)) return {};
	CellRect out;
	out.x = std::max(o.x, x);
	out.y = std::max(o.y, y);
	out.w = std::min(o.x + o.w, x + w) - out.x;
	out.h = std::min(o.y + o.h, y + h) - out.y;
	return out;
}
CellRect CellRect::merged(const CellRect& o) const {
	const int bx = std::min(x, o.x), by = std::min(y, o.y);
	return {bx, by, std::max(x + w, o.x + o.w) - bx, std::max(y + h, o.y + o.h) - by};
}
CellRect CellRect::expandedTo(CellPos p) const {
	const int bx = std::min(x, p.x), by = std::min(y, p.y);
	return {bx, by, std::max(x + w, p.x) - bx, std::max(y + h, p.y) - by};
}

int64_t roundEven(double value) {
	const double low = std::floor(value), part = value - low;
	const int64_t base = int64_t(low);
	return base + ((part > 0.5 || (part == 0.5 && (base & 1) != 0)) ? 1 : 0);
}
int64_t roundAway(double value) { return int64_t(std::round(value)); }
CellPos cellOf(Vec2 p) {
	return {int(roundEven(double(p.x) / CellMetres - 0.5)), int(roundEven(double(p.y) / CellMetres - 0.5))};
}
Vec2 centerOf(CellPos c) { return {(float(c.x) + 0.5f) * 0.5f, (float(c.y) + 0.5f) * 0.5f}; }
int octileCells(int dx, int dy) {
	const int lo = std::min(dx, dy), hi = std::max(dx, dy);
	return hi - lo + ((lo * 0x5a8) >> 10);
}
int stampKey(double r) { return r <= 0.20000000298023224 ? 0 : int(roundEven(float(r * 10.0 + 1.0))); }
int stampThreshold(double r) { return int(std::max<int64_t>(0, roundEven(float((2.0 - r) * 16.0)))); }
int stampValue(int k, int dx, int dy) {
	if (k == 0 || dx < -8 || dy < -8 || dx > 7 || dy > 7) return 0;
	const uint8_t* table = stampTable(k);
	const int index = (dy + 8) * 16 + dx + 8;
	if (table) return table[index];
	const double radius = float(double(k) * 0.1);
	const int64_t value = roundEven(float((radius + 2.0 - std::sqrt(double(dx * dx + dy * dy)) * 0.5) * 16.0));
	return value > 0 ? int(value & 255) : 0;
}
int signedStamp(int value) { return (value & 128) ? value - 256 : value; }
int stampStepLayer(int primaryNow, int primaryNext, int movingNow, int movingNext, double radius) {
	const int threshold = stampThreshold(radius) & 255;
	if (primaryNext > threshold && primaryNext > primaryNow) return 1;
	if (signedStamp(movingNext) > threshold && signedStamp(movingNext) > signedStamp(movingNow)) return 2;
	return 0;
}
int moveClassOf(float width, float height) {
	if (width > 1.5f) return 7;
	if (double(width) > 0.8500000238418579) return double(height) <= 1.7000000476837158 ? 5 : 6;
	if (double(height) < 0.6000000238418579) return 1;
	if (double(height) < 1.2000000476837158) return 2;
	return double(height) < 1.8999999761581421 ? 3 : 4;
}
float bodyRadius(float radiusBase, bool partyUnit, bool highFlyer) {
	if (highFlyer) return float(0.009999999776482582);
	return float(std::min(2.0, double(radiusBase) + (partyUnit ? 0.20000000298023224 : 0.0)));
}
int movementByte(double value, double scale) {
	const float stored = float(value);
	const float scaled = float(double(stored) * scale);
	return int(std::min<int64_t>(roundEven(scaled) & 0xffffffffLL, 255));
}
double moveBase(double postureSpeed, double tuningMove, double woundFactor) {
	const int sb = movementByte(postureSpeed, 127.5);
	const int fb = movementByte(tuningMove * woundFactor, 25.5);
	return double(sb) * 2.0 / 255.0 * double(fb) / 25.5;
}
int headingIndex(double facing) {
	static const int table[8] = {7, 6, 5, 4, 3, 2, 1, 8};
	const int64_t turns = roundAway(facing / (NavPi / 4.0));
	return table[size_t(((turns % 8) + 8) % 8)];
}
// PAR-10f8d59: ei-rebuild ai_path.cpp:240-243 / ai_path_smooth.cpp:170, in float as game.exe: the goal's offset from
// the nearest cell edge on each axis (a = |x - RoundEven(x)|, b the same for y, in cells), fraction = min(2a, 2b),
// and a diagonal end pays RoundEven((1 - fraction) x 2048). Before, only the x offset counted (rounded half away).
int turnEndCost(Vec2 end) {
	const float x = end.x * 2.0f, y = end.y * 2.0f;  // cells of 0.5 m
	const float a = std::abs(x - float(roundEven(x))), b = std::abs(y - float(roundEven(y)));
	const float fraction = std::min(a + a, b + b);
	return int(roundEven((1.0f - fraction) * 2048.0f));
}

CellSource cellSource(const Terrain& t, const reg::File& tiledesc) {
	CellSource out;
	out.quadsX = t.sectorsX * Terrain::SECTOR;
	out.quadsY = t.sectorsY * Terrain::SECTOR;
	out.vertexWidth = t.gridWidth();
	out.maxAltitude = t.maxAltitude;
	out.heights = t.heights;
	const double scale = double(t.maxAltitude) / 65535.0;
	// PAR-e2b513d: game.exe's vertex height (ei-rebuild ai_map_load.cpp:185-198 VertexHeight), in float in this order:
	// altitude x maxZ x the altitude unit 32769 / 2^31 (1 / 65534 as a float, not 1 / 65535).
	if (t.heightSamples.size() == t.heights.size())
		for (size_t i = 0; i < out.heights.size(); ++i)
			out.heights[i] = navVertexHeight(t.heightSamples[i], float(t.maxAltitude));
	out.water = t.water;
	if (scale > 0)
		for (float& level : out.water)
			if (std::isfinite(level)) level = float(double(roundAway(double(level) / (double(float(t.maxAltitude / 65535.0f))))) * scale);
	out.ground = t.ground;
	out.liquidGround = t.liquidGround;
	out.waterMaterial = t.waterMat;
	for (size_t m = 0; m < t.materials.size() && m < 256; ++m)
		out.liquidApplies[m] = t.materials[m].type == 2 || t.materials[m].type == 3 ? 1 : 0;
	for (int g = 0; g < 32; ++g) out.costOf[size_t(g)] = play::groundCostMul(tiledesc, g);
	return out;
}

bool tiledSources(const CellSource& board, const std::vector<ObjectSource>& objects, int across, int down,
		CellSource& cells, std::vector<ObjectSource>& placed) {
	const int qx = board.quadsX, qy = board.quadsY, gw = board.vertexWidth;
	if (qx <= 2 || qy <= 2 || across <= 0 || down <= 0 || gw < qx + 1 || board.heights.size() < size_t(gw) * size_t(qy + 1))
		return false;
	const size_t quads = size_t(qx) * size_t(qy);
	const bool hasWater = !board.water.empty(), hasGround = !board.ground.empty();
	const bool hasLiquid = hasWater && board.liquidGround.size() == quads && board.waterMaterial.size() == quads;
	if ((hasWater && board.water.size() != quads) || (hasGround && board.ground.size() != quads)) return false;
	std::array<bool, 32> used{};
	for (uint8_t g : board.ground) used[g & 31] = true;
	if (hasLiquid)
		for (uint8_t g : board.liquidGround)
			if (g != 255) used[g & 31] = true;
	int seam = -1, plain = -1;
	for (int g = 31; g >= 0; --g)
		if (!used[size_t(g)]) {
			if (seam < 0) seam = g;
			else if (plain < 0 && !hasGround) plain = g;
		}
	if (seam < 0 || (!hasGround && plain < 0)) return false;
	cells = CellSource{};
	cells.quadsX = qx * across;
	cells.quadsY = qy * down;
	cells.vertexWidth = cells.quadsX + 1;
	cells.maxAltitude = board.maxAltitude;
	cells.liquidApplies = board.liquidApplies;
	cells.costOf = board.costOf;
	cells.costOf[size_t(seam)] = -1;
	if (plain >= 0) cells.costOf[size_t(plain)] = 2;  // buildCells' cost where a board has no ground
	cells.heights.assign(size_t(cells.vertexWidth) * size_t(cells.quadsY + 1), 0.0f);
	for (int y = 0; y <= cells.quadsY; ++y)
		for (int x = 0; x <= cells.quadsX; ++x) {
			const int bx = std::min(x / qx, across - 1), by = std::min(y / qy, down - 1);
			cells.heights[size_t(y) * size_t(cells.vertexWidth) + size_t(x)] =
				board.heights[size_t(y - by * qy) * size_t(gw) + size_t(x - bx * qx)];
		}
	const size_t total = size_t(cells.quadsX) * size_t(cells.quadsY);
	cells.ground.assign(total, uint8_t(seam));
	if (hasWater) cells.water.assign(total, -std::numeric_limits<float>::infinity());
	if (hasLiquid) {
		cells.liquidGround.assign(total, 255);
		cells.waterMaterial.assign(total, 255);
	}
	for (int y = 0; y < cells.quadsY; ++y)
		for (int x = 0; x < cells.quadsX; ++x) {
			const int lx = x % qx, ly = y % qy;
			if (lx == 0 || ly == 0 || lx == qx - 1 || ly == qy - 1) continue;  // the seam ring
			const size_t at = size_t(y) * size_t(cells.quadsX) + size_t(x), from = size_t(ly) * size_t(qx) + size_t(lx);
			cells.ground[at] = hasGround ? board.ground[from] : uint8_t(plain);
			if (hasWater) cells.water[at] = board.water[from];
			if (hasLiquid) {
				cells.liquidGround[at] = board.liquidGround[from];
				cells.waterMaterial[at] = board.waterMaterial[from];
			}
		}
	placed.clear();
	placed.reserve(objects.size() * size_t(across) * size_t(down));
	for (int by = 0; by < down; ++by)
		for (int bx = 0; bx < across; ++bx)
			for (const ObjectSource& object : objects) {
				placed.push_back(object);
				placed.back().record.position.x += float(bx * qx);
				placed.back().record.position.y += float(by * qy);
			}
	return true;
}

std::vector<ObjectSource> mapObjects(const Mob& mob,
		const std::function<std::shared_ptr<const FigModel>(const std::string&)>& lookup, const Bytes* mobFile,
		const Bytes* questFile) {
	// OBJROTATION records (0xB00A, 24 bytes) by the value Mob::load keeps. The key
	// is the whole normalized quaternion, so stray bytes cannot match an object.
	std::map<std::array<uint32_t, 4>, Quat> authored;
	const auto bitsOf = [](const Quat& q) {
		std::array<uint32_t, 4> key{};
		std::memcpy(&key[0], &q.w, 4);
		std::memcpy(&key[1], &q.x, 4);
		std::memcpy(&key[2], &q.y, 4);
		std::memcpy(&key[3], &q.z, 4);
		return key;
	};
	for (const Bytes* file : {mobFile, questFile})
		if (file)
			for (size_t p = 0; p + 24 <= file->size(); ++p) {
				if (u32(*file, p) != 0xB00A || u32(*file, p + 4) != 24) continue;
				const Quat raw{f32(*file, p + 8), f32(*file, p + 12), f32(*file, p + 16), f32(*file, p + 20)};
				const float squared = raw.w * raw.w + raw.x * raw.x + raw.y * raw.y + raw.z * raw.z;
				if (!(squared > 0.000001f)) continue;
				const float l = std::sqrt(squared);
				authored.emplace(bitsOf(Quat{raw.w / l, raw.x / l, raw.y / l, raw.z / l}), raw);
			}
	std::vector<ObjectSource> out;
	std::unordered_map<std::string, std::shared_ptr<const FigModel>> models;
	for (const MobObject& record : mob.objects) {
		if (record.kind == "UNIT" || record.templ.empty()) continue;
		auto found = models.find(record.templ);
		if (found == models.end()) found = models.emplace(record.templ, lookup(record.templ)).first;
		if (!found->second || found->second->empty()) continue;
		out.push_back({record, found->second});
		const auto raw = authored.find(bitsOf(record.rotation));
		if (raw != authored.end()) out.back().record.rotation = raw->second;
	}
	return out;
}

// ----------------------------------------------------------- footprints ----
struct Footprint {
	struct Row { int bottom, top, kind; bool operator==(const Row& o) const { return bottom == o.bottom && top == o.top && kind == o.kind; } };
	std::unordered_map<int, Row> spans;
	std::unordered_map<int, int> floors;
	double radius = 0;
	std::vector<float> floorBoxes;  // what the floor planes derive from
	bool empty() const { return spans.empty() && floors.empty(); }
	bool same(const Footprint& o) const {
		return radius == o.radius && floorBoxes == o.floorBoxes && spans == o.spans && floors == o.floors;
	}
};

struct Grid::ObjectRow {
	MobObject record;
	std::shared_ptr<const FigModel> model;
	std::shared_ptr<Footprint> fp;
	// The last setObjectMorph state (-1: the authored complexion). A move keeps it, as the live mesh and the
	// GetZValue height grid do (Port audit AUD-551213c: a moved switched lever got its authored footprint back).
	float morph = -1.0f;
};

namespace {
// EIFigure.bone_pos: scalar binary64 lerps before the Vector3 store.
Vec3 navBonePos(const std::vector<float>& bone, const Vec3& c) {
	if (bone.size() < 24) return {};
	const auto lerp = [](double a, double b, double w) { return a + (b - a) * w; };
	const auto blend = [&](size_t p) {
		const double low = lerp(lerp(bone[p], bone[p + 3], c.y), lerp(bone[p + 6], bone[p + 9], c.y), c.x);
		const double high = lerp(lerp(bone[p + 12], bone[p + 15], c.y), lerp(bone[p + 18], bone[p + 21], c.y), c.x);
		return float(lerp(low, high, c.z));
	};
	return {blend(0), blend(1), blend(2)};
}
Vec3 addV3(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 subV3(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 scaleV3(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
// NavGrid._footprint_of's Basis of _ei_rot columns: EISpace.quat's normalized
// Godot quaternion and Quaternion::xform, whose float stores decide which side
// of a cell boundary a sample lands on.
struct NavBasis {
	Vec3 x, y, z;
	explicit NavBasis(const Quat& record) {
		float qx = record.x, qy = record.z, qz = -record.y, qw = record.w;
		const float squared = qx * qx + qy * qy + qz * qz + qw * qw;
		if (double(squared) > 0.000001) {
			const float inverse = 1.0f / std::sqrt(squared);
			qx *= inverse;
			qy *= inverse;
			qz *= inverse;
			qw *= inverse;
		} else {
			qx = qy = qz = 0;
			qw = 1;
		}
		const auto turn = [&](const Vec3& e) {
			const Vec3 v{e.x, e.z, -e.y};
			const Vec3 uv{qy * v.z - qz * v.y, qz * v.x - qx * v.z, qx * v.y - qy * v.x};
			const Vec3 uuv{qy * uv.z - qz * uv.y, qz * uv.x - qx * uv.z, qx * uv.y - qy * uv.x};
			const Vec3 g{v.x + (uv.x * qw + uuv.x) * 2.0f, v.y + (uv.y * qw + uuv.y) * 2.0f, v.z + (uv.z * qw + uuv.z) * 2.0f};
			return Vec3{g.x, -g.z, g.y};
		};
		x = turn({1, 0, 0});
		y = turn({0, 1, 0});
		z = turn({0, 0, 1});
	}
	Vec3 apply(const Vec3& v) const {
		return {x.x * v.x + y.x * v.y + z.x * v.z, x.y * v.x + y.y * v.y + z.y * v.z, x.z * v.x + y.z * v.y + z.z * v.z};
	}
};
// NavGrid._raster_box.
void rasterBox(const Vec3& lo, const Vec3& hi, const NavBasis& rot, const Vec3& base, int kind, int width, int height,
		double altitude, std::unordered_map<int, Footprint::Row>& list) {
	Vec3 points[8];
	for (int k = 0; k < 8; ++k)
		points[k] = addV3(rot.apply({BoxCorners[k][0] ? hi.x : lo.x, BoxCorners[k][1] ? hi.y : lo.y, BoxCorners[k][2] ? hi.z : lo.z}), base);
	for (int k = 0; k < 6; ++k) {
		const bool top = rot.apply({BoxNormals[k][0], BoxNormals[k][1], BoxNormals[k][2]}).z > 0.0f;
		const Vec3 o = points[k + 1], a = subV3(points[k], o), b = subV3(points[k + 2], o);
		const int na = int(roundAway(double(std::sqrt(a.x * a.x + a.y * a.y)) * 3.0)) + 2;
		const int nb = int(roundAway(double(std::sqrt(b.x * b.x + b.y * b.y)) * 3.0)) + 2;
		const Vec3 da{a.x / float(na), a.y / float(na), a.z / float(na)};
		const Vec3 db{b.x / float(nb), b.y / float(nb), b.z / float(nb)};
		for (int ia = 0; ia < na; ++ia) {
			const Vec3 pa = addV3(addV3(o, scaleV3(da, float(double(ia) + 0.5))), scaleV3(db, 0.5f));
			for (int ib = 0; ib < nb; ++ib) {
				const double px = double(pa.x) + double(db.x) * ib, py = double(pa.y) + double(db.y) * ib;
				const int cx = int(std::floor(px / CellMetres)), cy = int(std::floor(py / CellMetres));
				if (cx < 0 || cy < 0 || cx >= width || cy >= height) continue;
				const int64_t rounded = roundEven(float((double(pa.z) + double(db.z) * ib) * altitude));
				const int h = int(std::max<int64_t>(0, std::min<int64_t>(rounded, SpanMax)));
				const int i = cy * width + cx;
				const auto found = list.find(i);
				if (found == list.end()) {
					list.emplace(i, top ? Footprint::Row{0x7fffffff, h, kind} : Footprint::Row{h, 0, kind});
					continue;
				}
				if (top) {
					if (h > found->second.top) found->second.top = h;
					if (kind < found->second.kind) found->second.kind = kind;
				} else if (h < found->second.bottom) {
					found->second.bottom = h;
				}
			}
		}
	}
}
}  // namespace

std::shared_ptr<Footprint> Grid::footprintOf(const MobObject& info, const FigModel& model, float morph) const {
	auto out = std::make_shared<Footprint>();
	if (info.kind == "UNIT" || model.empty()) return out;
	Vec3 c = info.complexion;
	if (morph >= 0) c.x = morph;
	std::unordered_map<std::string, Vec3> offsets;
	std::unordered_map<std::string, const FigModel::Part*> parts;
	std::vector<std::string> names;
	for (const FigModel::Part& part : model.parts) {
		Vec3 offset = navBonePos(part.bone, c);
		const auto parent = offsets.find(part.parent);
		if (parent != offsets.end()) offset = addV3(parent->second, offset);
		offsets[part.name] = offset;
		parts[part.name] = &part;
		names.push_back(part.name);
	}
	if (!info.parts.empty()) {
		names.clear();
		for (const std::string& name : info.parts) names.push_back(lower(name));
	}
	const NavBasis rot(info.rotation);
	const Vec2 flat{info.position.x, info.position.y};
	const CellPos oc = cellOf(flat);
	const Vec3 base{info.position.x, info.position.y,
		float(double(info.position.z) + (in(oc) ? double(baseSteps_[size_t(indexOf(oc))]) / altitude_ : 0.0))};
	std::unordered_map<int, Footprint::Row> spans, floors;
	bool any = false;
	Vec3 lo{3.402823466e38f, 3.402823466e38f, 3.402823466e38f}, hi{-3.402823466e38f, -3.402823466e38f, -3.402823466e38f};
	for (const std::string& name : names) {
		const auto offset = offsets.find(name);
		const auto foundPart = parts.find(name);
		if (offset == offsets.end() || foundPart == parts.end() || !foundPart->second->hasFig) continue;
		const bool isBase = name.rfind("base", 0) == 0, crown = name.rfind("crown", 0) == 0, hollow = name.rfind("empty", 0) == 0;
		int flags = 5;
		if (isBase) flags |= 0x400;
		if (crown) flags |= 0x90;
		if (hollow) flags |= 0x890;
		const sight::Box box = sight::figBox(foundPart->second->fig, c);
		if (!box.valid) continue;
		// FigureGeometry.combine over every part with a box, EMPTY* included.
		const Vec3& pos = offset->second;
		if (double(pos.x) * pos.x + double(pos.y) * pos.y + double(pos.z) * pos.z <= 1.0e9) {
			const Vec3 pmin{float(double(box.min.x) + pos.x + box.centre.x), float(double(box.min.y) + pos.y + box.centre.y),
				float(double(box.min.z) + pos.z + box.centre.z)};
			const Vec3 pmax{float(double(box.max.x) + pos.x + box.centre.x), float(double(box.max.y) + pos.y + box.centre.y),
				float(double(box.max.z) + pos.z + box.centre.z)};
			lo = {std::min(lo.x, pmin.x), std::min(lo.y, pmin.y), std::min(lo.z, pmin.z)};
			hi = {std::max(hi.x, pmax.x), std::max(hi.y, pmax.y), std::max(hi.z, pmax.z)};
			any = true;
		}
		if (flags & 0x800) continue;
		if (box.min.x > box.max.x || box.min.y > box.max.y || box.min.z > box.max.z) continue;
		const Vec3 origin = addV3(pos, box.centre);
		const Vec3 boxLo = addV3(origin, box.min), boxHi = addV3(origin, box.max);
		rasterBox(boxLo, boxHi, rot, base, (flags >> 3) & 7, width_, height_, altitude_, isBase ? floors : spans);
		if (isBase) {
			const float row[6] = {boxLo.x, boxLo.y, boxLo.z, boxHi.x, boxHi.y, boxHi.z};
			out->floorBoxes.insert(out->floorBoxes.end(), row, row + 6);
		}
	}
	if (any) {
		const Vec3 centre{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
		const Vec3 a = subV3(lo, centre);
		out->radius = float(std::sqrt(double(a.x) * a.x + double(a.y) * a.y + double(a.z) * a.z));
	}
	for (const auto& row : spans)
		if (row.second.bottom < row.second.top) out->spans.emplace(row.first, row.second);
	for (const auto& row : floors)
		if (row.second.bottom < row.second.top) out->floors.emplace(row.first, row.second.top);
	return out;
}

void Grid::putFootprint(int64_t key, const Footprint& fp) {
	for (const auto& row : fp.spans) spans_[row.first].push_back({row.second.bottom, row.second.top, row.second.kind, key});
	for (const auto& row : fp.floors) floors_[row.first].push_back({row.second, key});
}
void Grid::takeFootprint(int64_t key, const Footprint& fp) {
	for (const auto& row : fp.spans) {
		const auto found = spans_.find(row.first);
		if (found == spans_.end()) continue;
		std::vector<Span>& list = found->second;
		list.erase(std::remove_if(list.begin(), list.end(), [key](const Span& s) { return s.key == key; }), list.end());
		if (list.empty()) spans_.erase(found);
	}
	for (const auto& row : fp.floors) {
		const auto found = floors_.find(row.first);
		if (found == floors_.end()) continue;
		auto& list = found->second;
		list.erase(std::remove_if(list.begin(), list.end(), [key](const std::pair<int, int64_t>& f) { return f.second == key; }), list.end());
		if (list.empty()) floors_.erase(found);
	}
}
int64_t Grid::nextObjectKey(int64_t wanted) {
	if (wanted != 0 && !objects_.count(wanted)) return wanted;
	const int64_t key = nextKey_;
	--nextKey_;
	return key;
}

size_t Grid::footprints() const { return objects_.size(); }
const std::vector<Span>* Grid::spansAt(int index) const {
	const auto found = spans_.find(index);
	return found == spans_.end() ? nullptr : &found->second;
}

// ----------------------------------------------------------- construction --
Grid::Grid() = default;
Grid::~Grid() = default;

void Grid::buildSlopeTables() {
	for (int k = 0; k < 2; ++k) {
		std::vector<int>& table = slopes_[size_t(k)];
		table.resize(SlopeMid * 2 + 1);
		for (int i = 0; i < SlopeMid * 2 + 1; ++i) table[size_t(i)] = slopeDivide(i - SlopeMid, k, altitude_);
	}
}

void Grid::buildCells(const CellSource& s) {
	source_ = s;
	++revision_;
	cellMiss_.valid = false;
	width_ = s.quadsX * 2;
	height_ = s.quadsY * 2;
	quadsX_ = s.quadsX;
	const size_t n = size_t(width_) * size_t(height_);
	layers_ = {};
	graphs_ = {};
	closureRevisions_ = {};
	editedChunks_.clear();
	spans_.clear();
	floors_.clear();
	objects_.clear();
	fixed_ = {};
	altitude_ = s.maxAltitude > 0 ? 511.0 / s.maxAltitude : 1.0;
	buildSlopeTables();
	floorCost_ = s.costOf[FloorGround];
	occupancy_.assign(n, 0);
	baseMetres_.resize(n);
	baseSteps_.resize(n);
	baseCost_.resize(n);
	baseDepth_.assign(n, 0.0f);
	liquid_.assign(n, 255);
	const int gw = s.vertexWidth;
	const bool hasGround = !s.ground.empty(), hasWater = !s.water.empty();
	const bool hasLiquid = hasWater && s.liquidGround.size() == s.water.size() && s.waterMaterial.size() == s.water.size();
	for (int cy = 0; cy < height_; ++cy)
		for (int cx = 0; cx < width_; ++cx) {
			const int qx = cx >> 1, qy = cy >> 1, nx = cx & 1, ny = (cy & 1) ? gw : 0;
			const size_t vi = size_t(qy) * gw + qx;
			// PAR-e2b513d: LandHeights / HeightUnits (ai_map_load.cpp:218-231, :256) in float: the cell's own corner x
			// 0.5 plus the two beside it x 0.25, then RoundEven(height x float(511 / maxZ)).
			const float gzf = navCellHeight(s.heights[vi + ny + nx], s.heights[vi + ny + 1 - nx], s.heights[vi + gw - ny + nx]);
			const double gz = double(gzf);
			const size_t i = size_t(cy) * width_ + cx, q = size_t(qy) * s.quadsX + qx;
			baseMetres_[i] = gzf;
			baseSteps_[i] = navHeightUnits(gzf, float(s.maxAltitude));
			baseCost_[i] = hasGround ? s.costOf[s.ground[q] & 31] : 2;
			if (!hasWater) continue;
			setCellWater(i, q, std::max(0.0, double(s.water[q]) - gz));
		}
	metres_ = baseMetres_;
	steps_ = baseSteps_;
	cost_ = baseCost_;
	depth_ = baseDepth_;
	ground_ = s.ground;
}

int Grid::steepAt(int i) const {
	const int x = i % width_, y = i / width_;
	if (x < 1 || y < 1 || x >= width_ - 1 || y >= height_ - 1) return 0;
	const int z = steps_[size_t(i)];
	const int d = std::max(std::max(std::abs(steps_[size_t(i - 1)] - z), std::abs(steps_[size_t(i + 1)] - z)),
		std::max(std::abs(steps_[size_t(i - width_)] - z), std::abs(steps_[size_t(i + width_)] - z)));
	if (d > SlopeMid || slopes_[0][size_t(d + SlopeMid)] < 0) return 2;
	return slopes_[1][size_t(d + SlopeMid)] < 0 ? 1 : 0;
}

void Grid::dryCell(int i) {
	const size_t at = size_t(i);
	dryRaw_[at] = 0;
	dryCost_[at] = 1024;
	if (depth_[at] > 0.0f || spans_.count(i) || spellArea_.count(i)) {
		special_[at] = 1;
		return;
	}
	special_[at] = 0;
	const int v = valueOf(cost_[at], 1024);
	if (v == 0) dryRaw_[at] = 1;
	else if (v != 14) dryCost_[at] = StepCostTable[v];
}

void Grid::applyFloor(int i) {
	const size_t at = size_t(i);
	const auto found = floors_.find(i);
	if (found == floors_.end() || found->second.empty()) {
		metres_[at] = baseMetres_[at];
		steps_[at] = baseSteps_[at];
		depth_[at] = baseDepth_[at];
		cost_[at] = baseCost_[at];
		return;
	}
	int top = 0;
	for (const auto& row : found->second) top = std::max(top, row.first);
	metres_[at] = float(std::max(double(baseMetres_[at]), double(top) / altitude_));
	steps_[at] = int(roundAway(double(metres_[at]) * altitude_));
	depth_[at] = 0.0f;
	cost_[at] = floorCost_;
}

void Grid::buildRest() {
	const size_t n = size_t(width_) * size_t(height_);
	for (const auto& row : floors_) applyFloor(row.first);
	steep_.assign(n, 0);
	dryRaw_.assign(n, 0);
	dryCost_.assign(n, 1024);
	special_.assign(n, 0);
	for (int i = 0; i < int(n); ++i) {
		steep_[size_t(i)] = uint8_t(steepAt(i));
		dryCell(i);
	}
	mutableLayer(WalkClass);
}

bool Grid::build(const CellSource& s, const std::vector<ObjectSource>& objects, unsigned threads) {
	if (s.quadsX <= 0 || s.quadsY <= 0 || s.vertexWidth < s.quadsX + 1 ||
		s.heights.size() < size_t(s.vertexWidth) * size_t(s.quadsY + 1) ||
		(!s.ground.empty() && s.ground.size() != size_t(s.quadsX) * s.quadsY) ||
		(!s.water.empty() && s.water.size() != size_t(s.quadsX) * s.quadsY)) return false;
	buildCells(s);
	std::vector<std::shared_ptr<Footprint>> footprints(objects.size());
	runLanes(objects.size(), threads, [&](size_t i) { footprints[i] = footprintOf(objects[i].record, *objects[i].model, -1.0f); });
	for (size_t k = 0; k < objects.size(); ++k) {
		const int64_t key = nextObjectKey(int64_t(objects[k].record.nid));
		auto row = std::make_unique<ObjectRow>();
		row->record = objects[k].record;
		row->model = objects[k].model;
		row->fp = footprints[k];
		putFootprint(key, *row->fp);
		objects_[key] = std::move(row);
	}
	buildRest();
	return true;
}

int Grid::cellValue(int i, int cls) const {
	const size_t at = size_t(i);
	int64_t cost = cls == 0 ? 1 : cost_[at];
	if (cost < 0) return 0;
	int64_t speed = 1024;
	const double depth = depth_[at];
	const double wade = ClassHeight[cls];
	if (depth > 0.0 && cls != 0) {
		const int64_t dq = std::min<int64_t>(63, roundAway(depth * altitude_));
		const int64_t hq = cls == 1 ? 0 : roundAway(wade * altitude_);
		if (dq == 63 || hq - 1 <= dq) return 0;
		if (hq < 1024) {
			if (hq / 2 < dq) {
				speed = 800;
				cost += 30;
			} else {
				speed = 880;
			}
		}
	}
	const auto found = spans_.find(i);
	if (found != spans_.end() && !found->second.empty()) {
		const int64_t bb = steps_[at] + (cls == 0 ? std::min<int64_t>(63, roundAway(depth * altitude_)) : 0);
		const int64_t bt = bb + roundAway(wade * altitude_);
		for (const Span& s : found->second) {
			if (s.kind >= 2 || s.bottom > bt || s.top < bb) continue;
			if (bt == bb) continue;
			const double f = double(std::min<int64_t>(s.top, bt) - std::max<int64_t>(s.bottom, bb)) / double(bt - bb);
			cost += roundAway(ObjectCost[s.kind] * f);
			speed = roundAway(double(speed) * std::pow(0.6, ObjectSlow[s.kind] * f));
		}
	}
	return valueOf(cost, speed, spellArea_.count(i) != 0);
}

void Grid::markSpellArea(const std::vector<int>& cells, int delta) {
	if (cells.empty() || delta == 0) return;
	int lx = width_, ly = height_, hx = -1, hy = -1;
	for (int i : cells) {
		if (i < 0 || i >= width_ * height_) continue;
		int& n = spellArea_[i];
		n += delta;
		if (n <= 0) spellArea_.erase(i);
		const int x = i % width_, y = i / width_;
		lx = std::min(lx, x);
		ly = std::min(ly, y);
		hx = std::max(hx, x);
		hy = std::max(hy, y);
	}
	if (hx < lx || hy < ly) return;
	++spellAreaRevision_;
	refreshRegion({lx, ly, hx - lx + 1, hy - ly + 1}, RegionEdit::Permanent);
}

std::vector<uint8_t> Grid::fixedSet(int cls) const {
	const int group = classGroup(cls);
	std::vector<uint8_t> out(steep_.size(), 0);
	const std::vector<ShapeOffset>& shape = classShape(cls);
	const std::vector<ShapeOffset>& around = steepNeighbours(group);
	const auto paint = [&](int i, const std::vector<ShapeOffset>& offsets) {
		const int x = i % width_, y = i / width_;
		for (const ShapeOffset& d : offsets) {
			const int qx = x + d.x, qy = y + d.y;
			if (qx >= 0 && qy >= 0 && qx < width_ && qy < height_) out[size_t(qy * width_ + qx)] = 1;
		}
	};
	for (int i = 0; i < int(out.size()); ++i) {
		if (dryRaw_[size_t(i)]) paint(i, shape);
		const uint8_t st = steep_[size_t(i)];
		if (st) {
			if (st == 2 || group != 0) out[size_t(i)] = 1;
			if (group == 5 && originalSteep_) {
				if (const int taken = originalSteepClosed(i); taken >= 0) out[size_t(taken)] = 1;
			} else {
				paint(i, around);
			}
		}
		const int x = i % width_, y = i / width_;
		if (x < Border || y < Border || x >= width_ - Border || y >= height_ - Border) out[size_t(i)] = 1;
	}
	return out;
}

void Grid::buildLayerInto(Layer& out, const std::vector<uint8_t>& fixed) const {
	const int cls = out.cls;
	out.raw = dryRaw_;
	out.land = fixed;
	const size_t n = dryRaw_.size();
	out.cost.resize(n);
	const std::vector<ShapeOffset>& shape = classShape(cls);
	for (size_t i = 0; i < n; ++i) {
		if (!special_[i]) {
			out.cost[i] = cls == 0 ? 1024 : dryCost_[i];
			continue;
		}
		const int v = cellValue(int(i), cls);
		out.cost[i] = v == 0 ? 1024 : StepCostTable[v];
		if (v == 0) out.raw[i] = 1;
	}
	for (size_t i = 0; i < n; ++i) {
		if (!special_[i] || !out.raw[i]) continue;
		const int x = int(i) % width_, y = int(i) / width_;
		for (const ShapeOffset& d : shape) {
			const int qx = x + d.x, qy = y + d.y;
			if (qx >= 0 && qy >= 0 && qx < width_ && qy < height_) out.land[size_t(qy * width_ + qx)] = 1;
		}
	}
}

Layer& Grid::mutableLayer(int cls) {
	cls = std::max(0, std::min(7, cls));
	if (!layers_[size_t(cls)]) {
		const int group = classGroup(cls);
		if (fixed_[size_t(group)].empty()) fixed_[size_t(group)] = fixedSet(cls);
		auto built = std::make_unique<Layer>();
		built->cls = cls;
		buildLayerInto(*built, fixed_[size_t(group)]);
		layers_[size_t(cls)] = std::move(built);
	}
	return *layers_[size_t(cls)];
}
const Layer& Grid::layer(int cls) { return mutableLayer(cls); }

void Grid::buildLayers(const std::vector<int>& classes, unsigned threads) {
	std::vector<int> wanted;
	for (int c : classes) {
		const int cls = std::max(0, std::min(7, c));
		if (!layers_[size_t(cls)] && std::find(wanted.begin(), wanted.end(), cls) == wanted.end()) wanted.push_back(cls);
	}
	for (int cls : wanted) {
		const int group = classGroup(cls);
		if (fixed_[size_t(group)].empty()) fixed_[size_t(group)] = fixedSet(cls);
	}
	std::vector<std::unique_ptr<Layer>> built(wanted.size());
	runLanes(wanted.size(), threads, [&](size_t i) {
		auto row = std::make_unique<Layer>();
		row->cls = wanted[i];
		buildLayerInto(*row, fixed_[size_t(classGroup(wanted[i]))]);
		built[i] = std::move(row);
	});
	for (size_t i = 0; i < wanted.size(); ++i) layers_[size_t(wanted[i])] = std::move(built[i]);
}

int Grid::originalSteepClosed(int index) const {
	const size_t i = size_t(index);
	if (i >= steep_.size() || !steep_[i]) return -1;
	const int x = index % width_, y = index / width_;
	if (steep_[i] == 2) {
		// The scan's order and its stop: the first neighbour past the 60-degree climb (the small classes' table).
		static constexpr int Dx[4] = {1, -1, 0, 0}, Dy[4] = {0, 0, 1, -1};
		const int z = steps_[i];
		for (int k = 0; k < 4; ++k) {
			const int qx = x + Dx[k], qy = y + Dy[k];
			if (qx < 0 || qy < 0 || qx >= width_ || qy >= height_) continue;
			const int d = std::abs(steps_[size_t(qy * width_ + qx)] - z);
			if (d > SlopeMid || slopes_[0][size_t(d + SlopeMid)] < 0) return qy * width_ + qx;
		}
		return -1;
	}
	// 40-60 degrees: the scan ran out, the index is 4: table entry 4 is (dy 0, dx 2).
	return x + 2 < width_ ? index + 2 : -1;
}

int Grid::closedAt(CellPos c, int group, const std::vector<uint8_t>& raw) const {
	if (c.x < Border || c.y < Border || c.x >= width_ - Border || c.y >= height_ - Border) return 1;
	const size_t i = size_t(indexOf(c));
	if (steep_[i] == 2 || (steep_[i] != 0 && group != 0)) return 1;
	if (group == 5 && originalSteep_) {
		// The steep cells whose one taken cell this is: a 4-neighbour over 60 degrees, or the cell two to -x.
		static constexpr int Dx[5] = {1, -1, 0, 0, -2}, Dy[5] = {0, 0, 1, -1, 0};
		const int here = indexOf(c);
		for (int k = 0; k < 5; ++k) {
			const CellPos q{c.x + Dx[k], c.y + Dy[k]};
			if (in(q) && originalSteepClosed(indexOf(q)) == here) return 1;
		}
	} else if (group == 5 || group == 7) {
		for (const ShapeOffset& d : steepNeighbours(group)) {
			const CellPos q{c.x + d.x, c.y + d.y};
			if (in(q) && steep_[size_t(indexOf(q))] != 0) return 1;
		}
	}
	for (const ShapeOffset& d : classShape(group != 1 ? group : 3)) {
		const CellPos q{c.x + d.x, c.y + d.y};
		if (in(q) && raw[size_t(indexOf(q))] != 0) return 1;
	}
	return 0;
}

// ---------------------------------------------------------- route graph ----
// nav_kernel.cpp, nav_topology.h and the graph half of nav_blocks.gd.
struct Graph {
	Grid& grid;
	const Layer& layer;
	const int cls;
	const int width, height, blocksX, blocksY;
	const std::vector<int>& slopes;
	bool undirected = true;
	bool componentsPrepared = false;
	int nextComponent = 0;
	std::vector<CellPos> representatives;
	std::vector<uint16_t> connectionBits;  // bit 8: initialized
	std::vector<int> components;
	std::vector<std::array<int, 8>> blockEdges;
	std::vector<uint8_t> blockReady;
	std::map<std::tuple<int, int, int, int>, std::vector<int>> labelCache;
	std::unordered_map<uint64_t, std::vector<CellPos>> seedCache[2];
	std::unordered_map<uint64_t, std::vector<SeedCost>> seedCosts[2];
	std::unordered_map<uint64_t, int> cellComponents;
	std::unordered_map<uint64_t, std::set<int>> neighbourComponents;
	std::unordered_map<uint64_t, bool> singleSource;
	// Keyed by component number, so it is renewed with the components in
	// updateRegion (port audit AUD-b50ee82; Godot's graph keeps it there).
	std::unordered_map<int, CellRect> relocationBounds;

	Graph(Grid& owner, const Layer& movementLayer)
		: grid(owner), layer(movementLayer), cls(movementLayer.cls), width(owner.width_), height(owner.height_),
		  blocksX(owner.width_ / BlockCells), blocksY(owner.height_ / BlockCells),
		  slopes(owner.slopes_[movementLayer.cls == 0 ? 0 : 1]) {
		for (size_t i = 0; i < slopes.size(); ++i)
			if ((slopes[i] >= 0) != (slopes[slopes.size() - 1 - i] >= 0)) {
				undirected = false;
				break;
			}
		const size_t n = size_t(blocksX) * size_t(blocksY);
		representatives.assign(n, CellPos{-1, -1});
		connectionBits.assign(n, 0);
		components.assign(n, 0);
		blockEdges.resize(n);
		blockReady.assign(n, 0);
	}
	const std::vector<uint8_t>& land() const { return layer.land; }
	const std::vector<int>& costs() const { return layer.cost; }
	const std::vector<int>& heights() const { return grid.steps_; }
	bool inside(CellPos b) const { return b.x >= 0 && b.y >= 0 && b.x < blocksX && b.y < blocksY; }

	void updateRegion(CellRect rect) {
		const CellRect changed = rect.grown(1);
		const int x0 = std::max(0, (changed.x - 25) / 8), y0 = std::max(0, (changed.y - 25) / 8);
		const int x1 = std::min(blocksX, (changed.x + changed.w + 16) / 8 + 1);
		const int y1 = std::min(blocksY, (changed.y + changed.h + 16) / 8 + 1);
		for (int y = y0; y < y1; ++y)
			for (int x = x0; x < x1; ++x) {
				if (!CellRect{x * 8 - 16, y * 8 - 16, 41, 41}.intersects(changed)) continue;
				const size_t i = size_t(y) * blocksX + x;
				representatives[i] = CellPos{-1, -1};
				connectionBits[i] = 0;
				blockReady[i] = 0;
				for (const int extent : {9, 25}) {
					const int ox = x * 8 - (extent == 25 ? 8 : 0), oy = y * 8 - (extent == 25 ? 8 : 0);
					if (!CellRect{ox, oy, extent, extent}.intersects(changed)) continue;
					labelCache.erase(std::make_tuple(ox, oy, extent, extent));
				}
			}
		std::fill(components.begin(), components.end(), 0);
		nextComponent = 0;
		seedCache[0].clear();
		seedCache[1].clear();
		seedCosts[0].clear();
		seedCosts[1].clear();
		cellComponents.clear();
		neighbourComponents.clear();
		singleSource.clear();
		if (!grid.keepRelocationBounds_) relocationBounds.clear();
		componentsPrepared = false;
	}

	bool slopeOpen(int from, int to) const {
		const int64_t dh = int64_t(heights()[size_t(to)]) - heights()[size_t(from)] + SlopeMid;
		return dh >= 0 && dh < int64_t(slopes.size()) && slopes[size_t(dh)] >= 0;
	}

	std::vector<int> computeLabels(CellRect rect) const {
		const int rw = rect.w, rh = rect.h;
		std::vector<int> values(size_t(rw) * size_t(rh), 0);
		const std::vector<uint8_t>& l = land();
		const std::vector<int>& c = costs();
		bool connected = rect.x >= 0 && rect.y >= 0 && int64_t(rect.x) + rw <= width && int64_t(rect.y) + rh <= height;
		for (int y = 0; y < rh && connected; ++y)
			for (int x = 0; x < rw; ++x) {
				const int i = (rect.y + y) * width + rect.x + x;
				if (l[size_t(i)] || (x + 1 < rw && !slopeOpen(i, i + 1)) || (y + 1 < rh && !slopeOpen(i, i + width))) {
					connected = false;
					break;
				}
			}
		if (connected) {
			std::fill(values.begin(), values.end(), 1);
			return values;
		}
		std::vector<int> parents(1, 0);
		parents.reserve(values.size() + 1);
		for (int y = 0; y < rh; ++y) {
			const int gy = rect.y + y;
			if (gy < 0 || gy >= height) continue;
			for (int x = 0; x < rw; ++x) {
				const int gx = rect.x + x;
				if (gx < 0 || gx >= width) continue;
				const int gi = gy * width + gx, i = y * rw + x;
				if (l[size_t(gi)]) continue;
				const auto open = [&](int tx, int ty) {
					if (tx < 0 || ty < 0 || tx >= width || ty >= height) return false;
					const int to = ty * width + tx;
					return !l[size_t(to)] && c[size_t(to)] >= 0 && slopeOpen(gi, to);
				};
				int label = x > 0 && open(gx - 1, gy) ? values[size_t(i - 1)] : 0;
				if (!label) {
					label = int(parents.size());
					parents.push_back(label);
				}
				values[size_t(i)] = label;
				if (y == 0) continue;
				for (int ox = -1; ox <= 1; ++ox) {
					if (x + ox < 0 || x + ox >= rw || !open(gx + ox, gy - 1)) continue;
					const int above = values[size_t(i - rw + ox)];
					if (!above || above == label) continue;
					int a = label, b = above;
					while (parents[size_t(a)] != a) a = parents[size_t(a)];
					while (parents[size_t(b)] != b) b = parents[size_t(b)];
					if (a != b) parents[size_t(std::max(a, b))] = std::min(a, b);
				}
			}
		}
		for (size_t i = 1; i < parents.size(); ++i) parents[i] = parents[size_t(parents[i])];
		for (int& value : values) value = parents[size_t(value)];
		return values;
	}

	struct Reach {
		CellRect rect;
		const std::vector<int>* labels = nullptr;
		std::vector<uint8_t> reached;
		int component = 0;
		bool seen(CellPos p) const {
			if (!rect.hasPoint(p)) return false;
			const size_t i = size_t((p.y - rect.y) * rect.w + p.x - rect.x);
			return labels ? (*labels)[i] == component : reached[i] != 0;
		}
	};
	Reach reachFrom(CellRect rect, CellPos start, bool reverse = false) {
		Reach result;
		result.rect = rect;
		const int rw = rect.w, rh = rect.h;
		const bool inMap = start.x >= 0 && start.y >= 0 && start.x < width && start.y < height;
		if (undirected && rect.hasPoint(start) && inMap && land()[size_t(start.y * width + start.x)] == 0) {
			const auto key = std::make_tuple(rect.x, rect.y, rw, rh);
			auto it = labelCache.find(key);
			if (it == labelCache.end()) it = labelCache.emplace(key, computeLabels(rect)).first;
			result.labels = &it->second;
			result.component = it->second[size_t((start.y - rect.y) * rw + start.x - rect.x)];
			return result;
		}
		result.reached.assign(size_t(rw) * size_t(rh), 0);
		if (!rect.hasPoint(start)) return result;
		std::vector<int> pending;
		const int si = (start.y - rect.y) * rw + start.x - rect.x;
		pending.push_back(si);
		result.reached[size_t(si)] = 1;
		for (size_t at = 0; at < pending.size(); ++at) {
			const int i = pending[at], x = i % rw, y = i / rw;
			const int gx = rect.x + x, gy = rect.y + y;
			if (gx < 0 || gy < 0 || gx >= width || gy >= height) continue;
			const int gi = gy * width + gx;
			for (int k : CellOrder) {
				const int qx = x + DirX[k], qy = y + DirY[k];
				if (qx < 0 || qy < 0 || qx >= rw || qy >= rh || gx + DirX[k] < 0 || gy + DirY[k] < 0 ||
					gx + DirX[k] >= width || gy + DirY[k] >= height) continue;
				const int qi = qy * rw + qx;
				if (result.reached[size_t(qi)]) continue;
				int from = gi, to = gi + DirY[k] * width + DirX[k];
				if (reverse) std::swap(from, to);
				if (land()[size_t(to)] || costs()[size_t(to)] < 0 || !slopeOpen(from, to)) continue;
				result.reached[size_t(qi)] = 1;
				pending.push_back(qi);
			}
		}
		return result;
	}

	static int costIndex(int cost) {
		for (int i = 0; i < 16; ++i)
			if (StepCostTable[i] == cost) return i;
		return -1;
	}
	CellPos representative(CellPos b) {
		if (!inside(b)) return {-1, -1};
		const size_t index = size_t(b.y) * blocksX + b.x;
		if (representatives[index].x >= 0) return representatives[index];
		CellPos chosen{b.x * 8 + 3, b.y * 8 + 3};
		int best = 0;
		bool crossing = false;
		const CellRect rect{b.x * 8, b.y * 8, 9, 9};
		for (int radius = 1; radius < 5; ++radius)
			for (int y = 4 - radius; y < 4 + radius; ++y)
				for (int x = 4 - radius; x < 4 + radius; ++x) {
					const CellPos p{b.x * 8 + x, b.y * 8 + y};
					const size_t gi = size_t(p.y * width + p.x);
					const int value = land()[gi] ? 0 : costIndex(costs()[gi]);
					if (!value || (crossing && value <= best)) continue;
					const Reach reachable = reachFrom(rect, p);
					bool left = false, right = false, top = false, bottom = false;
					for (int j = 0; j < 9; ++j) {
						left = left || reachable.seen({b.x * 8, b.y * 8 + j});
						right = right || reachable.seen({b.x * 8 + 8, b.y * 8 + j});
						top = top || reachable.seen({b.x * 8 + j, b.y * 8});
						bottom = bottom || reachable.seen({b.x * 8 + j, b.y * 8 + 8});
					}
					const bool connects = (left && right) || (top && bottom);
					if (connects || !crossing) {
						chosen = p;
						best = value;
						crossing = connects;
					}
				}
		representatives[index] = chosen;
		return chosen;
	}
	uint8_t connectionMask(CellPos b) {
		const size_t i = size_t(b.y) * blocksX + b.x;
		if (connectionBits[i] & 256) return uint8_t(connectionBits[i]);
		const CellPos start = representative(b);
		const Reach reachable = reachFrom({b.x * 8 - 8, b.y * 8 - 8, 25, 25}, start);
		uint8_t bits = 0;
		for (int k = 1; k <= 8; ++k) {
			const CellPos q{b.x + DirX[k], b.y + DirY[k]};
			if (inside(q) && reachable.seen(representative(q))) bits = uint8_t(bits | (1 << (k - 1)));
		}
		connectionBits[i] = uint16_t(uint16_t(bits) | 256);
		return bits;
	}
	bool edgeOpen(CellPos b, int k) {
		const CellPos q{b.x + DirX[k], b.y + DirY[k]};
		return inside(b) && inside(q) && (connectionMask(b) & (1 << (k - 1))) && (connectionMask(q) & (1 << ((k + 3) & 7)));
	}
	int component(CellPos b) {
		if (!inside(b)) return 0;
		const int first = b.y * blocksX + b.x;
		if (components[size_t(first)]) return components[size_t(first)];
		const int label = ++nextComponent;
		std::vector<int> pending{first};
		components[size_t(first)] = label;
		for (size_t at = 0; at < pending.size(); ++at) {
			const int i = pending[at];
			const CellPos p{i % blocksX, i / blocksX};
			const uint8_t open = connectionMask(p);
			for (int k = 1; k <= 8; ++k) {
				const CellPos q{p.x + DirX[k], p.y + DirY[k]};
				if (!inside(q)) continue;
				const int qi = q.y * blocksX + q.x;
				if (components[size_t(qi)] || !(open & (1 << (k - 1)))) continue;
				if (connectionMask(q) & (1 << ((k + 3) & 7))) {
					components[size_t(qi)] = label;
					pending.push_back(qi);
				}
			}
		}
		return label;
	}
	CellPos blockOf(CellPos p) const {
		return {std::max(0, std::min(p.x / 8, blocksX - 1)), std::max(0, std::min(p.y / 8, blocksY - 1))};
	}
	const std::vector<CellPos>& topologySeeds(CellPos p, bool reverse) {
		auto& cache = seedCache[reverse ? 1 : 0];
		const uint64_t key = pointKey(p);
		const auto saved = cache.find(key);
		if (saved != cache.end()) return saved->second;
		const CellPos block = blockOf(p);
		const Reach reachable = reachFrom({block.x * 8 - 8, block.y * 8 - 8, 25, 25}, p, reverse);
		std::vector<CellPos> result;
		for (int y = block.y - 1; y <= block.y + 1; ++y)
			for (int x = block.x - 1; x <= block.x + 1; ++x) {
				const CellPos b{x, y};
				if (inside(b) && reachable.seen(representative(b))) result.push_back(b);
			}
		if (cache.size() >= 8192) cache.clear();
		return cache.emplace(key, std::move(result)).first->second;
	}
	const std::array<int, 8>& rawEdges(CellPos b) {
		const size_t i = size_t(b.y) * blocksX + b.x;
		if (!blockReady[i]) {
			std::vector<CellPos> goals;
			for (int k = 1; k <= 8; ++k) {
				const CellPos q{b.x + DirX[k], b.y + DirY[k]};
				if (inside(q)) goals.push_back(representative(q));
			}
			const CellRect rect{b.x * 8 - 8, b.y * 8 - 8, 25, 25};
			const std::vector<int> found = distances(rect, representative(b), false, goals);
			for (int k = 1; k <= 8; ++k) {
				const CellPos q{b.x + DirX[k], b.y + DirY[k]};
				int value = NoRoute;
				if (inside(q)) {
					const CellPos r = representative(q);
					value = found[size_t((r.y - rect.y) * rect.w + r.x - rect.x)];
				}
				blockEdges[i][size_t(k - 1)] = value < NoRoute ? std::min(value >> 7, 32767) : -1;
			}
			blockReady[i] = 1;
		}
		return blockEdges[i];
	}
	std::vector<int> distances(CellRect rect, CellPos start, bool reverse, const std::vector<CellPos>& goals) const {
		const int rw = rect.w, rh = rect.h, n = rw * rh;
		std::vector<int> distance(size_t(n), NoRoute);
		if (!rect.hasPoint(start) || goals.empty()) return distance;
		const std::vector<uint8_t>& l = land();
		const std::vector<int>& c = costs();
		const std::vector<int>& h = heights();
		const auto stepCostOf = [&](int from, int to, int k) -> int {
			if (reverse) std::swap(from, to);
			const int64_t dh = int64_t(h[size_t(to)]) - h[size_t(from)] + SlopeMid;
			if (l[size_t(to)] != 0 || dh < 0 || dh >= int64_t(slopes.size()) || slopes[size_t(dh)] < 0 || c[size_t(to)] < 0) return -1;
			const int base = (k & 1) == 0 ? StepDiagonal : StepStraight;
			return int((((int64_t(slopes[size_t(dh)]) * c[size_t(to)]) >> 10) * base) >> 10);
		};
		const auto eachNeighbour = [&](int i, auto visit) {
			const int x = i % rw, y = i / rw, gx = rect.x + x, gy = rect.y + y;
			if (gx < 0 || gy < 0 || gx >= width || gy >= height) return;
			const int gi = gy * width + gx;
			for (int k : CellOrder) {
				const int qx = x + DirX[k], qy = y + DirY[k];
				if (qx < 0 || qy < 0 || qx >= rw || qy >= rh || gx + DirX[k] < 0 || gy + DirY[k] < 0 ||
					gx + DirX[k] >= width || gy + DirY[k] >= height) continue;
				const int cost = stepCostOf(gi, gi + DirY[k] * width + DirX[k], k);
				if (cost >= 0) visit(qy * rw + qx, cost);
			}
		};
		const int si = (start.y - rect.y) * rw + start.x - rect.x;
		std::vector<uint8_t> reached(size_t(n), 0), wanted(size_t(n), 0), closed(size_t(n), 0);
		const bool labelled = undirected && start.x >= 0 && start.y >= 0 && start.x < width && start.y < height &&
			l[size_t(start.y * width + start.x)] == 0;
		std::vector<int> pending;
		pending.reserve(size_t(n));
		pending.push_back(si);
		reached[size_t(si)] = 1;
		for (size_t at = 0; at < pending.size(); ++at)
			eachNeighbour(pending[at], [&](int q, int) {
				const int gi = (rect.y + q / rw) * width + rect.x + q % rw;
				if (!reached[size_t(q)] && (!labelled || l[size_t(gi)] == 0)) {
					reached[size_t(q)] = 1;
					pending.push_back(q);
				}
			});
		int remaining = 0;
		for (const CellPos& p : goals) {
			if (!rect.hasPoint(p)) continue;
			const size_t q = size_t((p.y - rect.y) * rw + p.x - rect.x);
			if (reached[q] && !wanted[q]) {
				wanted[q] = 1;
				++remaining;
			}
		}
		if (!remaining) return distance;
		std::priority_queue<uint64_t, std::vector<uint64_t>, std::greater<uint64_t>> heap;
		distance[size_t(si)] = 0;
		heap.push(uint64_t(si));
		while (!heap.empty()) {
			const uint64_t item = heap.top();
			heap.pop();
			const int current = int(item & 0xffff), cost = int(item >> 16);
			if (closed[size_t(current)] || distance[size_t(current)] != cost) continue;
			closed[size_t(current)] = 1;
			if (wanted[size_t(current)] && --remaining == 0) break;
			eachNeighbour(current, [&](int q, int edge) {
				const int64_t next = int64_t(cost) + edge;
				if (!closed[size_t(q)] && next < distance[size_t(q)]) {
					distance[size_t(q)] = int(next);
					heap.push((uint64_t(next) << 16) | uint64_t(q));
				}
			});
		}
		return distance;
	}
	int componentOf(CellPos p) {
		const uint64_t key = pointKey(p);
		const auto saved = cellComponents.find(key);
		if (saved != cellComponents.end()) return saved->second;
		std::vector<std::pair<int, int>> counts;  // first occurrence wins ties
		for (const CellPos& entry : topologySeeds(p, false)) {
			const int c = component(entry);
			const auto found = std::find_if(counts.begin(), counts.end(), [c](const std::pair<int, int>& row) { return row.first == c; });
			if (found == counts.end()) counts.emplace_back(c, 1);
			else ++found->second;
		}
		int chosen = 0, best = 0;
		for (const std::pair<int, int>& row : counts)
			if (row.second > best) {
				chosen = row.first;
				best = row.second;
			}
		cellComponents[key] = chosen;
		return chosen;
	}
	bool inComponent(CellPos p, int wanted, bool rejectNeighbours = true) {
		if (rejectNeighbours) {
			const CellPos block = blockOf(p);
			const uint64_t key = pointKey(block);
			auto found = neighbourComponents.find(key);
			if (found == neighbourComponents.end()) {
				std::set<int> labels;
				for (int y = block.y - 1; y <= block.y + 1; ++y)
					for (int x = block.x - 1; x <= block.x + 1; ++x)
						if (inside({x, y})) labels.insert(component({x, y}));
				found = neighbourComponents.emplace(key, std::move(labels)).first;
			}
			if (!found->second.count(wanted)) return false;
		}
		for (const CellPos& entry : topologySeeds(p, true))
			if (component(entry) == wanted) return true;
		return false;
	}
	CellRect smallComponentBounds(CellPos p, int wanted) {
		const auto saved = relocationBounds.find(wanted);
		if (saved != relocationBounds.end()) return saved->second;
		std::vector<CellPos> pending;
		for (const CellPos& entry : topologySeeds(p, false))
			if (component(entry) == wanted) {
				pending.push_back(entry);
				break;
			}
		if (pending.empty()) return {};
		std::set<std::pair<int, int>> visited{{pending[0].x, pending[0].y}};
		CellPos lo = pending[0], hi = pending[0];
		for (size_t at = 0; at < pending.size(); ++at) {
			const CellPos b = pending[at];
			for (int k = 1; k <= 8; ++k) {
				const CellPos q{b.x + DirX[k], b.y + DirY[k]};
				if (!visited.count({q.x, q.y}) && edgeOpen(b, k)) {
					visited.insert({q.x, q.y});
					pending.push_back(q);
					if (pending.size() > 64) {
						relocationBounds[wanted] = CellRect{};
						return {};
					}
					lo = {std::min(lo.x, q.x), std::min(lo.y, q.y)};
					hi = {std::max(hi.x, q.x), std::max(hi.y, q.y)};
				}
			}
		}
		const CellRect bounds{(lo.x - 1) * 8, (lo.y - 1) * 8, (hi.x - lo.x + 3) * 8, (hi.y - lo.y + 3) * 8};
		relocationBounds[wanted] = bounds;
		return bounds;
	}
	bool sourceSeedsConnected(CellPos p) {
		const uint64_t key = pointKey(p);
		const auto saved = singleSource.find(key);
		if (saved != singleSource.end()) return saved->second;
		const std::vector<CellPos> seeds = topologySeeds(p, false);
		std::set<std::pair<int, int>> allowed;
		for (const CellPos& entry : seeds) allowed.insert({entry.x, entry.y});
		if (allowed.empty()) {
			singleSource[key] = false;
			return false;
		}
		std::vector<CellPos> pending{seeds[0]};
		std::set<std::pair<int, int>> visited{{seeds[0].x, seeds[0].y}};
		for (size_t at = 0; at < pending.size(); ++at) {
			const CellPos b = pending[at];
			for (int k = 1; k <= 8; ++k) {
				const CellPos q{b.x + DirX[k], b.y + DirY[k]};
				if (allowed.count({q.x, q.y}) && !visited.count({q.x, q.y}) && edgeOpen(b, k)) {
					visited.insert({q.x, q.y});
					pending.push_back(q);
				}
			}
		}
		bool proved = visited.size() == allowed.size();
		if (!proved) {
			const CellPos block = blockOf(p);
			const CellRect bounds{block.x - 4, block.y - 4, 9, 9};
			pending.assign(1, seeds[0]);
			visited = {{seeds[0].x, seeds[0].y}};
			std::set<std::pair<int, int>> remaining = allowed;
			remaining.erase({seeds[0].x, seeds[0].y});
			for (size_t at = 0; at < pending.size() && !remaining.empty(); ++at) {
				const CellPos b = pending[at];
				for (int k = 1; k <= 8; ++k) {
					const CellPos q{b.x + DirX[k], b.y + DirY[k]};
					if (bounds.hasPoint(q) && !visited.count({q.x, q.y}) && edgeOpen(b, k)) {
						visited.insert({q.x, q.y});
						pending.push_back(q);
						remaining.erase({q.x, q.y});
					}
				}
			}
			proved = remaining.empty();
		}
		singleSource[key] = proved;
		return proved;
	}
	const std::vector<SeedCost>& seedsWithCost(CellPos p, bool reverse) {
		auto& cache = seedCosts[reverse ? 1 : 0];
		const uint64_t key = pointKey(p);
		const auto saved = cache.find(key);
		if (saved != cache.end()) return saved->second;
		const CellPos block = blockOf(p);
		std::vector<CellPos> goals;
		for (int y = block.y - 1; y <= block.y + 1; ++y)
			for (int x = block.x - 1; x <= block.x + 1; ++x)
				if (inside({x, y})) goals.push_back(representative({x, y}));
		const CellRect rect{block.x * 8 - 8, block.y * 8 - 8, 25, 25};
		const std::vector<int> found = distances(rect, p, reverse, goals);
		std::vector<SeedCost> out;
		for (int y = block.y - 1; y <= block.y + 1; ++y)
			for (int x = block.x - 1; x <= block.x + 1; ++x) {
				if (!inside({x, y})) continue;
				const CellPos r = representative({x, y});
				const int cost = rect.hasPoint(r) ? found[size_t((r.y - rect.y) * rect.w + r.x - rect.x)] : NoRoute;
				if (cost < NoRoute) out.push_back({{x, y}, cost >> 7});
			}
		return cache.emplace(key, std::move(out)).first->second;
	}
	std::vector<CellPos> blockRoute(CellPos start, CellPos goal, const std::vector<CellPos>& avoid) {
		std::vector<CellPos> result;
		const int bw = blocksX, bh = blocksY, count = bw * bh;
		if (!count) return result;
		struct Side {
			std::vector<int> costs, parents;
			std::vector<uint8_t> closed;
			std::array<std::vector<int>, 8> queues;
			explicit Side(int n) : costs(size_t(n), NoRoute), parents(size_t(n), 0), closed(size_t(n), 0) {}
			void insert(int i, int x) {
				std::vector<int>& q = queues[size_t(x & 7)];
				const auto previous = std::find(q.begin(), q.end(), i);
				if (previous != q.end()) q.erase(previous);
				q.insert(std::lower_bound(q.begin(), q.end(), costs[size_t(i)],
					[this](int entry, int cost) { return costs[size_t(entry)] < cost; }), i);
			}
			int front() const {
				int chosen = -1, best = NoRoute;
				for (const std::vector<int>& q : queues)
					if (!q.empty() && costs[size_t(q.front())] < best) {
						chosen = q.front();
						best = costs[size_t(chosen)];
					}
				return chosen;
			}
		};
		std::array<Side, 2> sides = {Side(count), Side(count)};
		const std::vector<SeedCost> sources = seedsWithCost(start, false);
		const std::vector<SeedCost> targets = seedsWithCost(goal, true);
		for (int side = 0; side < 2; ++side) {
			Side& s = sides[size_t(side)];
			for (const CellPos& b : avoid)
				if (inside(b)) s.costs[size_t(b.y * bw + b.x)] = -1;
			for (const SeedCost& entry : side == 0 ? sources : targets) {
				if (!inside(entry.block)) continue;
				const int i = entry.block.y * bw + entry.block.x;
				if (entry.cost <= s.costs[size_t(i)]) {
					s.costs[size_t(i)] = entry.cost;
					s.insert(i, entry.block.x);
				}
			}
		}
		int meet = -1;
		while (true) {
			for (Side& s : sides) {
				const int current = s.front();
				if (current < 0) return result;
				const int x = current % bw, y = current / bw;
				std::vector<int>& q = s.queues[size_t(x & 7)];
				q.erase(q.begin());
				s.closed[size_t(current)] = 1;
				for (int k = 1; k <= 8; ++k) {
					const int qx = x + DirX[k], qy = y + DirY[k];
					if (qx < 0 || qy < 0 || qx >= bw || qy >= bh) continue;
					const int qi = qy * bw + qx;
					const int first = rawEdges({x, y})[size_t(k - 1)];
					const int second = rawEdges({qx, qy})[size_t((k + 3) & 7)];
					const int edge = std::min(first, second);
					if (edge < 0) continue;
					const int64_t next = int64_t(s.costs[size_t(current)]) + edge;
					if (next < s.costs[size_t(qi)]) {
						s.costs[size_t(qi)] = int(next);
						s.parents[size_t(qi)] = ((k + 3) & 7) + 1;
						s.insert(qi, qx);
					}
				}
			}
			for (int side = 0; side < 2; ++side) {
				const int current = sides[size_t(side)].front();
				if (current < 0) return result;
				const Side& other = sides[size_t(1 - side)];
				if (other.closed[size_t(current)] && other.costs[size_t(current)] < NoRoute) {
					meet = current;
					break;
				}
			}
			if (meet >= 0) break;
		}
		for (int side = 0; side < 2; ++side) {
			std::vector<CellPos> path;
			int i = meet;
			for (int guard = 0; guard <= count; ++guard) {
				const CellPos b{i % bw, i / bw};
				path.push_back(b);
				const int k = sides[size_t(side)].parents[size_t(i)];
				if (k == 0) break;
				i = (b.y + DirY[k]) * bw + b.x + DirX[k];
				if (guard == count || i < 0 || i >= count) return {};
			}
			if (side == 0) result.insert(result.end(), path.rbegin(), path.rend());
			else result.insert(result.end(), path.begin() + 1, path.end());
		}
		return result;
	}
	std::vector<CellPos> connectedRoute(CellPos start, CellPos goal) {
		if (!sourceSeedsConnected(start)) return {};
		if (componentsPrepared && !inComponent(goal, componentOf(start), false)) return {};
		return blockRoute(start, goal, {});
	}

	void advance(Frontier& f, int current) const {
		if (current < 0) current = f.front();
		if (current < 0 || current >= int(f.costs.size())) return;
		const int rw = f.rect.w, rh = f.rect.h;
		const int x = current % rw, y = current / rw;
		const int gx = f.rect.x + x, gy = f.rect.y + y;
		std::vector<int>& list = f.queues[size_t((x + 1) & 3)];
		const auto at = std::find(list.begin(), list.end(), current);
		if (at != list.end()) list.erase(at);
		f.closed[size_t(current)] = 1;
		if (gx < 0 || gy < 0 || gx >= width || gy >= height) return;
		const int gi = gy * width + gx;
		const std::vector<uint8_t>& l = land();
		const std::vector<int>& c = costs();
		const std::vector<int>& h = heights();
		const bool stamped = !f.stamp.empty();
		const int64_t barrier = stamped ? std::max(int64_t(f.threshold), int64_t(f.stamp[size_t(current)]) - 1) : 0;
		for (int k : CellOrder) {
			const int qx = x + DirX[k], qy = y + DirY[k];
			if (qx < 0 || qy < 0 || qx >= rw || qy >= rh || gx + DirX[k] < 0 || gy + DirY[k] < 0 ||
				gx + DirX[k] >= width || gy + DirY[k] >= height) continue;
			const int qi = qy * rw + qx;
			if (f.closed[size_t(qi)] || (stamped && f.stamp[size_t(qi)] > barrier)) continue;
			int from = gi, to = gi + DirY[k] * width + DirX[k];
			if (f.reverse) std::swap(from, to);
			const int64_t dh = int64_t(h[size_t(to)]) - h[size_t(from)] + SlopeMid;
			if (l[size_t(to)] || dh < 0 || dh >= int64_t(slopes.size()) || slopes[size_t(dh)] < 0 || c[size_t(to)] < 0) continue;
			const int base = (k & 1) == 0 ? StepDiagonal : StepStraight;
			const int64_t edge = f.flat ? (int64_t(slopes[size_t(dh)]) * base) >> 10 :
				(((int64_t(slopes[size_t(dh)]) * c[size_t(to)]) >> 10) * base) >> 10;
			const int64_t next = int64_t(f.costs[size_t(current)]) + edge;
			if (next < f.costs[size_t(qi)]) {
				f.costs[size_t(qi)] = int(next);
				f.parents[size_t(qi)] = ((k + 3) & 7) + 1;
				f.insert(qi, qx + 1);
			}
		}
	}
	std::unique_ptr<Frontier> flood(CellRect rect, CellPos start, bool reverse, std::vector<int> stamp, bool flat,
			CellPos goal, const Frontier* previous, bool reopen, int threshold) const {
		auto f = std::make_unique<Frontier>();
		const int rw = rect.w, rh = rect.h, n = rw * rh;
		f->rect = rect;
		f->reverse = reverse;
		f->flat = flat;
		f->stamp = std::move(stamp);
		f->threshold = threshold;
		f->costs.assign(size_t(n), NoRoute);
		f->parents.assign(size_t(n), 0);
		f->closed.assign(size_t(n), 0);
		int cutoff = NoRoute;
		if (previous && reopen) {
			const CellRect old = previous->rect;
			for (int y = old.y; y < old.y + old.h; ++y)
				for (int x = old.x; x < old.x + old.w; ++x)
					if (rect.hasPoint({x, y}) && (x == old.x || x == old.x + old.w - 1 || y == old.y || y == old.y + old.h - 1))
						cutoff = std::min(cutoff, previous->costs[size_t((y - old.y) * old.w + x - old.x)]);
		}
		for (int y = 0; y < rh; ++y)
			for (int x = 0; x < rw; ++x) {
				const int gx = rect.x + x, gy = rect.y + y;
				if (gx < 0 || gy < 0 || gx >= width || gy >= height) f->closed[size_t(y * rw + x)] = 1;
			}
		if (previous) {
			const CellRect old = previous->rect, overlap = rect.intersection(old);
			for (int y = overlap.y; y < overlap.y + overlap.h; ++y)
				for (int x = overlap.x; x < overlap.x + overlap.w; ++x) {
					const size_t i = size_t((y - rect.y) * rw + x - rect.x), oi = size_t((y - old.y) * old.w + x - old.x);
					f->costs[i] = previous->costs[oi];
					f->parents[i] = previous->parents[oi];
					f->closed[i] = reopen ? uint8_t(f->costs[i] < cutoff) : previous->closed[oi];
					if (f->costs[i] < NoRoute && !f->closed[i]) f->insert(int(i), x - rect.x + 1);
				}
		} else if (rect.hasPoint(start)) {
			const int i = (start.y - rect.y) * rw + start.x - rect.x;
			f->costs[size_t(i)] = 0;
			f->closed[size_t(i)] = 0;
			f->insert(i, start.x - rect.x + 1);
		}
		while (true) {
			const int current = f->front();
			if (current < 0) break;
			if (rect.x + current % rw == goal.x && rect.y + current / rw == goal.y) break;
			advance(*f, current);
		}
		return f;
	}
	bool directWindow(CellRect rect, CellPos start, CellPos goal, const std::vector<int>& stamp, bool flat, int threshold,
			std::vector<int32_t>* cells) const {
		const std::unique_ptr<Frontier> a = flood(rect, start, false, stamp, flat, start, nullptr, false, threshold);
		const std::unique_ptr<Frontier> b = flood(rect, goal, true, stamp, flat, goal, nullptr, false, threshold);
		Frontier* sides[2] = {a.get(), b.get()};
		int meet = -1;
		while (true) {
			advance(*a, -1);
			advance(*b, -1);
			for (int side = 0; side < 2; ++side) {
				const int current = sides[side]->front();
				if (current < 0) return false;
				const Frontier& other = *sides[1 - side];
				if (other.closed[size_t(current)] && other.costs[size_t(current)] < NoRoute) {
					meet = current;
					break;
				}
			}
			if (meet >= 0) break;
		}
		cells->clear();
		for (int side = 0; side < 2; ++side) {
			std::vector<int32_t> chain;
			int i = meet;
			for (int guard = 0; guard <= int(a->costs.size()); ++guard) {
				const CellPos p{rect.x + i % rect.w, rect.y + i / rect.w};
				chain.push_back(p.y * width + p.x);
				const int k = sides[side]->parents[size_t(i)];
				if (!k) break;
				const CellPos next{p.x + DirX[k], p.y + DirY[k]};
				if (!rect.hasPoint(next)) break;
				i = (next.y - rect.y) * rect.w + next.x - rect.x;
				if (guard == int(a->costs.size())) return false;
			}
			if (side == 0) cells->insert(cells->end(), chain.rbegin(), chain.rend());
			else cells->insert(cells->end(), chain.begin() + 1, chain.end());
		}
		return true;
	}
	CellRect frameOf(CellPos start, CellPos goal) const {
		const int dx = std::abs(goal.x - start.x), dy = std::abs(goal.y - start.y);
		if (dx >= 32 || dy >= 32 || !grid.in(start) || !grid.in(goal)) return {};
		return {std::min((start.x + goal.x) / 2 - 16, std::min(start.x, goal.x) - 1) + 1,
			std::min((start.y + goal.y) / 2 - 16, std::min(start.y, goal.y) - 1) + 1, 32, 32};
	}
	void mergeParents(const Frontier& f, std::unordered_map<int, int>& parents) const {
		const int rw = f.rect.w;
		for (int y = 0; y < f.rect.h; ++y) {
			const int gy = f.rect.y + y;
			if (gy < 0 || gy >= height) continue;
			for (int x = 0; x < rw; ++x) {
				const int gx = f.rect.x + x;
				if (gx < 0 || gx >= width) continue;
				const int i = y * rw + x, key = gy * width + gx;
				if (f.costs[size_t(i)] < NoRoute) {
					int& slot = parents[key];
					if (slot == 0) slot = f.parents[size_t(i)];
				}
			}
		}
	}
	bool sealedReach(CellRect rect, CellPos start, Vec2 target, double reach, const std::vector<int>& stamp, int threshold) const {
		const int rw = rect.w;
		const int64_t n = int64_t(rw) * rect.h;
		if (n > 4096 || int64_t(stamp.size()) != n || !std::isfinite(reach) || !finiteV(target) || !rect.hasPoint(start) ||
			start.x < 0 || start.y < 0 || start.x >= width || start.y >= height) return false;
		std::vector<uint8_t> seen(size_t(n), 0);
		std::array<int, 128> pending;
		int count = 1;
		pending[0] = (start.y - rect.y) * rw + start.x - rect.x;
		seen[size_t(pending[0])] = 1;
		const double radius = std::max(reach, 0.0) + 0.354;
		for (int at = 0; at < count; ++at) {
			const int i = pending[size_t(at)], x = rect.x + i % rw, y = rect.y + i / rw;
			const double rx = x * 0.5 + 0.25 - target.x, ry = y * 0.5 + 0.25 - target.y;
			if (rx * rx + ry * ry <= radius * radius) return false;
			const int gi = y * width + x;
			const int64_t barrier = std::max(int64_t(threshold), int64_t(stamp[size_t(i)]) - 1);
			for (int k : CellOrder) {
				const int qx = x + DirX[k], qy = y + DirY[k];
				if (qx < 0 || qy < 0 || qx >= width || qy >= height) continue;
				const int qg = qy * width + qx;
				if (land()[size_t(qg)] || costs()[size_t(qg)] < 0 || !slopeOpen(gi, qg)) continue;
				if (!rect.hasPoint({qx, qy})) return false;
				const int qi = (qy - rect.y) * rw + qx - rect.x;
				if (seen[size_t(qi)] || stamp[size_t(qi)] > barrier) continue;
				if (count == int(pending.size())) return false;
				seen[size_t(qi)] = 1;
				pending[size_t(count++)] = qi;
			}
		}
		return true;
	}
	// The components flood in order (their numbers follow it); the edges of every block in a component then come in
	// lanes. A block's edges are one Dijkstra over its 25-cell window between representatives, which the flood has
	// already chosen (connectionMask asks for each neighbour's), and write only that block's row: 75-85% of zone19's
	// 0.78 s of preparation, one block after another before.
	size_t prepareRoutes(const std::vector<CellPos>& points, unsigned threads = 1) {
		for (const CellPos& point : points)
			for (const CellPos& block : std::vector<CellPos>(topologySeeds(point, false))) {
				component(block);
				rawEdges(block);
			}
		std::vector<int> todo;
		for (int i = 0; i < int(components.size()); ++i)
			if (components[size_t(i)] && !blockReady[size_t(i)]) todo.push_back(i);
		// Every representative the lanes read, chosen here (on this thread) when the flood has not: the lanes only read them.
		for (const int i : todo) {
			const CellPos b{i % blocksX, i / blocksX};
			representative(b);
			for (int k = 1; k <= 8; ++k)
				if (inside({b.x + DirX[k], b.y + DirY[k]})) representative({b.x + DirX[k], b.y + DirY[k]});
		}
		runLanes(todo.size(), threads, [&](size_t j) { rawEdges({todo[j] % blocksX, todo[j] / blocksX}); });
		return todo.size();
	}
};

Graph& Grid::graphFor(int cls) {
	cls = std::max(0, std::min(7, cls));
	if (!graphs_[size_t(cls)]) {
		Layer& movement = mutableLayer(cls);
		graphs_[size_t(cls)] = std::make_unique<Graph>(*this, movement);
	}
	return *graphs_[size_t(cls)];
}

void Grid::prepareStaticNavigation(unsigned threads) {
	std::array<std::vector<CellPos>, 8> starts;
	for (const UnitRow& u : units_) {
		if (u.dead || !u.registered) continue;
		for (int c : {u.moveClass, u.standingClass}) {
			std::vector<CellPos>& list = starts[size_t(std::max(0, std::min(7, c)))];
			const CellPos at = cellOf(u.pos);
			if (std::find(list.begin(), list.end(), at) == list.end()) list.push_back(at);
		}
	}
	std::vector<int> classes;
	for (int c = 0; c < 8; ++c)
		if (!starts[size_t(c)].empty()) {
			graphFor(c);
			classes.push_back(c);
		}
	// The cores shared out among the classes' lanes, for each class's block edges.
	const unsigned cores = threads ? threads : std::max(1u, std::thread::hardware_concurrency());
	const unsigned inner = classes.empty() ? 1u : std::max(1u, unsigned(cores / classes.size()));
	std::vector<size_t> laned(classes.size(), 0);
	runLanes(classes.size(), threads, [&](size_t i) { laned[i] = graphs_[size_t(classes[i])]->prepareRoutes(starts[size_t(classes[i])], inner); });
	for (int c : classes) graphs_[size_t(c)]->componentsPrepared = true;
	preparedEdgeLanes_ = inner;
	preparedEdgeBlocks_ = 0;
	for (const size_t n : laned) preparedEdgeBlocks_ += n;
}

// ------------------------------------------------------------ region edits --
namespace {
constexpr int TopologyChunkSize = 16;
CellPos topologyChunkOrigin(CellPos cell) {
	return {cell.x / TopologyChunkSize * TopologyChunkSize, cell.y / TopologyChunkSize * TopologyChunkSize};
}
}  // namespace

void Grid::updateRegion(CellRect r) {
	refreshRegion(r, RegionEdit::Permanent);
}
void Grid::refreshRegion(CellRect r, RegionEdit edit) {
	if (r.w == 0 && r.h == 0) return;
	const bool durable = edit == RegionEdit::Permanent;
	const bool probe = edit == RegionEdit::ObjectProbe;
	if (!probe) ++revision_;
	cellMiss_.valid = false;  // a probe changes the land too
	const CellRect full{0, 0, width_, height_};
	r = r.intersection(full);
	for (int y = r.y; y < r.endY(); ++y)
		for (int x = r.x; x < r.endX(); ++x) {
			const int i = y * width_ + x;
			applyFloor(i);
			dryCell(i);
		}
	const CellRect r1 = r.grown(1).intersection(full);
	for (int y = r1.y; y < r1.endY(); ++y)
		for (int x = r1.x; x < r1.endX(); ++x) steep_[size_t(y * width_ + x)] = uint8_t(steepAt(y * width_ + x));
	const CellRect g = r.grown(3).intersection(full);
	if (durable && g.w > 0 && g.h > 0) {
		++topologyRevision_;
		const CellPos origin = topologyChunkOrigin({g.x, g.y});
		for (int y = origin.y; y < g.endY(); y += TopologyChunkSize)
			for (int x = origin.x; x < g.endX(); x += TopologyChunkSize)
				editedChunks_[indexOf({x, y})] = topologyRevision_;
	}
	for (std::unique_ptr<Layer>& held : layers_) {
		if (!held) continue;
		Layer& l = *held;
		for (int y = r.y; y < r.endY(); ++y)
			for (int x = r.x; x < r.endX(); ++x) {
				const size_t i = size_t(y * width_ + x);
				int entry;
				if (special_[i]) {
					const int v = cellValue(int(i), l.cls);
					entry = v == 0 ? 0 : StepCostTable[v];
				} else {
					entry = dryRaw_[i] ? 0 : (l.cls == 0 ? 1024 : dryCost_[i]);
				}
				l.raw[i] = entry <= 0 ? 1 : 0;
				if (!probe && entry > 0) l.cost[i] = entry;
			}
		const int group = classGroup(l.cls);
		auto& revisions = closureRevisions_[size_t(l.cls)];
		for (int y = g.y; y < g.endY(); ++y)
			for (int x = g.x; x < g.endX(); ++x) {
				const int i = indexOf({x, y});
				const uint8_t closed = uint8_t(closedAt({x, y}, group, l.raw));
				if (durable) {
					if (closed && !l.land[size_t(i)]) revisions[i] = topologyRevision_;
					else if (!closed && l.land[size_t(i)]) revisions.erase(i);
				}
				l.land[size_t(i)] = closed;
			}
	}
	if (probe) return;
	for (int group : {0, 1, 5, 7}) {
		std::vector<uint8_t>& fs = fixed_[size_t(group)];
		if (fs.empty()) continue;
		for (int y = g.y; y < g.endY(); ++y)
			for (int x = g.x; x < g.endX(); ++x) fs[size_t(y * width_ + x)] = uint8_t(closedAt({x, y}, group, dryRaw_));
	}
	for (std::unique_ptr<Graph>& graph : graphs_)
		if (graph) graph->updateRegion(g);
}

namespace {
CellRect navFootprintRect(const Footprint& fp, int width) {
	bool first = true;
	int lx = 0, ly = 0, hx = 0, hy = 0;
	const auto note = [&](int i) {
		const int x = i % width, y = i / width;
		if (first) {
			lx = hx = x;
			ly = hy = y;
			first = false;
		} else {
			lx = std::min(lx, x);
			ly = std::min(ly, y);
			hx = std::max(hx, x);
			hy = std::max(hy, y);
		}
	};
	for (const auto& row : fp.spans) note(row.first);
	for (const auto& row : fp.floors) note(row.first);
	if (first) return {};
	return {lx, ly, hx - lx + 1, hy - ly + 1};
}
}  // namespace

int64_t Grid::addObject(const MobObject& record, std::shared_ptr<const FigModel> model) {
	if (width_ == 0 || !model) return 0;
	const int64_t key = nextObjectKey(int64_t(record.nid));
	auto row = std::make_unique<ObjectRow>();
	row->record = record;
	row->model = std::move(model);
	row->fp = footprintOf(row->record, *row->model, -1.0f);
	putFootprint(key, *row->fp);
	const CellRect region = navFootprintRect(*row->fp, width_);
	objects_[key] = std::move(row);
	updateRegion(region);
	return key;
}
bool Grid::removeObject(int64_t key) {
	const auto found = objects_.find(key);
	if (found == objects_.end()) return false;
	const std::shared_ptr<Footprint> fp = found->second->fp;
	takeFootprint(key, *fp);
	objects_.erase(found);
	updateRegion(navFootprintRect(*fp, width_));
	return true;
}
bool Grid::moveObject(int64_t key, Vec3 position) {
	if (width_ == 0) return false;
	const auto found = objects_.find(key);
	if (found == objects_.end()) return false;
	ObjectRow& row = *found->second;
	const std::shared_ptr<Footprint> old = row.fp;
	row.record.position = position;
	row.fp = footprintOf(row.record, *row.model, row.morph);
	takeFootprint(key, *old);
	putFootprint(key, *row.fp);
	const CellRect a = navFootprintRect(*old, width_), b = navFootprintRect(*row.fp, width_);
	if (a.w == 0 && a.h == 0) updateRegion(b);
	else if (b.w == 0 && b.h == 0) updateRegion(a);
	else if (a.grown(3).intersects(b.grown(3))) updateRegion(a.merged(b));
	else {
		updateRegion(a);
		updateRegion(b);
	}
	return true;
}
std::vector<RelocatedUnit> Grid::setObjectMorph(int64_t key, float morph) {
	std::vector<RelocatedUnit> moved;
	const auto found = objects_.find(key);
	if (found == objects_.end()) return moved;
	ObjectRow& row = *found->second;
	const Vec2 at{row.record.position.x, row.record.position.y};
	std::shared_ptr<Footprint> fp = footprintOf(row.record, *row.model, morph);
	row.morph = morph;
	if (fp->same(*row.fp)) return moved;
	// The units either stamp can enclose: a widening mechanism closes cells beyond its old radius (Port audit
	// AUD-3656874; the old-radius search left a unit sealed inside the new stamp).
	const double radius = std::max(row.fp->radius, fp->radius) + 0.5;
	std::vector<int> nearUnits;
	for (int u : unitsAround(at, radius, false))
		if (distance2V(units_[size_t(u)].pos, at) < radius * radius) nearUnits.push_back(u);
	for (int u : nearUnits) {
		UnitRow& unitRow = units_[size_t(u)];
		if (unitRow.occupied.x >= 0) {
			stampOccupied(unitRow.occupied, unitRow.occupiedRadius, -1);
			unitRow.occupied = {-1, -1};
			unitRow.trackedValid = false;
		}
	}
	const std::shared_ptr<Footprint> old = row.fp;
	takeFootprint(key, *old);
	row.fp = fp;
	putFootprint(key, *fp);
	const CellRect a = navFootprintRect(*old, width_), b = navFootprintRect(*fp, width_);
	updateRegion(a.w == 0 && a.h == 0 ? b : (b.w == 0 && b.h == 0 ? a : a.merged(b)));
	std::vector<int> lifted = nearUnits;
	for (int u : nearUnits) {
		if (!cellOrNeighbourOpen(units_[size_t(u)].pos, units_[size_t(u)].moveClass)) {
			const Placement placed = placeUnit(units_[size_t(u)].pos, units_[size_t(u)].pos, units_[size_t(u)].moveClass, units_[size_t(u)].radius, lifted);
			setUnitPos(u, placed.point);
			moved.push_back({u, placed.point, placed.ok});
		}
		lifted.erase(std::find(lifted.begin(), lifted.end(), u));
		trackUnit(u);
	}
	return moved;
}
std::vector<RelocatedUnit> Grid::placeUnitsAtObject(int64_t key) {
	std::vector<RelocatedUnit> moved;
	const auto found = objects_.find(key);
	if (width_ == 0 || found == objects_.end()) return moved;
	const Vec2 at{found->second->record.position.x, found->second->record.position.y};
	const double radius = 2.0 * found->second->fp->radius;
	std::vector<int> nearUnits;
	for (int u : unitsAround(at, radius, false))
		if (distance2V(units_[size_t(u)].pos, at) < radius * radius) nearUnits.push_back(u);
	for (int u : nearUnits) {
		UnitRow& unitRow = units_[size_t(u)];
		if (unitRow.occupied.x >= 0) {
			stampOccupied(unitRow.occupied, unitRow.occupiedRadius, -1);
			unitRow.occupied = {-1, -1};
			unitRow.trackedValid = false;
		}
	}
	std::vector<int> lifted = nearUnits;
	for (int u : nearUnits) {
		if (!cellOrNeighbourOpen(units_[size_t(u)].pos, units_[size_t(u)].moveClass)) {
			const Placement placed = placeUnit(units_[size_t(u)].pos, units_[size_t(u)].pos, units_[size_t(u)].moveClass, units_[size_t(u)].radius, lifted);
			setUnitPos(u, placed.point);
			moved.push_back({u, placed.point, placed.ok});
		}
		lifted.erase(std::find(lifted.begin(), lifted.end(), u));
		trackUnit(u);
	}
	return moved;
}
double Grid::objectRadius(int64_t key) const {
	const auto found = objects_.find(key);
	return found == objects_.end() ? std::numeric_limits<double>::quiet_NaN() : found->second->fp->radius;
}
bool Grid::setCellWater(size_t i, size_t q, double dep) {
	const CellSource& s = source_;
	const bool hasLiquid = !s.water.empty() && s.liquidGround.size() == s.water.size() && s.waterMaterial.size() == s.water.size();
	const bool wet = roundAway(dep * altitude_) >= 1;
	const float depth = wet ? float(dep) : 0.0f;
	uint8_t liquid = 255;
	if (wet && hasLiquid && s.liquidGround[q] != 255 && s.liquidApplies[s.waterMaterial[q]] == 1) liquid = uint8_t(s.liquidGround[q] & 31);
	const int cost = liquid != 255 ? int(s.costOf[liquid]) : (!s.ground.empty() ? int(s.costOf[s.ground[q] & 31]) : 2);
	const bool changed = depth != baseDepth_[i] || liquid != liquid_[i] || cost != baseCost_[i];
	baseDepth_[i] = depth;
	liquid_[i] = liquid;
	baseCost_[i] = cost;
	return changed;
}

void Grid::setWaterLevels(const std::vector<float>& quads) {
	const CellSource& s = source_;
	if (quads.size() != size_t(s.quadsX) * s.quadsY) return;
	bool any = false;
	int lx = 0, ly = 0, hx = 0, hy = 0;
	for (int cy = 0; cy < height_; ++cy)
		for (int cx = 0; cx < width_; ++cx) {
			const size_t i = size_t(cy) * width_ + cx, q = size_t(cy >> 1) * s.quadsX + (cx >> 1);
			const int gw = s.vertexWidth, nx = cx & 1, ny = (cy & 1) ? gw : 0;
			const size_t vi = size_t(cy >> 1) * gw + (cx >> 1);
			const double gz = double(s.heights[vi + ny + nx]) * 0.5 +
				(double(s.heights[vi + ny + 1 - nx]) + double(s.heights[vi + gw - ny + nx])) * 0.25;
			// AUD-53b0729: the depth with the liquid's ground type and cost, as the build sets them (before: the depth
			// alone, so a drained cell kept its liquid type and cost, and a flooded one its dry cost).
			if (!setCellWater(i, q, std::max(0.0, double(quads[q]) - gz))) continue;
			if (!any) {
				lx = hx = cx;
				ly = hy = cy;
				any = true;
			} else {
				lx = std::min(lx, cx);
				ly = std::min(ly, cy);
				hx = std::max(hx, cx);
				hy = std::max(hy, cy);
			}
		}
	if (any) updateRegion({lx, ly, hx - lx + 1, hy - ly + 1});
}

// ---------------------------------------------------------------- queries --
bool Grid::solid(CellPos c, int cls) {
	const size_t i = size_t(indexOf(c));
	return mutableLayer(cls).land[i] != 0 || occupancy_[i] != 0;
}
bool Grid::walkable(Vec2 p, int cls) {
	const CellPos c = cellOf(p);
	return in(c) && !solid(c, cls);
}
bool Grid::walkableFor(int u, Vec2 p, int cls) {
	const UnitRow& row = units_[size_t(u)];
	const bool lift = row.occupied.x >= 0;
	if (lift) stampOccupied(row.occupied, row.occupiedRadius, -1);
	const bool open = walkable(p, cls);
	if (lift) stampOccupied(row.occupied, row.occupiedRadius, 1);
	return open;
}
bool Grid::cellOpen(Vec2 p, int cls) {
	const CellPos c = cellOf(p);
	return in(c) && mutableLayer(cls).land[size_t(indexOf(c))] == 0;
}
bool Grid::cellOrNeighbourOpen(Vec2 p, int cls) {
	const CellPos c = cellOf(p);
	if (!in(c)) return false;
	const Layer& l = mutableLayer(cls);
	const int z = steps_[size_t(indexOf(c))];
	const std::vector<int>& slope = slopes_[cls == 0 ? 0 : 1];
	static const int offsets[9][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
	for (const int (&o)[2] : offsets) {
		const CellPos q{c.x + o[0], c.y + o[1]};
		if (!in(q)) continue;
		const int i = indexOf(q);
		const int dh = steps_[size_t(i)] - z + SlopeMid;
		if (l.land[size_t(i)] == 0 && dh >= 0 && dh <= SlopeMid * 2 && slope[size_t(dh)] > 0) return true;
	}
	return false;
}
bool Grid::cellWet(Vec2 p) const {
	const CellPos c = cellOf(p);
	return in(c) && depth_[size_t(indexOf(c))] > 0.0f;
}
int Grid::cellGround(Vec2 p) const {
	const CellPos c = cellOf(p);
	if (!in(c)) return -1;
	const int i = indexOf(c);
	if (floors_.count(i)) return FloorGround;
	if (liquid_[size_t(i)] != 255) return liquid_[size_t(i)];
	const int cx = int(p.x), cy = int(p.y);
	if (cx < 0 || cy < 0 || cx >= quadsX_ || ground_.empty() || size_t(cy) * quadsX_ + cx >= ground_.size()) return 0;
	return ground_[size_t(cy) * quadsX_ + cx];
}
double Grid::ray(Vec2 a, double za, Vec2 b, double zb) const {
	if (width_ == 0) {
		return 1.0;
	}
	const float dx = b.x - a.x, dy = b.y - a.y;
	const double d = double(std::sqrt(dx * dx + dy * dy + float(zb - za) * float(zb - za))) / CellMetres;
	if (d == 0.0) {
		return 1.0;
	}
	const int n = int(std::llround(d));
	const Vec2 step{float(dx / float(d)), float(dy / float(d))};
	const auto along = [&](int k) { return Vec2{a.x + step.x * float(k), a.y + step.y * float(k)}; };
	if (!in(cellOf(a)) || !in(cellOf(along(n)))) {
		return 0.0;
	}
	const long long h0 = std::llround(za * altitude_);
	const double dh = double(std::llround(zb * altitude_) - h0) / d;
	double f = 1.0;
	for (int k = 1; k <= n; ++k) {
		const CellPos c = cellOf(along(k));
		if (!in(c)) {
			return 0.0;
		}
		const int i = indexOf(c);
		const long long hs = (long long)(std::floor(double(h0) + dh * double(k)));
		if (hs <= std::llround(double(metres_[size_t(i)]) * altitude_)) {
			return 0.0;
		}
		if (const std::vector<Span>* spans = spansAt(i)) {
			for (const Span& s : *spans) {
				if (hs <= s.top && s.bottom <= hs) {
					f *= s.kind == 2 ? 0.99 : 0.0;
					if (f < 0.0001) {
						return 0.0001;
					}
				}
			}
		}
	}
	return f;
}

double Grid::maxStep(Vec2 a, Vec2 b) const {
	const double dx = double(b.x) - a.x, dy = double(b.y) - a.y;
	const double nf = std::sqrt(dx * dx + dy * dy) / CellMetres;
	if (nf == 0.0) return 1.0;
	const int n = int(std::llround(nf));
	int64_t x = std::llround(double(a.x) * 65536.0 / CellMetres), y = std::llround(double(a.y) * 65536.0 / CellMetres);
	const int64_t sx = std::llround(dx / nf * 65536.0 / CellMetres), sy = std::llround(dy / nf * 65536.0 / CellMetres);
	const CellPos c0{int(x >> 16), int(y >> 16)}, c1{int((x + sx * n) >> 16), int((y + sy * n) >> 16)};
	if (!in(c0) || !in(c1)) return 100.0;
	auto height = [&](CellPos c) { return std::llround(double(metres_[size_t(indexOf(c))]) * altitude_); };
	int64_t prev = height(c0), best = 0;
	for (int k = 0; k < n; ++k) {
		x += sx;
		y += sy;
		const CellPos c{int(x >> 16), int(y >> 16)};
		const int64_t h = in(c) ? height(c) : prev;
		best = std::max<int64_t>(best, h > prev ? h - prev : prev - h);
		prev = h;
	}
	return double(best) / altitude_;
}

double Grid::cellHeight(Vec2 p) const {
	const CellPos c = cellOf(p);
	return in(c) ? double(metres_[size_t(indexOf(c))]) : 0.0;
}
double Grid::quantizedCellHeight(Vec2 p) const {
	const CellPos c = cellOf(p);
	return in(c) ? double(steps_[size_t(indexOf(c))]) / altitude_ : 0.0;
}
double Grid::cellSlope(Vec2 p) const {
	const CellPos c = cellOf(p);
	if (c.x <= 0 || c.y <= 0 || c.x > width_ - 2 || c.y > height_ - 2) return 0.0;
	const int i = indexOf(c), h0 = steps_[size_t(i)];
	int best = 0;
	for (int j : {i + width_, i - width_, i + 1, i - 1}) best = std::max(best, std::abs(steps_[size_t(j)] - h0));
	return double(best) / altitude_;
}
double Grid::stepFactor(Vec2 p, Vec2 q, int cls) const {
	const CellPos c = cellOf(p), n = cellOf(q);
	if (c == n || !in(c) || !in(n)) return 1.0;
	const int i = indexOf(n);
	const int cost = cost_[size_t(i)];
	const int v = special_[size_t(i)] ? cellValue(i, cls)
		: (cls == 0 && cost >= 0 && cost <= 70 ? valueOf(0, 1024) : valueOf(cost, 1024));
	int sp = SpeedByValue[v];
	if (sp < 0) sp = 1024;
	const int d = slopeDivide(steps_[size_t(i)] - steps_[size_t(indexOf(c))], cls, altitude_);
	if (d <= 0) return 1.0;
	return double((sp << 9) / d) / 512.0;
}
int Grid::stepCost(int from, int to, int cls, bool flat) {
	const Layer& l = mutableLayer(cls);
	if (l.land[size_t(to)] != 0) return -1;
	const int c = flat ? FlatCost : l.cost[size_t(to)];
	if (c < 0) return -1;
	const int dh = steps_[size_t(to)] - steps_[size_t(from)];
	if (dh < -SlopeMid || dh > SlopeMid) return -1;
	const int d = slopes_[cls == 0 ? 0 : 1][size_t(dh + SlopeMid)];
	if (d < 0) return -1;
	const int dx = std::abs(to % width_ - from % width_), dy = std::abs(to / width_ - from / width_);
	return (((d * c) >> 10) * (dx != 0 && dy != 0 ? StepDiagonal : StepStraight)) >> 10;
}
Vec2 Grid::nearestWalkable(Vec2 p, double radius, int cls) {
	const CellPos c = cellOf(p);
	if (in(c) && !solid(c, cls)) return p;
	Vec2 best = p;
	double bestD = std::numeric_limits<double>::infinity();
	const int r = int(std::ceil(radius / CellMetres));
	for (int dy = -r; dy <= r; ++dy)
		for (int dx = -r; dx <= r; ++dx) {
			const CellPos q{c.x + dx, c.y + dy};
			if (!in(q) || solid(q, cls)) continue;
			const Vec2 centre = centerOf(q);
			const double d = distance2V(centre, p);
			if (d < bestD) {
				bestD = d;
				best = centre;
			}
		}
	return best;
}
Vec2 Grid::nearestWalkableFor(int u, Vec2 p, double radius, int cls) {
	const UnitRow& row = units_[size_t(u)];
	const bool lift = row.occupied.x >= 0;
	if (lift) stampOccupied(row.occupied, row.occupiedRadius, -1);
	const Vec2 out = nearestWalkable(p, radius, cls);
	if (lift) stampOccupied(row.occupied, row.occupiedRadius, 1);
	return out;
}
std::array<std::vector<int>, 2> Grid::placementLayers(CellRect r, const std::vector<int>& lifted) const {
	std::array<std::vector<int>, 2> out;
	out[0].assign(size_t(r.w) * r.h, 0);
	out[1].assign(size_t(r.w) * r.h, 0);
	const Vec2 base = centerOf({r.x, r.y});
	const Vec2 mid{base.x + float(r.w - 1) * 0.5f * 0.5f, base.y + float(r.h - 1) * 0.5f * 0.5f};
	const double reach = double(std::sqrt(float(r.w) * float(r.w) + float(r.h) * float(r.h))) * CellMetres * 0.5 + 6.0;
	for (int u : unitsAround(mid, reach, true)) {
		if (std::find(lifted.begin(), lifted.end(), u) != lifted.end()) continue;
		const UnitRow& row = units_[size_t(u)];
		const int key = stampKey(row.radius);
		if (key == 0) continue;
		const CellPos c = cellOf(row.pos);
		std::vector<int>& layerOut = out[row.moving ? 1 : 0];
		for (int y = std::max(r.y, c.y - 8); y < std::min(r.endY(), c.y + 8); ++y)
			for (int x = std::max(r.x, c.x - 8); x < std::min(r.endX(), c.x + 8); ++x) {
				const size_t i = size_t((y - r.y) * r.w + x - r.x);
				layerOut[i] = std::max(layerOut[i], stampValue(key, x - c.x, y - c.y));
			}
	}
	return out;
}
Placement Grid::placeUnit(Vec2 start, Vec2 goal, int cls, double radius, const std::vector<int>& lifted) {
	const CellPos source = cellOf(start);
	if (source.x <= 0 || source.y <= 0 || source.x >= width_ - 1 || source.y >= height_ - 1) return {false, goal};
	const CellPos target = cellOf(goal);
	const Layer& l = mutableLayer(cls);
	Graph& graph = graphFor(cls);
	const int wanted = graph.componentOf(source);
	const CellRect rect{target.x - 10, target.y - 10, 21, 21};
	const std::array<std::vector<int>, 2> stamps = placementLayers(rect, lifted);
	const int threshold = stampThreshold(radius) & 255;
	const size_t count = sizeof(NearOffsets) / sizeof(NearOffsets[0]);
	for (size_t k = 0; k < count; k += 2) {
		const CellPos q{target.x + NearOffsets[k], target.y + NearOffsets[k + 1]};
		if (!in(q) || l.land[size_t(indexOf(q))] != 0) continue;
		const size_t i = size_t((q.y - rect.y) * rect.w + q.x - rect.x);
		if (stamps[0][i] > threshold || signedStamp(stamps[1][i]) > threshold) continue;
		if (wanted != 0 && graph.componentOf(q) != wanted) continue;
		return {true, k == 0 ? goal : centerOf(q)};
	}
	return {false, goal};
}
bool Grid::legClear(int cls, Vec2 a, Vec2 b, bool actors) {
	const CellPos ca = cellOf(a), cb = cellOf(b);
	const int steps = int(double(distanceV(a, b)) * 64.0) + 1;
	const Layer& l = mutableLayer(cls);
	for (int i = 1; i < steps; ++i) {
		const CellPos c = cellOf(lerpV(a, b, float(double(i) / steps)));
		if (c != ca && c != cb && (!in(c) || (actors ? solid(c, cls) : l.land[size_t(indexOf(c))] != 0))) return false;
	}
	return true;
}
int Grid::lineCost(int cls, Vec2 a, Vec2 b, bool actors) {
	const Layer& l = mutableLayer(cls);
	const int steps = int(double(distanceV(a, b)) * 4.0) + 1;
	const auto cellAtPoint = [&](Vec2 p) {
		return actors ? CellPos{int(std::floor(double(p.x) / CellMetres)), int(std::floor(double(p.y) / CellMetres))} : cellOf(p);
	};
	CellPos prev = cellAtPoint(a);
	if (!in(prev)) return -1;
	const std::vector<int>& slope = slopes_[cls == 0 ? 0 : 1];
	int total = 0;
	for (int s = 1; s <= steps; ++s) {
		const CellPos c = cellAtPoint(lerpV(a, b, float(double(s) / steps)));
		if (c == prev) continue;
		if (!in(c) || (actors && solid(c, cls))) return -1;
		const int ax = std::abs(c.x - prev.x), ay = std::abs(c.y - prev.y);
		if (ax > 1 || ay > 1) return -1;
		const int i = indexOf(prev), j = indexOf(c);
		if (l.land[size_t(j)] != 0) return -1;
		const int dh = steps_[size_t(j)] - steps_[size_t(i)];
		if (dh < -SlopeMid || dh > SlopeMid) return -1;
		const int f = slope[size_t(dh + SlopeMid)];
		if (f < 0) return -1;
		total += ((f * l.cost[size_t(j)] >> 10) * (ax != 0 && ay != 0 ? StepDiagonal : StepStraight)) >> 10;
		prev = c;
	}
	return total;
}
bool Grid::directLine(int u, Vec2 b, bool actors) {
	const UnitRow& row = units_[size_t(u)];
	const int cls = row.moveClass;
	const Vec2 a = row.pos;
	const CellPos ca = cellOf(a), cb = cellOf(b);
	if (!in(ca) || !in(cb)) return false;
	const Layer& l = mutableLayer(cls);
	if (!actors)
		return l.land[size_t(indexOf(ca))] == 0 && l.land[size_t(indexOf(cb))] == 0 && legClear(cls, a, b, false) && lineCost(cls, a, b, false) >= 0;
	const bool lift = row.occupied.x >= 0;
	if (lift) stampOccupied(row.occupied, row.occupiedRadius, -1);
	const bool ok = !solid(ca, cls) && !solid(cb, cls) && legClear(cls, a, b, true) && lineCost(cls, a, b, true) >= 0;
	if (lift) stampOccupied(row.occupied, row.occupiedRadius, 1);
	return ok;
}

// ------------------------------------------------------------------ units --
int Grid::addUnit(const UnitInit& init) {
	UnitRow row;
	row.pos = init.pos;
	row.radius = init.radius;
	row.moveClass = init.moveClass;
	row.standingClass = init.standingClass;
	row.moving = init.moving;
	row.dead = init.dead;
	row.registered = true;
	units_.push_back(row);
	unitBucket_.push_back(std::numeric_limits<int64_t>::min());
	const int handle = int(units_.size()) - 1;
	rebucket(handle);
	return handle;
}
void Grid::removeUnit(int u) {
	UnitRow& row = units_[size_t(u)];
	if (row.occupied.x >= 0) {
		stampOccupied(row.occupied, row.occupiedRadius, -1);
		row.occupied = {-1, -1};
	}
	unbucket(u);
	row.registered = false;
	row.trackedValid = false;
}
namespace {
int64_t navBucketKey(Vec2 p) {
	return int64_t(std::floor(double(p.x) / BucketMetres)) + int64_t(std::floor(double(p.y) / BucketMetres)) * 4096;
}
}  // namespace
void Grid::rebucket(int u) {
	auto& row = units_[size_t(u)];
	const auto sector = activity::cellOf(float(row.pos.x), float(row.pos.y));
	if (!row.sectorEntry || row.sectorX != sector.first || row.sectorY != sector.second) {
		row.sectorX = sector.first;
		row.sectorY = sector.second;
		row.sectorEntry = ++sectorSequence_;
	}
	const int64_t key = navBucketKey(row.pos);
	if (unitBucket_[size_t(u)] == key) return;
	unbucket(u);
	unitBucket_[size_t(u)] = key;
	buckets_[key].push_back(u);
}
void Grid::unbucket(int u) {
	const int64_t key = unitBucket_[size_t(u)];
	if (key == std::numeric_limits<int64_t>::min()) return;
	const auto found = buckets_.find(key);
	if (found != buckets_.end()) {
		std::vector<int>& list = found->second;
		const auto at = std::find(list.begin(), list.end(), u);
		if (at != list.end()) list.erase(at);
		if (list.empty()) buckets_.erase(found);
	}
	unitBucket_[size_t(u)] = std::numeric_limits<int64_t>::min();
}
void Grid::setUnitPos(int u, Vec2 pos) {
	units_[size_t(u)].pos = pos;
	if (units_[size_t(u)].registered) rebucket(u);
}
void Grid::setUnitMoving(int u, bool moving) { units_[size_t(u)].moving = moving; }
void Grid::setUnitDead(int u, bool dead) { units_[size_t(u)].dead = dead; }
void Grid::setUnitRadius(int u, float radius) { units_[size_t(u)].radius = radius; }
void Grid::setUnitClass(int u, int moveClass, int standingClass) {
	units_[size_t(u)].moveClass = moveClass;
	units_[size_t(u)].standingClass = standingClass;
}
void Grid::stampOccupied(CellPos c, double radius, int add) {
	const int key = stampKey(radius);
	if (key == 0) return;
	const int thr = int(roundAway((2.0 - ReferenceRadius) * 16.0));
	for (int dy = -8; dy < 8; ++dy)
		for (int dx = -8; dx < 8; ++dx) {
			if (stampValue(key, dx, dy) <= thr) continue;
			const CellPos q{c.x + dx, c.y + dy};
			if (in(q)) occupancy_[size_t(indexOf(q))] += add;
		}
}
void Grid::trackUnit(int u) {
	UnitRow& row = units_[size_t(u)];
	const bool standing = !row.dead && !row.moving && width_ > 0;
	if (row.trackedValid && sameV(row.pos, row.trackedPos) && row.trackedStanding == standing && row.trackedDead == row.dead &&
		row.radius == row.trackedRadius) return;
	row.trackedValid = true;
	row.trackedPos = row.pos;
	row.trackedStanding = standing;
	row.trackedDead = row.dead;
	row.trackedRadius = row.radius;
	const CellPos c = standing ? cellOf(row.pos) : CellPos{-1, -1};
	if (c != row.occupied || (standing && double(row.radius) != row.occupiedRadius)) {
		if (row.occupied.x >= 0) stampOccupied(row.occupied, row.occupiedRadius, -1);
		row.occupied = c;
		row.occupiedRadius = row.radius;
		if (standing) stampOccupied(c, row.occupiedRadius, 1);
	}
	rebucket(u);
}
std::vector<int> Grid::unitsAround(Vec2 p, double radius, bool alive) const {
	std::vector<int> out;
	const double r2 = radius * radius;
	const auto append = [&](int u) {
		const UnitRow& row = units_[size_t(u)];
		if (!row.registered || (alive && row.dead)) return;
		if (distance2V(row.pos, p) <= r2) out.push_back(u);
	};
	const double x0 = std::floor((double(p.x) - radius) / BucketMetres), x1 = std::floor((double(p.x) + radius) / BucketMetres);
	const double y0 = std::floor((double(p.y) - radius) / BucketMetres), y1 = std::floor((double(p.y) + radius) / BucketMetres);
	const double spanX = x1 - x0 + 1.0, spanY = y1 - y0 + 1.0;
	const bool local = std::isfinite(radius) && radius >= 0 && finiteV(p) && double(p.x) - radius >= 0 && double(p.y) - radius >= 0 &&
		spanX < 4096.0 && spanY < 4096.0 && spanX * spanY <= double(std::max<size_t>(16, units_.size() * 4));
	if (!local) {
		for (int u = 0; u < int(units_.size()); ++u) append(u);
		return out;
	}
	for (int64_t y = int64_t(y0); y <= int64_t(y1); ++y)
		for (int64_t x = int64_t(x0); x <= int64_t(x1); ++x) {
			const auto found = buckets_.find(x + y * 4096);
			if (found == buckets_.end()) continue;
			for (int u : found->second) append(u);
		}
	std::sort(out.begin(), out.end());
	return out;
}
BlockHit Grid::stepBlockerPass(int u, Vec2 q, CellPos cq, bool excludeSeparating, const std::vector<int>& rows) const {
	const UnitRow& me = units_[size_t(u)];
	const CellPos c0 = cellOf(me.pos);
	const double radius = me.radius;
	const auto separating = [&](const UnitRow& other) {
		const double sum = double(me.radius) + double(other.radius);
		const double before = distance2V(me.pos, other.pos);
		return before < sum * sum && distance2V(q, other.pos) > before + 0.000001;
	};
	int now[2] = {0, 0}, next[2] = {0, 0};
	for (int o : rows) {
		if (o == u) continue;
		const UnitRow& other = units_[size_t(o)];
		if (other.dead || (excludeSeparating && separating(other))) continue;
		const int k = stampKey(other.radius);
		const CellPos oc = cellOf(other.pos);
		const int layerIndex = other.moving ? 1 : 0;
		next[layerIndex] = std::max(next[layerIndex], stampValue(k, cq.x - oc.x, cq.y - oc.y));
		now[layerIndex] = std::max(now[layerIndex], stampValue(k, c0.x - oc.x, c0.y - oc.y));
	}
	const int stepLayer = stampStepLayer(now[0], next[0], now[1], next[1], radius);
	if (stepLayer == 0) return {};
	const int thr = stampThreshold(radius) & 255;
	for (int o : rows) {
		if (o == u) continue;
		const UnitRow& other = units_[size_t(o)];
		if (other.dead || (excludeSeparating && separating(other))) continue;
		if (double(distanceV(q, other.pos)) >= radius + double(other.radius)) continue;
		const CellPos oc = cellOf(other.pos);
		const int ox = c0.x - oc.x, oy = c0.y - oc.y;
		const int key = stampKey(other.radius);
		if (key == 0 || ox < -8 || oy < -8 || ox > 7 || oy > 7 || signedStamp(stampValue(key, ox, oy)) >= thr) {
			BlockHit hit;
			hit.unit = o;
			hit.standing = stepLayer == 1;
			return hit;
		}
	}
	return {};
}
BlockHit Grid::stepBlocker(int u, Vec2 q, CellPos nextCell) const {
	const UnitRow& me = units_[size_t(u)];
	const CellPos cq = nextCell.x >= 0 ? nextCell : cellOf(q);
	if (finiteV(q) && finiteV(me.pos)) {
		if (cq == cellOf(me.pos)) return {};
		const std::vector<int> rows = unitsAround(q, 10.0);
		const BlockHit hit = stepBlockerPass(u, q, cq, false, rows);
		if (!hit) return hit;
		const UnitRow& other = units_[size_t(hit.unit)];
		const double sum = double(me.radius) + double(other.radius);
		const double before = distance2V(me.pos, other.pos);
		if (!(before < sum * sum && distance2V(q, other.pos) > before + 0.000001)) return hit;
		// Quantized stamps can rise even while overlapping bodies separate.
		return stepBlockerPass(u, q, cq, true, rows);
	}
	if (cq == cellOf(me.pos)) return {};
	return stepBlockerPass(u, q, cq, true, unitsAround(q, 10.0));
}
int Grid::steeringBlocker(int u, Vec2 q) const {
	const UnitRow& me = units_[size_t(u)];
	const Vec2 step = subV(q, me.pos);
	if (std::abs(step.x) < 0.00001f && std::abs(step.y) < 0.00001f) return -1;
	for (int o : unitsAround(me.pos, double(lengthV(step)) + me.radius + 2.0)) {
		if (o == u) continue;
		const UnitRow& other = units_[size_t(o)];
		if (other.dead) continue;
		const double radius = double(me.radius) + double(other.radius);
		const Vec2 offset = subV(me.pos, other.pos);
		const double offset2 = double(offset.x * offset.x + offset.y * offset.y);
		const double along = double(offset.x * step.x + offset.y * step.y);
		if (offset2 < radius * radius && along >= -0.000001 && distance2V(q, other.pos) > offset2) continue;
		const double t = std::max(0.0, std::min(1.0, -along / double(step.x * step.x + step.y * step.y)));
		const float ft = float(t);
		const Vec2 closest{offset.x + step.x * ft, offset.y + step.y * ft};
		if (double(closest.x * closest.x + closest.y * closest.y) < radius * radius - 0.000001) return o;
	}
	return -1;
}

// ------------------------------------------------------------- stamp paint --
struct Grid::StampContext {
	int threshold = 0;
	const std::vector<int>* supplied = nullptr;  // whole-map stamps instead of the units'
	const std::vector<int>* lifted = nullptr;
	const std::vector<int>* avoid = nullptr;
	CellRect movingRect;
};
std::vector<int> Grid::paintStamps(CellRect r, const StampContext& context) const {
	std::vector<int> out;
	if (context.supplied) {
		out.resize(size_t(r.w) * r.h);
		for (int y = 0; y < r.h; ++y)
			for (int x = 0; x < r.w; ++x)
				out[size_t(y * r.w + x)] = (*context.supplied)[size_t((r.y + y) * width_ + r.x + x)];
		return out;
	}
	const bool hasMoving = context.movingRect.hasArea();
	struct Row { CellPos c; double radius; CellRect clip; };
	std::vector<Row> rows;
	const Vec2 mid{(float(r.x) + float(r.w) * 0.5f) * 0.5f, (float(r.y) + float(r.h) * 0.5f) * 0.5f};
	const double reach = double(std::sqrt(float(r.w) * float(r.w) + float(r.h) * float(r.h))) * CellMetres * 0.5 + 4.5;
	const auto isIn = [](const std::vector<int>* list, int u) {
		return list && std::find(list->begin(), list->end(), u) != list->end();
	};
	const auto reachesWindow = [&](CellPos c) {
		return !(c.x < 0 || c.x + 8 < r.x || c.y + 8 < r.y || c.x - 8 >= r.endX() || c.y - 8 >= r.endY());
	};
	for (int u : unitsAround(mid, reach, true)) {
		const UnitRow& row = units_[size_t(u)];
		CellPos c = row.occupied;
		if (!hasMoving || !row.moving) {
			if (c.x < 0) continue;
		} else {
			c = cellOf(row.pos);
		}
		if (!reachesWindow(c)) continue;
		if (isIn(context.lifted, u) || isIn(context.avoid, u)) continue;
		rows.push_back({c, row.moving ? double(row.radius) : row.occupiedRadius, row.moving ? r.intersection(context.movingRect) : r});
	}
	if (context.avoid)
		for (int u : *context.avoid) {
			const UnitRow& row = units_[size_t(u)];
			if (!row.registered || row.dead || isIn(context.lifted, u)) continue;
			const CellPos c = cellOf(row.pos);
			if (c.x + 8 < r.x || c.y + 8 < r.y || c.x - 8 >= r.endX() || c.y - 8 >= r.endY()) continue;
			rows.push_back({c, double(row.radius), r});
		}
	// The kernel refuses windows over 65536 cells and the search then runs
	// without stamps; a relocation across 63.5 m or more reaches that.
	if (rows.empty() || int64_t(r.w) * r.h > 65536) return out;
	out.assign(size_t(r.w) * r.h, 0);
	for (const Row& row : rows) {
		const int key = stampKey(row.radius);
		if (key == 0) continue;
		const uint8_t* table = stampTable(key);
		const int cx = row.c.x - r.x, cy = row.c.y - r.y;
		// The stamp's 16 x 16 cells inside both the window and the row's clip, bounded
		// once per row instead of tested per cell (a big fight paints ~100 rows a window).
		const int clipX = row.clip.x - r.x, clipY = row.clip.y - r.y;
		const int y0 = std::max({cy - 8, 0, clipY}), y1 = std::min({cy + 8, r.h, clipY + row.clip.h});
		const int x0 = std::max({cx - 8, 0, clipX}), x1 = std::min({cx + 8, r.w, clipX + row.clip.w});
		for (int y = y0; y < y1; ++y) {
			int* line = out.data() + size_t(y) * size_t(r.w);
			const int dy = y - cy;
			for (int x = x0; x < x1; ++x) {
				const int dx = x - cx;
				const int v = table ? int(table[(dy + 8) * 16 + dx + 8]) : stampValue(key, dx, dy);
				if (v > context.threshold && v > line[x]) line[x] = v;
			}
		}
	}
	return out;
}

// ---------------------------------------------------------------- turn pass --
namespace {
struct TurnState {
	std::array<int, 9> costs, chain;
	TurnState() {
		costs.fill(NoRoute);
		chain.fill(-1);
	}
};
}  // namespace

bool Grid::refineTurn(const std::vector<int32_t>& cells, double facing, Vec2 end, int cls, bool flat,
		const StampContext& context, std::vector<int32_t>* outCells, int* outCost) {
	if (cells.size() < 3) {
		*outCells = cells;
		*outCost = 0;
		return true;
	}
	const std::array<TurnTemplate, 81>& templates = turnTemplates();
	const Layer& l = mutableLayer(cls);
	const std::vector<int>& slope = slopes_[cls == 0 ? 0 : 1];
	const int heading = headingIndex(facing), endCost = turnEndCost(end);
	std::vector<int> stamps;
	CellRect rect;
	std::unordered_map<int64_t, int> baseCache;
	std::vector<int> nodes, parents;
	bool valid = true;
	const auto baseCost = [&](CellPos p, int dir) -> int {
		if (!in(p)) return -1;
		const int i = indexOf(p);
		const int64_t key = int64_t(i) * 9 + dir;
		const auto found = baseCache.find(key);
		if (found != baseCache.end()) return found->second;
		const CellPos q{p.x + DirX[dir], p.y + DirY[dir]};
		int value = -1;
		if (in(q)) {
			const int j = indexOf(q);
			const int64_t dh = int64_t(steps_[size_t(j)]) - steps_[size_t(i)] + SlopeMid;
			if (!l.land[size_t(j)] && dh >= 0 && dh <= SlopeMid * 2 && slope[size_t(dh)] >= 0) {
				bool clear = true;
				if (!stamps.empty()) {
					if (!rect.hasPoint(p) || !rect.hasPoint(q)) {
						valid = false;
						return -1;
					}
					const int v = stamps[size_t((q.y - rect.y) * rect.w + q.x - rect.x)];
					clear = v <= context.threshold || v < stamps[size_t((p.y - rect.y) * rect.w + p.x - rect.x)];
				}
				if (clear) value = int((int64_t(slope[size_t(dh)]) * (flat ? FlatCost : l.cost[size_t(j)])) >> 10);
			}
		}
		baseCache.emplace(key, value);
		return value;
	};
	const auto makeNode = [&](int cell, int parent) {
		nodes.push_back(cell);
		parents.push_back(parent);
		return int(nodes.size()) - 1;
	};
	const auto relax = [&](const std::vector<int>& records, const TurnState& from, TurnState& to, CellPos at) {
		for (size_t m = 0; m < records.size(); m += 9) {
			const int i = records[m], j = records[m + 1];
			if (from.costs[size_t(i)] == NoRoute) continue;
			const CellPos p{at.x + records[m + 2], at.y + records[m + 3]};
			const int dir = ((records[m + 8] + 3) & 7) + 1;
			const int base = baseCost(p, dir);
			if (base < 0) continue;
			const int64_t cost = int64_t(from.costs[size_t(i)]) + ((int64_t(base) * records[m + 7]) >> 10) + records[m + 6] * TurnCostPer45;
			if (cost < to.costs[size_t(j)]) {
				to.costs[size_t(j)] = int(cost);
				const CellPos q{p.x + records[m + 4], p.y + records[m + 5]};
				to.chain[size_t(j)] = makeNode(indexOf(q), from.chain[size_t(i)]);
			}
		}
	};
	const auto advanceState = [&](const TurnState& from, int prev, int next, CellPos at) {
		TurnState to;
		const TurnTemplate& t = templates[size_t(prev * 9 + next)];
		for (size_t m = 0; m < t.copy.size(); m += 2) {
			to.costs[size_t(t.copy[m + 1])] = from.costs[size_t(t.copy[m])];
			to.chain[size_t(t.copy[m + 1])] = from.chain[size_t(t.copy[m])];
		}
		relax(t.cross, from, to, at);
		relax(t.within, to, to, at);
		return to;
	};
	const auto once = [&](const std::vector<int32_t>& path, std::vector<int32_t>* out) -> int {
		const CellPos start = cellAt(path[0]);
		CellRect bounds{start.x, start.y, 1, 1};
		for (int32_t c : path) bounds = bounds.expandedTo(cellAt(c));
		bounds = bounds.grown(2).intersection({0, 0, width_, height_});
		if (bounds != rect) {
			rect = bounds;
			stamps = paintStamps(rect, context);
		}
		nodes.clear();
		parents.clear();
		TurnState state;
		for (int k = 1; k <= 8; ++k) {
			const int base = baseCost(start, k);
			if (base < 0) continue;
			const int turn = std::min(std::abs(k - heading), 8 - std::abs(k - heading));
			state.costs[size_t(k - 1)] = int(((int64_t(base) * ((k & 1) ? 1024 : 1448)) >> 10) + std::max(0, turn - 1) * TurnCostPer45);
			state.chain[size_t(k - 1)] = makeNode(indexOf({start.x + DirX[k], start.y + DirY[k]}), -1);
		}
		int prev = 0;
		CellPos at = start;
		for (size_t m = 1; m < path.size(); ++m) {
			const CellPos q = cellAt(path[m]);
			const int next = dirOf(q.x - at.x, q.y - at.y);
			state = advanceState(state, prev, next, at);
			prev = next;
			at = q;
		}
		state = advanceState(state, prev, 0, at);
		int best = NoRoute, chain = -1;
		for (int k = 1; k <= 8; ++k) {
			if (state.costs[size_t(k - 1)] == NoRoute) continue;
			const int64_t cost = int64_t(state.costs[size_t(k - 1)]) + ((k & 1) ? 0 : endCost);
			if (cost < best) {
				best = int(cost);
				chain = state.chain[size_t(k - 1)];
			}
		}
		out->clear();
		while (chain >= 0) {
			out->push_back(nodes[size_t(chain)]);
			chain = parents[size_t(chain)];
		}
		out->push_back(path[0]);
		std::reverse(out->begin(), out->end());
		return best;
	};
	int best = NoRoute;
	std::vector<int32_t> path = cells, next;
	while (true) {
		const int cost = once(path, &next);
		if (!valid) return false;
		if (cost >= best) break;
		best = cost;
		if (next == path) break;
		path = next;
	}
	*outCells = std::move(path);
	*outCost = best;
	return true;
}

// ------------------------------------------------------------------- search --
namespace {
float navF(double v) { return float(v); }
}  // namespace

// NavBlocks.relocate: the goal-biased eight-ray search, from the goal towards the
// mover. Its result stays in cell space for the path record.
GoalRelocation Grid::relocate(const PathQuery& query, const StampContext& context, bool connected) {
	GoalRelocation result;
	const CellPos start = cellOf(query.from);
	Graph& graph = graphFor(query.cls);
	const Layer& l = graph.layer;
	const CellPos target = cellOf(query.to);
	const CellPos delta{target.x - start.x, target.y - start.y};
	const int radius = std::max(std::abs(delta.x), std::abs(delta.y));
	const CellRect rect{target.x - radius - 1, target.y - radius - 1, radius * 2 + 3, radius * 2 + 3};
	const std::vector<int> stamp = paintStamps(rect, context);
	const auto open = [&](CellPos p) {
		if (!in(p) || l.land[size_t(indexOf(p))] != 0) return false;
		if (stamp.empty() || !rect.hasPoint(p)) return true;
		return stamp[size_t((p.y - rect.y) * rect.w + p.x - rect.x)] <= context.threshold;
	};
	const Vec2 goalCells{query.to.x * 2.0f, query.to.y * 2.0f};
	if (!connected && open(target)) {
		result.ok = true;
		result.cell = target;
		result.point = goalCells;
		return result;
	}
	const int wanted = connected ? graph.componentOf(start) : 0;
	int first = int(std::max<int64_t>(0, roundEven(query.minRadius * 2.0) - 1));
	float dx = navF(double(delta.x) / std::max(double(radius), 1.0));
	float dy = navF(double(delta.y) / std::max(double(radius), 1.0));
	float x = navF(double(dx) * 0.707 - double(dy) * 0.707);
	float y = navF((double(dy) + double(dx)) * 0.707);
	const float scale = navF(1.0 / std::max(std::max(std::abs(double(x)), std::abs(double(y))), 0.000001));
	if (scale < 1.0f) {
		x = navF(double(x) * scale);
		y = navF(double(y) * scale);
		dx = navF(double(dx) * scale);
		dy = navF(double(dy) * scale);
	}
	const Vec2 rays[8] = {{dx, dy}, {x, y}, {y, -x}, {dy, -dx}, {-dy, dx}, {-y, x}, {-x, -y}, {-dx, -dy}};
	const CellRect bounds = connected ? graph.smallComponentBounds(start, wanted) : CellRect{};
	if (bounds.hasArea()) {
		const CellPos nearest{std::max(bounds.x, std::min(target.x, bounds.endX() - 1)), std::max(bounds.y, std::min(target.y, bounds.endY() - 1))};
		const int distX = std::abs(target.x - nearest.x), distY = std::abs(target.y - nearest.y);
		double longest = 0.0;
		for (const Vec2& ray : rays) longest = std::max(longest, std::max(std::abs(double(ray.x)), std::abs(double(ray.y))));
		if (longest > 0.0) first = std::max(first, int(std::floor(double(std::max(distX, distY) - 1) / longest)) - 1);
	}
	std::unordered_map<uint64_t, bool> checked;
	for (int r = first; r <= radius; ++r) {
		const int rayCount = r == 0 ? 1 : 8;
		for (int k = 0; k < rayCount; ++k) {
			const Vec2& ray = rays[k];
			const CellPos p{target.x - int(roundEven(double(r) * double(ray.x))), target.y - int(roundEven(double(r) * double(ray.y)))};
			if (bounds.hasArea() && !bounds.hasPoint(p)) continue;
			if (!open(p)) continue;
			if (connected) {
				const uint64_t key = pointKey(p);
				auto found = checked.find(key);
				if (found == checked.end()) found = checked.emplace(key, graph.inComponent(p, wanted)).first;
				if (!found->second) continue;
			}
			Vec2 point = goalCells;
			if (r != 0) {
				point = {float(p.x) + 0.5f, float(p.y) + 0.5f};
				const double ox = double(point.x), oy = double(point.y);
				point.x = float(ox + (double(target.x) < ox ? -0.49 : (ox < double(target.x) ? 0.49 : 0.0)));
				point.y = float(oy + (double(target.y) < oy ? -0.49 : (oy < double(target.y) ? 0.49 : 0.0)));
			}
			result.ok = true;
			result.cell = p;
			result.point = point;
			return result;
		}
	}
	return result;
}

Grid::StampContext Grid::contextOf(const PathQuery& query) const {
	StampContext context;
	context.threshold = stampThreshold(query.moverRadius);
	context.lifted = &query.lifted;
	context.avoid = &query.avoid;
	if (query.hasMovingAt) {
		const CellPos c{int(double(query.movingAt.x) * 2.0), int(double(query.movingAt.y) * 2.0)};
		const CellPos lo{std::max(c.x - 7, 0), std::max(c.y - 7, 0)};
		const CellPos hi{std::min(c.x + 7, width_ - 1), std::min(c.y + 7, height_ - 1)};
		context.movingRect = {lo.x, lo.y, std::max(hi.x - lo.x, 0), std::max(hi.y - lo.y, 0)};
	}
	return context;
}

GoalRelocation Grid::relocateGoal(const PathQuery& query, bool connected) {
	if (!in(cellOf(query.from))) return {};
	return relocate(query, contextOf(query), connected);
}

PathResult Grid::findNative(const PathQuery& query, const StampContext& context) {
	PathResult out;
	const CellPos start = cellOf(query.from);
	if (!in(start)) return out;
	Graph& graph = graphFor(query.cls);
	GoalRelocation adjusted = relocate(query, context, false);
	const Vec2 fromCells{query.from.x * 2.0f, query.from.y * 2.0f};
	if (!adjusted.ok || distance2V(fromCells, adjusted.point) < 0.001) return out;
	CellPos goal = adjusted.cell;
	bool have = false;
	std::vector<int32_t> cells;
	int blocks = 0;
	if (start == goal) {
		cells.assign(1, indexOf(start));
		have = true;
	} else if (octileCells(std::abs(goal.x - start.x), std::abs(goal.y - start.y)) < DirectCells) {
		const CellRect rect = graph.frameOf(start, goal);
		if (rect.hasArea())
			have = graph.directWindow(rect, start, goal, paintStamps(rect, context), query.flat, context.threshold, &cells);
	}
	if (!have) {
		if (graph.topologySeeds(start, false).empty()) return out;
		const std::vector<CellPos> provedRoute = graph.connectedRoute(start, goal);
		if (provedRoute.empty()) {
			adjusted = relocate(query, context, true);
			if (!adjusted.ok) return out;
			goal = adjusted.cell;
		}
		if (start == goal) {
			cells.assign(1, indexOf(start));
		} else {
			// carrier(): static block representatives under one moving frontier.
			const int64_t maxCells = roundEven(query.limit * 2.0 - 0.5);
			std::function<CarrierResult(const std::vector<CellPos>&, const std::vector<CellPos>&)> carrier =
				[&](const std::vector<CellPos>& avoidBlocks, const std::vector<CellPos>& proved) -> CarrierResult {
				CarrierResult result;
				const std::vector<CellPos> routeBlocks = !proved.empty() ? proved : graph.blockRoute(start, goal, avoidBlocks);
				if (routeBlocks.empty() || int64_t(routeBlocks.size()) * 8 > maxCells) return result;
				std::vector<CellPos> points;
				for (const CellPos& b : routeBlocks) points.push_back(graph.representative(b));
				points.push_back(goal);
				std::unique_ptr<Frontier> f;
				std::unordered_map<int, int> parentsOf;
				CellPos current = start;
				bool reached = true, partial = false;
				for (size_t at = 0; at < points.size(); ++at) {
					const CellPos point = points[at];
					if (point == current) continue;
					const CellRect windowRect = graph.frameOf(current, point);
					bool valid = windowRect.hasArea();
					if (valid && f) valid = std::abs(windowRect.x - f->rect.x) < 31 && std::abs(windowRect.y - f->rect.y) < 31;
					if (valid) {
						f = graph.flood(windowRect, current, false, paintStamps(windowRect, context), query.flat, point, f.get(), !reached, context.threshold);
						reached = f->costAt(point) < NoRoute;
						if (reached) {
							current = point;
						} else {
							valid = false;
							const size_t count = sizeof(NearOffsets) / sizeof(NearOffsets[0]);
							for (size_t offset = 0; offset < count; offset += 2) {
								const CellPos p{point.x + NearOffsets[offset], point.y + NearOffsets[offset + 1]};
								if (f->settledAt(p) < NoRoute) {
									current = p;
									valid = true;
									break;
								}
							}
						}
						if (valid && at == points.size() - 1 && f->settledAt(goal) == NoRoute) {
							graph.mergeParents(*f, parentsOf);
							const CellRect nextRect = graph.frameOf(current, goal);
							valid = nextRect.hasArea() && std::abs(nextRect.x - f->rect.x) < 31 && std::abs(nextRect.y - f->rect.y) < 31;
							if (valid) {
								f = graph.flood(nextRect, current, false, paintStamps(nextRect, context), query.flat, {-1, -1}, f.get(), true, context.threshold);
								valid = f->settledAt(goal) < NoRoute;
							}
						}
					}
					if (!valid) {
						if (octileCells(std::abs(current.x - start.x), std::abs(current.y - start.y)) <= 15) {
							if (query.retry) {
								const CellPos bad = routeBlocks[size_t(std::max(0, std::min(int(at) - 1, int(routeBlocks.size()) - 1)))];
								if (std::find(avoidBlocks.begin(), avoidBlocks.end(), bad) == avoidBlocks.end()) {
									std::vector<CellPos> excluded = avoidBlocks;
									excluded.push_back(bad);
									return carrier(excluded, {});
								}
							}
							return result;
						}
						partial = true;
						if (f) graph.mergeParents(*f, parentsOf);
						break;
					}
					graph.mergeParents(*f, parentsOf);
				}
				parentsOf[indexOf(start)] = 0;
				const CellPos finish = partial ? current : goal;
				std::vector<int32_t> chain;
				std::set<int> seen;
				CellPos p = finish;
				while (in(p)) {
					const int key = indexOf(p);
					if (!seen.insert(key).second) return result;
					chain.push_back(key);
					const auto parent = parentsOf.find(key);
					const int direction = parent == parentsOf.end() ? 0 : parent->second;
					if (direction == 0) break;
					p = {p.x + DirX[direction], p.y + DirY[direction]};
				}
				if (p != start) return result;
				std::reverse(chain.begin(), chain.end());
				result.ok = true;
				result.partial = partial;
				result.cells = std::move(chain);
				result.end = finish;
				result.blocks = int(routeBlocks.size());
				return result;
			};
			const CarrierResult result = carrier({}, provedRoute);
			if (!result.ok) return out;
			cells = result.cells;
			blocks = result.blocks;
			if (result.partial) adjusted.point = {float(result.end.x) + 0.5f, float(result.end.y) + 0.5f};
			out.partial = result.partial;
		}
	}
	out.cells = std::move(cells);
	out.blocks = blocks;
	out.end = scaleV(adjusted.point, 0.5f);
	out.path.reserve(out.cells.size());
	for (int32_t i : out.cells) out.path.push_back(centerOf(cellAt(i)));
	out.path.back() = out.end;
	return out;
}

std::vector<int32_t> Grid::cellRoute(CellPos start, CellPos goal, int cls, bool flat) {
	std::vector<int32_t> route;
	if (!in(start) || !in(goal)) return route;
	const int from = indexOf(start), to = indexOf(goal);
	if (from == to) return {from};
	++cellSearches;
	if (cellMiss_.valid && cellMiss_.goal == to && cellMiss_.cls == cls && cellMiss_.flat == flat
		&& cellMiss_.reached.size() == size_t(width_) * height_ && cellMiss_.reached[size_t(from)]) {
		++cellSearchMemoHits;  // the start lies in the flood that failed to reach this goal
		return route;
	}
	// The cheapest step anywhere bounds the heuristic from below: an octile distance of such steps.
	const Layer& l = mutableLayer(cls);
	int cheapestCost = flat ? FlatCost : NoRoute;
	for (size_t i = 0; !flat && i < l.cost.size(); ++i)
		if (!l.land[i] && l.cost[i] >= 0) cheapestCost = std::min(cheapestCost, l.cost[i]);
	int cheapestSlope = NoRoute;
	for (const int d : slopes_[cls == 0 ? 0 : 1])
		if (d >= 0) cheapestSlope = std::min(cheapestSlope, d);
	if (cheapestCost == NoRoute || cheapestSlope == NoRoute) return route;
	const int64_t unit = (int64_t(cheapestSlope) * cheapestCost) >> 10;
	const auto guess = [&](int i) {
		const int dx = std::abs(i % width_ - goal.x), dy = std::abs(i / width_ - goal.y);
		return ((unit * StepStraight) >> 10) * (std::max(dx, dy) - std::min(dx, dy))
			+ ((unit * StepDiagonal) >> 10) * std::min(dx, dy);
	};
	std::vector<int64_t> cost(size_t(width_) * height_, std::numeric_limits<int64_t>::max());
	std::vector<int32_t> parent(cost.size(), -1);
	using Entry = std::pair<int64_t, int32_t>;
	std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
	cost[size_t(from)] = 0;
	open.push({guess(from), from});
	while (!open.empty()) {
		const auto [f, i] = open.top();
		open.pop();
		if (i == to) break;
		if (f - guess(i) > cost[size_t(i)]) continue;  // a stale entry
		const int x = i % width_, y = i / width_;
		for (int k = 1; k <= 8; ++k) {
			const CellPos q{x + DirX[k], y + DirY[k]};
			if (!in(q)) continue;
			const int j = indexOf(q);
			const int step = stepCost(i, j, cls, flat);
			if (step < 0) continue;
			const int64_t next = cost[size_t(i)] + step;
			if (next < cost[size_t(j)]) {
				cost[size_t(j)] = next;
				parent[size_t(j)] = i;
				open.push({next + guess(j), j});
			}
		}
	}
	if (parent[size_t(to)] < 0) {
		// The open list ran dry: every cell the start reaches has a cost. Any of them fails the same way.
		cellMiss_.valid = true;
		cellMiss_.goal = to;
		cellMiss_.cls = cls;
		cellMiss_.flat = flat;
		cellMiss_.reached.assign(cost.size(), 0);
		for (size_t i = 0; i < cost.size(); ++i) cellMiss_.reached[i] = cost[i] != std::numeric_limits<int64_t>::max();
		return route;
	}
	for (int32_t at = to; at >= 0; at = parent[size_t(at)]) route.push_back(at);
	std::reverse(route.begin(), route.end());
	++cellSearchRoutes;
	return route;
}

PathResult Grid::findPath(const PathQuery& query) {
	const StampContext context = contextOf(query);
	// The original improves the complete cell route for the unit's facing (NavTurn.refine) before its spline.
	const auto turned = [&](PathResult out) {
		if (!out.path.empty() && !std::isnan(query.facing)) {
			std::vector<int32_t> improved;
			int cost = NoRoute;
			const bool done = refineTurn(out.cells, query.facing, out.end, query.cls, query.flat, context, &improved, &cost);
			out.turnCost = done ? cost : NoRoute;
			if (done && cost < NoRoute) {
				out.cells = std::move(improved);
				out.path.clear();
				for (int32_t i : out.cells) out.path.push_back(centerOf(cellAt(i)));
				out.path.back() = out.end;
			} else {
				out.path.clear();
			}
		}
		if (out.path.empty()) out.cells.clear();
		return out;
	};
	PathResult out = turned(findNative(query, context));
	// GitHub #260: the original's block graph (one representative per 8-cell block, an edge only where two
	// representatives meet within a 25-cell window both ways) can cut a valley or a saddle the cells walk, and a
	// goal past the cut is then moved into the start's part of the map. A party unit's fresh order (its first
	// plan, reachGoal) that does not end at its goal looks over every cell once; AI searches and replans keep the
	// native answer (`retry` is set for every AI plan, so it cannot gate this). Its route replaces the native one
	// only when the turn pass keeps it (the units' stamps, which the cell search does not read, can refuse it).
	if (query.reachGoal) {
		const GoalRelocation wanted = relocate(query, context, false);
		const Vec2 goalAt = scaleV(wanted.point, 0.5f);
		if (wanted.ok && in(cellOf(query.from)) && (out.path.empty() || distance2V(out.end, goalAt) > 0.25 * 0.25)
			&& distance2V(query.from, goalAt) > 0.25 * 0.25) {
			PathResult search;
			search.cells = cellRoute(cellOf(query.from), wanted.cell, query.cls, query.flat);
			if (search.cells.size() > 1) {
				search.blocks = int((search.cells.size() + BlockCells - 1) / BlockCells);
				search.end = goalAt;
				for (int32_t i : search.cells) search.path.push_back(centerOf(cellAt(i)));
				search.path.back() = search.end;
				search.cellSearch = true;
				search = turned(std::move(search));
				if (!search.path.empty()) out = std::move(search);
			}
		}
	}
	return out;
}

CellRect Grid::objectLayerRegion(int64_t key) const {
	const auto found = objects_.find(key);
	if (found == objects_.end()) return {};
	const CellRect region = navFootprintRect(*found->second->fp, width_);
	if (region.w == 0 && region.h == 0) return {};
	return region.grown(3).intersection({0, 0, width_, height_});
}
std::vector<int> Grid::closedCells(CellRect region, int cls) {
	std::vector<int> closed;
	if (region.w == 0 || region.h == 0) return closed;
	const Layer& passability = layer(cls);
	for (int y = region.y; y < region.endY(); ++y)
		for (int x = region.x; x < region.endX(); ++x) {
			const int i = indexOf({x, y});
			if (passability.land[size_t(i)]) closed.push_back(i);
		}
	return closed;
}
void Grid::retainOpenedCells(std::vector<int>& cells, int cls) {
	const Layer& passability = layer(cls);
	cells.erase(std::remove_if(cells.begin(), cells.end(), [&](int i) {
		return passability.land[size_t(i)] != 0;
	}), cells.end());
}
std::vector<int> Grid::cellsOpenedByObjectLift(int64_t key, int cls) {
	const auto found = objects_.find(key);
	if (found == objects_.end()) return {};
	const Footprint& fp = *found->second->fp;
	const CellRect region = navFootprintRect(fp, width_);
	auto opened = closedCells(objectLayerRegion(key), cls);
	if (opened.empty()) return opened;
	// Preserve contribution order, since normal step costs round each span's
	// slowdown separately. A motion probe must leave the actual grid untouched.
	decltype(spans_) savedSpans;
	decltype(floors_) savedFloors;
	for (const auto& row : fp.spans) savedSpans.emplace(row.first, spans_.at(row.first));
	for (const auto& row : fp.floors) savedFloors.emplace(row.first, floors_.at(row.first));
	takeFootprint(key, fp);
	refreshRegion(region, RegionEdit::ObjectProbe);
	retainOpenedCells(opened, cls);
	for (auto& row : savedSpans) spans_[row.first] = std::move(row.second);
	for (auto& row : savedFloors) floors_[row.first] = std::move(row.second);
	refreshRegion(region, RegionEdit::ObjectProbe);
	return opened;
}
PathResult Grid::findObjectPath(PathQuery query, int64_t key, std::vector<int>* liftedCells) {
	const auto found = objects_.find(key);
	const std::shared_ptr<Footprint> fp = found == objects_.end() ? nullptr : found->second->fp;
	const CellRect region = fp ? navFootprintRect(*fp, width_) : CellRect{};
	if (liftedCells) *liftedCells = closedCells(objectLayerRegion(key), query.cls);
	if (fp) {
		takeFootprint(key, *fp);
		refreshRegion(region, RegionEdit::ObjectSearch);
		if (liftedCells && !liftedCells->empty()) retainOpenedCells(*liftedCells, query.cls);
	}
	query.flat = true;
	PathResult out = findPath(query);
	if (fp) {
		putFootprint(key, *fp);
		refreshRegion(region, RegionEdit::ObjectSearch);
	}
	return out;
}

bool Grid::refineSupplied(const TurnFixture& fixture, const std::vector<int32_t>& cells, double facing, Vec2 end,
		bool flat, std::vector<int32_t>* out, int* cost) {
	Grid grid;
	grid.width_ = fixture.width;
	grid.height_ = fixture.height;
	grid.steps_ = fixture.heightSteps;
	grid.slopes_[0] = grid.slopes_[1] = fixture.slope;
	auto layer = std::make_unique<Layer>();
	layer->cls = fixture.cls;
	layer->land = fixture.land;
	layer->cost = fixture.cost;
	grid.layers_[size_t(fixture.cls)] = std::move(layer);
	StampContext context;
	context.threshold = fixture.threshold;
	context.supplied = &fixture.stamps;
	return grid.refineTurn(cells, facing, end, fixture.cls, flat, context, out, cost);
}

int Grid::cellsCost(const std::vector<int32_t>& cells, double facing, Vec2 end, int cls, bool flat, const PathQuery& stamps) {
	StampContext context;
	context.threshold = stampThreshold(stamps.moverRadius);
	context.lifted = &stamps.lifted;
	context.avoid = &stamps.avoid;
	std::vector<int32_t> improved;
	int cost = NoRoute;
	return refineTurn(cells, facing, end, cls, flat, context, &improved, &cost) ? cost : NoRoute;
}

bool Grid::targetIsSealed(int mover, int target, double reach) {
	const UnitRow& me = units_[size_t(mover)];
	const CellPos start = cellOf(me.pos);
	if (!in(start)) return false;
	const CellRect rect{start.x - 8, start.y - 8, 17, 17};
	const std::vector<int> lifted{mover, target};
	StampContext context;
	context.threshold = stampThreshold(me.radius);
	context.lifted = &lifted;
	const std::vector<int> stamps = paintStamps(rect, context);
	if (stamps.empty()) return false;
	return graphFor(me.moveClass).sealedReach(rect, start, units_[size_t(target)].pos, reach, stamps, context.threshold);
}

bool Grid::pathFits(const PathResult& result, double limit) {
	if (result.path.empty()) return false;
	return result.blocks >= 0 && int64_t(result.blocks) * 8 <= roundEven(limit * 2.0 - 0.5);
}

MotionRecord Grid::motionRecord(Vec2 from, const std::vector<Vec2>& path, int cls) const {
	MotionRecord out;
	if (path.empty()) return out;
	CellPos current = cellOf(from);
	out.cells.push_back(current);
	for (const Vec2& p : path) {
		const CellPos goal = cellOf(p);
		const int dx = goal.x - current.x, dy = goal.y - current.y;
		const int length = std::max(std::abs(dx), std::abs(dy));
		for (int i = 1; i <= length; ++i) {
			const CellPos c{current.x + int(roundAway(double(dx) * i / length)), current.y + int(roundAway(double(dy) * i / length))};
			if (c != out.cells.back()) out.cells.push_back(c);
		}
		current = goal;
	}
	for (size_t i = 0; i + 1 < out.cells.size(); ++i)
		out.values.push_back(int(roundAway(stepFactor(centerOf(out.cells[i]), centerOf(out.cells[i + 1]), cls) * 512.0) & 65535));
	out.values.push_back(512);
	return out;
}

// ------------------------------------------------------------------- spline --
namespace {
int splineDirection(CellPos d) {
	for (int i = 1; i < 9; ++i)
		if (DirX[i] == d.x && DirY[i] == d.y) return i;
	return d.x == 0 && d.y == 0 ? 0 : -1;
}
int splineBend(int a, int b) {
	const int n = std::abs(a - b);
	return std::min(n, 8 - n);
}
Vec2 splineCoefficients(double a, double da, double b, double db, double length) {
	if (length <= 0.00000001) return {0, 0};
	const double f = ((b - a) - da * length) / length * 2.0;
	const double cubic = ((db - da) - f) / (length * length);
	const double quadratic = (f - cubic * length * length * 2.0) / length * 0.5;
	return {float(quadratic), float(cubic)};
}
}  // namespace

void Spline::buildCubicNodes(Vec2 to, const CellPos* cells, size_t cellCount, const int* values,
		size_t valueCount, double base) {
	controls_.push_back({start_, 0});
	const auto control = [&](float x, float y) { controls_.push_back({Vec2{x, y}, 0}); };
	int previous = 0;
	for (size_t i = 0; i < cellCount; ++i) {
		++controls_.back().n;
		if (i + 1 == cellCount) break;
		const int dir = splineDirection({cells[i + 1].x - cells[i].x, cells[i + 1].y - cells[i].y});
		const float cx = float(cells[i].x), cy = float(cells[i].y);
		if (dir == 2) control(cx, cy);
		else if (dir == 4) control(cx, cy + 1.0f);
		else if (dir == 6) control(cx + 1.0f, cy + 1.0f);
		else if (dir == 8) control(cx + 1.0f, cy);
		bool bent = previous != 0 && splineBend(previous, dir) >= 2;
		if (i + 2 < cellCount)
			bent = bent || splineBend(dir, splineDirection({cells[i + 2].x - cells[i + 1].x, cells[i + 2].y - cells[i + 1].y})) >= 2;
		if (bent) {
			if (dir == 1) control(cx + 0.5f, cy);
			else if (dir == 3) control(cx, cy + 0.5f);
			else if (dir == 5) control(cx + 0.5f, cy + 1.0f);
			else if (dir == 7) control(cx + 1.0f, cy + 0.5f);
		}
		previous = dir;
	}
	control(to.x / 0.5f, to.y / 0.5f);
	size_t vi = 0;
	const auto speedAt = [&]() { return double(vi < valueCount ? values[vi] : 512) * base / 512.0; };
	const auto cellAtNode = [&]() { return cells[std::min(vi, cellCount - 1)]; };
	for (size_t i = 0; i + 1 < controls_.size(); ++i) {
		const Vec2 a = controls_[i].p, b = controls_[i + 1].p;
		const float divisor = float(std::max(double(distanceV(a, b)), 0.00001));
		const Vec2 tangent{(b.x - a.x) / divisor, (b.y - a.y) / divisor};
		const int n = controls_[i].n;
		const double first = i == 0 ? -0.5 : 0.0, last = i + 2 == controls_.size() ? 0.5 : 0.0;
		if (n == 1 && first != 0.0 && last != 0.0) {
			const double v = speedAt();
			const CellPos cell = cellAtNode();
			nodes_.push_back({a, tangent, v, cell});
			nodes_.push_back({b, tangent, v, cell});
			++vi;
			continue;
		}
		for (int j = 0; j < n; ++j) {
			const double f = (double(j) + first + 0.5) / (double(n) + first - last);
			const double v = speedAt();
			nodes_.push_back({lerpV(a, b, float(f)), tangent, v, cellAtNode()});
			++vi;
		}
	}
}

void Spline::build(Vec2 from, Vec2 to, const CellPos* cells, size_t cellCount, const int* values, size_t valueCount,
		double base, double turn, double facing, bool centerLine) {
	controls_.clear();
	nodes_.clear();
	segments_.clear();
	start_ = {from.x / 0.5f, from.y / 0.5f};
	heading_ = facing;
	centerLine_ = centerLine;
	turnRate_ = turn;
	initialTurn_ = 0;
	duration_ = 0;
	turningTime_ = 0;
	if (cellCount == 0) return;
	if (centerLine_) {
		const auto add = [&](Vec2 point, size_t i) {
			if (!nodes_.empty() && sameV(point, nodes_.back().p)) return;
			const double v = double(i < valueCount ? values[i] : 512) * base / 512.0;
			nodes_.push_back({point, {}, v, cells[i], int(i)});
		};
		add(start_, 0);
		for (size_t i = 0; i < cellCount; ++i)
			add({float(cells[i].x) + 0.5f, float(cells[i].y) + 0.5f}, i);
		add(scaleV(to, 2.0f), cellCount - 1);
		for (size_t i = 0; i + 1 < nodes_.size(); ++i) {
			const Vec2 d{nodes_[i + 1].p.x - nodes_[i].p.x, nodes_[i + 1].p.y - nodes_[i].p.y};
			nodes_[i].d = scaleV(d, 1.0f / lengthV(d));
		}
		if (nodes_.size() > 1) nodes_.back().d = nodes_[nodes_.size() - 2].d;
	} else {
		buildCubicNodes(to, cells, cellCount, values, valueCount, base);
	}
	for (size_t i = 0; i + 1 < nodes_.size(); ++i) {
		Node& a = nodes_[i];
		const Node& b = nodes_[i + 1];
		const double delta = std::abs(wrapAngle(double(angleV(a.d)) - double(angleV(b.d)), -NavPi, NavPi));
		const double length = distanceV(a.p, b.p);
		if (delta > 0.0 && (turn <= 0.0 || length / std::max(a.v, 0.00000001) < delta / turn)) a.v = length * turn / delta;
	}
	if (nodes_.empty()) return;
	const Vec2 firstDirection = nodes_[0].d;
	const double diff = wrapAngle(double(angleV(firstDirection)) - facing, -NavPi, NavPi);
	if (std::cos(diff) > 0.9) {
		if (!centerLine_) nodes_[0].d = fromAngle(float(facing));
	}
	else if (firstDirection.x != 0 || firstDirection.y != 0) initialTurn_ = diff;
	turningTime_ = turnRate_ > 0.0 ? std::abs(initialTurn_) / turnRate_
		: (initialTurn_ != 0.0 ? std::numeric_limits<double>::infinity() : 0.0);
	duration_ = turningTime_;
	for (size_t i = 0; i + 1 < nodes_.size(); ++i) {
		const Node& a = nodes_[i];
		const Node& b = nodes_[i + 1];
		const double length = distanceV(a.p, b.p);
		const double interval = a.v > 0.0 ? length / a.v : std::numeric_limits<double>::infinity();
		Segment segment;
		segment.length = length;
		segment.interval = interval;
		if (!centerLine_) {
			segment.cx = splineCoefficients(a.p.x, a.d.x, b.p.x, b.d.x, length);
			segment.cy = splineCoefficients(a.p.y, a.d.y, b.p.y, b.d.y, length);
		}
		segments_.push_back(segment);
		duration_ += interval;
	}
}

double Spline::segmentEndAfter(double tick) const {
	double end = turningTime_;
	for (const Segment& segment : segments_) {
		if (end > tick + 0.0000001) return end;
		end += segment.interval;
	}
	return duration_;
}

SplineSample Spline::sample(double tick) const {
	SplineSample out;
	if (nodes_.empty()) {
		out.p = scaleV(start_, 0.5f);
		out.d = fromAngle(float(heading_));
		return out;
	}
	if (tick <= turningTime_) {
		const double sign = initialTurn_ > 0.0 ? 1.0 : (initialTurn_ < 0.0 ? -1.0 : 0.0);
		out.p = scaleV(start_, 0.5f);
		out.d = fromAngle(float(heading_ + sign * std::max(tick, 0.0) * turnRate_));
		out.cell = nodes_[0].cell;
		out.turning = true;
		out.active = true;
		return out;
	}
	double t = tick - turningTime_;
	for (size_t i = 0; i < segments_.size(); ++i) {
		const Segment& seg = segments_[i];
		if (t <= seg.interval) {
			const Node& a = nodes_[i];
			const Node& b = nodes_[i + 1];
			const double s = std::min(t * a.v, seg.length);
			const Vec2 p{float(((s * double(seg.cx.y) + double(seg.cx.x)) * s + double(a.d.x)) * s + double(a.p.x)),
				float(((s * double(seg.cy.y) + double(seg.cy.x)) * s + double(a.d.y)) * s + double(a.p.y))};
			out.d = {float((2.0 * double(seg.cx.x) + s * double(seg.cx.y) * 3.0) * s + double(a.d.x)),
				float((2.0 * double(seg.cy.x) + s * double(seg.cy.y) * 3.0) * s + double(a.d.y))};
			out.p = centerLine_ ? scaleV(lerpV(a.p, b.p, float(s / seg.length)), 0.5f) : scaleV(p, 0.5f);
			out.v = a.v;
			out.cell = b.cell;
			out.index = centerLine_ ? b.pathIndex : int(i + 1);
			out.active = true;
			return out;
		}
		t -= seg.interval;
	}
	const Node& last = nodes_.back();
	out.p = scaleV(last.p, 0.5f);
	out.d = last.d;
	out.cell = last.cell;
	out.index = centerLine_ ? last.pathIndex : int(nodes_.size()) - 1;
	return out;
}

// ------------------------------------------------------------------ blocked --
BlockDecision decideBlocked(const BlockInput& in) {
	BlockDecision out;
	if (in.freshLeaderOfBlocker) return out;
	if (in.waitingFor && in.waitingFor(in.self) == in.blocker) return out;
	const bool queue = in.hasAttackTarget && in.blockerSharesTarget &&
		in.distanceToTarget * in.distanceToTarget > 60.0 && !in.blockerSwinging;
	bool temporaryMoving = false;
	if (queue) {
		std::set<int> visited;
		int cursor = in.blocker;
		while (cursor >= 0 && !visited.count(cursor)) {
			visited.insert(cursor);
			cursor = in.waitingFor ? in.waitingFor(cursor) : -1;
			if (cursor == in.self) {
				out.cancelWaits = true;
				temporaryMoving = true;
				break;
			}
		}
		if (!temporaryMoving) {
			out.action = BlockDecision::Queue;
			return out;
		}
	}
	if (temporaryMoving || in.standing || in.speed > in.blockerSpeed || (in.headOn && in.uid > in.blockerUid)) {
		out.action = BlockDecision::Replan;
		out.hasMovingAt = temporaryMoving || !in.standing;
	}
	return out;
}

bool headOn(bool hasPath, Vec2 pathNext, Vec2 pos, bool blockerHasPath, Vec2 blockerNext, Vec2 blockerPos) {
	if (!hasPath || !blockerHasPath) return false;
	const Vec2 a = normalizedV(subV(pathNext, pos)), b = normalizedV(subV(blockerNext, blockerPos));
	return double(a.x * b.x + a.y * b.y) < -0.25;
}

bool GroupRetry::retry(double now, bool hasGroup, bool memberStillMoving) {
	if (!hasGroup || (armed && now >= until)) return false;
	if (!memberStillMoving) return false;
	if (!armed) {
		armed = true;
		until = now + 2.0;
	}
	nextAt = now + 0.2;
	return true;
}

// -------------------------------------------------------------------- mover --
void Mover::clear() {
	path.clear();
	lineWalk_ = false;
	recoveringTopology_ = false;
	motionCenterLine_ = false;
	active_ = false;
	planned_ = false;
	pathCurrent_ = false;
	publicFirst_ = -1;
	offset_ = 0;
	count_ = 0;
	tick_ = 0;
	moveSpeed = 0;
}
void Mover::remember(const PathResult& result, double limit, std::optional<int64_t> objectKey, std::vector<int> liftedCells) {
	const UnitRow& row = grid_->unit(unit_);
	planBlocks = result.blocks;
	plannedRecord_ = grid_->motionRecord(row.pos, result.path, row.moveClass);
	plannedPath_ = result.path;
	plannedFrom_ = row.pos;
	const bool recovery = recoveringTopology_ && objectKey == motionObjectKey_;
	plannedRevision_ = recovery ? motionRevision_ : grid_->topologyRevision_;
	plannedObjectKey_ = objectKey;
	plannedLiftedCells_ = recovery ? motionLiftedCells_ : std::move(liftedCells);
	planned_ = true;
	pathLimit = limit;
}
std::vector<int> liftNearby(Vec2 moverPos, Vec2 goal, bool moving, const std::vector<LiftCandidate>& others) {
	std::vector<int> out;
	const double gx = goal.x - moverPos.x, gy = goal.y - moverPos.y;
	const bool away = gx * gx + gy * gy > 16.0;
	for (const LiftCandidate& o : others) {
		if (o.handle < 0) continue;
		if (o.party) {
			if ((moving && o.moving) || o.followsMover) out.push_back(o.handle);
			continue;
		}
		const double dx = o.pos.x - goal.x, dy = o.pos.y - goal.y;
		if (away && dx * dx + dy * dy <= 16.0) out.push_back(o.handle);
	}
	return out;
}
PathResult Mover::plan(Vec2 to, int target, int flatOverride, double limit) {
	const UnitRow& row = grid_->unit(unit_);
	PathQuery query;
	query.from = row.pos;
	query.to = to;
	query.cls = row.moveClass;
	query.flat = flatOverride >= 0 ? flatOverride != 0 : (target >= 0 || flatCost);
	query.facing = facing;
	query.limit = limit;
	query.retry = !partyUnit || freshOrder;
	query.reachGoal = partyUnit && freshOrder;
	query.hasMovingAt = hasAvoidAt;
	query.movingAt = avoidAt;
	query.moverRadius = row.radius;
	query.lifted.push_back(unit_);
	if (target >= 0) query.lifted.push_back(target);
	query.lifted.insert(query.lifted.end(), liftOnce.begin(), liftOnce.end());
	liftOnce.clear();
	hasAvoidAt = false;
	freshOrder = false;
	PathResult result = grid_->findPath(query);
	incomplete = result.partial && !result.path.empty();
	remember(result, limit);
	return result;
}
PathResult Mover::planToObject(Vec2 to, int64_t objectKey, double limit) {
	const UnitRow& row = grid_->unit(unit_);
	PathQuery query;
	query.from = row.pos;
	query.to = to;
	query.cls = row.moveClass;
	query.facing = facing;
	query.limit = limit;
	query.retry = !partyUnit || freshOrder;
	query.reachGoal = partyUnit && freshOrder;
	query.hasMovingAt = hasAvoidAt;
	query.movingAt = avoidAt;
	query.moverRadius = row.radius;
	query.lifted.push_back(unit_);
	hasAvoidAt = false;
	freshOrder = false;
	std::vector<int> liftedCells;
	PathResult result = grid_->findObjectPath(query, objectKey, &liftedCells);
	incomplete = result.partial && !result.path.empty();
	remember(result, limit, objectKey, std::move(liftedCells));
	return result;
}
bool Mover::pathTo(Vec2 to, int target, int flatOverride, double limit) {
	// unit.gd _do_move: the stick's moves ("line") take the straight line when it can be walked as it is
	// (NavGrid.direct_line) and the walk is not replanning round a blocker, else the path search.
	if (line && target < 0 && !hasAvoidAt && grid_->directLine(unit_, to)) {
		clear();
		path = {to};
		lineWalk_ = true;
		freshOrder = false;  // as a plan clears them
		liftOnce.clear();
		return true;
	}
	lineWalk_ = false;
	path = plan(to, target, flatOverride, limit).path;
	return !path.empty();
}
Mover::Step Mover::stepLine(double ticks, const std::function<bool(Vec2)>& allowed) {
	// unit.gd _step_line_path: speed() * dt metres (_move_base * SPEED_SCALE * TICK a tick), the facing turned
	// toward the goal by _turn_to (turn a tick), each point checked against the village and the movement blockers.
	Step out;
	double budget = base * SpeedScale * TickSeconds * std::max(0.0, ticks);
	const double turnStep = turn * std::max(0.0, ticks);
	while (budget > 0.0 && !path.empty()) {
		const Vec2 pos = grid_->unit(unit_).pos, target = path.front();
		const double dx = double(target.x) - double(pos.x), dy = double(target.y) - double(pos.y);
		const double d = std::sqrt(dx * dx + dy * dy);
		if (d > 0.001) {
			const double diff = wrapAngle(std::atan2(dy, dx) - facing, -NavPi, NavPi);
			facing = std::abs(diff) <= turnStep ? std::atan2(dy, dx) : facing + (diff < 0 ? -turnStep : turnStep);
		}
		const Vec2 q = d <= budget ? target : Vec2{float(double(pos.x) + dx / d * budget), float(double(pos.y) + dy / d * budget)};
		if (allowed && !allowed(q)) {
			out.arrived = true;
			out.vetoed = true;
			moveSpeed = 0;
			return out;
		}
		const BlockHit hit = grid_->stepBlocker(unit_, q);
		if (hit) {
			out.blocked = true;
			out.blocker = hit;
			out.blockedAt = q;
			moveSpeed = 0;
			return out;
		}
		moving = true;
		grid_->setUnitMoving(unit_, true);
		grid_->setUnitPos(unit_, q);
		if (d <= budget) {
			budget -= d;
			path.erase(path.begin());
		} else {
			budget = 0.0;
		}
	}
	out.arrived = path.empty();
	moveSpeed = moving && !out.arrived ? base * SpeedScale : 0.0;
	if (out.arrived) lineWalk_ = false;
	return out;
}
void Mover::buildBatch(Vec2 from, double angle) {
	count_ = std::min(SplineBatch, int(cells_.size()) - offset_);
	tick_ = 0;
	if (count_ <= 0) {
		active_ = false;
		return;
	}
	const bool lastBatch = offset_ + count_ == int(cells_.size());
	const Vec2 end = lastBatch ? goal_ : centerOf(cells_[size_t(offset_ + count_ - 1)]);
	spline_.build(from, end, cells_.data() + offset_, size_t(count_), values_.data() + offset_, size_t(count_), motionBase_, motionTurn_, angle, motionCenterLine_);
	active_ = true;
}
bool Mover::ensureMotion() {
	if (path.empty()) {
		active_ = false;
		lineWalk_ = false;
		return false;
	}
	if (lineWalk_) return true;  // the straight line has no spline (unit.gd: `not order.line and _ensure_motion()`)
	if (!planned_ && (active_ || recoveringTopology_) && pathCurrent_ && motionBase_ == base && motionTurn_ == turn) {
		active_ = true;
		return true;
	}
	const UnitRow& row = grid_->unit(unit_);
	MotionRecord record;
	if (planned_ && plannedPath_.size() == path.size() && sameV(plannedFrom_, row.pos) &&
		std::equal(path.begin(), path.end(), plannedPath_.begin(), sameV)) {
		record = std::move(plannedRecord_);
		motionRevision_ = plannedRevision_;
		motionObjectKey_ = plannedObjectKey_;
		motionLiftedCells_ = std::move(plannedLiftedCells_);
		motionCenterLine_ = recoveringTopology_;
		currentLiftedClass_ = -1;
	} else {
		record = grid_->motionRecord(row.pos, path, row.moveClass);
		if (!pathCurrent_ || (!active_ && !recoveringTopology_)) {
			motionRevision_ = grid_->topologyRevision_;
			motionObjectKey_.reset();
			motionLiftedCells_.clear();
		}
	}
	planned_ = false;
	cells_ = std::move(record.cells);
	values_ = std::move(record.values);
	goal_ = path.back();
	pathCurrent_ = true;
	publicFirst_ = -1;
	offset_ = 0;
	motionBase_ = base;
	motionTurn_ = turn;
	buildBatch(row.pos, facing);
	return active_;
}
bool Mover::crossesNewClosure(Vec2 from, Vec2 to, int cls) {
	const uint64_t revision = grid_->topologyRevision_;
	if (revision == motionRevision_) return false;
	CellPos cell = cellOf(from);
	const CellPos end = cellOf(to);
	if (cell == end) return false;
	const auto& passability = grid_->layer(cls);
	const auto& closures = grid_->closureRevisions_[size_t(passability.cls)];
	const auto closed = [&](CellPos candidate) {
		if (!grid_->in(candidate)) return false;
		const int i = grid_->indexOf(candidate);
		if (!passability.land[size_t(i)]) return false;
		const auto entry = closures.find(i);
		bool newlyClosed = entry != closures.end() && entry->second > motionRevision_;
		if (!motionObjectKey_) return newlyClosed;

		// The target may already have closed this cell at plan time. If other
		// geometry changed nearby, verify the old lifted exception still exists.
		if (!newlyClosed && std::binary_search(motionLiftedCells_.begin(), motionLiftedCells_.end(), i)) {
			const auto edited = grid_->editedChunks_.find(grid_->indexOf(topologyChunkOrigin(candidate)));
			newlyClosed = edited != grid_->editedChunks_.end() && edited->second > motionRevision_;
		}
		if (!newlyClosed) return false;
		if (currentLiftedRevision_ != revision || currentLiftedClass_ != passability.cls) {
			currentLiftedCells_ = grid_->cellsOpenedByObjectLift(*motionObjectKey_, passability.cls);
			currentLiftedRevision_ = revision;
			currentLiftedClass_ = passability.cls;
		}
		return !std::binary_search(currentLiftedCells_.begin(), currentLiftedCells_.end(), i);
	};

	// Walk the actual XY segment. The spline's node cell can precede the
	// position, and a fast or batched step can pass through a whole cell.
	const double dx = double(to.x) - from.x, dy = double(to.y) - from.y;
	const int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
	const auto crossing = [](int coordinate, double start, double delta, int direction) {
		if (delta == 0) return std::numeric_limits<double>::infinity();
		const double boundary = (coordinate + (direction > 0 ? 1 : 0)) * CellMetres;
		return (boundary - start) / delta;
	};
	// A true centre-to-centre diagonal can round its two float coordinates
	// differently. Count that corner touch as simultaneous at float precision.
	const double cornerPrecision = motionCenterLine_ ? std::numeric_limits<float>::epsilon() *
		std::max({1.0, std::abs(double(from.x)), std::abs(double(from.y)), std::abs(double(to.x)), std::abs(double(to.y))}) : 0.0;
	const double span = std::max(std::abs(dx), std::abs(dy));
	while (cell != end) {
		const double infinity = std::numeric_limits<double>::infinity();
		const double tx = cell.x == end.x ? infinity : crossing(cell.x, from.x, dx, sx);
		const double ty = cell.y == end.y ? infinity : crossing(cell.y, from.y, dy, sy);
		if (std::min(tx, ty) >= 1.0) break;
		const bool corner = std::abs(tx - ty) * span <= cornerPrecision;
		if (corner || tx < ty) cell.x += sx;
		if (corner || ty < tx) cell.y += sy;
		if (closed(cell)) return true;
	}
	return cell != end && closed(end);
}
Mover::Step Mover::stepAlongPath(double ticks, const std::function<bool(Vec2)>& allowed) {
	// unit.gd _step_along_path: straight stick movement walks its line; ordinary commands the cell spline.
	if (walkingLine()) return stepLine(ticks, allowed);
	Step out;
	if (!ensureMotion()) {
		out.arrived = true;
		return out;
	}
	double left = std::max(0.0, ticks);
	SplineSample sampleNow;
	if (left <= 0.0) sampleNow = spline_.sample(tick_);
	while (left > 0.0) {
		const double remaining = std::max(0.0, spline_.duration() - tick_);
		double step = std::min(left, remaining);
		if (motionCenterLine_) step = std::min(step, spline_.segmentEndAfter(tick_) - tick_);
		const SplineSample next = spline_.sample(tick_ + step);
		const Vec2 q = next.p;
		if (allowed && !allowed(q)) {
			out.arrived = true;
			out.vetoed = true;
			return out;
		}
		const UnitRow& row = grid_->unit(unit_);
		if (distance2V(q, row.pos) > 0.00000001) {
			if (crossesNewClosure(row.pos, q, row.moveClass)) {
				out.topologyBlocked = true;
				out.topologyRetry = !recoveringTopology_ || topologyRetryRevision_ != grid_->topologyRevision_;
				recoveringTopology_ = true;
				topologyRetryRevision_ = grid_->topologyRevision_;
				active_ = false;
				out.blockedAt = q;
				moveSpeed = 0;
				return out;
			}
			const BlockHit hit = grid_->stepBlocker(unit_, q, next.cell);
			if (hit) {
				out.blocked = true;
				out.blocker = hit;
				out.blockedAt = q;
				moveSpeed = 0;
				return out;
			}
			moving = true;
			grid_->setUnitMoving(unit_, true);
			grid_->setUnitPos(unit_, q);
		}
		if (next.d.x != 0 || next.d.y != 0) facing = double(angleV(next.d));
		tick_ += step;
		left -= step;
		sampleNow = next;
		if (tick_ + 0.0000001 < spline_.duration()) {
			if (!motionCenterLine_) break;
			continue;
		}
		if (offset_ + count_ == int(cells_.size())) {
			path.clear();
			pathCurrent_ = false;
			active_ = false;
			recoveringTopology_ = false;
			moveSpeed = 0;
			break;
		}
		offset_ += count_ - 1;
		buildBatch(grid_->unit(unit_).pos, facing);
		if (left <= 0.0) sampleNow = spline_.sample(0.0);
	}
	if (active_) {
		const int first = offset_ + std::max(0, sampleNow.index - 1);
		if (first != publicFirst_) {
			path.clear();
			for (size_t i = size_t(first); i < cells_.size(); ++i) path.push_back(centerOf(cells_[i]));
			path.back() = goal_;
			publicFirst_ = first;
		}
		moveSpeed = double(lengthV(sampleNow.d)) * sampleNow.v * SpeedScale;
	}
	out.arrived = path.empty();
	return out;
}
SplineSample Mover::future(double ticks) const {
	if (walkingLine()) {
		// unit.gd future_pos / pos_ahead on a line: speed() * ticks * TICK metres toward the goal, not past it.
		const Vec2 pos = grid_->unit(unit_).pos, target = path.front();
		const double dx = double(target.x) - double(pos.x), dy = double(target.y) - double(pos.y);
		const double d = std::sqrt(dx * dx + dy * dy), ahead = std::min(d, base * SpeedScale * TickSeconds * std::max(0.0, ticks));
		SplineSample out;
		out.p = d > 0.0 ? Vec2{float(double(pos.x) + dx / d * ahead), float(double(pos.y) + dy / d * ahead)} : pos;
		out.d = fromAngle(float(facing));
		out.v = base;
		out.active = true;
		return out;
	}
	if (!active_) {
		SplineSample out;
		out.p = grid_->unit(unit_).pos;
		out.d = fromAngle(float(facing));
		return out;
	}
	double at = tick_ + ticks;
	int offset = offset_, count = count_;
	Spline local;
	const Spline* current = &spline_;
	while (offset + count < int(cells_.size()) && at > current->duration()) {
		at -= current->duration();
		const SplineSample end = current->sample(current->duration() + 0.000001);
		offset += count - 1;
		count = std::min(SplineBatch, int(cells_.size()) - offset);
		const bool lastBatch = offset + count == int(cells_.size());
		const Vec2 to = lastBatch ? goal_ : centerOf(cells_[size_t(offset + count - 1)]);
		Spline built;
		built.build(end.p, to, cells_.data() + offset, size_t(count), values_.data() + offset, size_t(count), motionBase_, motionTurn_, double(angleV(end.d)), motionCenterLine_);
		local = std::move(built);
		current = &local;
	}
	return current->sample(at);
}

}  // namespace nav
}  // namespace ei
