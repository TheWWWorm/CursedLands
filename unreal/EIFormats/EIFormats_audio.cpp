#include "EIFormats_audio.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ei {
namespace audio {
namespace {
const int IndexTable[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
const int StepTable[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60,
	66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494,
	544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024,
	3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289,
	16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

// EIAudio._step: the next predictor and step index for a nibble.
inline void step(int& pred, int& idx, int nib) {
	const int s = StepTable[idx];
	int diff = s >> 3;
	if (nib & 4) diff += s;
	if (nib & 2) diff += s >> 1;
	if (nib & 1) diff += s >> 2;
	pred = std::clamp(nib & 8 ? pred - diff : pred + diff, -32768, 32767);
	idx = std::clamp(idx + IndexTable[nib], 0, 88);
}

inline int16_t s16(const uint8_t* p) { return int16_t(uint16_t(p[0]) | uint16_t(p[1]) << 8); }
}  // namespace

std::vector<int16_t> imaDecode(const uint8_t* src, size_t size, int align, int channels) {
	std::vector<int16_t> out;
	if (channels < 1 || channels > 8 || align <= 4 * channels || size > 128u * 1024u * 1024u) return out;
	const size_t hdr = size_t(4 * channels);
	std::vector<int> pred(static_cast<size_t>(channels), 0), idx(static_cast<size_t>(channels), 0);
	for (size_t pos = 0; pos + hdr <= size; pos += size_t(align)) {
		const size_t bend = std::min(size, pos + size_t(align));
		const size_t start = out.size();
		for (int c = 0; c < channels; ++c) {
			pred[size_t(c)] = s16(src + pos + size_t(c) * 4);
			idx[size_t(c)] = std::clamp(int(src[pos + size_t(c) * 4 + 2]), 0, 88);
			out.push_back(int16_t(pred[size_t(c)]));
		}
		if (channels == 1) {
			for (size_t i = pos + 4; i < bend; ++i) {
				step(pred[0], idx[0], src[i] & 0x0f);
				out.push_back(int16_t(pred[0]));
				step(pred[0], idx[0], src[i] >> 4);
				out.push_back(int16_t(pred[0]));
			}
		} else {
			// 4 bytes (8 samples) per channel in turn, interleaved on output.
			const size_t body = pos + hdr;
			const size_t groups = (bend - body) / (4 * size_t(channels));
			for (size_t g = 0; g < groups; ++g) {
				const size_t base = out.size();
				out.resize(base + 8 * size_t(channels));
				for (int c = 0; c < channels; ++c) {
					size_t at = base + size_t(c);
					for (int k = 0; k < 4; ++k) {
						const uint8_t b = src[body + g * 4 * size_t(channels) + size_t(c) * 4 + size_t(k)];
						step(pred[size_t(c)], idx[size_t(c)], b & 0x0f);
						out[at] = int16_t(pred[size_t(c)]);
						at += size_t(channels);
						step(pred[size_t(c)], idx[size_t(c)], b >> 4);
						out[at] = int16_t(pred[size_t(c)]);
						at += size_t(channels);
					}
				}
			}
		}
		if (out.size() == start) break;
	}
	return out;
}

Pcm decodeWav(const Bytes& d) {
	Pcm out;
	if (d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) != 0) return out;
	int fmt = 0, channels = 1, rate = 22050, align = 0, bits = 16;
	size_t dataAt = 0, dataSize = 0;
	for (size_t p = 12; p + 8 <= d.size();) {
		const uint32_t size = u32(d, p + 4);
		if (std::memcmp(d.data() + p, "fmt ", 4) == 0 && p + 24 <= d.size()) {
			fmt = u16(d, p + 8);
			channels = u16(d, p + 10);
			rate = int(u32(d, p + 12));
			align = u16(d, p + 20);
			bits = u16(d, p + 22);
		} else if (std::memcmp(d.data() + p, "data", 4) == 0) {
			dataAt = p + 8;
			dataSize = std::min<size_t>(size, d.size() - dataAt);
		}
		p += 8 + size_t(size) + (size & 1);
	}
	if (dataAt == 0 || channels < 1) return out;
	out.channels = channels;
	out.rate = rate;
	if (fmt == 1 && bits == 8) {
		out.samples.resize(dataSize);
		for (size_t i = 0; i < dataSize; ++i) out.samples[i] = int16_t((int(d[dataAt + i]) - 128) << 8);
	} else if (fmt == 1 && bits == 16) {
		out.samples.resize(dataSize / 2);
		for (size_t i = 0; i < out.samples.size(); ++i) out.samples[i] = s16(d.data() + dataAt + 2 * i);
	} else if (fmt == 17) {
		out.samples = imaDecode(d.data() + dataAt, dataSize, align, channels);
	}
	return out;
}

int dirCount(const ResArchive& sfx, const std::string& dir) {
	std::string d = lower(dir);
	std::replace(d.begin(), d.end(), '\\', '/');
	while (!d.empty() && d.back() == '/') d.pop_back();
	if (d.empty()) return 0;
	d += '/';
	const auto direct = [&](std::string name) {
		std::replace(name.begin(), name.end(), '\\', '/');
		return name.compare(0, d.size(), d) == 0 && name.find('/', d.size()) == std::string::npos;
	};
	int n = 0;
	for (const auto& e : sfx.entries())
		if (direct(e.first)) ++n;
	// GH-308: a mod's added files in the folder are more variants to pick from (ResArchive::overrides, laid on by
	// EIMods::Overlay); a replaced one is already counted.
	if (sfx.overrides)
		for (const auto& [name, file] : *sfx.overrides)
			if (!sfx.entries().count(name) && direct(name)) ++n;
	return n;
}
}  // namespace audio

namespace unitsound {
bool sounding(int act) {
	return act == SPECIAL || act == ATTACK || act == WALK || act == RUN || act == IDLE || act == DEATH || act == HIT;
}

bool stepSounds(const std::array<int32_t, 4>& steps, float prev, float cur) {
	for (int32_t st : steps) {
		const int32_t f = st - 1;
		if (f == 0) break;
		if (prev < float(f) && float(f) <= cur) return true;
	}
	return false;
}

bool stepHeard(const std::array<int32_t, 4>& steps, float prev, float cur, bool silenced) {
	return !silenced && stepSounds(steps, prev, cur);
}

bool voiceFrame(int32_t frame, float prev, float cur) {
	return frame != 0 && prev <= float(frame) && float(frame) < cur;
}

int soundCount(const std::array<int32_t, 4>& sounds) {
	int n = 0;
	while (n < 4 && sounds[size_t(n)] != 0) ++n;
	return n;
}

std::string voicePath(int act, uint32_t code, const std::string& dir, int n, bool bowCharacter) {
	const std::string num = std::to_string(n) + ".wav";
	switch (act) {
	case IDLE: return dir + "\\idle\\" + num;
	case DEATH: return dir + "\\death\\" + num;
	case HIT: return dir + "\\hit\\" + num;
	case ATTACK: return bowCharacter ? "weapons\\" + num : dir + "\\attack\\" + num;
	case SPECIAL:
		switch ((code >> 22) & 0xffu) {
		case 0x13: return "heroes\\human\\skills\\tame.wav";
		case 0x14: return "heroes\\human\\skills\\steal.wav";
		case 0x15: return "heroes\\human\\skills\\science.wav";
		case 0x16: case 0x30: case 0x34: case 0x35: return "heroes\\human\\skills\\loot.wav";
		default: return {};
		}
	default: return {};
	}
}

std::string stepPath(const std::vector<std::string>& paths, int ground, bool offTerrain, bool crawling,
	const std::function<int(const std::string&)>& count, int r) {
	int t = ground;
	// The ground's own folder must have files, even when the unit then steps on stone.
	if (t < 0 || size_t(t) >= paths.size() || count(paths[size_t(t)]) == 0) return {};
	if (offTerrain) t = 2;
	r = std::max(0, r);
	if (crawling && t != 14 && t != 6) return "steps\\human\\crawl\\" + std::to_string(r % 6 + 1) + ".wav";
	if (size_t(t) >= paths.size()) return {};
	const int n = count(paths[size_t(t)]);
	if (n == 0) return {};
	return paths[size_t(t)] + "\\" + std::to_string(r % n + 1) + ".wav";
}

int volume(float dist, float minD, float maxD) {
	if (dist > maxD) return 0;
	if (dist < minD || maxD <= minD) return 100;
	// GameUnit._fistp: round half to even.
	return 100 - int(std::nearbyint((dist - minD) / (maxD - minD) * 100.0f));
}
}  // namespace unitsound

namespace ambient {
const Type TYPES[16] = {
	{"Grass", 1.0f, 30, 6}, {"Ground", 1.0f, 30, 6}, {"Stone", 1.0f, 30, 6}, {"sand", 1.0f, 30, 6},
	{"rock", 1.5f, 100, 4}, {"field", 1.0f, 30, 6}, {"water", 3.0f, 100, 6}, {"road", 3.0f, 30, 6},
	{"", 0.0f, 100, 0}, {"snow", 1.0f, 30, 6}, {"Ice", 3.0f, 30, 6}, {"DryGrass", 1.0f, 30, 6},
	{"SnowBall", 1.0f, 30, 6}, {"lava", 3.0f, 100, 0}, {"swamp", 3.0f, 100, 7}, {"rock", 1.5f, 100, 4},
};

std::string setName(const std::string& allod, bool dungeon) {
	if (dungeon) return "Dungeon";
	const std::string a = lower(allod);
	return a == "ingos" ? "Ingos" : a == "suslanger" ? "Suslanger" : "Gipat";
}

std::string daytime(float hour) {
	float h = std::fmod(hour, 24.0f);
	if (h < 0) h += 24.0f;
	if (h >= 6.0f && h <= 18.0f) return "day";
	if (h > 2.0f && h < 6.0f) return "morning";
	if (h > 18.0f && h < 22.0f) return "evening";
	return "night";
}

std::vector<float> sectorCounts(const Terrain& t, int sx, int sy) {
	std::vector<float> out;
	if (sx < 0 || sy < 0 || sx >= t.sectorsX || sy >= t.sectorsY || t.ground.empty()) return out;
	out.assign(16, 0.0f);
	const size_t w = size_t(t.sectorsX) * Terrain::SECTOR;
	for (int y = 0; y < Terrain::SECTOR; ++y)
		for (int x = 0; x < Terrain::SECTOR; ++x) {
			const size_t i = (size_t(sy) * Terrain::SECTOR + size_t(y)) * w + size_t(sx) * Terrain::SECTOR + size_t(x);
			if (i >= t.ground.size()) continue;
			// A 2 m tile covers 4 cells: each cell is a quarter vote.
			if (t.ground[i] < 16) out[t.ground[i]] += 0.25f;
			if (i < t.liquidGround.size() && t.liquidGround[i] < 16) out[t.liquidGround[i]] += 0.25f;
		}
	return out;
}

Vote vote(float lx, float ly, float lz, const std::function<std::vector<float>(int, int)>& counts,
	const std::function<float(float, float)>& groundAt) {
	Vote v;
	const int sx = int(std::floor(std::nearbyint(lx) / SECTOR));
	const int sy = int(std::floor(std::nearbyint(ly) / SECTOR));
	std::array<float, 16> sum{};
	std::array<Vec3, 16> dirs{};
	for (int gy = 0; gy < 3; ++gy)
		for (int gx = 0; gx < 3; ++gx) {
			const int cx0 = sx - 1 + gx, cy0 = sy - 1 + gy;
			const std::vector<float> c = counts(cx0, cy0);
			Cell cell;
			if (c.size() < 16) {
				v.cells.push_back(cell);
				continue;
			}
			const float cx = (float(cx0) + 0.5f) * SECTOR, cy = (float(cy0) + 0.5f) * SECTOR;
			cell.rel = {cx - lx, cy - ly, groundAt(cx, cy) - lz};
			float best = -1.0f;
			for (int i = 0; i < 16; ++i) {
				const float w = c[size_t(i)] * TYPES[i].weight;
				if (w > best) {
					best = w;
					cell.type = i;
				}
			}
			const float d2 = std::min(cell.rel.x * cell.rel.x + cell.rel.y * cell.rel.y, RANGE2);
			cell.vol = (RANGE2 - d2) / RANGE2 * 100.0f;
			sum[size_t(cell.type)] += cell.vol * cell.vol;
			dirs[size_t(cell.type)] = cell.rel;
			v.cells.push_back(cell);
		}
	std::array<int, 16> order{};
	for (int i = 0; i < 16; ++i) order[size_t(i)] = i;
	std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return sum[size_t(a)] > sum[size_t(b)]; });
	for (int k = 0; k < 3; ++k) {
		const int t = order[size_t(k)];
		if (sum[size_t(t)] <= 0.001f) break;
		Voice voice;
		voice.type = t;
		voice.dir = dirs[size_t(t)];
		for (const Cell& c : v.cells)
			if (c.type == t) {
				voice.dir.x += c.vol * c.rel.x;
				voice.dir.y += c.vol * c.rel.y;
				voice.dir.z += c.vol * c.rel.z;
			}
		voice.vol = std::min(int(std::lround(std::sqrt(sum[size_t(t)]))), 100);
		v.top.push_back(voice);
	}
	return v;
}

