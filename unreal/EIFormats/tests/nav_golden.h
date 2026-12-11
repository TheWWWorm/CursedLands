#pragma once
// Replays unreal/godot/nav_oracle.gd's dump against EIFormats_nav.
// Shared by tests/nav_tests.cpp and tools/nav_probe.cpp. The goldens derive from
// original game data and stay outside Git.
#include "../EIFormats_nav.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace ei_nav_golden {
using namespace ei;

struct Report {
	std::map<std::string, std::pair<long long, long long>> tally;  // category: checks, failures
	std::vector<std::string> first;
	std::map<std::string, long long> coverage;  // what the comparison actually exercised
	void note(const std::string& category, bool ok, const std::string& detail = {}) {
		auto& row = tally[category];
		++row.first;
		if (!ok) {
			++row.second;
			if (first.size() < 40) first.push_back(category + ": " + detail);
		}
	}
	long long failures() const {
		long long total = 0;
		for (const auto& row : tally) total += row.second.second;
		return total;
	}
	long long checks() const {
		long long total = 0;
		for (const auto& row : tally) total += row.second.first;
		return total;
	}
};

struct Options {
	long maxRoutes = -1;  // route and spline rows replayed; -1 all
	bool sims = true, regions = true;
};

class Tokens {
public:
	explicit Tokens(const std::string& text) { split(text); }
	bool done() const { return at_ >= parts_.size(); }
	const std::string& word() { static const std::string none; return at_ < parts_.size() ? parts_[at_++] : none; }
	long long i() { return std::strtoll(word().c_str(), nullptr, 10); }
	float f32() {
		const uint32_t bits = uint32_t(i());
		float out;
		std::memcpy(&out, &bits, 4);
		return out;
	}
	double f64() {
		const long long bits = i();
		double out;
		std::memcpy(&out, &bits, 8);
		return out;
	}
	Vec2 v2() {
		const float x = f32();
		const float y = f32();
		return {x, y};
	}
private:
	void split(const std::string& text) {
		size_t start = 0;
		while (start < text.size()) {
			size_t end = text.find(' ', start);
			if (end == std::string::npos) end = text.size();
			if (end > start) parts_.push_back(text.substr(start, end - start));
			start = end + 1;
		}
	}
	std::vector<std::string> parts_;
	size_t at_ = 0;
};

inline bool sameBits(float a, float b) { return std::memcmp(&a, &b, 4) == 0; }
inline bool sameV2(Vec2 a, Vec2 b) { return sameBits(a.x, b.x) && sameBits(a.y, b.y); }
inline bool sameD(double a, double b) { return (std::isnan(a) && std::isnan(b)) || a == b; }
inline std::string text2(Vec2 v) { char b[64]; std::snprintf(b, sizeof b, "(%.9g,%.9g)", v.x, v.y); return b; }

