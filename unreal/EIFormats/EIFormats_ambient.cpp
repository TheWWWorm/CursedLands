#include "EIFormats_ambient.h"

#include <algorithm>
#include <cmath>

namespace ei {
namespace ambient {
namespace {
float clamp01(float v) { return std::min(1.0f, std::max(0.0f, v)); }
float smooth(float e0, float e1, float x) {
	const float t = clamp01((x - e0) / (e1 - e0));
	return t * t * (3.0f - 2.0f * t);
}
float fract(float v) { return v - std::floor(v); }
std::pair<int, int> bucket(Vec2 p) { return {int(std::floor(p.x / Bucket)), int(std::floor(p.y / Bucket))}; }
Quat conjugate(const Quat& q) { return {q.w, -q.x, -q.y, -q.z}; }
// Godot AABB.intersects_segment: the slab test over t in [0, 1].
bool segmentHitsBox(const Vec3& a, const Vec3& b, const Vec3& lo, const Vec3& hi) {
	const float from[3] = {a.x, a.y, a.z}, to[3] = {b.x, b.y, b.z}, mn[3] = {lo.x, lo.y, lo.z}, mx[3] = {hi.x, hi.y, hi.z};
	float t0 = 0.0f, t1 = 1.0f;
	for (int i = 0; i < 3; ++i) {
		const float d = to[i] - from[i];
		if (std::fabs(d) < 1e-9f) {
			if (from[i] < mn[i] || from[i] > mx[i]) return false;
			continue;
		}
		float ta = (mn[i] - from[i]) / d, tb = (mx[i] - from[i]) / d;
		if (ta > tb) std::swap(ta, tb);
		t0 = std::max(t0, ta);
		t1 = std::min(t1, tb);
		if (t0 > t1) return false;
	}
	return true;
}
}  // namespace

std::string regionOf(const std::string& biome) {
	if (biome == "cave" || biome == "dead_city" || biome == "unknown") return biome;
	if (biome == "ingos") return "snow";
	if (biome == "suslanger") return "desert";
	if (biome == "gipat" || biome == "gipat2") return "outdoor";
	return "unknown";
}

std::string area(int type) {
	switch (type) {
	case 0: return "grass";
	case 1: case 2: case 4: case 7: case 15: return "bare";
	case 3: return "sand";
	case 5: case 11: return "dry";
	case 9: case 10: case 12: return "snow";
	case 6: return "water";
	case 13: return "lava";
	case 14: return "swamp";
	default: return "unknown";
	}
}

float random(uint32_t seed, int kx, int ky, int salt) {
	return wind::lattice(seed ^ (uint32_t(kx) * 0x85ebca77u) ^ (uint32_t(ky) * 0xc2b2ae3du), salt);
}

float particleSize(int kind) { return kind == Leaves ? 0.13f : (kind == BlownDust ? 0.09f : 0.055f); }

float nightAt(float hour) { return 1.0f - smooth(5.0f, 7.0f, hour) * (1.0f - smooth(18.0f, 20.0f, hour)); }

std::vector<int> particles(const std::string& context, const std::string& biome, const Habitat& hit, float night) {
	std::vector<int> out;
	if (!hit.valid || context == "unknown" || !hit.clear) return out;
	const std::string& cover = hit.area;
	if (cover == "lava") return {Embers};
	if (context == "cave") return {CaveDust};
	if (context == "dead_city") out.push_back(Motes);
	if (context == "outdoor" && (cover == "grass" || cover == "dry") && night < 0.75f) out.push_back(Pollen);
	if (hit.leafy && (context == "outdoor" || context == "dead_city") && cover != "snow" && cover != "water" && cover != "swamp") out.push_back(Leaves);
	if (context == "desert" && (cover == "sand" || cover == "bare" || cover == "dry")) out.push_back(BlownDust);
	if (cover == "snow" && context != "cave") out.push_back(SnowGlitter);
	if (biome == "gipat" && context == "outdoor" && night > 0.3f && (cover == "grass" || cover == "swamp")) out.push_back(Fireflies);
	return out;
}

bool broadleaf(const std::string& templateName) {
	const std::string t = lower(templateName);
	return t == "nafltr56" || t == "nafltr57" || t == "nafltr75" || t == "nafltr76";
}

void Scenery::addBox(const Vec3& position, const Quat& rotation, const Vec3& lo, const Vec3& hi) { addBox(nextKey_--,position,rotation,lo,hi); }

void Scenery::addBox(int64_t nid, const Vec3& position, const Quat& rotation, const Vec3& lo, const Vec3& hi) {
	const int index = freeBoxes_.empty() ? int(boxes_.size()) : freeBoxes_.back();
	if(freeBoxes_.empty()) boxes_.push_back({}); else freeBoxes_.pop_back();
	boxes_[size_t(index)] = {position,conjugate(rotation),lo,hi,{},{}};
	boxesByOwner_[nid].push_back(index);++boxCount_;
	// The box's footprint: its eight turned corners.
	float x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
	for (int c = 0; c < 8; ++c) {
		const Vec3 corner{c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z};
		const Vec3 w = rotate(rotation, corner);
		x0 = std::min(x0, w.x + position.x);
		x1 = std::max(x1, w.x + position.x);
		y0 = std::min(y0, w.y + position.y);
		y1 = std::max(y1, w.y + position.y);
	}
	const auto a = bucket({x0, y0}), b = bucket({x1, y1});
	for (int y = a.second; y <= b.second; ++y)
		for (int x = a.first; x <= b.first; ++x) boxBuckets_[{x, y}].push_back(index);
	boxes_[size_t(index)].first=a;boxes_[size_t(index)].last=b;
}

void Scenery::addTree(Vec2 point) { addTree(nextKey_--,point); }

void Scenery::addTree(int64_t nid,Vec2 point) {
	// One broadleaf marker per object; boxes may have many parts.
	if(treeByOwner_.count(nid)) return;
	treeByOwner_[nid]=point;++treeCount_;
	const auto a = bucket({point.x - LeafyRadius, point.y - LeafyRadius}), b = bucket({point.x + LeafyRadius, point.y + LeafyRadius});
	for (int y = a.second; y <= b.second; ++y)
		for (int x = a.first; x <= b.first; ++x) trees_[{x, y}].push_back({point,nid});
}

void Scenery::eraseObject(int64_t nid) {
 auto boxes=boxesByOwner_.find(nid);
 if(boxes!=boxesByOwner_.end()){
  for(int index:boxes->second){const auto& box=boxes_[size_t(index)];
   for(int y=box.first.second;y<=box.last.second;++y)for(int x=box.first.first;x<=box.last.first;++x){auto at=boxBuckets_.find({x,y});if(at==boxBuckets_.end())continue;auto& list=at->second;list.erase(std::remove(list.begin(),list.end(),index),list.end());if(list.empty())boxBuckets_.erase(at);}
   freeBoxes_.push_back(index);--boxCount_;
  }boxesByOwner_.erase(boxes);
 }
 const auto tree=treeByOwner_.find(nid);if(tree==treeByOwner_.end())return;const auto point=tree->second;
 const auto a=bucket({point.x-LeafyRadius,point.y-LeafyRadius}),b=bucket({point.x+LeafyRadius,point.y+LeafyRadius});
 for(int y=a.second;y<=b.second;++y)for(int x=a.first;x<=b.first;++x){auto at=trees_.find({x,y});if(at==trees_.end())continue;auto& list=at->second;list.erase(std::remove_if(list.begin(),list.end(),[nid](const Tree& value){return value.nid==nid;}),list.end());if(list.empty())trees_.erase(at);}
 treeByOwner_.erase(tree);--treeCount_;
}

bool Scenery::leafy(Vec2 p) const {
	const auto found = trees_.find(bucket(p));
	if (found == trees_.end()) return false;
	for (const Tree& t : found->second) {
		const float dx = t.point.x - p.x, dy = t.point.y - p.y;
		if (dx * dx + dy * dy < LeafyRadius * LeafyRadius) return true;
	}
	return false;
}

void Clearance::add(const Vec3& position, const Quat& inverse, const Vec3& lo, const Vec3& hi, float radius) {
	// The circle's extent along box axis i: radius x |row i of the turn, horizontal part| (inverse.basis rows).
	const Vec3 ax = rotate(inverse, {1.0f, 0.0f, 0.0f}), ay = rotate(inverse, {0.0f, 1.0f, 0.0f});
	const Vec3 pad{radius * std::hypot(ax.x, ay.x), radius * std::hypot(ax.y, ay.y), radius * std::hypot(ax.z, ay.z)};
	boxes_.push_back({position, inverse, {lo.x - pad.x, lo.y - pad.y, lo.z - pad.z}, {hi.x + pad.x, hi.y + pad.y, hi.z + pad.z}});
}

bool Clearance::clear(Vec2 p, float z0, float z1) const {
	for (const Box& box : boxes_) {
		const Vec3 from = rotate(box.inverse, {p.x - box.position.x, p.y - box.position.y, z0 - box.position.z});
		const Vec3 to = rotate(box.inverse, {p.x - box.position.x, p.y - box.position.y, z1 - box.position.z});
		if (segmentHitsBox(from, to, box.lo, box.hi)) return false;
	}
	return true;
}

Clearance Scenery::clearance(Vec2 lo, Vec2 hi, float radius) const {
	Clearance out;
	std::vector<int> seen;
	const auto a = bucket({lo.x - radius, lo.y - radius}), b = bucket({hi.x + radius, hi.y + radius});
	for (int y = a.second; y <= b.second; ++y)
		for (int x = a.first; x <= b.first; ++x) {
			const auto found = boxBuckets_.find({x, y});
			if (found == boxBuckets_.end()) continue;
			for (int index : found->second) {
				if (std::find(seen.begin(), seen.end(), index) != seen.end()) continue;
				seen.push_back(index);
				const Box& box = boxes_[size_t(index)];
				out.add(box.position, box.inverse, box.lo, box.hi, radius);
			}
		}
	return out;
}

bool Scenery::clearAt(Vec2 p, float height) const { return !blocks(p, height + 0.05f, height + 0.40f, 0.12f); }

bool Scenery::blocks(Vec2 p, float z0, float z1, float grow) const {
	// The grown box may sit in a neighbouring bucket only.
	std::vector<int> seen;
	const auto a = bucket({p.x - grow, p.y - grow}), b = bucket({p.x + grow, p.y + grow});
	for (int y = a.second; y <= b.second; ++y) {
		for (int x = a.first; x <= b.first; ++x) {
			const auto found = boxBuckets_.find({x, y});
			if (found == boxBuckets_.end()) continue;
			for (int index : found->second) {
				if (std::find(seen.begin(), seen.end(), index) != seen.end()) continue;
				seen.push_back(index);
				const Box& box = boxes_[size_t(index)];
				const Vec3 from = rotate(box.inverse, {p.x - box.position.x, p.y - box.position.y, z0 - box.position.z});
				const Vec3 to = rotate(box.inverse, {p.x - box.position.x, p.y - box.position.y, z1 - box.position.z});
				const Vec3 lo{box.lo.x - grow, box.lo.y - grow, box.lo.z - grow}, hi{box.hi.x + grow, box.hi.y + grow, box.hi.z + grow};
				if (segmentHitsBox(from, to, lo, hi)) return true;
			}
		}
	}
	return false;
}

Habitat habitat(const GroundAt& ground, const LiquidAt& liquid, const FloorAt& floor, const Scenery* scenery, Vec2 p) {
	Habitat h;
	const Ground g = ground(p);
	if (!g.valid) return h;
	if (floor && floor(p) > g.height + 0.10f) return h;  // no creatures / dust under floors
	h.valid = true;
	h.height = g.height;
	h.type = g.type;
	h.normal = g.normal;
	const Liquid w = liquid ? liquid(p) : Liquid();
	if (w.valid && w.height > g.height + 0.06f) {
		h.height = w.height;
		h.type = w.type;
		h.wet = true;
	}
	h.area = area(h.type);
	h.leafy = scenery && scenery->leafy(p);
	h.clear = !scenery || scenery->clearAt(p, h.height);
	return h;
}

std::vector<Record> cellRecords(uint32_t seed, const std::string& context, const std::string& biome, const HabitatAt& habitatAt, int kx, int ky) {
	std::vector<Record> out;
	for (int lane = 0; lane < Lanes; ++lane) {
		const Vec2 p{(float(kx) + random(seed, kx, ky, 100 + lane * 5)) * Spacing, (float(ky) + random(seed, kx, ky, 101 + lane * 5)) * Spacing};
		const Habitat hit = habitatAt(p);
		std::vector<int> kinds = particles(context, biome, hit, 0.0f);
		for (int k : particles(context, biome, hit, 1.0f))
			if (std::find(kinds.begin(), kinds.end(), k) == kinds.end()) kinds.push_back(k);
		if (kinds.empty()) continue;
		Record r;
		r.kx = kx;
		r.ky = ky;
		r.lane = lane;
		r.seed = random(seed, kx, ky, 102 + lane * 5);
		r.kind = kinds[size_t(std::min(int(r.seed * float(kinds.size())), int(kinds.size()) - 1))];
		r.point = {p.x, p.y, hit.height};
		r.size = particleSize(r.kind);
		out.push_back(r);
	}
	return out;
}

void Admission::invalidate(Vec2 low,Vec2 high){
 const int x0=int(std::floor(low.x/Spacing)),x1=int(std::floor(high.x/Spacing));
 const int y0=int(std::floor(low.y/Spacing)),y1=int(std::floor(high.y/Spacing));
 for(auto it=cells_.begin();it!=cells_.end();)if(it->first.first>=x0 && it->first.first<=x1 && it->first.second>=y0 && it->first.second<=y1){it=cells_.erase(it);dirty_=true;}else ++it;
}

bool Admission::rebuild(Vec2 centre, uint32_t seed, const std::string& context, const std::string& biome, const HabitatAt& habitatAt, bool force) {
	const int cx = int(std::floor(centre.x / Spacing)), cy = int(std::floor(centre.y / Spacing));
	if (cx == cx_ && cy == cy_ && !force && !dirty_) return false;
	dirty_=false;
	if (force) cells_.clear();
	cx_ = cx;
	cy_ = cy;
	records_.clear();
	for (auto it = cells_.begin(); it != cells_.end();) {
		if (std::abs(it->first.first - cx) > Reach || std::abs(it->first.second - cy) > Reach)
			it = cells_.erase(it);
		else
			++it;
	}
	const float mx = (float(cx) + 0.5f) * Spacing, my = (float(cy) + 0.5f) * Spacing;
	for (int y = cy - Reach; y <= cy + Reach && records_.size() < size_t(MaxParticles); ++y) {
		for (int x = cx - Reach; x <= cx + Reach && records_.size() < size_t(MaxParticles); ++x) {
			auto found = cells_.find({x, y});
			if (found == cells_.end()) {
				found = cells_.emplace(std::make_pair(x, y), cellRecords(seed, context, biome, habitatAt, x, y)).first;
				++cellsBuilt;
			}
			for (const Record& r : found->second) {
				const float dx = r.point.x - mx, dy = r.point.y - my;
				if (std::sqrt(dx * dx + dy * dy) > Range) continue;  // the outermost corners have faded
				records_.push_back(r);
				if (records_.size() >= size_t(MaxParticles)) break;
			}
		}
	}
	return true;
}

Pose pose(const Record& r, float seconds, Vec2 windDir, float windAmplitude, Vec2 focus, float night, float rain, float snow,
	const std::vector<std::array<float, 4>>& threats) {
	const int kind = r.kind;
	const float period = kind == Pollen ? 60.0f : (kind == Leaves ? 12.0f : (kind == Embers ? 4.0f : 18.0f));
	const float phase = fract(seconds / period + r.seed);
	const float wave = seconds * 0.7f + r.seed * 31.0f;
	const float wander = kind == Pollen ? 0.0f : 0.22f;
	// Godot (x, z) = EI (x, -y).
	float ox = std::sin(wave) * wander, oy = -std::cos(wave * 0.8f) * wander;
	float height = 0.3f + phase * 2.0f;
	if (kind == Leaves) height = 0.15f + (1.0f - phase) * 3.0f;
	if (kind == Embers) height = 0.10f + phase * 2.5f;
	if (kind == BlownDust) height = 0.15f + phase * 0.75f;
	if (kind == SnowGlitter) height = 0.3f + (1.0f - phase) * 2.0f;
	if (kind == Fireflies) height = 0.8f + std::sin(wave * 0.4f) * 0.35f;
	if (kind != Fireflies && kind != CaveDust) {
		ox += windDir.x * windAmplitude * (phase - 0.5f) * 1.2f;
		oy += windDir.y * windAmplitude * (phase - 0.5f) * 1.2f;
	}
	Pose out;
	out.point = {r.point.x + ox, r.point.y + oy, r.point.z + height};
	float presence = smooth(0.0f, 0.12f, phase) * (1.0f - smooth(0.82f, 1.0f, phase));
	const float fx = out.point.x - focus.x, fy = out.point.y - focus.y;
	presence *= 1.0f - smooth(18.0f, 24.0f, std::sqrt(fx * fx + fy * fy));
	if (kind == Pollen) presence *= (1.0f - 0.8f * night) * (1.0f - 0.95f * rain) * (1.0f - snow);
	if (kind == Leaves) presence *= (1.0f - 0.4f * rain) * (1.0f - 0.8f * snow);
	if (kind == BlownDust) presence *= (1.0f - 0.97f * rain) * (1.0f - 0.7f * snow);
	if (kind == SnowGlitter) presence *= (1.0f - 0.9f * rain) * (1.0f - 0.9f * snow);
	if (kind == Fireflies) {
		const float s = std::sin(wave * 1.3f);
		presence *= night * (1.0f - rain) * (1.0f - snow) * (0.45f + 0.55f * s * s);
	}
	for (size_t i = 0; i < threats.size() && i < size_t(MaxThreats); ++i) {
		const auto& t = threats[i];
		const float dx = out.point.x - t[0], dy = out.point.y - t[1], dz = out.point.z - t[2];
		presence *= smooth(t[3], t[3] + 1.5f, std::sqrt(dx * dx + dy * dy + dz * dz));
	}
	out.presence = presence;
	return out;
}

const Spec* spec(const std::string& kind) {
	static const std::map<std::string, Spec> specs = {
		{"rat", {"unanwira", "rat00", 0.23f}}, {"snowmouse", {"unanwira", "rat00", 0.16f}},
		{"spider", {"unmosp", "spider00", 0.19f}}, {"frog", {"unmoto", "toad00", 0.16f}},
		{"bird", {"unmobi", "bird00", 0.22f}}};
	const auto found = specs.find(kind);
	return found == specs.end() ? nullptr : &found->second;
}

Vec2 anchor(uint32_t seed, int kx, int ky) {
	return {float(kx) * LifeCell + 4.0f + 24.0f * random(seed, kx, ky, 1), float(ky) * LifeCell + 4.0f + 24.0f * random(seed, kx, ky, 2)};
}

bool shore(const HabitatAt& open, Vec2 p, float height) {
	for (int i = 0; i < 8; ++i) {
		const float a = float(i) * 6.2831853071795864f / 8.0f;
		const Habitat hit = open({p.x + std::cos(a) * 2.0f, p.y + std::sin(a) * 2.0f});
		if (hit.valid && hit.wet && (hit.type == 6 || hit.type == 14) && std::fabs(hit.height - height) < 0.8f) return true;
	}
	return false;
}

std::string species(const std::string& region, const Habitat& hit, float roll, const std::function<bool()>& shoreHere) {
	if (!hit.valid || hit.wet || !hit.clear || std::fabs(hit.normal.z) < 0.94f) return "";
	const std::string& cover = hit.area;
	if (region == "cave" && cover == "bare") return roll < 0.60f ? "rat" : "spider";
	if (region == "dead_city" && cover == "bare") return "spider";
	if (region == "snow" && cover == "snow") return "snowmouse";
	if (region == "outdoor" && (cover == "grass" || cover == "bare") && shoreHere()) return "frog";
	return "";
}

bool inView(float forward, float right, float up, float tanX, float tanY, float radius) {
	if (forward < -radius) return false;
	// A side plane's distance to the point: (|lateral| - forward * tan) * cos = (...) / sqrt(1 + tan^2).
	return std::fabs(right) - forward * tanX <= radius * std::sqrt(1.0f + tanX * tanX)
		&& std::fabs(up) - forward * tanY <= radius * std::sqrt(1.0f + tanY * tanY);
}

float threatRadius(bool action, bool moving, bool sneaking, bool running) {
	if (action) return 9.0f;
	if (moving) return sneaking ? 1.8f : (running ? 5.5f : 3.5f);
	return 1.4f;
}

Vec2 threatAt(const std::vector<Threat>& threats, Vec2 p, float margin, float height) {
	float closest = INFINITY;
	Vec2 away{0, 0};
	for (const Threat& t : threats) {
		if (std::isfinite(height) && std::fabs(t.height - height) > 3.0f) continue;
		const float dx = p.x - t.p.x, dy = p.y - t.p.y, d = std::sqrt(dx * dx + dy * dy);
		if (d < t.radius + margin && d < closest) {
			closest = d;
			away = d > 0.001f ? Vec2{dx / d, dy / d} : Vec2{1, 0};
		}
	}
	return away;
}

void Life::clear() {
	residents_.clear();
	flock_.clear();
	cooldowns_.clear();
	unavailable_.clear();
	clock_ = -INFINITY;
	nextAdmission_ = 0;
	flockKey_ = {0x7fffffff, 0x7fffffff};
}

std::vector<const Resident*> Life::all() const {
	std::vector<const Resident*> out;
	for (const auto& [key, r] : residents_) out.push_back(&r);
	for (const Resident& r : flock_) out.push_back(&r);
	return out;
}

void Life::rest(int kx, int ky) {
	const std::pair<int, int> key{kx, ky};
	if (cooldowns_.size() >= size_t(MaxCooldowns) && !cooldowns_.count(key)) {
		auto oldest = cooldowns_.begin();
		for (auto it = cooldowns_.begin(); it != cooldowns_.end(); ++it)
			if (it->second < oldest->second) oldest = it;
		cooldowns_.erase(oldest);
	}
	cooldowns_[key] = clock_ + Cooldown;
}

bool Life::move(const World& w, Resident& r, float dt, const std::vector<Threat>& threats) {
	const bool bird = r.kind == "bird";
	const Ground standing = w.ground(r.p);
	const Vec2 away = threatAt(threats, r.p, bird ? 2.0f : 0.0f, standing.valid ? standing.height : INFINITY);
	if ((away.x != 0 || away.y != 0) && r.flee.x == 0 && r.flee.y == 0) {
		r.flee = away;
		r.left = FleeSeconds;
		++fled;
	}
	const bool fleeing = r.flee.x != 0 || r.flee.y != 0;
	Vec2 next = r.p;
	if (fleeing) {
		r.left -= dt;
		if (r.left <= 0.0f) return false;
		const float speed = bird ? 4.0f : 1.6f;
		next = {next.x + r.flee.x * dt * speed, next.y + r.flee.y * dt * speed};
	} else {
		const float phase = float(clock_) * (bird ? 0.55f : 0.23f) + r.phase;
		const float reach = bird ? 2.0f : 0.45f;
		next = {r.home.x + std::sin(phase) * reach, r.home.y + std::cos(bird ? phase : phase * 0.93f) * reach};
	}
	Habitat hit = w.habitat(next);
	if (!hit.valid || (!bird && (hit.wet || !hit.clear || std::fabs(hit.normal.z) < 0.94f))) {
		if (fleeing) return false;
		next = r.p;
		hit = w.habitat(r.p);
		if (!hit.valid) return false;
	}
	float height = hit.height;
	if (!bird && standing.valid && std::fabs(height - standing.height) > 0.20f) return false;
	if (bird) {
		const Ground home = w.ground(r.home);
		if (!home.valid) return false;
		height = home.height + 2.0f + std::sin(float(clock_) * 0.8f + r.phase) * 0.25f;
		if (fleeing) height += (FleeSeconds - r.left) * 0.7f;
		if (height < hit.height + 0.4f || !w.clearAt(next, height)) return false;
	} else {
		const Ground drawn = w.ground(next);
		if (!drawn.valid) return false;
		height = drawn.height;
		if (!w.clearAt(next, height)) return false;
	}
	const Vec2 d{next.x - r.p.x, next.y - r.p.y};
	const float len = std::sqrt(d.x * d.x + d.y * d.y);
	if (len * len > 0.000001f) r.heading = {d.x / len, d.y / len};
	r.point = {next.x, next.y, height};
	r.p = next;
	r.fleeing = fleeing;
	r.moving = fleeing || len > 0.002f;
	return true;
}

bool Life::make(const World& w, const std::string& kind, Vec2 p, int kx, int ky, int lane, uint32_t seed, const std::vector<Threat>& threats, Resident& out) {
	if (unavailable_.count(kind)) return false;
	if (w.available && !w.available(kind)) {
		unavailable_[kind] = true;
		return false;
	}
	out = Resident();
	out.kind = kind;
	out.kx = kx;
	out.ky = ky;
	out.lane = lane;
	out.home = out.p = p;
	out.phase = random(seed, kx, ky, 20) * 6.2831853071795864f + float(lane) * 6.2831853071795864f / float(MaxBirds);
	out.heading = {0, 1};
	if (!move(w, out, 0.0f, threats)) {
		rest(kx, ky);
		return false;
	}
	out.id = nextId_++;
	++created;
	return true;
}

void Life::admit(const World& w, Vec2 centre, float night, uint32_t seed, const std::string& region, const std::vector<Threat>& threats) {
	for (auto it = cooldowns_.begin(); it != cooldowns_.end();) {
		if (it->second <= clock_)
			it = cooldowns_.erase(it);
		else
			++it;
	}
	const int ox = int(std::floor(centre.x / LifeCell)), oy = int(std::floor(centre.y / LifeCell));
	const Ground view = w.ground(centre);
	struct Candidate {
		int kx, ky;
		Vec2 p;
		float d2;
	};
	std::vector<Candidate> candidates;
	for (int y = oy - 1; y <= oy + 1; ++y) {
		for (int x = ox - 1; x <= ox + 1; ++x) {
			const Vec2 p = anchor(seed, x, y);
			const float dx = p.x - centre.x, dy = p.y - centre.y;
			if (std::sqrt(dx * dx + dy * dy) > LifeRange - 8.0f || cooldowns_.count({x, y})) continue;
			candidates.push_back({x, y, p, dx * dx + dy * dy});
		}
	}
	std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.d2 < b.d2; });
	for (const Candidate& c : candidates) {
		if (residents_.count({c.kx, c.ky})) continue;
		const Habitat hit = w.habitat(c.p);
		if (!hit.valid) continue;
		const Vec2 t = threatAt(threats, c.p, 3.0f, hit.height);
		if (t.x != 0 || t.y != 0) continue;
		// Cave rim plateaus and deep pits can be near the view on another floor.
		if (view.valid && std::fabs(hit.height - view.height) > 4.0f) continue;
		const std::string kind = species(region, hit, random(seed, c.kx, c.ky, 3), [&] { return shore(w.open, c.p, hit.height); });
		Resident r;
		if (!kind.empty() && residents_.size() < size_t(MaxGround) && make(w, kind, c.p, c.kx, c.ky, 0, seed, threats, r)) residents_[{c.kx, c.ky}] = r;
		if (flock_.empty() && region == "outdoor" && night < 0.25f && !hit.wet && hit.clear && (hit.area == "grass" || hit.area == "dry" || hit.area == "bare")) {
			for (int i = 0; i < MaxBirds; ++i) {
				Resident b;
				if (make(w, "bird", c.p, c.kx, c.ky, i, seed, threats, b)) flock_.push_back(b);
			}
			flockKey_ = {c.kx, c.ky};
		}
	}
}