float screenPan(float dx, float dy, float viewX, float viewY, float rightX, float rightY) {
	const float dist = std::sqrt(dx * dx + dy * dy);
	const float dot = dx * viewX + dy * viewY;
	if (dist == 0.0f || dist < std::fabs(dot)) return 0.0f;
	float a = std::acos(std::clamp(dot / dist, -1.0f, 1.0f));
	const float half = 1.5707963f;
	if (a > half) a = 2.0f * half - a;
	const float mag = std::nearbyint(100.0f / half * a);
	return dx * rightX + dy * rightY >= 0.0f ? -mag : mag;
}

float camFade(float z) {
	if (z >= 70.0f) return 0.0f;
	if (z > 30.0f) return 1.0f - (z - 30.0f) / 40.0f;
	return 1.0f;
}

std::string loopPath(const std::string& set, int type) {
	return "ambient\\" + set + "\\" + TYPES[type].name + "\\circle.wav";
}

std::string oneShotPath(const std::string& set, int type, const std::string& time, int n) {
	return "ambient\\" + set + "\\" + TYPES[type].name + "\\" + time + "\\" + std::to_string(n) + ".wav";
}

bool randomSourceDue(float dist, float inner, float outer, float minMs, float maxMs, float elapsedMs, int roll) {
	// 0x6b9ad0: from the inner radius on, a source within 1 mm of the outer one or slowed past 255 times stays
	// silent, and the stretched window is rounded to whole milliseconds (AUD-324fc65).
	float lo = minMs, hi = maxMs;
	if (dist >= inner) {
		if (outer - 0.001f < dist) return false;
		const float k = (outer - inner) / (outer - dist);
		if (k > 255.0f) return false;
		lo = std::nearbyint(minMs * k);
		hi = std::nearbyint(maxMs * k);
	}
	if (elapsedMs < lo) return false;
	if (elapsedMs >= hi) return true;
	const int n = int((hi - lo) / 100.0f);
	return n <= 1 || std::max(0, roll) % n == 0;
}
}  // namespace ambient