inline std::vector<uint8_t> readChunk(std::ifstream& file) {
	int64_t size = 0;
	file.read(reinterpret_cast<char*>(&size), 8);
	std::vector<uint8_t> bytes(size_t(size > 0 ? size : 0));
	if (size > 0) file.read(reinterpret_cast<char*>(bytes.data()), size);
	return bytes;
}
template <class T> void compareArray(Report& report, const std::string& name, const std::vector<uint8_t>& bytes, const std::vector<T>& actual, int width) {
	const size_t count = bytes.size() / sizeof(T);
	if (count != actual.size()) {
		report.note(name, false, "size " + std::to_string(actual.size()) + " vs " + std::to_string(count));
		return;
	}
	const T* wanted = reinterpret_cast<const T*>(bytes.data());
	long long differences = 0;
	size_t where = 0;
	for (size_t i = 0; i < count; ++i)
		if (std::memcmp(&wanted[i], &actual[i], sizeof(T)) != 0) {
			if (!differences) where = i;
			++differences;
		}
	report.note(name, differences == 0, differences ? std::to_string(differences) + " cells differ, first (" + std::to_string(int(where) % width) + "," +
		std::to_string(int(where) / width) + ") godot " + std::to_string(double(wanted[where])) + " native " + std::to_string(double(actual[where])) : "");
}
// Closed cells keep a stale table entry in Godot by design.
inline void compareCost(Report& report, const std::string& name, const std::vector<uint8_t>& bytes, const nav::Layer& layer, int width) {
	const int* wanted = reinterpret_cast<const int*>(bytes.data());
	long long differences = 0;
	size_t where = 0;
	for (size_t i = 0; i < layer.cost.size(); ++i)
		if (!layer.land[i] && wanted[i] != layer.cost[i]) {
			if (!differences) where = i;
			++differences;
		}
	report.note(name, differences == 0, differences ? std::to_string(differences) + " open cells differ, first (" + std::to_string(int(where) % width) + "," +
		std::to_string(int(where) / width) + ") godot " + std::to_string(wanted[where]) + " native " + std::to_string(layer.cost[where]) : "");
}
inline void compareGridFile(Report& report, const std::string& path, nav::Grid& grid, const std::string& tag) {
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		report.note("grid", false, "missing " + path);
		return;
	}
	int32_t w = 0, h = 0;
	double alt = 0;
	file.read(reinterpret_cast<char*>(&w), 4);
	file.read(reinterpret_cast<char*>(&h), 4);
	file.read(reinterpret_cast<char*>(&alt), 8);
	report.note(tag + "size", w == grid.width() && h == grid.height() && alt == grid.altitude(), std::to_string(w) + "x" + std::to_string(h));
	compareArray<int>(report, tag + "heightSteps", readChunk(file), grid.heightSteps(), w);
	compareArray<float>(report, tag + "heightMetres", readChunk(file), grid.heightMetres(), w);
	compareArray<int>(report, tag + "groundCost", readChunk(file), grid.groundCost(), w);
	compareArray<float>(report, tag + "depth", readChunk(file), grid.depth(), w);
	compareArray<uint8_t>(report, tag + "steep", readChunk(file), grid.steep(), w);
	compareArray<uint8_t>(report, tag + "dryClosed", readChunk(file), grid.dryClosed(), w);
	compareArray<uint8_t>(report, tag + "special", readChunk(file), grid.special(), w);
	compareArray<uint8_t>(report, tag + "liquid", readChunk(file), grid.liquidType(), w);
	compareArray<int>(report, tag + "slope0", readChunk(file), grid.slopeTable(0), 2047);
	compareArray<int>(report, tag + "slope1", readChunk(file), grid.slopeTable(1), 2047);
	for (int cls = 0; cls < 8; ++cls) {
		const nav::Layer& layer = grid.layer(cls);
		const std::string name = tag + "class" + std::to_string(cls);
		compareArray<uint8_t>(report, name + ".raw", readChunk(file), layer.raw, w);
		compareArray<uint8_t>(report, name + ".land", readChunk(file), layer.land, w);
		compareCost(report, name + ".cost", readChunk(file), layer, w);
	}
}
inline void compareRegionFile(Report& report, const std::string& path, nav::Grid& grid) {
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		report.note("region", false, "missing " + path);
		return;
	}
	int32_t w = 0, h = 0;
	double alt = 0;
	file.read(reinterpret_cast<char*>(&w), 4);
	file.read(reinterpret_cast<char*>(&h), 4);
	file.read(reinterpret_cast<char*>(&alt), 8);
	compareArray<int>(report, "region.heightSteps", readChunk(file), grid.heightSteps(), w);
	compareArray<uint8_t>(report, "region.steep", readChunk(file), grid.steep(), w);
	for (int cls : {0, 3, 7}) {
		const nav::Layer& layer = grid.layer(cls);
		compareArray<uint8_t>(report, "region.raw", readChunk(file), layer.raw, w);
		compareArray<uint8_t>(report, "region.land", readChunk(file), layer.land, w);
		compareCost(report, "region.cost", readChunk(file), layer, w);
	}
}

