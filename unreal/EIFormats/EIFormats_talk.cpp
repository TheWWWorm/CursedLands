#include "EIFormats_talk.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "EIScript.h"

namespace ei {
namespace talk {

static std::string trim(const std::string& s) {
	const size_t a = s.find_first_not_of(" \t\r");
	if (a == std::string::npos) {
		return "";
	}
	return s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

static std::string lowerAscii(std::string s) {
	for (char& c : s) {
		if (c >= 'A' && c <= 'Z') {
			c = char(c + 32);
		}
	}
	return s;
}

static std::vector<std::string> words(const std::string& s) {
	std::vector<std::string> out;
	std::string w;
	for (char c : s) {
		if (c == ' ' || c == '\t') {
			if (!w.empty()) {
				out.push_back(w);
				w.clear();
			}
		} else {
			w += c;
		}
	}
	if (!w.empty()) {
		out.push_back(w);
	}
	return out;
}

static int toInt(const std::string& s) { return std::atoi(s.c_str()); }

Briefing parse(const std::string& text) {
	std::vector<std::string> lines;
	std::string cur;
	for (char c : text) {
		if (c == '\r') {
			continue;
		}
		if (c == '\n') {
			lines.push_back(cur);
			cur.clear();
		} else {
			cur += c;
		}
	}
	lines.push_back(cur);
	Briefing out;
	out.title = lines.empty() ? "" : trim(lines[0]);
	int phrase = -1, anim = -1, cam = -1;
	std::vector<float> camArgs;
	std::vector<std::pair<std::string, int>> shows;
	bool nolips = false;
	for (size_t i = 1; i < lines.size(); ++i) {
		const std::string l = trim(lines[i]);
		if (!l.empty() && l[0] == '#') {
			const std::vector<std::string> w = words(l);
			const std::string d = lowerAscii(w[0]);
			if (d == "#phrase") {
				Phrase p;
				p.speaker = w.size() > 1 ? w[1] : "";
				p.actor = lowerAscii(p.speaker);
				p.n = w.size() > 2 ? toInt(w[2]) : 0;
				p.anim = anim;
				p.camera = cam;
				p.camArgs = camArgs;
				p.shows = shows;
				p.nolips = nolips;
				out.phrases.push_back(p);
				phrase = int(out.phrases.size()) - 1;
				nolips = false;
				shows.clear();
				anim = -1;
				cam = -1;
				camArgs.clear();
			} else if (d == "#nolips") {
				nolips = true;
			} else if (d == "#desc") {
				if (phrase >= 0) {
					out.phrases[size_t(phrase)].desc = trim(l.substr(5));
				}
			} else if (d == "#animation") {
				anim = w.size() > 1 ? toInt(w[1]) : -1;
			} else if (d == "#camera") {
				cam = w.size() > 1 ? toInt(w[1]) : -1;
				camArgs.clear();
				if (w.size() > 4) {
					camArgs = {float(std::atof(w[2].c_str())), float(std::atof(w[3].c_str())), float(std::atof(w[4].c_str()))};
				}
			} else if (d == "#show") {
				if (w.size() > 1) {
					const std::string a = lowerAscii(w[1]);
					if (std::find(out.actors.begin(), out.actors.end(), a) == out.actors.end()) {
						out.actors.push_back(a);
					}
					if (w.size() > 2) {
						shows.push_back({a, toInt(w[2])});
					}
				}
			} else if (d == "#hide") {
				if (w.size() > 1) {
					shows.push_back({lowerAscii(w[1]), 0});
				}
			}
		} else if (phrase >= 0 && !l.empty()) {
			std::string& t = out.phrases[size_t(phrase)].text;
			t += (t.empty() ? "" : "\n") + l;
		}
	}
	return out;
}

int topicCompare(const std::string& a, const std::string& b) {
	const size_t n = std::min(a.size(), b.size());
	for (size_t i = 0; i < n; ++i) {
		int x = int(uint8_t(a[i])), y = int(uint8_t(b[i]));
		x += x >= 65 && x <= 90 ? 32 : 0;
		y += y >= 65 && y <= 90 ? 32 : 0;
		if (x != y) {
			return x < y ? -1 : 1;
		}
	}
	return a.size() < b.size() ? -1 : a.size() > b.size() ? 1 : 0;
}

std::vector<Topic> pending(const std::vector<std::pair<std::string, float>>& vars, const std::string& unitName, int64_t unitId, bool network) {
	const std::string name = lowerAscii(unitName);
	std::vector<Topic> out;
	Topic constr;
	bool hasConstr = false;
	std::vector<std::string> seen;
	for (const auto& [key, value] : vars) {
		if (std::find(seen.begin(), seen.end(), key) != seen.end()) {
			continue;
		}
		seen.push_back(key);
		if (value != 1.0f) {
			continue;
		}
		const size_t d1 = key.find('.'), d2 = d1 == std::string::npos ? d1 : key.find('.', d1 + 1);
		if (d1 == std::string::npos || d2 == std::string::npos || key.find('.', d2 + 1) != std::string::npos || key.substr(0, d1) != "b") {
			continue;
		}
		const std::string owner = key.substr(d1 + 1, d2 - d1 - 1), id = key.substr(d2 + 1);
		if ((!name.empty() && owner == name) || script::nameId(owner) == unitId) {
			if (lowerAscii(id).rfind("constr", 0) == 0) {
				constr = {owner, id};
				hasConstr = true;
			} else {
				out.push_back({owner, id});
			}
		}
	}
	if (network) {
		std::stable_sort(out.begin(), out.end(), [](const Topic& a, const Topic& b) { return topicCompare(a.id, b.id) < 0; });
	}
	if (hasConstr) {
		out.push_back(constr);
	}
	return out;
}

Cast castOf(const std::vector<std::string>& actors, const std::function<int64_t(const std::string&)>& idOf, int64_t partner) {
	std::vector<int64_t> order;
	const int64_t hero = idOf("hero");
	if (hero >= 0) {
		order.push_back(hero);
	}
	for (const std::string& n : actors) {
		const int64_t id = idOf(n);
		if (id >= 0 && std::find(order.begin(), order.end(), id) == order.end()) {
			if (order.size() < 3) {
				order.push_back(id);
			} else {
				order[2] = id;
			}
		}
	}
	if (order.empty() && partner >= 0) {
		order.push_back(partner);
	}
	Cast c;
	c.a = order.size() > 0 ? order[0] : -1;
	c.b = order.size() > 1 ? order[1] : -1;
	c.c = order.size() > 2 ? order[2] : -1;
	return c;
}

std::string topicTitle(const std::string& id, const std::function<std::string(const std::string&)>& textOf) {
	const std::string text = textOf("briefing " + (lowerAscii(id).rfind("constr", 0) == 0 ? std::string("constr") : id));
	return trim(text.substr(0, text.find('\n')));
}

std::vector<TopicRow> visibleTopics(const std::vector<Topic>& topics, const std::function<std::string(const std::string&)>& textOf) {
	std::vector<TopicRow> out;
	for (const Topic& t : topics) {
		const std::string title = topicTitle(t.id, textOf);
		if (!title.empty()) out.push_back({t, title});
	}
	return out;
}

std::string zoneBriefing(const std::vector<std::pair<std::string, float>>& vars, const std::string& zone) {
	const std::string pre = "b." + lowerAscii(zone) + ".";
	for (const auto& v : vars) {
		if (v.second == 1.0f && v.first.rfind(pre, 0) == 0) {
			return v.first;
		}
	}
	return "";
}

std::vector<std::string> list(const DbValue& v, bool normalize) {
	std::vector<std::string> in;
	if (v.kind == DbValue::Kind::Strings) {
		in = v.strings;
	} else if (v.kind == DbValue::Kind::String) {
		size_t a = 0;
		for (size_t b = v.s.find(';'); ; b = v.s.find(';', a)) {
			in.push_back(v.s.substr(a, b == std::string::npos ? std::string::npos : b - a));
			if (b == std::string::npos) {
				break;
			}
			a = b + 1;
		}
	}
	std::vector<std::string> out;
	for (const std::string& s : in) {
		const std::string t = normalize ? lowerAscii(trim(s)) : trim(s);
		if (!t.empty()) {
			out.push_back(t);
		}
	}
	return out;
}

Reward reward(const DbRow* row) {
	Reward r;
	if (!row) {
		return r;
	}
	r.found = true;
	auto field = [row](const char* col) {
		const auto it = row->find(col);
		return it != row->end() ? it->second : DbValue();
	};
	r.experience = Database::number(*row, "unknown");
	r.money = int(Database::number(*row, "money"));
	r.giveItems = list(field("give_items"));
	r.takeItems = list(field("take_items"));
	for (const char* col : {"give_quests", "give_quests2", "open_zones", "unknown2"}) {
		const int to = std::string(col).back() == '2' ? 2 : 1;
		for (const std::string& q : list(field(col), false)) {
			r.sets.emplace_back(q, to);
		}
	}
	r.giveQuests = list(field("give_quests"));
	r.completeQuests = list(field("give_quests2"));
	r.bonus = int(Database::number(*row, "bonus"));
	return r;
}

float phraseSeconds(int nameChars, int textChars, bool first) {
	return float(13 + nameChars + textChars) * 0.05f + (first ? 1.0f : 0.0f);
}

bool phraseOver(bool voiced, bool followsPlayback, bool speechHeld, float timer) {
	if (voiced && followsPlayback) return !speechHeld;
	return timer < 0.0f;
}

void applyShows(std::vector<ItemShow>& shown, const std::vector<std::pair<std::string, int>>& shows,
	const std::function<bool(const std::string&)>& showable) {
	for (const auto& [item, n] : shows) {
		shown.erase(std::remove_if(shown.begin(), shown.end(), [&](const ItemShow& s) { return s.item == item; }), shown.end());
		if (n - 1 >= 0 && showable(item)) {
			shown.push_back({item, n - 1});
		}
	}
}

Rect showSquare(int slot) {
	return {ShowX[slot % 7] - 60, ShowY[slot % 7] - 60, 120, 120};
}

Rect showFrame(int slot) {
	return {ShowX[slot % 7] - 65, ShowY[slot % 7] - 65, 130, 130};
}

hud::ItemPlace showPlace(int slot, const Frame& frame) {
	hud::ItemPlace p;
	p.sx = ShowX[slot % 7];
	p.sy = ShowY[slot % 7];
	p.depth = 12;
	p.view = {p.sx - 120, p.sy - 120, 240, 240};
	p.pixels = {frame.x(p.view.x), frame.y(p.view.y), 240 * frame.k, 240 * frame.k};
	p.turn = hud::quatAxis(1, 0, 0, 3.14159265f);
	return p;
}

std::string speechKey(const std::function<bool(const std::string&)>& has, const std::string& id, int n, int pick) {
	const std::string key = "briefing/" + lowerAscii(id) + "/" + std::to_string(n) + ".mp3";
	if (has(key)) {
		return key;
	}
	const std::string set = (pick & 1 ? "s/" : "t/") + key;
	return has(set) ? set : std::string();
}

std::vector<Line> layout(const std::vector<Item>& items, float width, float space) {
	std::vector<Line> lines;
	const int n = int(items.size());
	int i = 0;
	while (i < n) {
		const int start = i;
		float acc = 0;
		bool parEnd = false;
		while (i < n) {
			if (items[size_t(i)].newline) {
				++i;
				parEnd = true;
				break;
			}
			acc += items[size_t(i)].width + space;
			if (acc >= width && i > start) {
				break;
			}
			++i;
		}
		Line l{start, i, parEnd, space};
		int count = 0;
		float sum = 0;
		for (int j = start; j < i; ++j) {
			if (!items[size_t(j)].newline) {
				++count;
				sum += items[size_t(j)].width;
			}
		}
		if (!parEnd && count >= 2 && i < n) {
			l.gap = std::floor((width - sum) / float(count - 1));
		}
		lines.push_back(l);
	}
	return lines;
}

void addText(std::vector<Item>& items, const std::string& text, const std::function<float(const std::string&)>& measure) {
	std::string para;
	auto flush = [&]() {
		for (const std::string& w : words(para)) {
			items.push_back({w, measure(w), false});
		}
		para.clear();
	};
	for (char c : text) {
		if (c == '\n') {
			flush();
			items.push_back({"", 0, true});
		} else {
			para += c;
		}
	}
	flush();
}

Frame fitFrame(float width, float height) {
	Frame f;
	f.k = std::min(std::max(width, 1.0f) / 800.0f, std::max(height, 1.0f) / 600.0f);
	f.ox = width * 0.5f - 400.0f * f.k;
	f.oy = height * 0.5f - 300.0f * f.k;
	return f;
}

int fontPx(float k) { return std::max(6, int(std::lround(FontEm * k))); }

float shadowPx(float k) { return std::max(1.0f, std::round(k)); }

Rect topicRow(int i) { return {210.0f, 440.0f + 24.0f * float(i), 360.0f, 24.0f}; }

Rect topicText(int i) { return {215.0f, 442.0f + 24.0f * float(i), 365.0f, 22.0f}; }

int topicAt(float x800, float y800, int top, int count) {
	for (int i = 0; i < TopicRows; ++i) {
		if (top + i < count && topicRow(i).contains(x800, y800)) {
			return top + i;
		}
	}
	return -1;
}

std::vector<Quad> frameQuads(const Rect& r, float w) {
	const float ox[4] = {r.x, r.x + r.w, r.x + r.w, r.x}, oy[4] = {r.y, r.y, r.y + r.h, r.y + r.h};
	const float ix[4] = {r.x + w, r.x + r.w - w, r.x + r.w - w, r.x + w}, iy[4] = {r.y + w, r.y + w, r.y + r.h - w, r.y + r.h - w};
	std::vector<Quad> out;
	for (int side = 0; side < 4; ++side) {
		const int a = side, b = (side + 1) % 4;
		out.push_back({{ox[a], ox[b], ix[b], ix[a]}, {oy[a], oy[b], iy[b], iy[a]}, {2, 180, 180, 2}, {254, 254, 249, 249}});
	}
	return out;
}

Stage stage(const float a[2], float facingA, const float b[2], float facingB, float camDistanceB, bool cage, const float* c) {
	Stage s;
	const float d = camDistanceB + 2.5f;
	s.a[0] = a[0];
	s.a[1] = a[1];
	s.b[0] = b[0];
	s.b[1] = b[1];
	if (cage) {
		s.b[0] = a[0] + std::cos(facingA) * d;
		s.b[1] = a[1] + std::sin(facingA) * d;
		s.moveB = true;
	} else {
		s.a[0] = b[0] + std::cos(facingB) * d;
		s.a[1] = b[1] + std::sin(facingB) * d;
		s.moveA = true;
	}
	s.angleA = std::atan2(s.b[1] - s.a[1], s.b[0] - s.a[0]);
	s.angleB = std::atan2(s.a[1] - s.b[1], s.a[0] - s.b[0]);
	if (c) {
		const float mx = (s.a[0] + s.b[0]) * 0.5f, my = (s.a[1] + s.b[1]) * 0.5f;
		s.c[0] = mx + (s.b[1] - my);
		s.c[1] = my + (mx - s.b[0]);
		s.angleC = std::atan2(my - s.c[1], mx - s.c[0]);
		s.moveC = true;
	}
	return s;
}

namespace {
struct Preset {
	char who;  // 'a', 'b', 'c' or 't' (the two-shot)
	float angle, distance, height;
};
// PRESETS by camera 1..12 (index 0 unused).
const Preset Presets[13] = {{'t', 0.0f, 3.0f, 1.5f}, {'t', 0.0f, 3.0f, 1.5f}, {'a', -0.5236f, 4.0f, 1.5f}, {'b', 0.5236f, 4.0f, 1.5f},
	{'c', 0.0f, 4.0f, 1.5f}, {'t', 0.2618f, 2.7f, 3.0f}, {'a', -0.7854f, 3.5f, 3.0f}, {'b', 0.7854f, 3.5f, 3.0f}, {'c', 0.2618f, 3.5f, 3.0f},
	{'t', -0.2618f, 2.4f, 3.0f}, {'a', -0.2618f, 3.0f, 1.0f}, {'b', 0.2618f, 3.0f, 1.0f}, {'c', -0.2618f, 3.0f, 1.0f}};
const char* const Hide[13] = {"", "", "b", "a", "", "", "b", "a", "", "", "", "", "ba"};

void normalize(float& x, float& y) {
	const float l = std::sqrt(x * x + y * y);
	if (l > 0.0f) {
		x /= l;
		y /= l;
	}
}

// DialogCamera._place.
Shot place(const ShotCast& c, char who, float angle, float dist, float h, bool relative) {
	const float* pa = c.pos[0];
	const float* pb = c.pos[1];
	const float* pc = c.pos[2];
	float tx = 0, ty = 0, tz = 0, dx = 0, dy = 0;
	if (who == 't' || (who == 'b' && !c.hasB) || (who == 'c' && !c.hasC)) {
		if (!c.hasB) {
			who = 'a';
		} else {
			tx = (pa[0] + pb[0]) * 0.5f;
			ty = (pa[1] + pb[1]) * 0.5f;
			tz = (c.z[0] + c.z[1]) * 0.5f;
			dx = pa[1] - pb[1];
			dy = pb[0] - pa[0];
			if (relative) {
				dist *= std::sqrt((pa[0] - pb[0]) * (pa[0] - pb[0]) + (pa[1] - pb[1]) * (pa[1] - pb[1]));
			}
		}
	}
	if (who != 't') {
		// The unit's own shot (a missing b or c falls back to a).
		const int u = who == 'b' && c.hasB ? 1 : who == 'c' && c.hasC ? 2 : 0;
		if (u == 0 && c.hasB) {
			dx = pb[0] - pa[0];
			dy = pb[1] - pa[1];
		} else if (u == 1) {
			dx = pa[0] - pb[0];
			dy = pa[1] - pb[1];
		} else if (u == 2) {
			dx = (pa[0] + pb[0]) * 0.5f - pc[0];
			dy = (pa[1] + pb[1]) * 0.5f - pc[1];
		} else {
			dx = std::cos(c.facingA);
			dy = std::sin(c.facingA);
		}
		normalize(dx, dy);
		tx = c.pos[u][0] + dx * c.camDistance[u];
		ty = c.pos[u][1] + dy * c.camDistance[u];
		tz = c.z[u] + c.camHeight[u];
	}
	normalize(dx, dy);
	const float cs = std::cos(angle), sn = std::sin(angle);
	Shot s;
	s.target[0] = tx;
	s.target[1] = ty;
	s.target[2] = tz;
	s.eye[0] = tx + (dx * cs + dy * sn) * dist;
	s.eye[1] = ty + (dy * cs - dx * sn) * dist;
	s.eye[2] = tz + h;
	return s;
}
}  // namespace

std::vector<std::array<float, 3>> eyeCandidates(const float eye[3], const float target[3]) {
	std::vector<std::array<float, 3>> out = {{eye[0], eye[1], eye[2]}};
	const float dx = eye[0] - target[0], dy = eye[1] - target[1], dz = eye[2] - target[2];
	const float angles[10] = {0, 30, -30, 60, -60, 90, -90, 135, -135, 180};
	for (const float scale : {1.0f, 0.75f, 0.5f}) {
		for (const float lift : {0.0f, 1.0f, 2.0f}) {
			for (const float deg : angles) {
				const float r = deg * 3.14159265f / 180.0f, cs = std::cos(r), sn = std::sin(r);
				out.push_back({target[0] + (dx * cs - dy * sn) * scale, target[1] + (dx * sn + dy * cs) * scale, target[2] + dz * scale + lift});
			}
		}
	}
	return out;
}

std::array<std::array<float, 3>, 3> probeTargets(const float eye[3], const float target[3]) {
	float sx = eye[1] - target[1], sy = target[0] - eye[0];
	normalize(sx, sy);
	sx *= 0.18f;
	sy *= 0.18f;
	return {{{target[0], target[1], target[2]}, {target[0] + sx, target[1] + sy, target[2] + 0.35f}, {target[0] - sx, target[1] - sy, target[2] + 0.35f}}};
}

bool shotIsCut(const float lastEye[3], const float lastTarget[3], const float eye[3], const float target[3], bool fromGameView) {
	if (fromGameView) return true;
	auto moved = [](const float* a, const float* b) {
		const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
		return dx * dx + dy * dy + dz * dz > CutReach * CutReach;
	};
	return moved(lastEye, eye) || moved(lastTarget, target);
}

int fallbackEye(const std::vector<int>& clearProbes, const std::vector<bool>& aboveGround) {
	int best = -1;
	for (size_t i = 0; i < clearProbes.size() && i < aboveGround.size(); ++i)
		if (aboveGround[i] && (best < 0 || clearProbes[i] > clearProbes[size_t(best)])) best = int(i);
	return best;
}

Shot shot(const ShotCast& cast, int camera, const std::vector<float>& camArgs, int speaker, bool first) {
	const auto missing = [&cast](char who) { return (who == 'b' && !cast.hasB) || (who == 'c' && !cast.hasC); };
	Shot kept;
	kept.keep = true;
	// A speaker who is not one of the shown speakers: the loop that sets the camera never matches (PAR-74d614e).
	if (speaker == NotShown) return kept;
	if (camArgs.size() >= 3) {
		const char who = camera == 2 ? 'a' : camera == 3 ? 'b' : camera == 4 ? 'c' : 't';
		if (missing(who)) return kept;  // "#camera N a d h" on an actor who is not there
		return place(cast, who, camArgs[0] * 3.14159265358979f / 180.0f, camArgs[1], camArgs[2], false);
	}
	int n = camera;
	if (n < 1) {
		n = first ? 1 : speaker == 0 ? 2 : cast.hasC && speaker == 2 ? 4 : 3;
	}
	n = n >= 1 && n <= 12 ? n : 1;
	const Preset& p = Presets[n];
	if (missing(p.who)) {
		kept.hide = Hide[n];  // ViewPreset sinks its actors before it asks for the one to view
		return kept;
	}
	Shot s = place(cast, p.who, p.angle, p.distance, p.height, p.who == 't');
	s.hide = Hide[n];
	return s;
}

int dialogueSpecial(const std::string& templateName, bool speaking, int special, uint32_t roll) {
	if (special >= 1) return special;
	static const int Speak[4] = {1, 6, 7, 8}, Listen[4] = {2, 10, 12, 13};
	if (lowerAscii(templateName) == "unhuma") return (speaking ? Speak : Listen)[roll % 4];
	return speaking ? 1 : 2;
}

MouthSpec mouthSpec(const DbRow* proto, const DbRow* race) {
	MouthSpec s;
	if (!race) return s;
	const int w = int(Database::number(*race, "mouth_width", 0)), h = int(Database::number(*race, "mouth_height", 0));
	if (w <= 0 || h <= 0) return s;
	s.name = lowerAscii(Database::text(*race, "mask")) + "mouth";
	if (int(Database::number(*race, "type_id", 0)) == 0x32) {
		char skin[8];
		std::snprintf(skin, sizeof skin, "_%02d", proto ? int(Database::number(*proto, "skin", 0)) : 0);
		s.name += skin;
	}
	s.x = float(int(Database::number(*race, "mouth_x", 0)));
	s.y = float(256 - int(Database::number(*race, "mouth_y", 0)) - h);
	s.w = float(w);
	s.h = float(h);
	return s;
}

bool mouthStrip(int imageW, int imageH, float rectW, float rectH, bool open, MouthStrip& out) {
	if (imageW <= 0 || imageH <= 0 || rectW <= 0 || rectH <= 0) return false;
	// Mouth atlases are padded to a power of two: the strip's own width rounded up, whatever the skin's density.
	int logical = 1;
	while (logical < int(rectW)) logical <<= 1;
	const float density = float(imageW) / float(logical);
	const float fx = rectW * density / float(imageW), fy = rectH * density / float(imageH);
	if (fx > 1.0f || fy > 0.5f) return false;
	out.w = int(std::lround(fx * float(imageW)));
	out.h = int(std::lround(fy * float(imageH)));
	out.x = 0;
	out.y = imageH - out.h * (open ? 2 : 1);
	return out.w > 0 && out.h > 0 && out.y >= 0;
}

Image composeMouth(const Image& base, const Image& mouth, const MouthSpec& spec, bool detailedHead, bool open, bool authoredLevel) {
	const float extent = detailedHead ? 128.0f : 256.0f;
	const float rect[4] = {spec.x / extent, (spec.y - (detailedHead ? 28.0f : 0.0f)) / extent, spec.w / extent, spec.h / extent};
	MouthStrip st;
	Image out;
	if (!base.valid() || !mouth.valid()) return out;
	if (!spec.valid() || !mouthStrip(mouth.width, mouth.height, spec.w, spec.h, open, st)) return out;
	out.width = base.width;
	out.height = base.height;
	out.name = base.name;
	out.mips.push_back(base.rgba());
	std::vector<uint8_t>& px = out.mips.front();
	const int tx = int(std::lround(rect[0] * float(base.width))), ty = int(std::lround(rect[1] * float(base.height)));
	const int tw = int(std::lround(rect[2] * float(base.width))), th = int(std::lround(rect[3] * float(base.height)));
	const std::vector<uint8_t>& src = mouth.rgba();
	auto at = [&](int x, int y, int c) {
		x = std::clamp(x, 0, st.w - 1);
		y = std::clamp(y, 0, st.h - 1);
		return float(src[(size_t(st.y + y) * size_t(mouth.width) + size_t(st.x + x)) * 4 + size_t(c)]);
	};
	for (int y = 0; y < th; ++y) {
		const int dy = ty + y;
		if (dy < 0 || dy >= base.height) continue;
		const float sy = (float(y) + 0.5f) * float(st.h) / float(th) - 0.5f;
		const int y0 = int(std::floor(sy));
		const float qy = sy - float(y0);
		for (int x = 0; x < tw; ++x) {
			const int dx = tx + x;
			if (dx < 0 || dx >= base.width) continue;
			const float sx = (float(x) + 0.5f) * float(st.w) / float(tw) - 0.5f;
			const int x0 = int(std::floor(sx));
			const float qx = sx - float(x0);
			for (int c = 0; c < 4; ++c) {
				const float v = (at(x0, y0, c) * (1 - qx) + at(x0 + 1, y0, c) * qx) * (1 - qy)
					+ (at(x0, y0 + 1, c) * (1 - qx) + at(x0 + 1, y0 + 1, c) * qx) * qy;
				px[(size_t(dy) * size_t(base.width) + size_t(dx)) * 4 + size_t(c)] = uint8_t(std::clamp(std::lround(v), 0L, 255L));
			}
		}
	}
	if (authoredLevel && base.mips.size() > 1 && base.mips[1].size() == size_t(base.width / 2) * (base.height / 2) * 4) {
		Image authored;
		authored.width = base.width / 2;
		authored.height = base.height / 2;
		authored.mips.push_back(base.mips[1]);
		Image lower = composeMouth(authored, mouth, spec, detailedHead, open);
		for (auto& level : lower.mips) out.mips.push_back(std::move(level));
	} else {
		mmp::generateMips(out);
	}
	return out;
}

}  // namespace talk
}  // namespace ei
