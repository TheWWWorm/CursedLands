#include "EIFormats_waterfall.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace ei {
namespace falls {
namespace {
constexpr float Inf = std::numeric_limits<float>::infinity();
float clamp01(float v) { return std::min(1.0f, std::max(0.0f, v)); }
float smoothstep(float e0, float e1, float x) {
	const float t = clamp01((x - e0) / (e1 - e0));
	return t * t * (3.0f - 2.0f * t);
}
float dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 scale(Vec2 a, float k) { return {a.x * k, a.y * k}; }

const TerrainSector* findSector(const Terrain& t, int sx, int sy) {
	for (const TerrainSector& s : t.sectors)
		if (s.sx == sx && s.sy == sy) return &s;
	return nullptr;
}
}  // namespace

bool operator==(const Fall& a, const Fall& b) {
	return a.id == b.id && a.lip.x == b.lip.x && a.lip.y == b.lip.y && a.direction.x == b.direction.x && a.direction.y == b.direction.y
		&& a.width == b.width && a.top == b.top && a.bottom == b.bottom && a.run == b.run && a.steepness == b.steepness
		&& a.topOwner == b.topOwner && a.bottomOwner == b.bottomOwner && a.vertices == b.vertices;
}

bool fallMaterial(const Terrain& t, const std::array<bool, 64>& lava, int m) {
	if (m < 0 || m >= int(t.materials.size()) || m >= 64 || lava[size_t(m)]) return false;
	const TerrainMaterial& authored = t.materials[size_t(m)];
	return (authored.type == 2 || authored.type == 3 || authored.type == 4) && authored.selfIllum <= 0.0f;
}

Field::Field(const Terrain& t, const std::array<bool, 64>& lava) {
	sizeX = t.sectorsX * 32 + 1;
	sizeY = t.sectorsY * 32 + 1;
	if (sizeX < 2 || sizeY < 2 || size_t(sizeX) * size_t(sizeY) > 4194304 || t.heights.size() != size_t(sizeX) * size_t(sizeY)) {
		sizeX = sizeY = 0;
		return;
	}
	const size_t count = size_t(sizeX) * size_t(sizeY);
	rest.assign(count, Inf);
	owners.assign(count, -1);
	bed = t.heights;
	for (const TerrainSector& s : t.sectors) {
		const MeshArrays& w = s.water;
		if (w.positions.size() % 9 != 0 || w.material.size() != w.positions.size()) continue;
		for (size_t first = 0; first < w.positions.size(); first += 9) {
			// Recover the whole tile before its vertices: type-4 XY offsets
			// exceed half a metre, so rounding each point is not reliable.
			const int tx = int(std::lround(w.positions[first].x / 2.0f)), ty = int(std::lround(w.positions[first].y / 2.0f));
			if (tx < 0 || ty < 0 || tx * 2 + 2 >= sizeX || ty * 2 + 2 >= sizeY) continue;
			const size_t cell = size_t(ty) * 2 * size_t(sizeX - 1) + size_t(tx) * 2;
			if (cell < t.liquidGround.size()) {
				const int g = t.liquidGround[cell];
				if (g == 13 || g == 14 || g == 255) continue;
			} else if (!t.liquidGround.empty()) {
				continue;
			}
			for (int lane = 0; lane < 9; ++lane) {
				const size_t index = size_t(ty * 2 + lane / 3) * size_t(sizeX) + size_t(tx * 2 + lane % 3);
				const int m = int(w.material[first + size_t(lane)]) % 64;
				if (!fallMaterial(t, lava, m)) continue;
				const float height = w.positions[first + size_t(lane)].z;
				if (!std::isfinite(height)) continue;
				if (owners[index] >= 0 && (owners[index] != m || std::fabs(rest[index] - height) > 0.001f)) {
					owners[index] = -2;
					++conflicts;
				} else if (owners[index] != -2) {
					owners[index] = m;
					rest[index] = height;
				}
			}
		}
	}
	refresh(std::vector<float>(64, 0.0f));
}

void Field::index() {
	for (size_t i = 0; i < rest.size(); ++i)
		if (owners[i] >= 0 && std::isfinite(rest[i]) && std::isfinite(bed[i])) eligible_.push_back(int(i));
	cardinal_.resize(eligible_.size() * 4);
	const int count = int(rest.size());
	for (size_t k = 0; k < eligible_.size(); ++k) {
		const int i = eligible_[k], x = i % sizeX;
		cardinal_[k * 4] = x + 1 < sizeX ? i + 1 : -1;
		cardinal_[k * 4 + 1] = x > 0 ? i - 1 : -1;
		cardinal_[k * 4 + 2] = i + sizeX < count ? i + sizeX : -1;
		cardinal_[k * 4 + 3] = i >= sizeX ? i - sizeX : -1;
	}
	indexed_ = true;
}

bool Field::refresh(const std::vector<float>& next) {
	if (builds > 0 && next == levels) return false;
	levels = next;
	falls.clear();
	candidates = 0;
	const size_t count = size_t(sizeX) * size_t(sizeY);
	if (sizeX < 2 || sizeY < 2 || count > 4194304 || rest.size() != count || owners.size() != count || bed.size() != count) return false;
	if (!indexed_) index();
	layer.assign(count, Inf);
	exposed.assign(count, Inf);
	std::vector<int> active;
	for (size_t k = 0; k < eligible_.size(); ++k) {
		const int i = eligible_[k], m = owners[size_t(i)];
		if (m >= int(levels.size())) continue;
		const float height = rest[size_t(i)] + levels[size_t(m)];
		if (!std::isfinite(height)) continue;
		layer[size_t(i)] = height;
		if (height < bed[size_t(i)] - 0.05f) continue;
		exposed[size_t(i)] = height;
		active.push_back(int(k));
	}
	std::vector<uint8_t> spikes(count, 0), edges(count, 0), seen(count, 0);
	std::vector<int> potential;
	for (int k : active) {
		const int i = eligible_[size_t(k)];
		int above = 0, below = 0, neighbours = 0;
		for (int d = 0; d < 4; ++d) {
			const int other = cardinal_[size_t(k) * 4 + size_t(d)];
			if (other < 0 || !std::isfinite(exposed[size_t(other)])) continue;
			++neighbours;
			const float difference = exposed[size_t(other)] - exposed[size_t(i)];
			above += difference >= EdgeDrop;
			below += difference <= -EdgeDrop;
		}
		spikes[size_t(i)] = neighbours >= 2 && (above == neighbours || below == neighbours);
		if (!spikes[size_t(i)] && above + below > 0) potential.push_back(k);
	}
	for (int k : potential) {
		const int i = eligible_[size_t(k)];
		for (int d = 0; d < 4; ++d) {
			const int other = cardinal_[size_t(k) * 4 + size_t(d)];
			if (other >= 0 && std::isfinite(exposed[size_t(other)]) && !spikes[size_t(other)]
				&& std::fabs(exposed[size_t(i)] - exposed[size_t(other)]) >= EdgeDrop) {
				edges[size_t(i)] = 1;
				break;
			}
		}
	}
	for (int k : potential) {
		const int start = eligible_[size_t(k)];
		if (!edges[size_t(start)] || seen[size_t(start)]) continue;
		std::vector<int> cluster, stack{start};
		seen[size_t(start)] = 1;
		while (!stack.empty()) {
			const int at = stack.back();
			stack.pop_back();
			cluster.push_back(at);
			const int px = at % sizeX, py = at / sizeX;
			for (int dy = -1; dy <= 1; ++dy)
				for (int dx = -1; dx <= 1; ++dx) {
					const int qx = px + dx, qy = py + dy;
					if (!inside(qx, qy)) continue;
					const size_t i = size_t(qy) * size_t(sizeX) + size_t(qx);
					if (edges[i] && !seen[i]) {
						seen[i] = 1;
						stack.push_back(int(i));
					}
				}
		}
		Fall fall;
		if (!classify(cluster, edges, fall)) continue;
		++candidates;
		if (int(falls.size()) < MaxFalls) falls.push_back(fall);
	}
	++builds;
	return true;
}

bool Field::valid(int x, int y) const { return inside(x, y) && std::isfinite(exposed[size_t(y) * size_t(sizeX) + size_t(x)]); }

bool Field::classify(const std::vector<int>& cluster, const std::vector<uint8_t>& edges, Fall& out) const {
	if (cluster.size() < 4) return false;
	float low = Inf, high = -Inf;
	int identity = cluster[0];
	for (int i : cluster) {
		const int px = i % sizeX, py = i / sizeX;
		if (px < 3 || py < 3 || px > sizeX - 4 || py > sizeY - 4) return false;
		low = std::min(low, exposed[size_t(i)]);
		high = std::max(high, exposed[size_t(i)]);
		identity = std::min(identity, i);
	}
	if (high - low < MinDrop) return false;
	const float middle = (low + high) * 0.5f;
	std::vector<int> ring;  // insertion order, as the remake's dictionary
	std::unordered_set<int> inRing;
	std::vector<float> tops, bottoms;
	Vec2 topCentre, bottomCentre;
	for (int i : cluster) {
		const int px = i % sizeX, py = i / sizeX;
		for (int dy = -2; dy <= 2; ++dy)
			for (int dx = -2; dx <= 2; ++dx) {
				const int qx = px + dx, qy = py + dy;
				if (!valid(qx, qy)) continue;
				const int at = qy * sizeX + qx;
				if (!inRing.insert(at).second) continue;
				ring.push_back(at);
				if (edges[size_t(at)]) continue;
				if (exposed[size_t(at)] >= middle) {
					tops.push_back(exposed[size_t(at)]);
					topCentre = add(topCentre, {float(qx), float(qy)});
				} else {
					bottoms.push_back(exposed[size_t(at)]);
					bottomCentre = add(bottomCentre, {float(qx), float(qy)});
				}
			}
	}
	if (tops.empty() || bottoms.empty()) return false;
	std::sort(tops.begin(), tops.end());
	std::sort(bottoms.begin(), bottoms.end());
	const float top = tops[tops.size() / 2], bottom = bottoms[bottoms.size() / 2];
	if (top - bottom < MinDrop) return false;
	Vec2 direction = add(scale(bottomCentre, 1.0f / float(bottoms.size())), scale(topCentre, -1.0f / float(tops.size())));
	const float length = std::sqrt(dot(direction, direction));
	if (length < 0.001f) return false;
	direction = scale(direction, 1.0f / length);
	const Vec2 side{-direction.y, direction.x};
	float lip = -Inf, sideLow = Inf, sideHigh = -Inf, foot = Inf;
	int topOwner = -1, bottomOwner = -1;
	for (int at : ring) {
		const Vec2 p{float(at % sizeX), float(at / sizeX)};
		if (exposed[size_t(at)] >= top - 0.4f) {
			lip = std::max(lip, dot(p, direction));
			topOwner = owners[size_t(at)];
		} else if (!edges[size_t(at)] && exposed[size_t(at)] <= bottom + 0.4f) {
			bottomOwner = owners[size_t(at)];
		}
	}
	for (int at : cluster) {
		const float across = dot({float(at % sizeX), float(at / sizeX)}, side);
		sideLow = std::min(sideLow, across);
		sideHigh = std::max(sideHigh, across);
	}
	if (topOwner < 0 || bottomOwner < 0) return false;
	for (int at : ring) {
		const Vec2 p{float(at % sizeX), float(at / sizeX)};
		const float across = dot(p, side);
		if (!edges[size_t(at)] && exposed[size_t(at)] <= bottom + 0.4f && across >= sideLow - 0.5f && across <= sideHigh + 0.5f)
			foot = std::min(foot, dot(p, direction));
	}
	if (!std::isfinite(foot) || foot <= lip) return false;
	const float steepness = (top - bottom) / std::max(foot - lip, 0.5f);
	const float width = sideHigh - sideLow + 1.0f;
	if (width > MaxWidth || width < 1.0f || steepness < MinSteepness) return false;
	out.id = identity;
	out.lip = add(scale(direction, lip), scale(side, (sideLow + sideHigh) * 0.5f));
	out.direction = direction;
	out.width = width;
	out.top = top;
	out.bottom = bottom;
	out.run = foot - lip;
	out.steepness = steepness;
	out.topOwner = topOwner;
	out.bottomOwner = bottomOwner;
	out.vertices = int(cluster.size());
	return true;
}

Vec2 Field::sample(Vec2 point) const {
	const int px = int(std::floor(point.x)), py = int(std::floor(point.y));
	if (!inside(px, py) || !inside(px + 1, py + 1) || layer.empty()) return {Inf, 0.0f};
	const float fx = point.x - float(px), fy = point.y - float(py);
	float height = 0, share = 0;
	for (int dy = 0; dy < 2; ++dy)
		for (int dx = 0; dx < 2; ++dx) {
			const size_t at = size_t(py + dy) * size_t(sizeX) + size_t(px + dx);
			if (!std::isfinite(layer[at])) return {Inf, 0.0f};
			const float weight = (dx ? fx : 1.0f - fx) * (dy ? fy : 1.0f - fy);
			height += layer[at] * weight;
			share += float(std::isfinite(exposed[at])) * weight;
		}
	return {height, share};
}

float Field::groundAt(Vec2 point) const {
	const int px = int(std::floor(point.x)), py = int(std::floor(point.y));
	if (!inside(px, py) || !inside(px + 1, py + 1) || bed.empty()) return Inf;
	const float fx = point.x - float(px), fy = point.y - float(py);
	const size_t at = size_t(py) * size_t(sizeX) + size_t(px);
	const auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
	return lerp(lerp(bed[at], bed[at + 1], fx), lerp(bed[at + size_t(sizeX)], bed[at + size_t(sizeX) + 1], fx), fy);
}

// ------------------------------------------------------------- surface ----
Surface::Surface(const Terrain& t, const std::array<bool, 64>& lava, const std::vector<float>& levels)
	: terrain_(t), lava_(lava), levels_(levels) {
	levels_.resize(64, 0.0f);
	sectors_.resize(size_t(std::max(0, t.sectorsX * t.sectorsY)));
	built_.assign(sectors_.size(), 0);
}

const Surface::Bucketed* Surface::sector(int sx, int sy) const {
	const size_t key = size_t(sy) * size_t(terrain_.sectorsX) + size_t(sx);
	Bucketed& b = sectors_[key];
	if (built_[key]) return b.mesh ? &b : nullptr;
	built_[key] = 1;
	const TerrainSector* s = findSector(terrain_, sx, sy);
	if (!s || s->water.empty() || s->water.material.size() != s->water.positions.size()) return nullptr;
	b.mesh = &s->water;
	// Type-4 vertices can inherit up to 128 / 252 m of the land's XY: two
	// metre buckets over the sector and a bucket of margin.
	b.x0 = sx * 16 - 1;
	b.y0 = sy * 16 - 1;
	b.w = b.h = 18;
	b.buckets.resize(size_t(b.w * b.h));
	const std::vector<Vec3>& v = b.mesh->positions;
	const std::vector<uint32_t>& ix = b.mesh->indices;
	for (size_t at = 0; at + 2 < ix.size(); at += 3) {
		const Vec3 &p = v[ix[at]], &q = v[ix[at + 1]], &r = v[ix[at + 2]];
		const int bx0 = int(std::floor(std::min({p.x, q.x, r.x}) / 2.0f)) - b.x0, bx1 = int(std::floor(std::max({p.x, q.x, r.x}) / 2.0f)) - b.x0;
		const int by0 = int(std::floor(std::min({p.y, q.y, r.y}) / 2.0f)) - b.y0, by1 = int(std::floor(std::max({p.y, q.y, r.y}) / 2.0f)) - b.y0;
		for (int y = std::max(0, by0); y <= std::min(b.h - 1, by1); ++y)
			for (int x = std::max(0, bx0); x <= std::min(b.w - 1, bx1); ++x) b.buckets[size_t(y * b.w + x)].push_back(uint32_t(at));
	}
	return &b;
}

void Surface::setLevels(const std::vector<float>& levels) {
	levels_ = levels;
	levels_.resize(64, 0.0f);
}

void Surface::setWaves(const waves::State* state, const std::vector<float>* phaseGrid) {
	const bool on = state && phaseGrid && phaseGrid->size() >= 33 * 33;
	waves_ = on ? state : nullptr;
	phaseGrid_ = on ? phaseGrid : nullptr;
	float wave = 0;
	if (on)
		for (const TerrainMaterial& m : terrain_.materials)
			if (m.type != 4) wave = std::max(wave, std::fabs(m.wave));
	sway_ = on ? 3.0f * std::fabs(state->amplitude) * wave : 0.0f;
}

Vec3 Surface::posed(const MeshArrays& m, uint32_t index, int material) const {
	Vec3 p = m.positions[index];
	if (waves_) {
		// As the map's wave UVs (EIMapActor water layer): the raw material's wave unless type 4, the vertex's cell
		// floor(p + 0.5) mod 32 and its phase-grid value.
		const uint16_t raw = m.material[index];
		const TerrainMaterial* mat = raw < terrain_.materials.size() ? &terrain_.materials[raw] : nullptr;
		const float wave = mat && mat->type != 4 ? mat->wave : 0.0f;
		if (wave != 0.0f) {
			const int cx = ((int(std::floor(p.x + 0.5f)) % 32) + 32) % 32, cy = ((int(std::floor(p.y + 0.5f)) % 32) + 32) % 32;
			p = waves::vertex(*waves_, p, cx, cy, 0, wave, (*phaseGrid_)[size_t(cy * 33 + cx)]);
		}
	}
	p.z += levels_[size_t(material)];
	return p;
}

SurfaceHit Surface::sample(Vec2 point) const {
	SurfaceHit best;
	if (!std::isfinite(point.x) || !std::isfinite(point.y)) return best;
	const float reach = 128.0f / 252.0f + sway_;
	const int fx = int(std::floor((point.x - reach) / 32.0f)), fy = int(std::floor((point.y - reach) / 32.0f));
	const int lx = int(std::floor((point.x + reach) / 32.0f)), ly = int(std::floor((point.y + reach) / 32.0f));
	for (int sy = std::max(0, fy); sy < std::min(terrain_.sectorsY, ly + 1); ++sy)
		for (int sx = std::max(0, fx); sx < std::min(terrain_.sectorsX, lx + 1); ++sx) {
			const Bucketed* b = sector(sx, sy);
			if (!b) continue;
			// The buckets hold the still triangles; a swaying one can reach the point from a neighbouring bucket.
			const int bx0 = std::max(0, int(std::floor((point.x - sway_) / 2.0f)) - b->x0);
			const int bx1 = std::min(b->w - 1, int(std::floor((point.x + sway_) / 2.0f)) - b->x0);
			const int by0 = std::max(0, int(std::floor((point.y - sway_) / 2.0f)) - b->y0);
			const int by1 = std::min(b->h - 1, int(std::floor((point.y + sway_) / 2.0f)) - b->y0);
			const MeshArrays& m = *b->mesh;
			for (int by = by0; by <= by1; ++by)
			for (int bx = bx0; bx <= bx1; ++bx)
			for (uint32_t at : b->buckets[size_t(by * b->w + bx)]) {
				const uint32_t ia = m.indices[at], ib = m.indices[at + 1], ic = m.indices[at + 2];
				const int ma = std::min(63, int(m.material[ia]) % 64), mb = std::min(63, int(m.material[ib]) % 64), mc = std::min(63, int(m.material[ic]) % 64);
				const Vec3 a = posed(m, ia, ma), bb = posed(m, ib, mb), c = posed(m, ic, mc);
				const double az = a.z, bz = bb.z, cz = c.z;
				const double abx = bb.x - a.x, aby = bb.y - a.y, acx = c.x - a.x, acy = c.y - a.y;
				const double apx = point.x - a.x, apy = point.y - a.y;
				const double det = abx * acy - aby * acx;
				if (std::fabs(det) < 1e-8) continue;
				const double v = (apx * acy - apy * acx) / det, w = (abx * apy - aby * apx) / det;
				if (v < -0.000001 || w < -0.000001 || v + w > 1.000001) continue;
				const float height = float(az + v * (bz - az) + w * (cz - az));
				if (best.valid && height <= best.height) continue;
				best.valid = true;
				best.height = height;
				best.material = ma;
				best.lava = lava_[size_t(ma)] || lava_[size_t(mb)] || lava_[size_t(mc)];
			}
		}
	return best;
}

// --------------------------------------------------------------- shell ----
Shell shell(const Field& field, const Terrain& t, const std::array<bool, 64>& lava, const Fall& fall, int limit) {
	Shell out;
	const Vec2 direction = fall.direction, side{-direction.y, direction.x};
	limit = std::min(MaxSiteVertices, limit);
	const float halfWidth = fall.width * 0.5f;
	Vec2 lo{Inf, Inf}, hi{-Inf, -Inf};
	for (float along : {-1.8f, fall.run + 1.8f})
		for (float across : {-halfWidth - 1.0f, halfWidth + 1.0f}) {
			const Vec2 p = add(add(fall.lip, scale(direction, along)), scale(side, across));
			lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
			hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
		}
	const auto level = [&field](int m) { return m < int(field.levels.size()) ? field.levels[size_t(m)] : 0.0f; };
	for (int sy = std::max(0, int(std::floor(lo.y / 32.0f))); sy < std::min(t.sectorsY, int(std::floor(hi.y / 32.0f)) + 1); ++sy)
		for (int sx = std::max(0, int(std::floor(lo.x / 32.0f))); sx < std::min(t.sectorsX, int(std::floor(hi.x / 32.0f)) + 1); ++sx) {
			const TerrainSector* s = findSector(t, sx, sy);
			if (!s || s->water.empty() || s->water.material.size() != s->water.positions.size()) continue;
			const MeshArrays& w = s->water;
			for (size_t first = 0; first + 2 < w.indices.size(); first += 3) {
				if (int(out.positions.size()) + 3 > limit) return out;
				float alpha[3];
				Vec2 coords[3];
				bool anyVisible = false;
				for (int k = 0; k < 3; ++k) {
					const uint32_t i = w.indices[first + size_t(k)];
					const Vec3& v = w.positions[i];
					const Vec2 p{v.x, v.y}, relative{p.x - fall.lip.x, p.y - fall.lip.y};
					const float along = dot(relative, direction), across = dot(relative, side);
					const int m = int(w.material[i]) % 64;
					const float h = v.z + level(m);
					float a = clamp01((halfWidth + 0.3f - std::fabs(across)) / 0.65f);
					a *= clamp01((along + 1.0f) / 0.8f) * clamp01((fall.run + 1.1f - along) / 0.8f);
					if (h < field.groundAt(p) - 0.04f || h > fall.top + 0.4f || h < fall.bottom - 0.4f || lava[size_t(m)]) a = 0.0f;
					if (!fallMaterial(t, lava, m)) a = 0.0f;
					const float drop = std::max(0.0f, fall.top - h);
					float travel = (std::sqrt(2.56f + 19.6f * drop) - 1.6f) / 9.8f;
					if (along < 0.0f)
						travel = along / 1.6f;
					else if (along > fall.run)
						travel += (along - fall.run) * 0.18f;
					alpha[k] = a;
					coords[k] = {across, travel};
					anyVisible = anyVisible || a > 0.0f;
				}
				if (!anyVisible) continue;
				for (int k = 0; k < 3; ++k) {
					const uint32_t i = w.indices[first + size_t(k)];
					out.indices.push_back(uint32_t(out.positions.size()));
					// AUD-137e25d: the foam rides at the liquid's level (Godot's shell inherits the water shader's level[]),
					// not at its authored height after a scripted rise.
					const Vec3& at = w.positions[i];
					out.positions.push_back({at.x, at.y, at.z + level(int(w.material[i]) % 64)});
					out.normals.push_back(i < w.normals.size() ? w.normals[i] : Vec3{0, 0, 1});
					out.uv.push_back(coords[k]);
					out.material.push_back(w.material[i]);
					out.alpha.push_back(alpha[k]);
				}
			}
		}
	return out;
}

// --------------------------------------------------------------- spray ----
Vec3 anchor(const Field& field, const Surface& surface, const Fall& fall, float across, bool impact) {
	const Vec2 side{-fall.direction.y, fall.direction.x};
	const float start = impact ? fall.run - 0.3f : -0.8f;
	const float desired = impact ? fall.bottom : fall.top;
	for (int k = 0; k < 13; ++k) {
		const Vec2 p = add(add(fall.lip, scale(side, across)), scale(fall.direction, start + float(k) * 0.1f));
		const SurfaceHit hit = surface.sample(p);
		if (!hit.valid || hit.lava || std::fabs(hit.height - desired) > 0.35f) continue;
		if (hit.height < field.groundAt(p) + 0.02f) continue;
		return {p.x, p.y, hit.height + 0.09f};
	}
	return {Inf, Inf, Inf};
}

std::vector<Sprite> spray(const Field& field, const Surface& surface, const Fall& fall, int limit) {
	std::vector<Sprite> out;
	const auto count = [&fall](float k, int lo, int hi) { return std::clamp(int(std::ceil(fall.width * k)), lo, hi); };
	const int counts[3] = {count(7.0f, 12, 36), count(8.0f, 14, 40), count(3.0f, 6, 20)};
	for (int role = 0; role < 3; ++role)
		for (int i = 0; i < counts[role]; ++i) {
			if (int(out.size()) >= limit) return out;
			const double raw = double(i + fall.id * 3 + role * 71) * 0.61803398875;
			const float seed = float(raw - std::floor(raw));
			const float across = (float(i) + 0.5f) / float(counts[role]) - 0.5f;
			const Vec3 a = anchor(field, surface, fall, across * fall.width * 0.85f, role > 0);
			if (!std::isfinite(a.x)) continue;
			out.push_back({a, seed, role});
		}
	return out;
}

SprayPose sprayPose(float seed, int role, Vec2 d, float clock) {
	const float period = role == 2 ? 8.0f : role == 1 ? 2.0f : 4.0f;
	const float age = std::fmod(clock + seed * period, period);
	const float life = role == 2 ? 3.0f : role == 1 ? 0.7f : 0.8f;
	const float t = std::min(age, life), fade = std::max(0.0f, 1.0f - age / life);
	const float spread = (seed * 17.7f - std::floor(seed * 17.7f)) - 0.5f;
	const Vec2 across{d.y, -d.x};  // the remake's (-dir.z, 0, dir.x) in EI
	SprayPose pose;
	float alongK, acrossK, rise;
	if (role == 2) {
		alongK = 0.35f;
		acrossK = 0.7f;
		rise = t * 0.35f;
		pose.extent = 0.3f + t * 0.28f;
		pose.opacity = fade * std::min(age * 3.0f, 1.0f) * 0.12f;
	} else if (role == 1) {
		alongK = 0.6f;
		acrossK = 2.0f;
		rise = t * 2.6f - 4.9f * t * t;
		pose.extent = 0.045f + seed * 0.065f;
		pose.opacity = fade * 0.6f;
	} else {
		alongK = 1.6f;
		acrossK = 0.6f;
		rise = t * 0.3f - 4.9f * t * t;
		pose.extent = 0.055f + seed * 0.065f;
		pose.opacity = fade * 0.5f;
	}
	pose.offset = {d.x * t * alongK + across.x * spread * t * acrossK, d.y * t * alongK + across.y * spread * t * acrossK, rise};
	return pose;
}

namespace {
float fallHash(float x, float y) {
	x = std::fmod(x, 64.0f);
	y = std::fmod(y, 64.0f);
	if (x < 0) x += 64.0f;
	if (y < 0) y += 64.0f;
	const float s = std::sin(x * 127.1f + y * 311.7f) * 43758.5453f;
	return s - std::floor(s);
}
float fallNoise(float x, float y) {
	const float ix = std::floor(x), iy = std::floor(y);
	float fx = x - ix, fy = y - iy;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	const float a = fallHash(ix, iy) + (fallHash(ix + 1, iy) - fallHash(ix, iy)) * fx;
	const float b = fallHash(ix, iy + 1) + (fallHash(ix + 1, iy + 1) - fallHash(ix, iy + 1)) * fx;
	return a + (b - a) * fy;
}
}  // namespace

float foam(Vec2 uv, float clock) {
	const float flow = (uv.y - clock) * 4.0f;
	const float ribbons = fallNoise(uv.x * 2.4f, flow), bubbles = fallNoise(uv.x * 7.0f, flow * 2.0f);
	return smoothstep(0.28f, 0.8f, ribbons * 0.65f + bubbles * 0.35f);
}
}  // namespace falls
}  // namespace ei