inline nav::BlockInput decisionRow(int mask, std::vector<int>& waits) {
	nav::BlockInput in;
	in.self = 0;
	in.blocker = 1;
	in.freshLeaderOfBlocker = (mask & 1) != 0;
	waits = {(mask & 2) ? 1 : -1, (mask & 64) ? 0 : -1};
	in.hasAttackTarget = (mask & 4) != 0;
	in.blockerSharesTarget = (mask & 4) && (mask & 8);
	in.distanceToTarget = (mask & 16) ? 10.0 : 5.0;
	in.blockerSwinging = (mask & 32) != 0;
	in.standing = (mask & 128) != 0;
	in.speed = (mask & 256) ? 2.0 : 1.0;
	in.blockerSpeed = 1.0;
	in.headOn = nav::headOn(true, {11, 10}, {10, 10}, true, (mask & 512) ? Vec2{11, 10} : Vec2{13, 10}, {12, 10});
	in.uid = (mask & 1024) ? 20 : 10;
	in.blockerUid = 15;
	return in;
}

// A move order under the rules layer: what a motor does for GameUnit._do_move.
struct SimUnit {
	std::unique_ptr<nav::Mover> mover;
	int handle = -1;
	double runSpeed = 0, walkSpeed = 0;
	long long uid = 0;
	bool hasOrder = false, costStarted = false, orderRun = true, running = true;
	Vec2 to;
	double speed() const { return nav::moveBase(running ? runSpeed : walkSpeed, 1.0, 1.0) * nav::SpeedScale; }
};

inline void simTick(nav::Grid& grid, std::vector<SimUnit>& units, size_t i, std::vector<std::pair<int, bool>>& blocks) {
	SimUnit& unit = units[i];
	nav::Mover& mover = *unit.mover;
	blocks.clear();
	grid.setUnitMoving(unit.handle, false);
	mover.moving = false;
	mover.moveSpeed = 0;
	if (unit.hasOrder) {
		const Vec2 here = grid.unit(unit.handle).pos;
		if (!unit.costStarted) {
			mover.flatCost = grid.cellWet(here);
			unit.costStarted = true;
		}
		unit.running = unit.orderRun;
		mover.base = unit.speed() / nav::SpeedScale;
		mover.turn = nav::moveBase(unit.runSpeed, 1.0, 1.0) * nav::RotateSpeedMult;
		bool failed = false;
		if (mover.path.empty() && !mover.pathTo(unit.to)) failed = true;
		if (failed) {
			unit.hasOrder = false;
		} else {
			const nav::Mover::Step step = mover.stepAlongPath(1.0);
			if (step.blocked) {
				const SimUnit* other = nullptr;
				size_t otherIndex = 0;
				for (size_t k = 0; k < units.size(); ++k)
					if (units[k].handle == step.blocker.unit) {
						other = &units[k];
						otherIndex = k;
					}
				blocks.emplace_back(int(otherIndex), step.blocker.standing);
				nav::BlockInput in;
				in.self = int(i);
				in.blocker = int(otherIndex);
				in.standing = step.blocker.standing;
				in.speed = unit.speed();
				in.blockerSpeed = other ? other->speed() : 0;
				in.uid = unit.uid;
				in.blockerUid = other ? other->uid : 0;
				const bool hasPath = !mover.path.empty(), otherPath = other && !other->mover->path.empty();
				in.headOn = nav::headOn(hasPath, hasPath ? mover.path[0] : Vec2{}, grid.unit(unit.handle).pos,
					otherPath, otherPath ? other->mover->path[0] : Vec2{}, other ? grid.unit(other->handle).pos : Vec2{});
				in.waitingFor = [&units](int who) { return units[size_t(who)].mover->waitOn; };
				const nav::BlockDecision decision = nav::decideBlocked(in);
				if (decision.action == nav::BlockDecision::Replan) {
					const Vec2 goal = !mover.path.empty() ? mover.path.back() : unit.to;
					mover.hasAvoidAt = decision.hasMovingAt;
					mover.avoidAt = step.blockedAt;
					if (!mover.pathTo(goal, -1, -1, mover.pathLimit)) unit.hasOrder = false;
				}
			} else if (step.arrived) {
				unit.hasOrder = false;
			}
		}
	}
	grid.trackUnit(unit.handle);
}