void Life::step(const World& w, Vec2 centre, double seconds, float night, uint32_t seed, const std::string& region, const std::vector<Threat>& threats, bool wildlife) {
	if (!wildlife || !std::isfinite(seconds) || seconds == clock_) return;
	// Loads, clock corrections and long stalls get fresh residents.
	if (std::isfinite(clock_) && (seconds < clock_ || seconds - clock_ > 0.5)) {
		removed += int(residents_.size() + flock_.size());
		clear();
	}
	const float dt = std::isfinite(clock_) ? float(std::min(std::max(seconds - clock_, 0.0), 0.10)) : 0.0f;
	clock_ = seconds;
	if (night > 0.75f) {
		for (Resident& b : flock_) {
			if (b.flee.x == 0 && b.flee.y == 0) {
				b.flee = {std::cos(b.phase), std::sin(b.phase)};
				b.left = FleeSeconds;
			}
		}
	}
	for (auto it = residents_.begin(); it != residents_.end();) {
		Resident& r = it->second;
		const float dx = r.p.x - centre.x, dy = r.p.y - centre.y;
		if (std::sqrt(dx * dx + dy * dy) > LifeRange || !move(w, r, dt, threats)) {
			rest(it->first.first, it->first.second);
			it = residents_.erase(it);
			++removed;
		} else {
			++it;
		}
	}
	bool drop = false;
	for (Resident& b : flock_) {
		const float dx = b.p.x - centre.x, dy = b.p.y - centre.y;
		if (std::sqrt(dx * dx + dy * dy) > LifeRange || !move(w, b, dt, threats)) drop = true;
	}
	if (drop) {
		removed += int(flock_.size());
		flock_.clear();
		rest(flockKey_.first, flockKey_.second);
	}
	if (seconds >= nextAdmission_) {
		admit(w, centre, night, seed, region, threats);
		nextAdmission_ = seconds + AdmitEvery;
	}
}