namespace acks {
namespace {
struct Node {
	int id = 0;
	size_t body = 0, len = 0;
};

// EIAcks._node: (id, body start, body length) of the tagged node at p.
bool node(const Bytes& d, size_t p, Node& n) {
	if (p + 2 > d.size()) return false;
	n.id = d[p];
	const uint8_t b = d[p + 1];
	if (b & 1) {
		if (p + 5 > d.size()) return false;
		n.body = p + 5;
		n.len = (u32(d, p + 1) - 1) / 2;
	} else {
		n.body = p + 2;
		n.len = b / 2;
	}
	return n.body + n.len <= d.size();
}

std::vector<Node> kids(const Bytes& d, size_t p, size_t end) {
	std::vector<Node> out;
	Node n;
	while (p < end && node(d, p, n)) {
		out.push_back(n);
		p = n.body + n.len;
	}
	return out;
}

std::string str(const Bytes& d, const Node& n, int codePage) {
	size_t e = n.body + n.len;
	while (e > n.body && d[e - 1] == 0) --e;
	return text::toUtf8(Bytes(d.begin() + std::ptrdiff_t(n.body), d.begin() + std::ptrdiff_t(e)), codePage);
}
}  // namespace

int gaitAck(bool hereOk, bool postureOk, int gait, int runRefusal) {
	if (!postureOk) return CANT_CHANGE_POSITION;
	if (!hereOk) return -1;
	return gait == 3 && runRefusal != 0 ? -1 : CHANGE_POSITION;
}

bool replaces(int code, int older) {
	switch (code) {
	case CANT_CHANGE_POSITION: return older == CHANGE_POSITION;
	case NO_PATH: return older == MOVE;
	case 0xf: case 0x10: case 0x13: return older == 3;  // the cast refusals
	case SCIENCE_FAILED: return older == USE_OBJECT || older == STEAL;
	default: return false;
	}
}

int runRefusalAck(int runRefusal) { return runRefusal == 2 ? OVERLOAD : runRefusal == 1 ? INJURED : -1; }

std::pair<int, int> codeField(int code) {
	static const std::map<int, std::pair<int, int>> table = {
		{0, {1, 10}}, {1, {1, 11}}, {2, {1, 12}}, {3, {1, 13}}, {4, {1, 14}}, {5, {1, 15}}, {6, {1, 16}}, {7, {1, 17}},
		{8, {1, 18}}, {9, {1, 19}}, {0xa, {1, 36}}, {0xb, {1, 20}}, {0xc, {1, 33}}, {0xd, {1, 21}}, {0xe, {1, 22}},
		{0xf, {1, 23}}, {0x10, {1, 24}}, {0x11, {1, 25}}, {0x12, {1, 26}}, {0x13, {1, 27}}, {0x14, {1, 34}}, {0x15, {1, 35}},
		{0x1c, {1, 28}}, {0x1d, {1, 29}}, {0x1e, {1, 30}}, {0x1f, {1, 31}}, {0x20, {1, 39}}, {0x21, {1, 40}}, {0x22, {1, 42}},
		{0x23, {1, 37}}, {0x24, {1, 38}}, {0x27, {1, 43}}, {0x28, {1, 44}}, {0x29, {1, 32}}, {0x2a, {1, 41}},
		{0x2c, {3, 10}}, {0x2d, {3, 11}},
		{0x2e, {2, 10}}, {0x2f, {2, 11}}, {0x30, {2, 12}}, {0x31, {2, 13}}, {0x32, {2, 14}},
	};
	const auto it = table.find(code);
	return it == table.end() ? std::pair<int, int>{0, 0} : it->second;
}

Table parse(const Bytes& d, int codePage) {
	Table t;
	Node top;
	if (!node(d, 0, top)) return t;
	for (const Node& sec : kids(d, top.body, top.body + top.len)) {
		auto& byName = t.sets[sec.id];
		for (const Node& rec : kids(d, sec.body, sec.body + sec.len)) {
			std::string name;
			std::map<int, std::vector<Line>> fields;
			for (const Node& f : kids(d, rec.body, rec.body + rec.len)) {
				if (f.id == 1) {
					name = str(d, f, codePage);
					continue;
				}
				if (f.len == 0) continue;
				std::vector<Line> ls;
				for (const Node& line : kids(d, f.body, f.body + f.len)) {
					Line l;
					for (const Node& v : kids(d, line.body, line.body + line.len)) {
						switch (v.id) {
						case 1: l.wav = str(d, v, codePage); break;
						case 2: l.chance = v.len >= 4 ? int(int32_t(u32(d, v.body))) : 100; break;
						case 3: l.text = str(d, v, codePage); break;
						case 4: l.id = str(d, v, codePage); break;
						case 10: l.mask = v.len >= 4 ? u32(d, v.body) : 0; break;
						default: break;
						}
					}
					if (!l.wav.empty()) ls.push_back(std::move(l));
				}
				fields[f.id] = std::move(ls);
			}
			if (!name.empty() && !byName.count(lower(name))) byName[lower(name)] = std::move(fields);
		}
	}
	return t;
}

const std::vector<Line>* lines(const Table& t, const std::vector<std::string>& names, int code) {
	const auto cf = codeField(code);
	const auto sec = t.sets.find(cf.first);
	if (cf.first == 0 || sec == t.sets.end()) return nullptr;
	for (const std::string& n : names) {
		const auto rec = sec->second.find(lower(n));
		if (rec == sec->second.end()) continue;
		const auto f = rec->second.find(cf.second);
		if (f != rec->second.end()) return &f->second;
	}
	return nullptr;
}

const Line* pick(const std::vector<Line>& ls, int roll, int choice) {
	std::vector<const Line*> ok;
	for (const Line& l : ls)
		if (l.chance >= roll) ok.push_back(&l);
	if (ok.empty()) return nullptr;
	return ok[size_t(std::max(0, choice)) % ok.size()];
}

const Line* pickMasked(const std::vector<Line>& ls, uint32_t ctx, int roll, int choice) {
	std::vector<const Line*> ok;
	for (const Line& l : ls)
		if ((l.mask & ctx) == ctx && l.chance >= roll) ok.push_back(&l);
	if (ok.empty()) return nullptr;
	return ok[size_t(std::max(0, choice)) % ok.size()];
}

const Line* scenarioLine(const Table& t, const std::vector<std::string>& names, const std::string& id) {
	const std::vector<Line>* ls = lines(t, names, SCENARIO);
	if (!ls) return nullptr;
	for (const Line& l : *ls)
		if (l.id == id) return &l;
	return nullptr;
}

std::string itemSound(int code) {
	if (code == ARMOR_BROKEN || code == WEAPON_BROKEN) return "weapons\\crash.wav";
	if (code == ARMOR_CRITICAL || code == WEAPON_CRITICAL) return "weapons\\timecrash.wav";
	return {};
}

bool urgent(int code) {
	return code == 0x1d || code == 0x1e || code == 0x1f || (code >= 0x23 && code <= 0x26) || code == SCENARIO;
}

uint32_t boredContext(int gait, const std::string& allod, float hour, bool dungeon, int weather) {
	static const uint32_t gaits[5] = {8, 4, 2, 1, 0};
	uint32_t c = gaits[std::clamp(gait, 0, 4)];
	const std::string a = lower(allod);
	c |= a == "gipat" ? 0x10u : a == "ingos" ? 0x20u : a == "suslanger" ? 0x40u : 0u;
	c |= hour >= 6.0f && hour < 22.0f ? 0x80u : 0x100u;
	c |= dungeon ? 0x400u : 0x200u;
	return c | (weather == 1 ? 0x800u : weather == 2 ? 0x1000u : 0x2000u);
}

bool boredClipAllowed(uint32_t clipCode) {
	const uint32_t action = clipCode & 0x3c0000u;
	return action == 0x100000u || action == 0x140000u || action == 0x180000u;
}

bool boredStep(Bored& b, int gait, const std::string& held, bool idle, int roll, int combatFlag) {
	if (b.gait != gait || b.held != held) b = Bored{0, gait, held};
	++b.counter;
	bool said = false;
	if (b.counter > 500 && std::max(0, roll) % 1001 == 0) {
		if (combatFlag == 0) {
			said = true;
			b.counter = 400;
		} else {
			b.counter = 0;
		}
	}
	if (!idle) b.counter = 0;
	return said;
}

int quietCode(int code, bool named, bool standing) {
	if (!named || standing) return code;
	if ((code >= 0 && code <= 5) || (code >= 7 && code <= 0xa)) return SHOP_YES;
	if ((code >= 0xb && code <= 0x13) || code == 0x1d) return SHOP_NO;
	return code;
}
}  // namespace acks