// Compares one map. Returns false only when the inputs could not be read.
inline bool compareMap(const std::string& goldens, nav::Grid& grid, const std::vector<nav::ObjectSource>& objects, const std::string& map, const Options& options, Report& report) {
	const std::string directory = goldens + "/" + map;
	std::ifstream rows(directory + "/rows.txt");
	if (!rows) return false;
	compareGridFile(report, directory + "/grid.bin", grid, "grid.");
	std::map<long long, const nav::ObjectSource*> byKey;
	{
		int64_t next = -1;
		for (const nav::ObjectSource& source : objects) {
			int64_t key = int64_t(source.record.nid);
			if (key == 0 || byKey.count(key)) key = next--;
			byKey[key] = &source;
		}
	}
	std::vector<int> population;
	std::vector<SimUnit> sim;
	std::vector<std::pair<int, bool>> blocks;
	struct PopRow { Vec2 pos; float radius; bool moving, dead; int cls; };
	std::vector<PopRow> saved;
	long routesSeen = 0;
	long long regionObject = 0;
	std::string text;
	while (std::getline(rows, text)) {
		Tokens t(text);
		const std::string kind = t.word();
		if (kind == "meta") {
			continue;
		} else if (kind == "unit") {
			t.i();
			PopRow row;
			row.pos = t.v2();
			row.radius = t.f32();
			row.moving = t.i() != 0;
			row.dead = t.i() != 0;
			row.cls = int(t.i());
			saved.push_back(row);
			nav::UnitInit init;
			init.pos = row.pos;
			init.radius = row.radius;
			init.moveClass = row.cls;
			init.standingClass = row.cls;
			init.moving = row.moving;
			init.dead = row.dead;
			const int handle = grid.addUnit(init);
			grid.trackUnit(handle);
			population.push_back(handle);
		} else if (kind == "route") {
			const long long id = t.i();
			if (id < 100000 && options.maxRoutes >= 0 && routesSeen >= options.maxRoutes) continue;
			if (id < 100000) ++routesSeen;
			nav::PathQuery q;
			q.cls = int(t.i());
			q.flat = t.i() != 0;
			q.facing = t.f64();
			q.limit = t.f64();
			q.minRadius = t.f64();
			q.retry = t.i() != 0;
			q.hasMovingAt = t.i() != 0;
			q.movingAt = t.v2();
			q.moverRadius = t.f64();
			q.from = t.v2();
			q.to = t.v2();
			const long long liftedCount = t.i();
			for (long long k = 0; k < liftedCount; ++k) q.lifted.push_back(population[size_t(t.i())]);
			const long long pathCount = t.i();
			std::vector<Vec2> path;
			for (long long k = 0; k < pathCount; ++k) path.push_back(t.v2());
			const long long cellCount = t.i();
			std::vector<int32_t> cells;
			for (long long k = 0; k < cellCount; ++k) cells.push_back(int32_t(t.i()));
			const Vec2 end = t.v2();
			const long long blockCount = t.i(), turnCost = t.i();
			const long long recordCount = t.i();
			nav::MotionRecord record;
			for (long long k = 0; k < recordCount; ++k) {
				const int x = int(t.i());
				const int y = int(t.i());
				record.cells.push_back({x, y});
			}
			for (long long k = 0; k < recordCount; ++k) record.values.push_back(int(t.i()));
			const auto searchStarted = std::chrono::steady_clock::now();
			const nav::PathResult got = grid.findPath(q);
			report.coverage["route.microseconds"] += std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - searchStarted).count();
			const std::string tag = "route " + std::to_string(id);
			bool sameCells = got.cells == cells;
			report.note(id < 100000 ? "route.cells" : "region.route.cells", sameCells, tag + " " + text2(q.from) + "->" + text2(q.to) + " class " + std::to_string(q.cls) +
				" godot " + std::to_string(cells.size()) + " cells native " + std::to_string(got.cells.size()));
			bool samePath = got.path.size() == path.size();
			for (size_t k = 0; samePath && k < path.size(); ++k) samePath = sameV2(got.path[k], path[k]);
			report.note(id < 100000 ? "route.path" : "region.route.path", samePath, tag);
			if (!path.empty()) {
				report.note("route.end", sameV2(got.end, end), tag + " godot " + text2(end) + " native " + text2(got.end));
				report.note("route.blocks", got.blocks == blockCount, tag + " godot " + std::to_string(blockCount) + " native " + std::to_string(got.blocks));
				report.note("route.turnCost", got.turnCost == turnCost, tag + " godot " + std::to_string(turnCost) + " native " + std::to_string(got.turnCost));
			}
			++report.coverage[path.empty() ? "route.empty" : (blockCount > 0 ? "route.blockRoute" : "route.direct")];
			if (turnCost >= 0 && turnCost < nav::NoRoute) ++report.coverage["route.turnPass"];
			if (!path.empty() && !sameV2(end, nav::centerOf(grid.cellAt(cells.back())))) ++report.coverage["route.realEnd"];
			if (q.hasMovingAt) ++report.coverage["route.movingWindow"];
			if (q.flat) ++report.coverage["route.flat"];
			if (q.lifted.size() > 1) ++report.coverage["route.targetLifted"];
			const nav::MotionRecord motion = grid.motionRecord(q.from, path, q.cls);
			report.note("route.motionValues", motion.values == record.values && motion.cells.size() == record.cells.size(), tag);
		} else if (kind == "spline") {
			const long long id = t.i();
			if (options.maxRoutes >= 0 && routesSeen >= options.maxRoutes) continue;
			const double base = t.f64(), turn = t.f64(), facing = t.f64();
			const Vec2 from = t.v2(), to = t.v2();
			const long long count = t.i();
			const double duration = t.f64(), initialTurn = t.f64();
			std::vector<nav::CellPos> cells;
			std::vector<int> values;
			for (long long k = 0; k < count; ++k) {
				const int x = int(t.i());
				const int y = int(t.i());
				cells.push_back({x, y});
			}
			for (long long k = 0; k < count; ++k) values.push_back(int(t.i()));
			nav::Spline spline;
			spline.build(from, to, cells.data(), cells.size(), values.data(), values.size(), base, turn, facing);
			const std::string tag = "spline " + std::to_string(id);
			report.note("spline.duration", sameD(spline.duration(), duration), tag + " godot " + std::to_string(duration) + " native " + std::to_string(spline.duration()));
			report.note("spline.initialTurn", sameD(spline.initialTurn(), initialTurn), tag);
			const long long samples = t.i();
			for (long long k = 0; k < samples; ++k) {
				const double at = t.f64();
				const Vec2 p = t.v2(), d = t.v2();
				const double v = t.f64();
				const int cx = int(t.i()), cy = int(t.i()), index = int(t.i());
				const bool turning = t.i() != 0, active = t.i() != 0;
				const nav::SplineSample got = spline.sample(at);
				report.note("spline.position", sameV2(got.p, p), tag + " t " + std::to_string(at) + " godot " + text2(p) + " native " + text2(got.p));
				report.note("spline.tangent", sameV2(got.d, d), tag + " t " + std::to_string(at) + " godot " + text2(d) + " native " + text2(got.d));
				report.note("spline.speed", sameD(got.v, v), tag + " t " + std::to_string(at));
				report.note("spline.node", got.cell.x == cx && got.cell.y == cy && got.index == index && got.turning == turning && got.active == active, tag + " t " + std::to_string(at));
			}
		} else if (kind == "misc") {
			const int cls = int(t.i());
			const Vec2 p = t.v2(), q = t.v2();
			const double radius = t.f64();
			const nav::Placement placed = grid.placeUnit(p, q, cls, radius);
			const std::string tag = text2(p) + " class " + std::to_string(cls);
			report.note("misc.walkable", grid.walkable(p, cls) == (t.i() != 0), tag);
			report.note("misc.cellOpen", grid.cellOpen(p, cls) == (t.i() != 0), tag);
			report.note("misc.neighbourOpen", grid.cellOrNeighbourOpen(p, cls) == (t.i() != 0), tag);
			report.note("misc.wet", grid.cellWet(p) == (t.i() != 0), tag);
			{
				const long long want = t.i();
				report.note("misc.ground", grid.cellGround(p) == want, tag + " godot " + std::to_string(want) + " native " + std::to_string(grid.cellGround(p)));
			}
			{
				const double want = t.f64();
				report.note("misc.stepFactor", sameD(grid.stepFactor(p, q, cls), want), tag + " godot " + std::to_string(want) + " native " + std::to_string(grid.stepFactor(p, q, cls)));
			}
			{
				const Vec2 want = t.v2();
				const Vec2 got = grid.nearestWalkable(p, 6.0, cls);
				report.note("misc.nearestWalkable", sameV2(got, want), tag + " godot " + text2(want) + " native " + text2(got));
			}
			{
				const bool wantOk = t.i() != 0;
				const Vec2 want = t.v2();
				report.note("misc.placeUnit", placed.ok == wantOk && sameV2(placed.point, want), tag + " godot " + text2(want) + " native " + text2(placed.point));
			}
			report.note("misc.quantizedHeight", sameD(grid.quantizedCellHeight(p), t.f64()), tag);
			report.note("misc.slope", sameD(grid.cellSlope(p), t.f64()), tag);
			report.note("misc.height", sameD(grid.cellHeight(p), t.f64()), tag);
		} else if (kind == "line") {
			const int u = population[size_t(t.i())];
			const Vec2 b = t.v2();
			const std::string tag = "unit " + std::to_string(u) + " to " + text2(b);
			report.note("line.direct", grid.directLine(u, b) == (t.i() != 0), tag);
			report.note("line.directNoActors", grid.directLine(u, b, false) == (t.i() != 0), tag);
			const int target = population[size_t(t.i())];
			const double reach = t.f64();
			report.note("line.sealed", grid.targetIsSealed(u, target, reach) == (t.i() != 0), tag);
			const Vec2 q = t.v2();
			const long long steering = t.i();
			const int got = grid.steeringBlocker(u, q);
			report.note("line.steering", got == (steering < 0 ? -1 : population[size_t(steering)]), tag);
			const Vec2 want = t.v2();
			const Vec2 nearest = grid.nearestWalkableFor(u, grid.unit(u).pos, 6.0, grid.unit(u).moveClass);
			report.note("line.nearestFor", sameV2(nearest, want), tag);
		} else if (kind == "block") {
			const int u = population[size_t(t.i())];
			const Vec2 q = t.v2();
			const int nx = int(t.i()), ny = int(t.i());
			const long long blocker = t.i();
			const bool standing = t.i() != 0;
			const nav::BlockHit hit = grid.stepBlocker(u, q, nav::CellPos{nx, ny});
			const int want = blocker < 0 ? -1 : population[size_t(blocker)];
			++report.coverage[want >= 0 ? (standing ? "stepBlocker.standing" : "stepBlocker.moving") : "stepBlocker.free"];
			report.note("stepBlocker", hit.unit == want && (!hit || hit.standing == standing), "unit " + std::to_string(u) + " to " + text2(q) + " godot " + std::to_string(want) + " native " + std::to_string(hit.unit));
		} else if (kind == "decide") {
			const int mask = int(t.i());
			std::vector<int> waits;
			nav::BlockInput in = decisionRow(mask, waits);
			in.waitingFor = [&waits](int who) { return waits[size_t(who)]; };
			const nav::BlockDecision decision = nav::decideBlocked(in);
			if (decision.cancelWaits) waits = {-1, -1};
			if (decision.action == nav::BlockDecision::Queue) waits[0] = 1;
			const bool selfWaits = t.i() != 0, otherWaits = t.i() != 0, replan = t.i() != 0, movingAt = t.i() != 0;
			t.i();
			const bool same = (waits[0] == 1) == selfWaits && (waits[1] == 0) == otherWaits &&
				(decision.action == nav::BlockDecision::Replan) == replan && decision.hasMovingAt == movingAt;
			report.note("decideBlocked", same, "mask " + std::to_string(mask));
		} else if (kind == "simstart") {
			if (!options.sims) {
				// Replays are skipped: stop before the regions, which depend on them only through caches.
				break;
			}
			for (const int handle : population) grid.removeUnit(handle);
			for (SimUnit& unit : sim) grid.removeUnit(unit.handle);
			sim.clear();
		} else if (kind == "sim") {
			for (SimUnit& unit : sim) grid.removeUnit(unit.handle);
			sim.clear();
		} else if (kind == "simunit") {
			t.i();
			nav::UnitInit init;
			init.pos = t.v2();
			init.radius = t.f32();
			init.moveClass = int(t.i());
			init.standingClass = init.moveClass;
			const bool party = t.i() != 0;
			SimUnit unit;
			unit.handle = grid.addUnit(init);
			grid.trackUnit(unit.handle);
			unit.mover = std::make_unique<nav::Mover>(grid, unit.handle);
			unit.mover->partyUnit = party;
			unit.mover->facing = t.f64();
			unit.runSpeed = t.f64();
			unit.walkSpeed = t.f64();
			unit.uid = t.i();
			sim.push_back(std::move(unit));
		} else if (kind == "simorder") {
			t.i();
			SimUnit& unit = sim[size_t(t.i())];
			unit.to = t.v2();
			unit.orderRun = t.i() != 0;
			unit.hasOrder = true;
			unit.costStarted = false;
			unit.mover->path.clear();
			unit.mover->waitOn = -1;
		} else if (kind == "simtick") {
			const long long tick = t.i();
			const size_t i = size_t(t.i());
			simTick(grid, sim, i, blocks);
			const SimUnit& unit = sim[i];
			const Vec2 pos = t.v2();
			const double facing = t.f64();
			const bool moving = t.i() != 0;
			const long long pathSize = t.i();
			const bool hasOrder = t.i() != 0;
			const double moveSpeed = t.f64();
			const long long blockCount = t.i();
			const std::string tag = "tick " + std::to_string(tick) + " unit " + std::to_string(i);
			const Vec2 got = grid.unit(unit.handle).pos;
			report.note("sim.pos", sameV2(got, pos), tag + " godot " + text2(pos) + " native " + text2(got));
			report.note("sim.facing", sameD(unit.mover->facing, facing), tag + " godot " + std::to_string(facing) + " native " + std::to_string(unit.mover->facing));
			report.note("sim.moving", unit.mover->moving == moving, tag);
			report.note("sim.pathSize", int64_t(unit.mover->path.size()) == pathSize, tag + " godot " + std::to_string(pathSize) + " native " + std::to_string(unit.mover->path.size()));
			report.note("sim.hasOrder", unit.hasOrder == hasOrder, tag);
			report.note("sim.moveSpeed", sameD(unit.mover->moveSpeed, moveSpeed), tag + " godot " + std::to_string(moveSpeed) + " native " + std::to_string(unit.mover->moveSpeed));
			bool sameBlocks = blockCount == int64_t(blocks.size());
			for (long long k = 0; k < blockCount; ++k) {
				const long long who = t.i();
				const bool standing = t.i() != 0;
				if (sameBlocks && (blocks[size_t(k)].first != who || blocks[size_t(k)].second != standing)) sameBlocks = false;
			}
			report.note("sim.blocked", sameBlocks, tag);
			if (blockCount) ++report.coverage["sim.blocks"];
			if (moving) ++report.coverage["sim.movingTicks"];
			if (unit.mover->motionOffset() > 0) ++report.coverage["sim.laterBatchTicks"];
		} else if (kind == "regions") {
			for (SimUnit& unit : sim) grid.removeUnit(unit.handle);
			sim.clear();
			population.clear();
			for (const PopRow& row : saved) {
				nav::UnitInit init;
				init.pos = row.pos;
				init.radius = row.radius;
				init.moveClass = row.cls;
				init.standingClass = row.cls;
				init.moving = row.moving;
				init.dead = row.dead;
				const int handle = grid.addUnit(init);
				grid.trackUnit(handle);
				population.push_back(handle);
			}
			if (!options.regions) break;
			grid.prepareStaticNavigation();
		} else if (kind == "regionobject") {
			regionObject = t.i();
		} else if (kind == "regionunit") {
			nav::UnitInit init;
			init.pos = t.v2();
			init.radius = t.f32();
			const int handle = grid.addUnit(init);
			grid.trackUnit(handle);
			population.push_back(handle);
		} else if (kind == "objroute") {
			const long long key = t.i();
			nav::PathQuery q;
			q.lifted.push_back(population[size_t(t.i())]);
			q.from = t.v2();
			q.to = t.v2();
			q.facing = t.f64();
			q.moverRadius = t.f32();
			q.cls = int(t.i());
			q.retry = true;
			const long long pathCount = t.i();
			std::vector<Vec2> path;
			for (long long k = 0; k < pathCount; ++k) path.push_back(t.v2());
			const long long blockCount = t.i();
			const nav::PathResult got = grid.findObjectPath(q, key);
			bool samePath = got.path.size() == path.size();
			for (size_t k = 0; samePath && k < path.size(); ++k) samePath = sameV2(got.path[k], path[k]);
			report.note("region.objectRoute", samePath && (path.empty() || got.blocks == blockCount),
				"object " + std::to_string(key) + " godot " + std::to_string(path.size()) + " cells native " + std::to_string(got.path.size()));
		} else if (kind == "region") {
			const long long op = t.i();
			const std::string label = t.word();
			const long long key = t.i();
			(void)regionObject;
			const auto source = byKey.find(key);
			if (source == byKey.end()) {
				report.note("region.op", false, "unknown object " + std::to_string(key));
				continue;
			}
			const MobObject& record = source->second->record;
			if (label == "morph1") report.coverage["region.displacedUnits"] += (long long)(grid.setObjectMorph(key, 1.0f).size());
			else if (label == "morph0") report.coverage["region.displacedUnits"] += (long long)(grid.setObjectMorph(key, 0.0f).size());
			else if (label == "move") {
				grid.moveObject(key, {record.position.x + 3, record.position.y + 1, record.position.z + 2});
				// The recorded Godot move rebuilt this footprint from the authored complexion.
				// Game moves retain the switched shape; testNavRegions covers that rule (AUD-551213c).
				const auto displaced = grid.setObjectMorph(key, -1.0f);
				report.note("region.moveBystanders", displaced.empty(), "move " + std::to_string(key));
			}
			else if (label == "remove") grid.removeObject(key);
			else if (label == "add") grid.addObject(record, source->second->model);
			++report.coverage["region.ops"];
			report.note("region.radius", sameD(grid.objectRadius(key), t.f64()), label + " " + std::to_string(key));
			const long long count = t.i();
			bool samePositions = count == int64_t(population.size());
			for (long long k = 0; k < count; ++k) {
				const Vec2 want = t.v2();
				if (samePositions && !sameV2(grid.unit(population[size_t(k)]).pos, want)) samePositions = false;
			}
			report.note("region.relocated", samePositions, label + " " + std::to_string(key));
			compareRegionFile(report, directory + "/region-" + std::to_string(op) + ".bin", grid);
		}
	}
	if (options.regions && options.sims && options.maxRoutes < 0) compareGridFile(report, directory + "/grid-after.bin", grid, "after.");
	return true;
}