Vec3 QuestBird::startPoint(Vec3 hero, float standZ, const RayClear& clear, const Random& random) {
	float up = 30.0f, r = 50.0f;
	const float z0 = std::max(hero.z, standZ);
	Vec3 q = hero;
	for (int i = 0; i < 200; ++i) {
		r = std::max(r, 4.0f);
		const float a = (random ? random() : 0.0f) * 6.2831855f;
		q = {std::cos(a) * r + hero.x, std::sin(a) * r + hero.y, hero.z + up};
		if (!clear || clear({hero.x, hero.y, z0 + 1.5f}, q)) return q;
		up += 3.0f;
		r -= 5.0f;
	}
	return q;
}

void QuestBird::visit(Vec3 hero, float standZ, double ticks, const RayClear& clear, const Random& random) {
	p_ = startPoint(hero, standZ, clear, random);
	timer_ = 200.0f;
	phase_ = 0;
	last_ = ticks;
	flying_ = true;
}

bool QuestBird::update(double ticks, Vec3 hero, float standZ, const GroundAt& ground, const RayClear& clear, const Random& random, Vec3& step, float& dt) {
	step = {};
	dt = 0.0f;
	if (!flying_) return false;
	const float t = float(ticks);
	const float d = float(std::clamp(ticks - last_, 0.0, 5.0));
	last_ = ticks;
	timer_ -= d;
	dt = d;
	Vec3 to;
	switch (phase_) {
	case 0: {
		if (timer_ < 0.0f) {
			phase_ = 2;
			timer_ = 150.0f;
			exit_ = startPoint(hero, standZ, clear, random);
		}
		const Vec3 dv{hero.x - p_.x, hero.y - p_.y, hero.z - p_.z};
		if (dv.x * dv.x + dv.y * dv.y < 25.0f) {
			phase_ = 1;
			timer_ = 100.0f;
			height_ = 30.0f;
			angle_ = std::atan2(-dv.x, dv.y) - t * 0.2f - 1.5f;
		}
		Vec2 side{dv.y, -dv.x};
		const float l = std::hypot(side.x, side.y);
		side = l > 0.0f ? Vec2{side.x / l * 1.5f, side.y / l * 1.5f} : Vec2{0.0f, 0.0f};
		to = {hero.x + side.x, hero.y + side.y, hero.z + 3.2f};
		break;
	}
	case 1: {
		const float a = t * 0.2f + angle_;
		if (timer_ < 0.0f) {
			const float b = 1.5707964f + a;
			const Vec3 q{std::cos(b) * 50.0f + p_.x, std::sin(b) * 50.0f + p_.y, p_.z + height_};
			if (!clear || clear(p_, q)) {
				phase_ = 2;
				timer_ = 150.0f;
				exit_ = q;
			} else {
				height_ += 0.5f;
			}
		}
		to = {std::cos(a) * 1.5f + hero.x, std::sin(a) * 1.5f + hero.y, hero.z + 3.2f};
		break;
	}
	default:
		if (timer_ < 0.0f || (p_.x == exit_.x && p_.y == exit_.y && p_.z == exit_.z)) {
			flying_ = false;
			return false;
		}
		to = exit_;
		break;
	}
	if (ground) to.z = std::max(to.z, ground(to.x, to.y) + 0.5f);
	Vec3 s{to.x - p_.x, to.y - p_.y, to.z - p_.z};
	const float len = std::sqrt(s.x * s.x + s.y * s.y + s.z * s.z);
	if (len != 0.0f) {
		const float dh = std::sqrt((p_.x - hero.x) * (p_.x - hero.x) + (p_.y - hero.y) * (p_.y - hero.y) + (p_.z - hero.z) * (p_.z - hero.z));
		const float most = (std::sqrt(std::sqrt(dh)) * 0.03f + 0.3f) * d;
		if (most < len) s = {s.x * most / len, s.y * most / len, s.z * most / len};
		p_ = {p_.x + s.x, p_.y + s.y, p_.z + s.z};
	}
	step = s;
	return true;
}
}  // namespace ambient
}  // namespace ei