namespace impact {
std::string kind(int wt) {
	switch (wt) {
	case 0: case 1: case 0xd: return "slash";
	case 2: case 3: case 5: case 6: case 10: return "pierce";
	case 4: case 0xb: return "crash";
	case 9: return "hands1";
	case 0xc: return "hands4";
	case 0xe: return "hands6";
	case 0xf: return "hands7";
	default: return {};
	}
}

int attackerType(bool character, int heldType, int protoType, int realType) {
	if (!character) return realType;
	return heldType >= 0 ? heldType : protoType;
}

std::string material(const std::string& skin, bool character, const std::map<int, std::string>& worn, int part) {
	std::string mat = skin.empty() ? std::string("Leather") : skin;
	if (!character) return mat;
	static const int slots[6][3] = {{7, 7, 0}, {3, 7, 1}, {3, 6, 1}, {3, 6, 1}, {4, 5, 2}, {4, 5, 2}};
	if (part >= 0 && part < 6) {
		for (int k : {2, 0, 1}) {
			const int sl = slots[part][k];
			const auto it = worn.find(sl);
			if (sl != 7 && it != worn.end()) {
				mat = it->second;
				break;
			}
		}
	}
	if (mat == "Crystal" || mat == "Bone" || mat == "Stone") return "stone";
	return mat == "Metal" ? mat : "leather";
}

std::map<int, std::string> wornMaterials(const Database& db, const std::vector<std::string>& armors) {
	std::map<int, std::string> out;
	for (const std::string& id : armors) {
		std::string base = lower(id);
		base = base.substr(0, base.find('@'));
		base = base.substr(0, base.find('|'));
		std::string mat;
		const size_t dot = base.rfind('.');
		if (dot != std::string::npos && dot > 0) {
			mat = base.substr(dot + 1);
			base = base.substr(0, dot);
		}
		const DbRow* a = db.find("weapons", base) ? nullptr : db.find("armors", base);
		const DbRow* m = mat.empty() ? nullptr : db.find("materials", mat);
		if (a && m) out[int(Database::number(*a, "type_id", -1))] = Database::text(*m, "type");
	}
	return out;
}

std::string path(int weaponType, const std::string& material) {
	const std::string k = kind(weaponType);
	return k.empty() ? std::string() : "weapons\\" + k + "\\" + material + "\\1.wav";
}
}  // namespace impact
}  // namespace ei