inline bool compareMapFromGame(const std::string& goldens, const GameData& game, const std::string& map, const Options& options, Report& report) {
	const auto archive = ResArchive::open(game.findFile("maps/" + map + ".mpr"));
	if (!archive) return false;
	const auto terrain = Terrain::load(*archive, map, false);
	if (!terrain) return false;
	const Bytes mobFile = game.readFile("maps/" + map + ".mob");
	const Mob mob = Mob::load(mobFile);
	const std::vector<nav::ObjectSource> objects = nav::mapObjects(mob, [&game](const std::string& templ) {
		return std::make_shared<const FigModel>(game.model(templ));
	}, &mobFile);
	nav::Grid grid;
	// The dump is Godot's, with its relocation bounds kept across edits (the port renews them: AUD-b50ee82).
	grid.keepRelocationBoundsAcrossEdits(true);
	// Godot closes all four neighbours of a steep cell to classes 5 and 6; the port follows game.exe (PAR-a549e05).
	grid.useOriginalSteepClosing(false);
	if (!grid.build(nav::cellSource(*terrain, game.tiledesc), objects)) return false;
	grid.buildLayers({0, 1, 2, 3, 4, 5, 6, 7});
	return compareMap(goldens, grid, objects, map, options, report);
}

}  // namespace ei_nav_golden
