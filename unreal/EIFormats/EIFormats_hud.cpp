#include "EIFormats_hud.h"

#include <algorithm>
#include <cstdio>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <sstream>

namespace ei {
namespace hud {
namespace {
constexpr float Pi = 3.14159265358979f;
constexpr float Tau = 2.0f * Pi;

// Atlas point in the original's UV space -> normalized image UV (V flipped
// against the decoded image: row = 256 - v).
Vertex at(float x, float y, float u, float v, float shade = 1.0f) {
	return {x, y, u / 256.0f, (256.0f - v) / 256.0f, shade};
}

// A fan over screen angles a0..a1 (from +x, upwards) sampling the atlas round
// (uc, vc) at radius ur, turned by rot.
void disc(std::vector<Tri>& out, float ox, float oy, float r, float uc, float vc, float ur, float a0, float a1, float rot, float shade) {
	const int n = 16;
	const Vertex c = at(ox, oy, uc, vc, shade);
	Vertex prev;
	for (int i = 0; i <= n; ++i) {
		const float a = a0 + (a1 - a0) * float(i) / float(n);
		const Vertex p = at(ox + std::cos(a) * r, oy - std::sin(a) * r, uc + std::cos(a + rot) * ur, vc - std::sin(a + rot) * ur, shade);
		if (i > 0) out.push_back({c, prev, p});
		prev = p;
	}
}

// The triangle pointer sprite: (0,0) (17,11) (17,-11), atlas 104,19 / 115,2 / 93,2, its tip to the centre.
void pointer(std::vector<Tri>& out, float px, float py, float a, float s) {
	const float fx = std::cos(a), fy = -std::sin(a);
	const float sx = -fy, sy = fx;
	out.push_back({at(px, py, 104, 19), at(px + (fx * 17 + sx * 11) * s, py + (fy * 17 + sy * 11) * s, 115, 2),
		at(px + (fx * 17 - sx * 11) * s, py + (fy * 17 - sy * 11) * s, 93, 2)});
}

// in25arrow: model corners, their atlas points (image rows unflipped) and depth.
const float ArrowV[3][2] = {{0.1288f, -0.9239f}, {0.0057f, -0.7106f}, {-0.1175f, -0.9239f}};
const float ArrowUV[3][2] = {{253.5f, 246.7f}, {242.2f, 227.1f}, {230.9f, 246.7f}};
constexpr float ArrowZ = 8.106086f;
}  // namespace

float dialSize(float screenHeight) { return std::round(screenHeight * 80.0f / 600.0f); }

float ringAngle(float hour) { return Pi * 0.25f + (hour - 12.0f) / 24.0f * Tau; }

void advance(DialState& s, float dt) {
	s.phase = std::fmod(s.phase + dt, 1.0f);
	if (s.kind == DialKind::Clock && s.selected != 0) {
		s.theta += dt * (s.selected == 2 ? 1.0f : 0.5f);
		while (s.theta > Pi / 6.0f) s.theta -= Pi / 6.0f;
	}
}

int dialHit(DialKind kind, float dx, float dy, float scale) {
	const float x = std::abs(dx) / scale, y = -dy / scale;
	const float r = std::sqrt(x * x + y * y);
	if (r > DialR || y < 0) return -2;
	if (r < InnerR) return -1;
	const int n = kind == DialKind::Move ? 4 : 3;
	return std::clamp(int(std::atan2(y, x) / (Pi * 0.5f) * float(n)), 0, n - 1);
}

int tipId(DialKind kind, int hit) {
	if (hit < -1) return -1;
	if (kind == DialKind::Move) return hit == -1 ? 10500 : 10501 + hit;
	static const int clock[3] = {10400, 10402, 10403};
	return hit == -1 ? 10401 : clock[std::clamp(hit, 0, 2)];
}

int common(const std::vector<int>& values) {
	int v = -1;
	for (int x : values) v = v == -1 ? x : v == x ? v : -2;
	return v;
}

std::vector<float> arrow(float sx, float sy, float a, float scale) {
	const float k = 0.48157462f;
	const float cx = (sx * 0.0025f - 1.0f) * k * ArrowZ, cy = (sy * 0.0025f - 0.75f) * k * ArrowZ;
	const float zv = ArrowZ - 0.204f * scale;
	std::vector<float> out;
	for (const auto& v : ArrowV) {
		const float x = cx + (v[0] * std::cos(a) - v[1] * std::sin(a)) * scale;
		const float y = cy + (v[0] * std::sin(a) + v[1] * std::cos(a)) * scale;
		out.push_back((x / (zv * k) + 1.0f) / 0.0025f);
		out.push_back((y / (zv * k) + 0.75f) / 0.0025f);
	}
	return out;
}

Rect faceCell(int i, int n) { return {400.0f - float(n) * 28.0f + 56.0f * float(i), 510.0f, 56.0f, 90.0f}; }

Rect faceRect(const Rect& c) { return {c.x + 3, c.y + 3, c.w - 6, 587.0f - c.y - 5.0f}; }

std::vector<Rect> faceStrip(const std::vector<bool>& own, float room) {
	float total = 0;
	for (bool o : own) total += o ? 56.0f : 40.0f;
	const float fit = room > 0 && total > room ? std::max(room / total, 0.4f) : 1.0f;
	float x = 400.0f - total * fit * 0.5f;
	std::vector<Rect> out;
	for (bool o : own) {
		const float w = (o ? 56.0f : 40.0f) * fit, h = (o ? 90.0f : 78.0f) * fit;
		out.push_back({x, 600.0f - h, w, h});
		x += w;
	}
	return out;
}

int faceStripAt(const Layout& l, const std::vector<Rect>& cells, float px, float py) {
	for (size_t i = 0; i < cells.size(); ++i) {
		const Rect& c = cells[i];
		const Rect s{l.x(c.x), l.y(c.y), c.w * l.k(), c.h * l.k()};
		if (s.contains(px, py)) return int(i);
	}
	return -1;
}

int faceAt(const Layout& l, int n, float px, float py) {
	for (int i = 0; i < n; ++i) {
		const Rect c = faceCell(i, n);
		const Rect s{l.x(c.x), l.y(c.y), c.w * l.k(), c.h * l.k()};
		if (s.contains(px, py)) return i;
	}
	return -1;
}

void quad(std::vector<Tri>& out, const Layout& l, const Rect& d, const Rect& uv, float shade) {
	const Vertex a = at(l.x(d.x), l.y(d.y), uv.x, uv.y, shade), b = at(l.x(d.x + d.w), l.y(d.y), uv.x + uv.w, uv.y, shade);
	const Vertex c = at(l.x(d.x + d.w), l.y(d.y + d.h), uv.x + uv.w, uv.y + uv.h, shade), e = at(l.x(d.x), l.y(d.y + d.h), uv.x, uv.y + uv.h, shade);
	out.push_back({a, b, c});
	out.push_back({a, c, e});
}

// PartyFaces._strip: from -> to widened 1.5 each side by the direction's
// orthogonal (Godot's (y, -x)); the strip's UV corners in that order.
static void strip(std::vector<Tri>& out, const Layout& l, float fx, float fy, float tx, float ty, const Rect& uv) {
	const float dx = tx - fx, dy = ty - fy, len = std::sqrt(dx * dx + dy * dy);
	const float ox = dy / len * 1.5f, oy = -dx / len * 1.5f;
	const Vertex p0 = at(l.x(fx - ox), l.y(fy - oy), uv.x, uv.y), p1 = at(l.x(tx - ox), l.y(ty - oy), uv.x + uv.w, uv.y);
	const Vertex p2 = at(l.x(tx + ox), l.y(ty + oy), uv.x + uv.w, uv.y + uv.h), p3 = at(l.x(fx + ox), l.y(fy + oy), uv.x, uv.y + uv.h);
	out.push_back({p0, p1, p2});
	out.push_back({p0, p2, p3});
}

std::vector<Tri> faceCellParts(const Layout& l, const Rect& r, float health, float stamina, bool selected, bool followed) {
	std::vector<Tri> out;
	const float w = r.w - 6;
	health = std::clamp(health, 0.0f, 1.0f);
	stamina = std::clamp(stamina, 0.0f, 1.0f);
	if (health > 0) quad(out, l, {r.x + 3, 587, w * health, 5}, {9, 9, 64 * health, 13});
	if (stamina > 0) quad(out, l, {r.x + 3, 592, w * stamina, 5}, {9, 35, 64 * stamina, 13});
	if (selected) {
		// _strip: four 3 px strips along the cell's edges, 1.5 inside.
		const Rect uv{27, 96, 63, 5};
		const float ax = r.x + 1.5f, ay = r.y + 1.5f, bx = r.x + r.w - 1.5f, by = r.y + r.h - 1.5f;
		strip(out, l, r.x, ay, r.x + r.w, ay, uv);
		strip(out, l, r.x, by, r.x + r.w, by, uv);
		strip(out, l, ax, r.y, ax, r.y + r.h, uv);
		strip(out, l, bx, r.y, bx, r.y + r.h, uv);
	}
	if (followed) {
		const float cx = r.x + r.w * 0.5f;
		quad(out, l, {cx - 10, 478, 20, 20}, {34, 150, 20, 20});
	}
	return out;
}

CamPoint interfacePoint(float sx, float sy, float z) {
	return {(sx * 0.0025f - 1.0f) * InterfaceK * z, (sy * 0.0025f - 0.75f) * InterfaceK * z, z};
}

std::vector<Tri> dialFace(const DialState& d, float ox, float oy, float s) {
	std::vector<Tri> out;
	if (d.kind == DialKind::Move) {
		for (int i = 0; i < 4; ++i) {
			const float a0 = float(i) * Pi / 8.0f, a1 = float(i + 1) * Pi / 8.0f;
			const float c = i == d.selected ? 1.0f : 0.7f;
			out.push_back({at(ox, oy, 2, 254, c),
				at(ox + std::cos(a0) * DialR * s, oy - std::sin(a0) * DialR * s, std::cos(a0) * DialR + 2, 254 - std::sin(a0) * DialR, c),
				at(ox + std::cos(a1) * DialR * s, oy - std::sin(a1) * DialR * s, std::cos(a1) * DialR + 2, 254 - std::sin(a1) * DialR, c)});
		}
		const float du = d.aggression == 1 ? 0.0f : d.aggression == 0 ? 86.0f : 123.0f;
		disc(out, ox, oy, InnerR * s, 2 + du, 254, InnerR, 0.0f, Pi * 0.5f, 0.0f, 1.0f);
		return out;
	}
	// Paused: the sky ring at 1.4 - f; the pulsing scroll at f = cos(2 pi phase) x 0.3 + 0.7.
	const float f = std::cos(Tau * d.phase) * 0.3f + 0.7f;
	const float g = d.selected == 0 ? 1.4f - f : 1.0f;
	disc(out, ox, oy, DialR * s, 174, 81, DialR, Pi * 0.5f, Pi, 0.0f, 1.0f);
	disc(out, ox, oy, 65.0f * s, 174, 81, 65.0f, Pi * 0.5f, Pi, d.ringAngle, g);
	disc(out, ox, oy, InnerR * s, 174, 81, InnerR, Pi * 0.5f, Pi, 0.0f, d.pulse ? f : 1.0f);
	return out;
}

std::vector<Tri> dialMarks(const DialState& d, float ox, float oy, float s) {
	std::vector<Tri> out;
	if (d.kind == DialKind::Move) {
		if (d.selected >= 0) {
			const float a = float(d.selected * 2 + 1) * Pi / 16.0f;
			pointer(out, ox + std::cos(a) * 73.0f * s, oy - std::sin(a) * 73.0f * s, a, s);
		}
		return out;
	}
	for (int k = 0; k < 4; ++k) {
		const float a = d.theta - Pi / 12.0f - float(k) * Pi / 6.0f;
		const std::vector<float> p = arrow(800.0f + 30.0f * std::sin(a), 600.0f - 30.0f * std::cos(a), a, 0.4f);
		Vertex v[3];
		for (int i = 0; i < 3; ++i)
			v[i] = {ox + (p[size_t(i) * 2] - 800.0f) * s, oy + (p[size_t(i) * 2 + 1] - 600.0f) * s, ArrowUV[i][0] / 256.0f, ArrowUV[i][1] / 256.0f, 1.0f};
		out.push_back({v[0], v[1], v[2]});
	}
	if (d.selected >= 0 && (d.selected != 0 || d.phase > 0.5f)) {
		const float a = Pi - float(d.selected * 2 + 1) * Pi / 12.0f;
		pointer(out, ox + std::cos(a) * 73.0f * s, oy - std::sin(a) * 73.0f * s, a, s);
	}
	return out;
}

Frustum frustum(const Rect& v) {
	Frustum f;
	f.sx = 1.0f / (v.w * 0.00125f * InterfaceK);
	f.sy = 1.0f / (v.h * 0.00125f * InterfaceK);
	f.ox = ((v.x + v.w * 0.5f) * 0.0025f - 1.0f) * InterfaceK * f.sx;
	f.oy = ((v.y + v.h * 0.5f) * 0.0025f - 0.75f) * InterfaceK * f.sy;
	return f;
}

std::vector<int> weaponCellOrder(const std::vector<std::string>& weapons, const std::vector<std::string>& previous) {
	std::vector<int> order(previous.size(), -1);
	std::vector<bool> used(weapons.size(), false);
	const auto key = [](const std::string& item, bool exact) {
		return lower(exact ? item : item.substr(0, item.find('@')));
	};
	// Reserve every exact match before allowing an earlier, stale charge label
	// to use a later cell's still-current item. Match identical copies by occurrence.
	for (const bool exact : {true, false}) {
		for (size_t cell = 0; cell < previous.size(); ++cell) {
			if (order[cell] >= 0) continue;
			const std::string wanted = key(previous[cell], exact);
			for (size_t index = 0; index < weapons.size(); ++index) {
				if (!used[index] && key(weapons[index], exact) == wanted) {
					order[cell] = int(index);
					used[index] = true;
					break;
				}
			}
		}
	}
	order.erase(std::remove(order.begin(), order.end(), -1), order.end());
	for (size_t index = 0; index < weapons.size(); ++index) {
		if (!used[index]) order.push_back(int(index));
	}
	return order;
}

std::vector<std::string> weaponSlots(const std::vector<std::string>& weapons, const std::vector<std::string>& previous) {
	const std::vector<int> order = weaponCellOrder(weapons, previous);
	std::vector<std::string> out;
	const size_t count = std::min(order.size(), size_t(WeaponSlotCount));
	out.reserve(count);
	for (size_t cell = 0; cell < count; ++cell) out.push_back(weapons[size_t(order[cell])]);
	return out;
}

int selectWeaponIndex(const std::vector<std::string>& weapons, const std::string& item) {
	for (size_t i = 0; i < weapons.size(); ++i)
		if (lower(weapons[i]) == lower(item)) return i == 0 ? -1 : int(i);
	const auto uncharged = [](const std::string& s) { return lower(s.substr(0, s.find('~'))); };
	const std::string wanted = uncharged(item);
	for (size_t i = 1; i < weapons.size(); ++i)
		if (uncharged(weapons[i]) == wanted) return int(i);
	return -1;
}

Rect weaponCell(int i, float dial, float height) { return {dial + float(i) * dial * 0.5f, height - dial, dial * 0.5f, dial}; }

int weaponAt(int count, float dial, float height, float px, float py) {
	for (int i = 0; i < std::min(count, WeaponSlotCount); ++i)
		if (weaponCell(i, dial, height).contains(px, py)) return i;
	return -1;
}

ItemPlace weaponPlace(int i, bool active, float dial, float height) {
	ItemPlace p;
	p.sx = 100.0f + 40.0f * float(i);
	p.sy = active ? 540.0f : 560.0f;
	p.depth = active ? 12.0f / 0.65f : 24.0f;
	p.add = active ? 40.0f / 255.0f : 0.0f;
	p.view = {p.sx - 40.0f, p.sy - 60.0f, 80.0f, 120.0f};
	const Rect c = weaponCell(i, dial, height);
	const float k = dial / 80.0f;
	const float cx = c.x + c.w * 0.5f, cy = c.y + c.h * 0.5f - (active ? c.h * 0.25f : 0.0f);
	p.pixels = {cx - 40.0f * k, cy - 60.0f * k, 80.0f * k, 120.0f * k};
	p.turn = weaponTurn();
	return p;
}

Rect beltCell(int i, float dial, float width, float height) {
	const float c = dial * 0.625f;
	const float x0 = width - dial * 3.5f, y0 = height - dial * 1.25f;
	return {x0 + float(3 - i % 4) * c, y0 + float(1 - i / 4) * c, c, c};
}

int beltAt(unsigned filled, float dial, float width, float height, float px, float py) {
	for (int i = 0; i < BeltSlotCount; ++i)
		if ((filled >> i & 1u) && beltCell(i, dial, width, height).contains(px, py)) return i;
	return -1;
}

Rect spellCell(int i, int n, float width, float height, bool picked) {
	const float s = height * 80.0f / 600.0f, w = s * 0.5f, bottom = height - s * 90.0f / 80.0f;
	Rect r{width - w + 2, bottom - float(n - i) * w + 2, w - 4, w - 4};
	if (picked) {
		const float g = r.w * 0.075f;
		r = {r.x - g, r.y - g, r.w + 2 * g, r.h + 2 * g};
	}
	return r;
}

int spellCellAt(float x, float y, int n, float width, float height) {
	const float s = height * 80.0f / 600.0f, w = s * 0.5f, bottom = height - s * 90.0f / 80.0f;
	for (int i = 0; i < n; ++i)
		if (Rect{width - w, bottom - float(n - i) * w, w, w}.contains(x, y)) return i;
	return -1;
}

std::vector<Rect> runeRects(const Rect& cell, int count, bool ring) {
	std::vector<Rect> out;
	if (ring) {
		static const float c[8][2] = {{0.5f, 0.16f}, {0.84f, 0.16f}, {0.84f, 0.5f}, {0.84f, 0.84f}, {0.5f, 0.84f}, {0.16f, 0.84f}, {0.16f, 0.5f}, {0.16f, 0.16f}};
		const float side = std::min(cell.w, cell.h) / 6.0f;
		for (const auto& p : c) out.push_back({cell.x + cell.w * p[0] - side * 0.5f, cell.y + cell.h * p[1] - side * 0.5f, side, side});
		return out;
	}
	count = std::clamp(count, 0, 8);
	const int cols = std::min(4, count);
	const float side = cell.w / 6.0f;
	const float x0 = cell.x + cell.w * 0.5f - float(cols) * side * 0.5f, y0 = cell.y + cell.h * 0.04f;
	for (int i = 0; i < count; ++i) out.push_back({x0 + float(i % 4) * side, y0 + float(i / 4) * side, side, side});
	return out;
}

std::vector<Rect> campRuneRects(const Rect& slot) {
	static const float d[8][2] = {{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}};
	const float radius = slot.w * 0.48157462f * 0.0009375f * 550.0f, side = slot.w * 0.35f * 0.0009375f / (0.9f * 0.0025f);
	const float cx = slot.x + slot.w * 0.5f, cy = slot.y + slot.h * 0.5f;
	std::vector<Rect> out;
	for (const auto& v : d) out.push_back({cx + v[0] * radius - side * 0.5f, cy + v[1] * radius - side * 0.5f, side, side});
	return out;
}

Rect runeGlyph(int index, float atlasWidth) {
	if (index < 0 || index >= 28 || atlasWidth <= 0) return {};
	const float cell = atlasWidth / 8.0f;
	return {float(index % 8) * cell, float(index / 8) * cell, cell, cell};
}

ItemPlace beltPlace(int i, bool picked, float dial, float width, float height) {
	ItemPlace p;
	const bool bottom = i < 4;
	const float sc = bottom ? (picked ? 0.65f : 0.55f) : (picked ? 1.0f : 0.85f);
	p.sx = 695.0f - 50.0f * float(i % 4);
	p.sy = bottom ? 575.0f : 525.0f;
	p.depth = 20.0f / sc;
	p.add = picked ? 64.0f / 255.0f : 0.0f;
	p.view = {p.sx - 50.0f, p.sy - 50.0f, 100.0f, 100.0f};
	const Rect c = beltCell(i, dial, width, height);
	p.pixels = {c.x - c.w * 0.5f, c.y - c.h * 0.5f, c.w * 2.0f, c.h * 2.0f};
	p.turn = quatAxis(1, 0, 0, Pi);
	return p;
}

ItemLook weaponLook(const Database& db, const ResArchive* redress, const std::string& id) {
	static const char* Codes[] = {"sw", "ax", "dg", "sp", "hm", "bw", "cb"};
	const auto [base, material] = gear::itemId(id);
	const DbRow* row = db.find("weapons", base);
	if (!row) return {};
	const int t = int(Database::number(*row, "type_id", -1));
	if (t < 0 || t > 6) return {};
	const DbRow* mat = material.empty() ? nullptr : db.find("materials", material);
	ItemLook l;
	l.model = std::string("initwe") + Codes[t] + std::to_string(int(Database::number(*row, "texture1", 0))) + "weapon";
	l.layer = gear::equipmentLayer(db, redress, true, *row, mat, "unhuma");
	return l;
}

ItemLook itemLook(const Database& db, const ResArchive* redress, const ResArchive* textures, const std::string& id) {
	const std::string l = lower(id);
	if (l.rfind("spell:", 0) == 0 || l.rfind("keystone:", 0) == 0 || l.rfind("rune:", 0) == 0) {
		const int n = play::spellPieceTexture(db, l);
		if (n < 0) return {};
		char tex[32];
		std::snprintf(tex, sizeof(tex), l[0] == 'r' ? "modifier%04d" : l[0] == 's' ? "spell%04d" : "prototype%04d", n);
		ItemLook look;
		look.model = "initqi1item";
		look.texture = tex;
		return look;
	}
	if (l.rfind("bp:", 0) == 0) {
		// A blueprint: its prototype's figure; a weapon's or armour's in the
		// plain prototype skin "<code>_<texture1 %02d>.<texture2>".
		const std::string proto = l.substr(3);
		ItemLook look = itemLook(db, redress, textures, proto);
		const DbRow* w = db.find("weapons", proto);
		const DbRow* row = w ? w : db.find("armors", proto);
		if (look.model.empty() || !row) return look;
		static const char* WeaponCodes[] = {"sw", "ax", "dg", "sp", "hm", "bw", "cb"};
		static const char* ArmorCodes[] = {"hl", "pl", "lg", "sh", "pt", "bt", "gl"};
		const int type = int(Database::number(*row, "type_id", 0));
		if (type < 0 || type > 6) return {};
		char tex[48];
		std::snprintf(tex, sizeof(tex), "%s_%02d.%d", (w ? WeaponCodes : ArmorCodes)[type], int(Database::number(*row, "texture1", 0)),
			int(Database::number(*row, "texture2", 0)));
		look.layer.clear();
		look.texture = tex;
		return look;
	}
	const auto [base, material] = gear::itemId(id);
	if (base == "material" && !material.empty()) {
		// A material unit: "initlimt<n>item" with "material%04d", n its row
		// in the materials table.
		const std::vector<DbRow>& mats = db.table("materials");
		for (size_t n = 0; n < mats.size(); ++n) {
			if (lower(Database::text(mats[n], "name")) != lower(material)) continue;
			char tex[32];
			std::snprintf(tex, sizeof(tex), "material%04d", int(n));
			ItemLook look;
			look.model = "initlimt" + std::to_string(n) + "item";
			look.texture = tex;
			return look;
		}
		return {};
	}
	for (const char* table : {"weapons", "armors", "quick_items", "quest_items", "loot_items"}) {
		const DbRow* row = db.find(table, base);
		if (!row) continue;
		const std::string t = table;
		if (t == "weapons") return weaponLook(db, redress, id);
		if (t == "armors") {
			// "initar<hl|pl|lg|sh|pt|bt|gl><texture1>armor" with its redress layer.
			static const char* Codes[] = {"hl", "pl", "lg", "sh", "pt", "bt", "gl"};
			const int type = int(Database::number(*row, "type_id", -1));
			if (type < 0 || type > 6) return {};
			const DbRow* mat = material.empty() ? nullptr : db.find("materials", material);
			ItemLook l;
			l.model = std::string("initar") + Codes[type] + std::to_string(int(Database::number(*row, "texture1", 0))) + "armor";
			l.layer = gear::equipmentLayer(db, redress, false, *row, mat, "unhuma");
			return l;
		}
		const int n = int(Database::number(*row, "texture1", 0));
		char tex[32];
		ItemLook l;
		if (t == "loot_items") {
			std::snprintf(tex, sizeof(tex), "litem%04d", n);
			l.model = "initlitr" + std::to_string(n) + "item";
			l.texture = tex;
			return l;
		}
		std::snprintf(tex, sizeof(tex), "%s%04d", t == "quest_items" ? "quitem" : "qitem", n);
		l.model = (t == "quest_items" ? "initqu" : "initqi") + std::to_string(n) + "item";
		l.texture = tex;
		const DbRow* mat = material.empty() ? nullptr : db.find("materials", material);
		const std::string code = mat ? lower(Database::text(*mat, "code")) : std::string();
		const std::string kind = lower(Database::text(*row, "material_type"));
		if (!code.empty() && !kind.empty() && kind != "none" && textures && textures->has(l.texture + "." + code + ".mmp"))
			l.texture += "." + code;
		return l;
	}
	return {};
}

int textureCanvas(const std::string& model) {
	const std::string m = lower(model);
	if (m.rfind("initwe", 0) == 0 || m.rfind("initarhl", 0) == 0) return 128;
	if (m.rfind("initqi", 0) == 0 || m.rfind("initqu", 0) == 0 || m.rfind("initli", 0) == 0) return 64;
	return 256;
}

Vec2 canvasUV(Vec2 uv, int canvas) {
	const float k = 256.0f / float(canvas);
	return {uv.x * k, uv.y * k + 1.0f - k};
}

WeaponInfo weaponInfo(const Database& db, const std::string& id) {
	WeaponInfo w;
	const auto [base, material] = gear::itemId(id);
	const DbRow* row = db.find("weapons", base);
	if (!row) return w;
	const DbRow* mat = material.empty() ? nullptr : db.find("materials", material);
	const float m = mat ? Database::number(*mat, "damage", 1.0f) : 1.0f;
	w.damageMin = Database::number(*row, "min_damage", 1.0f) * m;
	w.damageMax = w.damageMin + Database::number(*row, "max_damage", 1.0f) * m;
	w.actions = Database::number(*row, "actions", -1.0f);
	w.range = Database::number(*row, "range", 0.0f);
	return w;
}

Quat weaponTurn() {
	// The original's float constants.
	return quatMul(quatMul(quatAxis(0, 0, 1, -0.1570796371f), quatAxis(0, 1, 0, -1.04719758f)), quatAxis(0, 0, 1, 2.35619449f));
}

Quat quatAxis(float ax, float ay, float az, float angle) {
	const float h = angle * 0.5f, sn = std::sin(h);
	return {std::cos(h), ax * sn, ay * sn, az * sn};
}

Quat quatMul(const Quat& a, const Quat& b) {
	return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}

Quat quatPow(const Quat& q, float t) {
	const float s = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
	if (s < 1e-7f) return {};
	const float angle = 2.0f * std::atan2(s, q.w);
	return quatAxis(q.x / s, q.y / s, q.z / s, angle * t);
}

void quatRotate(const Quat& q, float& x, float& y, float& z) {
	const Quat p = quatMul(quatMul(q, {0, x, y, z}), {q.w, -q.x, -q.y, -q.z});
	x = p.x;
	y = p.y;
	z = p.z;
}

ItemFit itemFit(const std::vector<Vec3>& points, const Quat& rest, const CamPoint& spin, float cell, float unitPoints, float angle) {
	ItemFit f;
	if (points.empty()) return f;
	Vec3 lo = points[0], hi = points[0];
	for (const Vec3& p : points) {
		lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
		hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
	}
	const Vec3 c{(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
	const bool turns = spin.x != 0 || spin.y != 0 || spin.z != 0;
	float bmin[3] = {0, 0, 0}, bmax[3] = {0, 0, 0};
	bool first = true;
	for (const Vec3& p : points) {
		float x = p.x - c.x, y = p.y - c.y, z = p.z - c.z;
		quatRotate(rest, x, y, z);
		float o[3] = {x, y, z}, e[3] = {0, 0, 0};
		if (turns) {
			const float d = x * spin.x + y * spin.y + z * spin.z;
			o[0] = spin.x * d;
			o[1] = spin.y * d;
			o[2] = spin.z * d;
			const float r = std::sqrt((x - o[0]) * (x - o[0]) + (y - o[1]) * (y - o[1]) + (z - o[2]) * (z - o[2]));
			e[0] = std::sqrt(std::max(0.0f, 1.0f - spin.x * spin.x)) * r;
			e[1] = std::sqrt(std::max(0.0f, 1.0f - spin.y * spin.y)) * r;
			e[2] = std::sqrt(std::max(0.0f, 1.0f - spin.z * spin.z)) * r;
		}
		for (int i = 0; i < 3; ++i) {
			bmin[i] = first ? o[i] - e[i] : std::min(bmin[i], o[i] - e[i]);
			bmax[i] = first ? o[i] + e[i] : std::max(bmax[i], o[i] + e[i]);
		}
		first = false;
	}
	// The view's height in units: the box's width or height (a square view).
	const float size = std::max(0.1f, std::max(bmax[1] - bmin[1], bmax[0] - bmin[0]) * 1.12f);
	f.extentX = bmax[0] - bmin[0];
	f.extentY = bmax[1] - bmin[1];
	const float unfitted = cell / unitPoints;
	f.scale = unfitted / std::max(size, unfitted);
	float rx = c.x, ry = c.y, rz = c.z;
	quatRotate(turns && angle != 0 ? quatMul(quatAxis(spin.x, spin.y, spin.z, angle), rest) : rest, rx, ry, rz);
	f.shift = {-(rx + (bmin[0] + bmax[0]) * 0.5f), -(ry + (bmin[1] + bmax[1]) * 0.5f), -(rz + (bmin[2] + bmax[2]) * 0.5f)};
	return f;
}

Quat placedTurn(const ItemPlace& p) {
	if (p.angle == 0 || (p.spin.x == 0 && p.spin.y == 0 && p.spin.z == 0)) return p.turn;
	return quatMul(quatAxis(p.spin.x, p.spin.y, p.spin.z, p.angle), p.turn);
}

void spinStep(ItemSpin& s, bool hovered, float dt) {
	constexpr float Tau = 6.28318531f;
	if (hovered) {
		s.speed = std::min(5.0f, s.speed + dt * 8.0f);
	} else if (s.speed >= 0.1f) {
		s.speed = std::min(5.0f, (Tau - s.angle) * 4.0f);
	} else {
		s.angle = 0;
		s.speed = 0;
		return;
	}
	s.angle += dt * s.speed;
	while (s.angle > Tau) s.angle -= Tau;
}

char updateExpression(FaceState& s, float hp, float stamina, float maxStamina, float dt) {
	if (s.lastHp >= 0.0f && hp < s.lastHp) {
		s.expression = 'c';
		s.expressionT = 0.0f;
		s.flashT = 1.0f;
	} else {
		s.flashT = std::max(0.0f, s.flashT - dt);
	}
	s.lastHp = hp;
	if (s.expression) {
		s.expressionT += dt;
		if (s.expressionT > (s.expression == 'a' ? SmileSeconds : PainSeconds)) s.expression = 0;
	}
	if (!s.expression && (maxStamina <= 0.0f || stamina / maxStamina < TiredStamina)) return 'b';
	return s.expression;
}

int flashAlpha(const FaceState& s) { return int(s.flashT * 200.0f); }

void acknowledgeFace(FaceState& s, int code, const FaceRandom& r) {
	if (code == 0x30) {
		s.expression = 'a';
		s.expressionT = 0.0f;
	} else if (code >= 0x0b && code <= 0x15) {
		beginMotion(s, FaceMotion::Shake, r);
	}
}

bool orderNods(int code) { return code >= 1 && code <= 8; }

void beginMotion(FaceState& s, FaceMotion kind, const FaceRandom& r) {
	s.motion = kind;
	s.motionT = -r.delay * 0.3f;
	if (kind == FaceMotion::Look) {
		s.look = quatMul(quatAxis(0, 1, 0, (r.yaw * 2.0f - 1.0f) * Pi / 24.0f), quatAxis(1, 0, 0, (r.pitch * 2.0f - 1.0f) * Pi / 24.0f));
		s.lookSpeed = 1.0f + 2.0f * r.speed;
	}
}

Quat updateHead(FaceState& s, bool selected, float dt, float start, const FaceRandom& r) {
	if (s.motion == FaceMotion::None && dt > 0.0f && start < dt / IdleLookEvery) beginMotion(s, FaceMotion::Look, r);
	Quat motion;
	if (s.motion != FaceMotion::None) {
		s.motionT += dt;
		if (s.motionT >= 0.0f) {
			const float duration = s.motion == FaceMotion::Look ? Tau / s.lookSpeed : s.motion == FaceMotion::Nod ? Pi / 5.0f : Tau / 5.0f;
			if (s.motionT >= duration) {
				s.motion = FaceMotion::None;
			} else if (s.motion == FaceMotion::Look) {
				motion = quatPow(s.look, 0.5f - 0.5f * std::cos(s.motionT * s.lookSpeed));
			} else {
				const float a = Pi * 0.5f * 0.1f * std::sin(5.0f * s.motionT);
				motion = s.motion == FaceMotion::Nod ? quatAxis(1, 0, 0, a) : quatAxis(0, 1, 0, a);
			}
		}
	}
	// Both ends turn about -x, so the slerp is a lerp of the angle.
	const float target = selected ? Pi / 14.0f : 0.0f;
	s.selectionAngle += (target - s.selectionAngle) * std::min(1.0f, 2.0f * dt);
	return quatMul(quatAxis(-1, 0, 0, s.selectionAngle), motion);
}
float ScrollBar::thumbY() const {
	const float y0 = rect.y + 26.0f, y1 = rect.y + rect.h - 26.0f;
	return y0 + (maxPos > 0.0f ? std::floor(pos) * (y1 - y0) / maxPos : 0.0f);
}

void ScrollBar::setPos(float v) { pos = std::clamp(v, 0.0f, maxPos); }

bool ScrollBar::press(float x, float y) {
	if (thumbRect().contains(x, y)) {
		held = 1;
		grab = y - thumbY();
	} else if (upRect().contains(x, y)) {
		held = 2;
	} else if (downRect().contains(x, y)) {
		held = 3;
	} else {
		return false;
	}
	acc = 0.0f;
	return true;
}

void ScrollBar::drag(float y) {
	const float y0 = rect.y + 26.0f, y1 = rect.y + rect.h - 26.0f;
	setPos((y - grab - y0) / (y1 - y0) * maxPos);
}

bool ScrollBar::hold(float dt) {
	acc += dt * speed * 16.0f / unit * (held == 2 ? -1.0f : 1.0f);
	const int step = int(acc);
	if (step == 0) {
		return false;
	}
	acc -= float(step);
	setPos(pos + float(step));
	return true;
}

float logOffset(float p) {
	const float e = p < 0.5f ? 2.0f * p * p : 1.0f - 2.0f * (1.0f - p) * (1.0f - p);
	return -std::floor(LogSlide * e);
}

void advanceLog(MessageLog& log, float dt) {
	const float target = log.open ? 0.0f : 1.0f, step = dt / LogSlideSeconds;
	log.slide = log.slide < target ? std::min(target, log.slide + step) : std::max(target, log.slide - step);
}

Rect logToggleRect(float slide) { return {385, std::max(0.0f, -LogSlide * slide), 30, 20}; }

static const Rect LogTabs[2] = {{185, 0, 30, 20}, {215, 0, 30, 20}};
static const Rect LogTabUV[2] = {{2, 128, 30, 20}, {2, 150, 30, 20}};

Layout logLayout(float width, float height) {
	Layout l;
	l.width = width;
	l.height = height;
	if (width >= height) return l;
	const float byHeight = std::max(height, 1.0f) / 600.0f;
	const float kt = topScale(width, height);
	l.scale = std::min(byHeight, width / 452.0f);
	l.top = std::ceil(std::max(225.0f * kt, 165.0f * kt) + 7.0f * l.scale);
	return l;
}

LogButton logButtonAt(const MessageLog& log, float x, float y) {
	if (logToggleRect(log.slide).contains(x, y)) {
		return LogButton::Toggle;
	}
	const float off = logOffset(log.slide);
	for (int i = 0; i < 2; ++i) {
		if (Rect{LogTabs[i].x, LogTabs[i].y + off, LogTabs[i].w, LogTabs[i].h}.contains(x, y)) {
			return i == 0 ? LogButton::Messages : LogButton::Items;
		}
	}
	return LogButton::None;
}

static void showMode(MessageLog& log) {
	if (log.mode == 1) {
		log.bars[1].setPos(0.0f);  // the listing opens at its top
	}
}

bool clickLog(MessageLog& log, LogButton b) {
	bool slid = false;
	if (b == LogButton::Toggle) {
		log.open = !log.open;
		slid = true;
	} else if (b == LogButton::Messages || b == LogButton::Items) {
		log.mode = b == LogButton::Items ? 1 : 0;
	}
	showMode(log);
	return slid;
}

bool keyLog(MessageLog& log, int mode) {
	bool slid = false;
	if (!log.open) {
		log.open = true;
		log.mode = mode;
		slid = true;
	} else if (log.mode != mode) {
		log.mode = mode;
	} else {
		log.open = false;
		slid = true;
	}
	showMode(log);
	return slid;
}

int logTipId(LogButton b) {
	return b == LogButton::Toggle ? 10200 : b == LogButton::Messages ? 10201 : b == LogButton::Items ? 10202 : -1;
}

// MessageLog._strip: from -> to widened width / 2 each side by the
// direction's orthogonal (Godot's (y, -x)); the UV corners in that order.
static void logStrip(std::vector<Tri>& out, const Layout& l, float off, float fx, float fy, float tx, float ty, float width, const Rect& uv) {
	const float dx = tx - fx, dy = ty - fy, len = std::sqrt(dx * dx + dy * dy);
	const float ox = dy / len * width * 0.5f, oy = -dx / len * width * 0.5f;
	const Vertex p0 = at(l.x(fx - ox), l.y(fy - oy + off), uv.x, uv.y), p1 = at(l.x(tx - ox), l.y(ty - oy + off), uv.x + uv.w, uv.y);
	const Vertex p2 = at(l.x(tx + ox), l.y(ty + oy + off), uv.x + uv.w, uv.y + uv.h), p3 = at(l.x(fx + ox), l.y(fy + oy + off), uv.x, uv.y + uv.h);
	out.push_back({p0, p1, p2});
	out.push_back({p0, p2, p3});
}

std::vector<Tri> logParts(const Layout& l, const MessageLog& log) {
	std::vector<Tri> out;
	const float off = logOffset(log.slide);
	for (int i = 0; i < 2; ++i) {
		const bool lit = (log.mode == 0) == (i == 0);
		quad(out, l, {LogTabs[i].x, LogTabs[i].y + off, LogTabs[i].w, LogTabs[i].h}, LogTabUV[i], lit ? 1.0f : 0.5f);
	}
	const Rect uvf{4, 55, 86, 5};
	logStrip(out, l, off, 180, -2.5f, 620, -2.5f, 5, uvf);
	logStrip(out, l, off, 180, 97.5f, 620, 97.5f, 5, uvf);
	logStrip(out, l, off, 182.5f, -5, 182.5f, 100, 5, uvf);
	logStrip(out, l, off, 617.5f, -5, 617.5f, 100, 5, uvf);
	// The arrow stays put: turned pi at (400, -52) when open (pointing up),
	// unturned at (400, 83) when closed (pointing down).
	const std::vector<float> p = log.open ? arrow(400, -52, Pi, 0.8f) : arrow(400, 83, 0.0f, 0.8f);
	Vertex v[3];
	for (int i = 0; i < 3; ++i) {
		v[i] = {l.x(p[size_t(i) * 2]), l.y(p[size_t(i) * 2 + 1]), ArrowUV[i][0] / 256.0f, ArrowUV[i][1] / 256.0f, 1.0f};
	}
	out.push_back({v[0], v[1], v[2]});
	return out;
}

// ---- the minimap
namespace {
constexpr Vec2 MapCentre{700, 80};

struct Mapper {
	const MapLayout& l;
	float off;
	Vertex at(float x, float y, float u, float v, float shade = 1.0f, bool fixed = false) const {
		return {l.x(x + (fixed ? 0.0f : off)), l.y(y), u / 256.0f, (256.0f - v) / 256.0f, shade};
	}
};

// Minimap._strip: from -> to widened by width / 2 each side along Godot's
// orthogonal (y, -x), the UV rect's corners in that order (slid).
void mapStrip(std::vector<Tri>& out, const Mapper& p, Vec2 f, Vec2 t, float width, const Rect& uv) {
	const float dx = t.x - f.x, dy = t.y - f.y, len = std::sqrt(dx * dx + dy * dy);
	const float ox = dy / len * width * 0.5f, oy = -dx / len * width * 0.5f;
	const Vertex p0 = p.at(f.x - ox, f.y - oy, uv.x, uv.y), p1 = p.at(t.x - ox, t.y - oy, uv.x + uv.w, uv.y);
	const Vertex p2 = p.at(t.x + ox, t.y + oy, uv.x + uv.w, uv.y + uv.h), p3 = p.at(f.x + ox, f.y + oy, uv.x, uv.y + uv.h);
	out.push_back({p0, p1, p2});
	out.push_back({p0, p2, p3});
}

// A convex polygon clipped to an axis-aligned rect (Sutherland-Hodgman).
std::vector<Vec2> clipToRect(std::vector<Vec2> poly, float x0, float y0, float x1, float y1) {
	for (int edge = 0; edge < 4 && !poly.empty(); ++edge) {
		auto inside = [&](Vec2 v) {
			return edge == 0 ? v.x >= x0 : edge == 1 ? v.x <= x1 : edge == 2 ? v.y >= y0 : v.y <= y1;
		};
		auto cross = [&](Vec2 a, Vec2 b) {
			const float t = edge < 2 ? ((edge == 0 ? x0 : x1) - a.x) / (b.x - a.x) : ((edge == 2 ? y0 : y1) - a.y) / (b.y - a.y);
			return Vec2{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
		};
		std::vector<Vec2> out;
		for (size_t i = 0; i < poly.size(); ++i) {
			const Vec2 a = poly[i], b = poly[(i + 1) % poly.size()];
			const bool ia = inside(a), ib = inside(b);
			if (ia) out.push_back(a);
			if (ia != ib) out.push_back(cross(a, b));
		}
		poly = std::move(out);
	}
	return poly;
}

void mapArrow(std::vector<Tri>& out, const MapLayout& l, const std::vector<float>& p) {
	Vertex v[3];
	for (int i = 0; i < 3; ++i) {
		v[i] = {l.x(p[size_t(i) * 2]), l.y(p[size_t(i) * 2 + 1]), ArrowUV[i][0] / 256.0f, ArrowUV[i][1] / 256.0f, 1.0f};
	}
	out.push_back({v[0], v[1], v[2]});
}

struct MapButtonDef {
	MapButton b;
	Rect rect, uv;
	int tip;
};
const MapButtonDef MapButtons[4] = {{MapButton::Toggle, {780, 0, 20, 30}, {}, 10300},
	{MapButton::North, {780, 70, 20, 30}, {34, 118, 20, 30}, 10303},
	{MapButton::In, {780, 100, 20, 30}, {25, 62, 20, 30}, 10301},
	{MapButton::Out, {780, 130, 20, 30}, {3, 62, 20, 30}, 10302}};
}  // namespace

float minimapOffset(float slide) {
	const float e = slide < 0.5f ? 2.0f * slide * slide : 1.0f - 2.0f * (1.0f - slide) * (1.0f - slide);
	return std::floor(MinimapSlide * e);
}

float minimapMaxZoom(float l) { return std::max(1.0f, 0.05f * l); }

void advanceMinimap(Minimap& m, float dt, float l, bool mouseDown) {
	m.northLit = std::max(m.northLit - dt, 0.0f);
	if (m.held == MapButton::In) m.zoom = std::min(m.zoom * std::pow(2.5f, dt), minimapMaxZoom(l));
	else if (m.held == MapButton::Out) m.zoom = std::max(m.zoom / std::pow(2.5f, dt), 1.0f);
	if (m.held != MapButton::None && !mouseDown) m.held = MapButton::None;
	const float goal = m.open ? 0.0f : 1.0f;
	if (m.slide != goal) m.slide = std::clamp(m.slide + dt * (m.open ? -1.0f : 1.0f) / MinimapSlideSeconds, 0.0f, 1.0f);
}

MapButton minimapButtonAt(const Minimap& m, float x, float y) {
	const float off = minimapOffset(m.slide);
	for (const MapButtonDef& d : MapButtons) {
		const Rect r = d.b == MapButton::Toggle ? d.rect : Rect{d.rect.x + off, d.rect.y, d.rect.w, d.rect.h};
		if (r.contains(x, y)) return d.b;
	}
	return MapButton::None;
}

bool minimapHas(const Minimap& m, float x, float y) {
	const float off = minimapOffset(m.slide);
	return Rect{780, 0, 20, 30}.contains(x, y) || Rect{780 + off, 0, 20, 160}.contains(x, y) ||
		Rect{MinimapView.x + off, MinimapView.y, MinimapView.w, MinimapView.h}.contains(x, y);
}

void toggleMinimap(Minimap& m) { m.open = !m.open; }

bool minimapFeeds(const Minimap& m) { return m.open || m.slide < 1.0f; }

void northMinimap(Minimap& m) { m.northLit = MinimapNorthSeconds; }

MapButton pressMinimap(Minimap& m, float x, float y) {
	const MapButton b = minimapButtonAt(m, x, y);
	if (b == MapButton::Toggle) toggleMinimap(m);
	else if (b == MapButton::North) northMinimap(m);
	else if (b != MapButton::None) m.held = b;
	return b;
}

int minimapTipId(MapButton b) {
	for (const MapButtonDef& d : MapButtons)
		if (d.b == b) return d.tip;
	return -1;
}

Vec2 toMinimap(Vec2 p, Vec2 c, float l, float zoom) {
	const float s = 160.0f / l * zoom;
	return {MapCentre.x + (p.x - c.x) * s, MapCentre.y - (p.y - c.y) * s};
}

Vec2 fromMinimap(Vec2 q, Vec2 c, float l, float zoom) {
	const float s = l / (160.0f * zoom);
	return {c.x + (q.x - MapCentre.x) * s, c.y - (q.y - MapCentre.y) * s};
}

bool minimapTarget(const Minimap& m, float x, float y, Vec2 c, Vec2 size, Vec2& world) {
	const float off = minimapOffset(m.slide);
	if (off >= MinimapSlide) return false;
	const float px = x - off;
	if (!MinimapView.contains(px, y)) return false;
	// The click ring: (700 - 65 sin a, 80 + 65 cos a), a = i pi / 8 (convex).
	bool inRing = true;
	for (int i = 0; i < 16 && inRing; ++i) {
		const float a0 = float(i) * Pi / 8.0f, a1 = float(i + 1) * Pi / 8.0f;
		const float ax = 700.0f - 65.0f * std::sin(a0), ay = 80.0f + 65.0f * std::cos(a0);
		const float bx = 700.0f - 65.0f * std::sin(a1), by = 80.0f + 65.0f * std::cos(a1);
		const float side = (bx - ax) * (y - ay) - (by - ay) * (px - ax);
		const float centre = (bx - ax) * (80.0f - ay) - (by - ay) * (700.0f - ax);
		inRing = side * centre >= 0.0f;
	}
	const float l = std::max(size.x, size.y);
	world = fromMinimap({px, y}, c, l, inRing ? m.zoom : 1.0f);
	return world.x > 0.0f && world.y > 0.0f && world.x < size.x && world.y < size.y;
}

std::vector<Tri> minimapPictures(const MapLayout& l, const Minimap& m, Vec2 c, Vec2 size) {
	std::vector<Tri> out;
	const float off = minimapOffset(m.slide);
	const float L = std::max(size.x, size.y);
	if (off >= MinimapSlide || L <= 0.0f) return out;
	auto vert = [&](Vec2 q, Vec2 w, float shade) { return Vertex{l.x(q.x + off), l.y(q.y), w.x / L, w.y / L, shade}; };
	// The unzoomed square: L across 160 points round c, clipped to the map.
	const float x0 = std::max(c.x - L * 0.5f, 0.0f), x1 = std::min(c.x + L * 0.5f, size.x);
	const float y0 = std::max(c.y - L * 0.5f, 0.0f), y1 = std::min(c.y + L * 0.5f, size.y);
	if (x1 > x0 && y1 > y0) {
		const Vec2 w[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
		Vertex v[4];
		for (int i = 0; i < 4; ++i) v[i] = vert(toMinimap(w[i], c, L, 1.0f), w[i], 0.8f);
		out.push_back({v[0], v[1], v[2]});
		out.push_back({v[0], v[2], v[3]});
	}
	// The zoomed 16-gon of radius 64, clipped to the map's zoomed rect.
	std::vector<Vec2> gon;
	for (int i = 0; i < 16; ++i) {
		const float a = Tau * float(i) / 16.0f;
		gon.push_back({MapCentre.x + std::cos(a) * 64.0f, MapCentre.y + std::sin(a) * 64.0f});
	}
	const Vec2 a = toMinimap({0, 0}, c, L, m.zoom), b = toMinimap(size, c, L, m.zoom);
	const std::vector<Vec2> poly = clipToRect(gon, std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
	for (size_t i = 2; i < poly.size(); ++i) {
		const Vec2 q[3] = {poly[0], poly[i - 1], poly[i]};
		Vertex v[3];
		for (int j = 0; j < 3; ++j) v[j] = vert(q[j], fromMinimap(q[j], c, L, m.zoom), 1.0f);
		out.push_back({v[0], v[1], v[2]});
	}
	return out;
}

std::vector<MarkTri> minimapMarks(const MapLayout& l, const Minimap& m, Vec2 c, float mapL, const std::vector<MapUnit>& units,
	const std::vector<Vec2>& questLights, const std::vector<Vec2>& exits, const std::vector<Vec2>& bodies) {
	std::vector<MarkTri> out;
	const float off = minimapOffset(m.slide);
	if (off >= MinimapSlide || mapL <= 0.0f) return out;
	auto tri = [&](Vec2 p0, Vec2 p1, Vec2 p2, int color) {
		MarkTri t;
		const Vec2 p[3] = {p0, p1, p2};
		for (int i = 0; i < 3; ++i) {
			t.x[i] = l.x(p[i].x + off);
			t.y[i] = l.y(p[i].y);
		}
		t.color = color;
		out.push_back(t);
	};
	for (const MapUnit& u : units) {
		const Vec2 n{(u.pos.x - c.x) * 2.0f / mapL * m.zoom, (u.pos.y - c.y) * 2.0f / mapL * m.zoom};
		if (n.x * n.x + n.y * n.y > 0.56f) continue;
		// The facing with EI y up on the screen; the base corners at +-135 degrees.
		const float dx = std::cos(u.facing), dy = -std::sin(u.facing);
		const Vec2 o{MapCentre.x + n.x * 80.0f, MapCentre.y - n.y * 80.0f};
		auto turned = [&](float a, float r) {
			return Vec2{o.x + (dx * std::cos(a) - dy * std::sin(a)) * r * 80.0f, o.y + (dx * std::sin(a) + dy * std::cos(a)) * r * 80.0f};
		};
		tri(turned(0.0f, 0.07f), turned(-0.75f * Pi, 0.04f), turned(0.75f * Pi, 0.04f), u.color);
	}
	// The non-unit marks' place: zoomed inside the zoomed disc, else on the rim of the unzoomed square, else none.
	auto place = [&](Vec2 p, Vec2& o) {
		Vec2 n{(p.x - c.x) * 2.0f / mapL, (p.y - c.y) * 2.0f / mapL};
		if ((n.x * n.x + n.y * n.y) * m.zoom * m.zoom <= 0.6f) {
			n = {n.x * m.zoom, n.y * m.zoom};
		} else if (n.x * n.x + n.y * n.y < 0.68f || std::abs(n.x) > 0.97f || std::abs(n.y) > 0.97f) {
			return false;
		}
		o = {MapCentre.x + n.x * 80.0f, MapCentre.y - n.y * 80.0f};
		return true;
	};
	auto square = [&](Vec2 p, int color) {
		Vec2 o;
		if (!place(p, o)) return;
		tri({o.x - 2.4f, o.y - 2.4f}, {o.x + 2.4f, o.y - 2.4f}, {o.x + 2.4f, o.y + 2.4f}, color);
		tri({o.x - 2.4f, o.y - 2.4f}, {o.x + 2.4f, o.y + 2.4f}, {o.x - 2.4f, o.y + 2.4f}, color);
	};
	for (const Vec2& p : questLights) square(p, 3);
	for (const Vec2& p : exits) square(p, 1);
	// 643d80: (x, y - r), (x + r, y), (x - r, y), (x, y + r) with r = 0.04 map units, green.
	constexpr float r = 0.04f * 80.0f;
	for (const Vec2& p : bodies) {
		Vec2 o;
		if (!place(p, o)) continue;
		tri({o.x, o.y - r}, {o.x + r, o.y}, {o.x - r, o.y}, 0);
		tri({o.x + r, o.y}, {o.x, o.y + r}, {o.x - r, o.y}, 0);
	}
	return out;
}

std::vector<Vec2> minimapExits(const daylight::Zone& z) {
	std::vector<Vec2> out;
	for (const daylight::ZoneExit& e : z.exits)
		if (e.hasArea && e.to != "none") out.push_back({(e.x0 + e.x1) * 0.5f, (e.y0 + e.y1) * 0.5f});
	return out;
}

float minimapHeading(Vec2 view, bool hasView, Vec2& kept) {
	if (hasView) {
		const float len2 = view.x * view.x + view.y * view.y;
		kept = len2 >= 1e-6f ? Vec2{view.x / std::sqrt(len2), view.y / std::sqrt(len2)} : Vec2{0, 1};
	}
	return std::atan2(-kept.x, -kept.y);
}

std::vector<Tri> minimapParts(const MapLayout& l, const Minimap& m, bool picture, float heading) {
	std::vector<Tri> out;
	const float off = minimapOffset(m.slide);
	const Mapper p{l, off};
	if (off < MinimapSlide && picture) {
		for (int i = 0; i < 16; ++i) {
			const float a0 = Tau * float(i) / 16.0f, a1 = Tau * float(i + 1) / 16.0f;
			mapStrip(out, p, {MapCentre.x + std::cos(a0) * 66.0f, MapCentre.y + std::sin(a0) * 66.0f},
				{MapCentre.x + std::cos(a1) * 66.0f, MapCentre.y + std::sin(a1) * 66.0f}, 3.0f, {27, 107, 64, 5});
		}
	}
	for (const MapButtonDef& d : MapButtons) {
		if (d.uv.w <= 0) continue;
		const bool lit = d.b == MapButton::North ? m.northLit > 0.0f : m.held == d.b;
		const float s = lit ? 1.0f : 0.5f;
		const Rect& r = d.rect;
		const Vertex a = p.at(r.x, r.y, d.uv.x, d.uv.y, s), b = p.at(r.x + r.w, r.y, d.uv.x + d.uv.w, d.uv.y, s);
		const Vertex c = p.at(r.x + r.w, r.y + r.h, d.uv.x + d.uv.w, d.uv.y + d.uv.h, s), e = p.at(r.x, r.y + r.h, d.uv.x, d.uv.y + d.uv.h, s);
		out.push_back({a, b, c});
		out.push_back({a, c, e});
	}
	const Rect uvf{4, 55, 86, 5};
	mapStrip(out, p, {615, -2.5f}, {805, -2.5f}, 5.0f, uvf);
	mapStrip(out, p, {615, 162.5f}, {805, 162.5f}, 5.0f, uvf);
	mapStrip(out, p, {617.5f, -5}, {617.5f, 165}, 5.0f, uvf);
	mapArrow(out, l, m.open ? arrow(850, 20, -Pi * 0.5f, 0.8f) : arrow(713, 20, Pi * 0.5f, 0.8f));
	mapArrow(out, l, arrow(694 + off, 84, heading, 0.8f));
	return out;
}

std::vector<FlyingGlyph> flyingGlyphs(float atX, float atY, int number, int flags, float ageMs,
	float viewW, float viewH, size_t sameTickIndex) {
	std::vector<FlyingGlyph> out;
	// Keep at least 18 px digits, then follow the smaller viewport scale (UiScale.fit).
	const float scale = std::max(1.5f, std::min(std::max(viewW, 1.0f) / 800.0f, std::max(viewH, 1.0f) / 600.0f));
	const float t = ageMs * 0.00033333332976326346f;  // native float32 1 / 3000
	if (t < 0.0f || t > 1.0f) return out;
	const float vw = viewW / scale, vh = viewH / scale;
	// Same-tick blows share the original trajectory but need separate glyph blocks.
	// Leave room for the longest number and for the 500 ms offset of an XP block.
	static constexpr float Columns[] = {0.0f, 100.0f, -100.0f};
	const float cx = float(int(atX / scale)) + float(int(120.0f * t)) + Columns[sameTickIndex % 3];
	const float cy = float(int(atY / scale)) + float(int(-100.0f * t)) + 52.0f * float(sameTickIndex / 3);
	const std::string text = std::to_string(std::max(number, 0));
	struct Label {
		int flag;
		float y0, y1;
	};
	static const Label Labels[3] = {{1, 59.0f, 78.0f}, {2, 78.0f, 97.0f}, {8, 97.0f, 116.0f}};
	int labels = 0;
	for (const Label& l : Labels) labels += (flags & l.flag) ? 1 : 0;
	const float w = std::max(float(text.size()) * 8.0f, labels ? 64.0f : 0.0f);
	const float h = 12.0f + float(labels) * 10.0f;
	const float bx = cx - w * 0.5f, by = cy - h * 0.5f;
	if (bx < 0.0f || by < 0.0f || bx + w > vw || by + h > vh) return out;
	auto add = [&](float x, float y, float gw, float gh, const Rect& source) {
		out.push_back({Rect{x * scale, y * scale, gw * scale, gh * scale}, source});
	};
	float x = bx + (w - float(text.size()) * 8.0f) * 0.5f;
	for (const char ch : text) {
		const int d = ch - '0';
		add(x, by, 8.0f, 12.0f, Rect{float(d & 3) * 16.0f + 0.25f, float(d >> 2) * 20.0f + 0.25f, 16.0f, 20.0f});
		x += 8.0f;
	}
	float y = by + 12.0f;
	for (const Label& l : Labels) {
		if (flags & l.flag) {
			add(bx + (w - 64.0f) * 0.5f, y, 64.0f, 10.0f, Rect{0.25f, l.y0 + 0.25f, 128.0f, l.y1 - l.y0});
			y += 10.0f;
		}
	}
	return out;
}

int tipFontPx(float areaW) {
	const int px = int(std::lround(areaW * 0.01733f));
	return px < 6 ? 6 : px;
}

Rect tipBox(float mx, float my, float textW, float textH, float areaW, float areaH) {
	const float kx = areaW / 800.0f, ky = areaH / 600.0f;
	Rect r{mx + 24.0f * kx, my + 24.0f * ky, textW + 12.0f * kx, textH + 8.0f * ky};
	if (r.x + r.w > areaW) r.x = std::max(0.0f, areaW - r.w);
	if (r.y + r.h > areaH) r.y = std::max(0.0f, my - r.h);
	return r;
}

bool TipTimer::update(double now, float x, float y, const std::string& t) {
	if (delay <= 0.0f) {
		shown = false;
		text.clear();
		return false;
	}
	if ((x != mx || y != my) && !shown) since = now;
	mx = x;
	my = y;
	if (!shown && now - since < double(delay)) return false;
	if (t.find_first_not_of(" \t\r\n") == std::string::npos) {
		shown = false;
		text.clear();
		return false;
	}
	if (t != text || !shown) {
		text = t;
		shown = true;
		return true;
	}
	return false;
}

void minimapMarkTexel(int i, int width, int height, int& px, int& py) {
	px = int((240.5f + 4.0f * float(i)) * float(width) / 256.0f);
	py = int(252.5f * float(height) / 256.0f);
}

Image gaitIcon(const Image& atlas, int g) {
	Image out;
	if (!atlas.valid() || g < 0 || g > 3) return out;
	const float scale = float(atlas.width) / 256.0f;
	const int S = int(std::lround(28.0f * scale));
	const float a0 = float(g) * 22.5f, am = (a0 + 11.25f) * 3.14159265f / 180.0f;
	const float cx = std::cos(am) * 58.0f, cy = std::sin(am) * 58.0f;  // the dial offset, y up
	out.width = out.height = S;
	out.name = "battle00 gait";
	std::vector<uint8_t> px(size_t(S) * size_t(S) * 4, 0);
	const std::vector<uint8_t>& src = atlas.rgba();
	for (int y = 0; y < S; ++y)
		for (int x = 0; x < S; ++x) {
			const float dx = cx - 14.0f + (float(x) + 0.5f) / scale, dy = cy + 14.0f - (float(y) + 0.5f) / scale;
			const float r = std::sqrt(dx * dx + dy * dy), ang = std::atan2(dy, dx) * 180.0f / 3.14159265f;
			if (r < 36.0f || r > 76.0f || ang < a0 - 1.0f || ang > a0 + 23.5f) continue;
			const int sx = int((2.0f + dx) * scale), sy = int((2.0f + dy) * scale);  // image row = 256 - v, v = 254 - dy
			if (sx < 0 || sy < 0 || sx >= atlas.width || sy >= atlas.height) continue;
			const size_t from = (size_t(sy) * size_t(atlas.width) + size_t(sx)) * 4, to = (size_t(y) * size_t(S) + size_t(x)) * 4;
			for (int c = 0; c < 4; ++c) px[to + c] = src[from + c];
		}
	out.mips.push_back(std::move(px));
	return out;
}

// ---- the unit panel
namespace {
const Rect PanelTabs[5] = {{0, 0, 20, 30}, {0, 100, 20, 30}, {0, 130, 20, 30}, {0, 160, 20, 30}, {0, 190, 20, 30}};
const Rect PanelTabUVs[5] = {{0, 0, 0, 0}, {47, 62, 20, 30}, {69, 62, 20, 30}, {3, 94, 20, 30}, {233, 112, 20, 30}};
const Vec2 PanelPartPos[6] = {{50, 35}, {50, 105}, {95, 70}, {5, 70}, {95, 140}, {5, 140}};

void panelQuad(std::vector<Tri>& out, const PanelLayout& l, float off, const Rect& d, const Rect& uv, float shade = 1.0f) {
	const Vertex a = at(l.x(d.x - off), l.y(d.y), uv.x, uv.y, shade), b = at(l.x(d.x + d.w - off), l.y(d.y), uv.x + uv.w, uv.y, shade);
	const Vertex c = at(l.x(d.x + d.w - off), l.y(d.y + d.h), uv.x + uv.w, uv.y + uv.h, shade);
	const Vertex e = at(l.x(d.x - off), l.y(d.y + d.h), uv.x, uv.y + uv.h, shade);
	out.push_back({a, b, c});
	out.push_back({a, c, e});
}

// UnitPanel._strip: from -> to widened width / 2 along Godot's (y, -x).
void panelStrip(std::vector<Tri>& out, const PanelLayout& l, float off, float fx, float fy, float tx, float ty, float width, const Rect& uv) {
	const float dx = tx - fx, dy = ty - fy, len = std::sqrt(dx * dx + dy * dy);
	const float ox = dy / len * width * 0.5f, oy = -dx / len * width * 0.5f;
	const Vertex p0 = at(l.x(fx - ox - off), l.y(fy - oy), uv.x, uv.y), p1 = at(l.x(tx - ox - off), l.y(ty - oy), uv.x + uv.w, uv.y);
	const Vertex p2 = at(l.x(tx + ox - off), l.y(ty + oy), uv.x + uv.w, uv.y + uv.h), p3 = at(l.x(fx + ox - off), l.y(fy + oy), uv.x, uv.y + uv.h);
	out.push_back({p0, p1, p2});
	out.push_back({p0, p2, p3});
}

// UnitPanel._bar: the frame, then the fill cut to the fraction.
void panelBar(std::vector<Tri>& out, const PanelLayout& l, float off, float x, float y, float w, float frac, float row, const Rect& frame) {
	panelQuad(out, l, off, {x - 5, y, w + 10, 5}, frame);
	frac = std::clamp(frac, 0.0f, 1.0f);
	if (frac > 0.0f) panelQuad(out, l, off, {x, y, w * frac, 5}, {64, row, w * frac, 5});
}
}  // namespace

Rect panelTabRect(PanelTab t) { return t == PanelTab::None ? Rect{} : PanelTabs[int(t)]; }
Rect panelTabUV(PanelTab t) { return t == PanelTab::None ? Rect{} : PanelTabUVs[int(t)]; }
int panelTipId(PanelTab t) { return t == PanelTab::None ? 0 : 10100 + int(t); }

float panelOffset(float slide) {
	const float e = slide < 0.5f ? 2.0f * slide * slide : 1.0f - 2.0f * (1.0f - slide) * (1.0f - slide);
	return std::floor(180.0f * e);
}

void advancePanel(UnitPanel& p, float dt) {
	const float to = p.open ? 0.0f : 1.0f;
	if (p.slide != to) p.slide = std::clamp(p.slide + dt * (p.open ? -1.0f : 1.0f) / 0.3f, 0.0f, 1.0f);
}

PanelTab panelTabAt(const UnitPanel& p, float x, float y) {
	const float off = panelOffset(p.slide);
	for (int i = 0; i < 5; ++i) {
		Rect r = PanelTabs[i];
		if (i > 0) r.x -= off;
		if (r.contains(x, y)) return PanelTab(i);
	}
	return PanelTab::None;
}

bool clickPanel(UnitPanel& p, PanelTab t) {
	if (t == PanelTab::None) return false;
	if (t == PanelTab::Toggle) {
		p.open = !p.open;
		return true;
	}
	p.view = t;
	p.open = true;
	return false;
}

bool keyPanel(UnitPanel& p, PanelTab view) {
	if (p.open && p.view != view) {
		p.view = view;
		return false;
	}
	p.open = !p.open;
	p.view = view;
	return true;
}

Vec2 panelPartPos(int i) { return i >= 0 && i < 6 ? PanelPartPos[i] : Vec2{}; }

float panelPartRow(float f) { return f > 2.0f / 3.0f ? 126.0f : f > 1.0f / 3.0f ? 133.0f : 140.0f; }

std::vector<Rect> panelRuler(float height) {
	std::vector<Rect> out;
	if (!(height > 0.0f) || !std::isfinite(height)) return out;
	const float s = 15.0f / height;
	const float top = 220.0f - s * 220.0f;
	for (int i = 0; i < 20; ++i) out.push_back({20, top + float(i) * 11.0f * s, 5, 11.0f * s});
	return out;
}

Rect panelText(const UnitPanel& p, const Rect& r) { return {r.x + 20.0f - panelOffset(p.slide), r.y, r.w, r.h}; }

std::vector<Tri> panelParts(const PanelLayout& l, const UnitPanel& p, const PanelUnit& u, PanelTab hover) {
	std::vector<Tri> out;
	const float off = panelOffset(p.slide);
	for (int i = 1; i < 5; ++i) {
		const float shade = int(p.view) == i ? 1.0f : (int(hover) == i ? 0.85f : 0.5f);
		panelQuad(out, l, off, PanelTabs[i], PanelTabUVs[i], shade);
	}
	const std::vector<float> a = p.open ? arrow(-50, 20, Pi * 0.5f, 0.8f) : arrow(87, 20, -Pi * 0.5f, 0.8f);
	Vertex v[3];
	for (int i = 0; i < 3; ++i) v[i] = {l.x(a[size_t(i) * 2]), l.y(a[size_t(i) * 2 + 1]), ArrowUV[i][0] / 256.0f, ArrowUV[i][1] / 256.0f, 1.0f};
	out.push_back({v[0], v[1], v[2]});
	const Rect uvf{4, 55, 86, 5};
	if (off < 180.0f) {
		if (u.present && p.view == PanelTab::Parts) {
			for (int i = 0; i < 6; ++i) {
				if (u.partState[i] == 0) continue;
				const float f = u.partLost[i] ? 0.0f : std::clamp(u.partFraction[i], 0.0f, 1.0f);
				panelBar(out, l, off, PanelPartPos[i].x + 25, PanelPartPos[i].y + 15, 50, f, panelPartRow(f), {59, 119, 60, 5});
			}
		}
		if (u.present && (p.view == PanelTab::General || p.view == PanelTab::Parts)) {
			panelBar(out, l, off, 40, 190, 100, u.health, 154, {59, 147, 110, 5});
			if (u.party) panelBar(out, l, off, 40, 205, 100, u.stamina, 161, {59, 147, 110, 5});
		}
		if (u.present && p.view == PanelTab::General)
			for (const Rect& r : panelRuler(u.ruler)) panelQuad(out, l, off, r, {85.5f, 2.5f, 5, 40});
		if (u.present && p.view == PanelTab::Effects && u.effects > 6) panelQuad(out, l, off, {164, 204, 16, 16}, {211, 2, 16, 16});
		panelStrip(out, l, off, -5, -2.5f, 185, -2.5f, 5, uvf);
		panelStrip(out, l, off, -5, 222.5f, 185, 222.5f, 5, uvf);
	}
	panelStrip(out, l, off, 182.5f, -5, 182.5f, 225, 5, uvf);
	return out;
}

namespace {
int panelFistp(float x) {
	const float f = std::floor(x);
	const float d = x - f;
	return d > 0.5f || (d == 0.5f && (int(f) % 2) != 0) ? int(f) + 1 : int(f);
}
}  // namespace

std::array<float, 7> panelArmor(const std::array<float, 7>& natural, bool named, float absorption, const int partType[6],
		const bool partCounts[6], const std::array<std::array<float, 7>, 4>& partArmor) {
	static const float Weight[4] = {10, 30, 15, 15};
	std::array<float, 7> out{};
	for (int t = 0; t < 7; ++t) out[size_t(t)] = float(panelFistp(natural[size_t(t)]) & 65535);
	if (!named) {
		for (float& v : out) v *= absorption;
		return out;
	}
	std::array<double, 7> sums{};
	double ws = 0;
	for (int i = 0; i < 6; ++i) {
		const int type = partType[i];
		if (!partCounts[i] || type < 0 || type > 3) continue;
		for (int t = 0; t < 7; ++t) sums[size_t(t)] += Weight[type] * double(panelFistp(partArmor[size_t(type)][size_t(t)]) & 65535);
		ws += Weight[type];
	}
	const double inverse = ws > 0 ? 1.0 / ws : 0.0;
	for (int t = 0; t < 7; ++t) out[size_t(t)] += float(sums[size_t(t)] * inverse);
	return out;
}

float panelSpeed(float raceSpeed, float tuningMove, float legFactor) {
	const int sb = std::min(255, panelFistp(raceSpeed * 255.0f / 2.0f));
	const int fb = std::min(255, panelFistp(tuningMove * legFactor * 25.5f));
	return float(sb) * 2.0f / 255.0f * (float(fb) * 10.0f / 255.0f);
}

void panelArmorLists(const std::array<float, 7>& armor, std::vector<int>& above, std::vector<int>& below) {
	for (int t = 0; t < 6; ++t) {
		if (armor[size_t(t)] > armor[6]) above.push_back(t);
		else if (armor[size_t(t)] < armor[6]) below.push_back(t);
	}
}

std::string panelConsiderKey(int unitLevel, int ownLevel) {
	const int d = std::clamp(unitLevel - ownLevel, -25, 25);
	return d >= 0 ? "string consider_more" + std::to_string(d) : "string consider_less" + std::to_string(-d);
}

int panelBestDamage(const std::vector<float>& types) {
	int best = -1;
	for (size_t t = 0; t < types.size(); ++t)
		if (best < 0 || types[t] > types[size_t(best)]) best = int(t);
	return best;
}

std::string panelEffectSpell(const std::string& effect) { return effect == "invisible" ? "invisibility" : effect; }

Rect panelEffectIcon(int i) { return {28, 38.0f + 30.0f * float(i), 24, 24}; }
Rect panelEffectName(int i) { return {40, 35.0f + 30.0f * float(i), 115, 15}; }
Rect panelEffectTime(int i) { return {40, 50.0f + 30.0f * float(i), 115, 15}; }
int panelEffectSteps(int ticks) { return int(float(ticks) / 15.0f); }

float panelBuffSide(int count) { return count > 0 ? std::min(24.0f, 150.0f / float(count) - 2.0f) : 24.0f; }

Rect panelBuffIcon(int i, float side) { return {178.0f - side, 28.0f + (side + 2.0f) * float(i), side, side}; }

// GameUnit.TICK in double precision, as the remake rounds it.
int panelBuffSeconds(int ticks) { return int(std::ceil(double(std::max(0, ticks)) * 0.055)); }

int panelBuffFontPx(float side, float k) { return std::max(6, int(std::lround(std::min(12.0f, side * 0.5f) * k))); }

CamPoint panelFigurePoint(float infoScale, float altitude) {
	const float b = infoScale == 0.0f ? 1.0f : infoScale;
	CamPoint c = interfacePoint(100.0f, 200.0f, 9.0f);
	c.y += altitude / b;
	return c;
}

Quat panelFigureTurn() {
	const float h = Pi * 0.5f;
	return quatMul(quatMul(quatAxis(0, 0, 1, h * 0.05f), quatAxis(1, 0, 0, h * 1.15f)), quatAxis(0, 0, 1, h * 0.4f));
}

float panelFigureScale(float infoScale) { return 1.0f / (infoScale == 0.0f ? 1.0f : infoScale); }

MessageBoxLayout messageBox(float titleH, float messageH, bool okOnly) {
	MessageBoxLayout l;
	const float h = titleH + messageH + 60.0f;
	l.top = std::floor((550.0f - h) / 2.0f);
	l.bottom = l.top + h;
	l.panel = {200, l.top, 400, h};
	l.frame = {195, l.top - 5, 410, h + 10};
	l.title = {215, l.top + 15, MessageWrap, titleH};
	l.message = {215, l.top + titleH + 30, MessageWrap, messageH};
	l.ok = {okOnly ? 363.0f : 263.0f, l.bottom + 26, 74, 48};
	l.cancel = {463, l.bottom + 26, 74, 48};
	return l;
}

}  // namespace hud

namespace credits {
std::vector<Line> parseRtf(const Bytes& rtf, const std::function<std::string(const std::string&)>& decode) {
	const std::string src(rtf.begin(), rtf.end());
	std::vector<Line> out;
	std::vector<uint32_t> colors;
	// The colour table: entries split at ';', the first (auto) white.
	const size_t ct = src.find("{\\colortbl");
	if (ct != std::string::npos) {
		const size_t end = src.find('}', ct);
		const std::string body = src.substr(ct + 10, end == std::string::npos ? std::string::npos : end - ct - 10);
		size_t a = 0;
		while (a <= body.size()) {
			const size_t b = std::min(body.find(';', a), body.size());
			const std::string entry = body.substr(a, b - a);
			auto num = [&entry](const char* key) {
				const size_t p = entry.find(key);
				return p == std::string::npos ? 0 : std::atoi(entry.c_str() + p + std::strlen(key));
			};
			colors.push_back(entry.find("\\red") != std::string::npos ? uint32_t(num("\\red") << 16 | num("\\green") << 8 | num("\\blue")) : 0xffffffu);
			if (b >= body.size()) break;
			a = b + 1;
		}
	}
	struct State {
		bool b = false;
		int fs = 24, cf = 0;
	};
	State st;
	std::vector<State> stack;
	int depth = 0, skip = -1;
	std::string line;
	Line fmt;
	bool fmtSet = false;
	auto visible = [&line]() { return line.find_first_not_of(" \t") != std::string::npos; };
	auto put = [&](char c) {
		if (!visible() && c != ' ') {
			fmt.bold = st.b;
			fmt.fs = st.fs;
			fmt.color = st.cf > 0 && size_t(st.cf) < colors.size() ? colors[size_t(st.cf)] : 0xd9d9ccu;
			fmtSet = true;
		}
		line += c;
	};
	auto emit = [&]() {
		size_t a = line.find_first_not_of(" \t");
		size_t b = line.find_last_not_of(" \t");
		Line l = fmtSet ? fmt : Line{};
		l.text = a == std::string::npos ? std::string() : decode(line.substr(a, b - a + 1));
		out.push_back(l);
		line.clear();
		fmtSet = false;
	};
	for (size_t i = 0; i < src.size();) {
		const char ch = src[i];
		if (ch == '{') {
			++depth;
			stack.push_back(st);
			const std::string rest = src.substr(i + 1, 12);
			if (skip < 0 && (rest.rfind("\\*", 0) == 0 || rest.rfind("\\fonttbl", 0) == 0 || rest.rfind("\\colortbl", 0) == 0 ||
								 rest.rfind("\\stylesheet", 0) == 0 || rest.rfind("\\info", 0) == 0))
				skip = depth;
			++i;
		} else if (ch == '}') {
			if (skip == depth) skip = -1;
			--depth;
			if (!stack.empty()) {
				st = stack.back();
				stack.pop_back();
			}
			++i;
		} else if (ch == '\\') {
			if (++i >= src.size()) break;
			const char c2 = src[i];
			if (c2 == '\'') {
				if (skip < 0 && i + 2 < src.size()) put(char(std::strtol(src.substr(i + 1, 2).c_str(), nullptr, 16)));
				i += 3;
				continue;
			}
			if (!std::isalpha(static_cast<unsigned char>(c2))) {
				if (skip < 0 && (c2 == '\\' || c2 == '{' || c2 == '}')) put(c2);
				++i;
				continue;
			}
			size_t j = i;
			while (j < src.size() && std::isalpha(static_cast<unsigned char>(src[j]))) ++j;
			const std::string word = src.substr(i, j - i);
			size_t k = j;
			if (k < src.size() && (src[k] == '-' || std::isdigit(static_cast<unsigned char>(src[k])))) {
				++k;
				while (k < src.size() && std::isdigit(static_cast<unsigned char>(src[k]))) ++k;
			}
			const std::string arg = src.substr(j, k - j);
			if (k < src.size() && src[k] == ' ') ++k;
			i = k;
			if (skip >= 0) continue;
			if (word == "par") emit();
			else if (word == "b") st.b = arg != "0";
			else if (word == "fs") st.fs = std::atoi(arg.c_str());
			else if (word == "cf") st.cf = std::atoi(arg.c_str());
			else if (word == "plain") st = State{};
			else if (word == "tab") put(' ');
		} else if (ch == '\n' || ch == '\r') {
			++i;
		} else {
			if (skip < 0) put(ch);
			++i;
		}
	}
	emit();
	return out;
}

Scroll parseScroll(const std::string& text) {
	Scroll s;
	std::istringstream in(text);
	std::string tag, file;
	float speed = 0;
	if (in >> tag >> speed >> file && tag == "#scroll") {
		s.speed = speed;
		s.file = file;
	}
	return s;
}

int advance(int offTwips, float dt, float speed) { return int(double(offTwips) + double(dt) / 0.055 * double(speed)); }

int fontPx(int fs) { return std::max(1, int(std::lround(double(fs) * 2.0 / 3.0))); }

std::vector<Line> graphicsCredits(bool nvidiaDlss, bool rtxdi, bool amdFsr) {
	std::vector<Line> out;
	if (!nvidiaDlss && !rtxdi && !amdFsr) return out;
	auto add = [&](const char* text, int fs) { Line l; l.text = text; l.fs = fs; out.push_back(l); };
	auto blank = [&] { add("", 24); };
	add("Graphics technologies", 39);
	blank();
	if (nvidiaDlss || rtxdi) {
		if (nvidiaDlss) add("NVIDIA DLSS Super Resolution and NVIDIA DLSS Ray Reconstruction.", 30);
		if (rtxdi) add("NVIDIA RTXDI: ReSTIR direct-light sampling for path tracing.", 30);
		add("This software contains source code provided by NVIDIA Corporation.", 24);
		blank();
		add("NVIDIA, the NVIDIA logo, GeForce RTX and DLSS are trademarks and/or registered trademarks of NVIDIA Corporation in the U.S. and other countries.", 24);
		blank();
		blank();
	}
	if (amdFsr) {
		add("AMD FSR Upscaling and AMD FSR Frame Generation via AMD FidelityFX SDK.", 30);
		add("AMD, the AMD Arrow logo, AMD FSR and combinations thereof are trademarks of Advanced Micro Devices, Inc.", 24);
		blank();
	}
	add("Full license and copyright notices are included in the licenses folder.", 24);
	blank();
	blank();
	blank();
	return out;
}

bool finished(float yPx, float textH, float boxH) { return yPx < -textH - 1000.0f / 15.0f - boxH; }

std::vector<std::string> iniMovies(const std::string& ini, const std::string& section) {
	auto lowerTrim = [](std::string s) {
		const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
		s = a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
		for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
		return s;
	};
	std::vector<std::string> out;
	std::istringstream in(ini);
	std::string line, cur;
	const std::string want = lowerTrim(section);
	while (std::getline(in, line)) {
		const std::string l = lowerTrim(line);
		if (l.size() >= 2 && l.front() == '[' && l.back() == ']') {
			cur = l.substr(1, l.size() - 2);
		} else if (cur == want && l.rfind("movies=", 0) == 0) {
			std::istringstream list(l.substr(7));
			std::string m;
			while (std::getline(list, m, ',')) {
				m = lowerTrim(m);
				const size_t dot = m.rfind('.');
				const size_t slash = m.find_last_of("/\\");
				if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) m = m.substr(0, dot);
				if (slash != std::string::npos) m = m.substr(slash + 1);
				if (!m.empty()) out.push_back(m);
			}
		}
	}
	return out;
}
}  // namespace credits

namespace menu {
const std::array<Board, 6> Boards = {{
	{"NewGame", "button01_new_game", "new", 1},
	{"LoadGame", "button02_load_game", "load", 3},
	{"ExitGame", "button08_exit", "exit", 5},
	{"Options", "button04_options", "options", 7},
	{"Credits", "button06_credits", "credits", 11},
	{"Multiplayer", "button03_multiplayer", "multiplayer", 9},
}};

Vec2 to800(float x, float y, float w, float h) {
	const float k = 600.0f / std::max(h, 1.0f);
	return {400.0f + (x - w * 0.5f) * k, y * k};
}

std::array<float, 4> windowRect(const std::array<float, 4>& r, float w, float h) {
	const float k = std::max(h, 1.0f) / 600.0f;
	return {w * 0.5f + (r[0] - 400.0f) * k, r[1] * k, w * 0.5f + (r[2] - 400.0f) * k, r[3] * k};
}

int boardAt(const std::vector<std::array<float, 4>>& rects, float x800, float y800) {
	for (size_t i = 0; i < rects.size(); ++i) {
		const auto& r = rects[i];
		if (x800 >= r[0] && y800 >= r[1] && x800 < r[2] && y800 < r[3]) return int(i);
	}
	return -1;
}

int closestBoardAt(const std::vector<std::array<float, 4>>& rects, float x800, float y800) {
	int selected = -1;
	float distance = std::numeric_limits<float>::max();
	for (size_t i = 0; i < rects.size(); ++i) {
		const auto& r = rects[i];
		if (x800 < r[0] || y800 < r[1] || x800 >= r[2] || y800 >= r[3]) continue;
		const float fromCenter = std::abs(y800 - (r[1] + r[3]) * 0.5f);
		if (fromCenter >= distance) continue;
		distance = fromCenter;
		selected = int(i);
	}
	return selected;
}

std::vector<std::array<float, 4>> regRects(const reg::File& menusReg) {
	std::vector<std::array<float, 4>> out;
	const auto sec = menusReg.find("MainMenu");
	for (const Board& b : Boards) {
		std::array<float, 4> r{};
		if (sec != menusReg.end()) {
			const auto it = sec->second.find(b.reg);
			if (it != sec->second.end() && it->second.numbers.size() == 4)
				for (int k = 0; k < 4; ++k) r[size_t(k)] = float(it->second.numbers[size_t(k)]);
		}
		if (std::string(b.reg) == "Multiplayer" && r[2] <= r[0] && r[3] <= r[1]) r = {354.0f, 265.0f, 495.0f, 308.0f};
		out.push_back(r);
	}
	return out;
}

CamPose camPose(const Bytes& cam) {
	CamPose p;
	if (cam.size() < 36) return p;
	auto f = [&cam](size_t at) {
		float v;
		std::memcpy(&v, cam.data() + at, 4);
		return v;
	};
	p.pos = {f(8), f(12), f(16)};
	p.rot = {f(20), f(24), f(28), f(32)};
	// EISpace.quat: LiA's first key is not of unit length, and a skewed view hides the signpost's top.
	const float lengthSquared = p.rot.w * p.rot.w + p.rot.x * p.rot.x + p.rot.y * p.rot.y + p.rot.z * p.rot.z;
	if (lengthSquared > 0.000001f) {
		const float length = std::sqrt(lengthSquared);
		p.rot = {p.rot.w / length, p.rot.x / length, p.rot.y / length, p.rot.z / length};
	} else {
		p.rot = Quat{};
	}
	p.valid = true;
	return p;
}

bool rainAtStart(float hour, bool bit) { return bit && hour < 7.0f; }
int rainChange(int lastHour, int hour, bool bit) {
	if (hour == lastHour || !bit) return -1;
	return hour == 0 ? 1 : hour == 7 ? 0 : -1;
}
bool strikeWindow(float hour, bool bit) {
	const bool day = hour > 7.0f && hour < 21.0f;
	return bit && !day && int(hour) < 6;
}
bool strikeTry(uint32_t r) { return r % 41u == 4u; }
weather::Strike strike(const std::function<uint32_t()>& rand) {
	weather::Strike s;
	const float x = weather::randf(rand()) * 20.0f;
	const float y = weather::randf(rand()) * 60.0f;
	s.tx = x;
	s.ty = y;
	s.tz = 17.0f;
	s.x = x + weather::randf(rand()) * 4.0f - 2.0f;
	s.y = y + weather::randf(rand()) * 4.0f - 2.0f;
	s.z = 1.0f;
	s.thunderOnly = (rand() & 3u) == 0;
	s.sound = int(rand() % (s.thunderOnly ? 4u : 3u)) + 1;
	return s;
}
SetupLayout setup(float titleH, float summaryH, float labelH, float help0H, float help1H, float w, float h) {
	constexpr float Pad = 24, Gap = 16, CardPad = 16, CardGap = 12, Button = 46;
	SetupLayout l;
	l.w = w;
	l.h = h;
	const float inner = w - 2 * Pad;
	l.title = {Pad, Pad, inner, titleH};
	l.summary = {Pad, l.title.y + titleH + Gap, inner, summaryH};
	const float cx = Pad + CardPad, cw = inner - 2 * CardPad;
	float y = l.summary.y + summaryH + Gap + CardPad;
	l.label = {cx, y, cw, labelH};
	y += labelH + CardGap;
	const float helps[2] = {help0H, help1H};
	for (int i = 0; i < 2; ++i) {
		l.choice[i] = {cx, y, cw, Button};
		y += Button + CardGap;
		l.help[i] = {cx, y, cw, helps[i]};
		y += helps[i] + (i == 0 ? CardGap : 0.0f);
	}
	l.card = {Pad, l.label.y - CardPad, inner, y + CardPad - (l.label.y - CardPad)};
	const float bw = (inner - CardGap) * 0.5f;
	l.back = {Pad, h - Pad - Button, bw, Button};
	l.start = {Pad + bw + CardGap, h - Pad - Button, bw, Button};
	l.mods = {Pad, l.card.y + l.card.h + Gap, inner, Button};
	l.status = {Pad, l.mods.y + Button + Gap, inner, std::max(0.0f, l.back.y - Gap - (l.mods.y + Button + Gap))};
	return l;
}
float setupScale(float safeW, float safeH) { return std::clamp(std::min(safeW / 1248.0f, safeH / 768.0f), 1.0f, 3.0f); }
hud::Rect setupSurface(float viewW, float viewH, float scale) {
	const float sw = std::max(viewW - 32.0f, 1.0f), sh = std::max(viewH - 32.0f, 1.0f);
	const float w = std::min(650.0f, sw / scale) * scale, h = std::min(590.0f, sh / scale) * scale;
	return {16.0f + (sw - w) * 0.5f, 16.0f + (sh - h) * 0.5f, w, h};
}
bool multiplayerBoardNeeded(const reg::File& menusReg) {
	const auto section = menusReg.find("MainMenu");
	if (section == menusReg.end()) return false;
	const auto entry = section->second.find("Multiplayer");
	if (entry == section->second.end() || entry->second.numbers.size() != 4) return true;
	const auto& v = entry->second.numbers;
	return int(v[0]) == int(v[2]) && int(v[1]) == int(v[3]);
}
void clearBoardCaption(std::vector<uint8_t>& rgba, int width, int height, int k) {
	constexpr int StoneA = 140, StoneB = 165;
	const int span = (StoneB - StoneA) * k, period = 2 * span;
	for (int y = BoardCaptionY * k; y < (BoardCaptionY + BoardCaptionH) * k && y < height; ++y) {
		for (int x = BoardCaptionX * k; x < (BoardCaptionX + BoardCaptionW) * k && x < width; ++x) {
			const int m = (x - BoardCaptionX * k) % period;
			const int source = m < span ? StoneB * k - 1 - m : StoneA * k + (m - span);
			for (int c = 0; c < 4; ++c) rgba[size_t(y * width + x) * 4 + size_t(c)] = rgba[size_t(y * width + source) * 4 + size_t(c)];
		}
	}
}
int setupHit(const SetupLayout& l, float x, float y) {
	const hud::Rect* rs[4] = {&l.choice[0], &l.choice[1], &l.back, &l.start};
	for (int i = 0; i < 4; ++i) {
		const hud::Rect& r = *rs[i];
		if (x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h) return i;
	}
	return -1;
}
}  // namespace menu

namespace saves {
namespace {
void put32(Bytes& b, uint32_t v) {
	for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
}
void putStr(Bytes& b, const std::string& s) {
	b.insert(b.end(), s.begin(), s.end());
	b.push_back(0);
}
struct Reader {
	const Bytes& b;
	size_t at = 0;
	bool ok = true;
	uint32_t u32() {
		if (at + 4 > b.size()) { ok = false; return 0; }
		uint32_t v = 0;
		for (int i = 0; i < 4; ++i) v |= uint32_t(b[at + size_t(i)]) << (8 * i);
		at += 4;
		return v;
	}
	std::string str() {
		std::string s;
		while (at < b.size() && b[at] != 0) s += char(b[at++]);
		if (at < b.size()) ++at;
		return s;
	}
};
}  // namespace

Bytes writeInfo(const Info& info) {
	Bytes b;
	put32(b, 0x111);
	put32(b, 3);
	uint32_t g = 0;
	std::memcpy(&g, &info.gtime, 4);
	put32(b, g);
	putStr(b, info.allod);
	putStr(b, info.zone);
	put32(b, info.time);
	putStr(b, info.name);
	return b;
}

Info readInfo(const Bytes& b) {
	Info info;
	Reader r{b};
	if (r.u32() != 0x111 || !r.ok) return info;
	const uint32_t version = r.u32();
	if (!r.ok || version > 3) return info;
	const uint32_t g = r.u32();
	std::memcpy(&info.gtime, &g, 4);
	info.allod = r.str();
	info.zone = r.str();
	if (version > 1) info.time = r.u32();
	if (version > 2) info.name = r.str();
	info.valid = r.ok;
	return info;
}

std::string newSlot(const std::vector<std::string>& slots) {
	int n = 0;
	for (const std::string& s : slots)
		if (s.size() > 4 && s.compare(0, 4, "save") == 0) n = std::max(n, std::atoi(s.c_str() + 4));
	return "save" + std::to_string(n + 1);
}

bool isProtected(const std::string& slot) {
	return slot == "quick" || slot == "autosave" || slot == "saveq" || slot == "savea" || slot == "saveb";
}

std::string dayText(float gtime, const std::string& dayWord) {
	const int m = int(gtime * 60.0f);
	char buf[96];
	std::snprintf(buf, sizeof(buf), "%s  %d,  %d:%02d", dayWord.c_str(), m / 1440 + 1, (m % 1440) / 60, m % 60);
	return buf;
}

std::string dateText(int day, int month, int hour, int minute) {
	char buf[32];
	std::snprintf(buf, sizeof(buf), "%02d/%02d, %02d:%02d", day, month, hour, minute);
	return buf;
}

hud::Rect rowRect(int k) { return {108.0f, 108.0f + 24.0f * float(k), 262.0f, 24.0f}; }
int maxTop(int count) { return std::max(0, count - Rows); }

std::pair<int, int> shotSize(int frameW, int frameH) {
	if (frameW <= 0 || frameH <= 0) return {0, 0};
	const double s = std::min({1.0, double(frameW) / 1024.0, double(frameH) / 768.0});
	return {std::max(1, int(std::lround(1024.0 * s))), std::max(1, int(std::lround(768.0 * s)))};
}

float thumbY(int top, int count) {
	const int m = maxTop(count);
	return BarRect.y + 26.0f + (m > 0 ? float(top) * (BarRect.h - 52.0f) / float(m) : 0.0f);
}

int dragTop(float y, float grab, int count) {
	const int m = maxTop(count);
	const float y0 = BarRect.y + 26.0f, y1 = BarRect.y + BarRect.h - 26.0f;
	return std::clamp(int((y - grab - y0) * float(m) / (y1 - y0)), 0, m);
}

HitAt hit(float x, float y, int top, int count) {
	if (OkRect.contains(x, y)) return {Hit::Ok};
	if (CancelRect.contains(x, y)) return {Hit::Cancel};
	if (DeleteRect.contains(x, y)) return {Hit::Delete};
	const hud::Rect column{BarRect.x + BarRect.w - 10.0f, BarRect.y, 10.0f, BarRect.h};
	if (column.contains(x, y)) {
		const float ty = thumbY(top, count);
		if (maxTop(count) > 0 && y >= ty - 14.0f && y < ty + 14.0f) return {Hit::Thumb};
		if (y < BarRect.y + 12.0f) return {Hit::Up};
		if (y >= BarRect.y + BarRect.h - 12.0f) return {Hit::Down};
		return {Hit::Track};
	}
	for (int k = 0; k < Rows; ++k)
		if (rowRect(k).contains(x, y) && top + k < count) return {Hit::Row, top + k};
	return {};
}

float boardDrop(float t, bool save) {
	t = std::clamp(t, 0.0f, 1.0f);
	const float e = t < 0.5f ? 2.0f * t * t : 1.0f - 2.0f * (1.0f - t) * (1.0f - t);
	return (save ? 80.0f : 150.0f) * (1.0f - e);
}
}  // namespace saves

namespace esc {
const std::array<Board, 5> Boards = {{
	{"SaveGame", "save", "save", 3},
	{"LoadGame", "load", "load", 4},
	{"ResumeGame", "return2game", "resume", 6},
	{"ExitMM", "exit2mainmenu", "exit", 7},
	{"Options", "options", "options", 5},
}};

std::vector<std::array<float, 4>> regRects(const reg::File& menusReg) {
	std::vector<std::array<float, 4>> out;
	const auto sec = menusReg.find("EscMenu");
	for (const Board& b : Boards) {
		std::array<float, 4> r{};
		if (sec != menusReg.end()) {
			const auto it = sec->second.find(b.reg);
			if (it != sec->second.end() && it->second.numbers.size() == 4)
				for (int k = 0; k < 4; ++k) r[size_t(k)] = float(it->second.numbers[size_t(k)]);
		}
		out.push_back(r);
	}
	return out;
}
}  // namespace esc

namespace travel {
Vec3 viewPoint(const Vec3& p, float angle) {
	// RotZ(angle) then RotX(Tilt), then the pivot at (400, 280) depth 10.
	const float cz = std::cos(angle), sz = std::sin(angle);
	const float x1 = p.x * cz - p.y * sz, y1 = p.x * sz + p.y * cz, z1 = p.z;
	const float cx = std::cos(Tilt), sx = std::sin(Tilt);
	const float y2 = y1 * cx - z1 * sx, z2 = y1 * sx + z1 * cx;
	const hud::CamPoint o = hud::interfacePoint(CenterX, CenterY, Dist);
	return {o.x + x1, o.y + y2, o.z + z2};
}

bool project(const Vec3& v, float& x800, float& y800) {
	if (v.z <= 1e-4f) return false;
	x800 = (v.x / (hud::InterfaceK * v.z) + 1.0f) / 0.0025f;
	y800 = (v.y / (hud::InterfaceK * v.z) + 0.75f) / 0.0025f;
	return true;
}

int pickPiece(const std::vector<std::vector<Vec3>>& pieces, float angle, float px, float py) {
	int hit = -1;
	float best = 1e30f;
	for (size_t i = 0; i < pieces.size(); ++i) {
		const std::vector<Vec3>& t = pieces[i];
		for (size_t k = 0; k + 2 < t.size(); k += 3) {
			float sx[3], sy[3], sz[3];
			bool ok = true;
			for (int j = 0; j < 3 && ok; ++j) {
				const Vec3 v = viewPoint(t[k + size_t(j)], angle);
				ok = project(v, sx[j], sy[j]);
				sz[j] = v.z;
			}
			if (!ok) continue;
			const float d = (sy[1] - sy[2]) * (sx[0] - sx[2]) + (sx[2] - sx[1]) * (sy[0] - sy[2]);
			if (std::fabs(d) < 1e-9f) continue;
			const float a = ((sy[1] - sy[2]) * (px - sx[2]) + (sx[2] - sx[1]) * (py - sy[2])) / d;
			const float b = ((sy[2] - sy[0]) * (px - sx[2]) + (sx[0] - sx[2]) * (py - sy[2])) / d;
			const float c = 1.0f - a - b;
			if (a < 0 || b < 0 || c < 0) continue;
			// AUD-4d90c30: the depth under the point is perspective-correct (1 / z interpolates linearly on screen);
			// a linear mix of the corners' depths put a sloped piece behind a flat one it covers (Godot compares the
			// ray's hit distances).
			const float w = a / sz[0] + b / sz[1] + c / sz[2];
			if (w <= 0.0f) continue;
			const float z = 1.0f / w;
			if (z < best) {
				best = z;
				hit = int(i);
			}
		}
	}
	return hit;
}

std::vector<Vec3> figureTriangles(const FigModel& model, const Vec3& complexion, const Vec3& at, float scale) {
	std::vector<Vec3> out;
	std::map<std::string, Vec3> offsets;
	for (const auto& part : model.parts) {
		Vec3 local = fig::bonePos(part.bone, complexion);
		const auto parent = offsets.find(part.parent);
		if (parent != offsets.end()) local = {local.x + parent->second.x, local.y + parent->second.y, local.z + parent->second.z};
		offsets[part.name] = local;
		if (!part.hasFig) continue;
		const FigMesh m = fig::build(part.fig, complexion);
		for (const uint32_t i : m.indices) {
			if (i >= m.positions.size()) continue;
			const Vec3& p = m.positions[i];
			out.push_back({at.x + (p.x + local.x) * scale, at.y + (p.y + local.y) * scale, at.z + (p.z + local.z) * scale});
		}
	}
	return out;
}

hud::Rect anchored(const hud::Rect& r, float width800) {
	// _r: the left half to the window's left edge, the right half to its right edge.
	const float left = 400.0f - width800 * 0.5f;
	return {r.x >= 400.0f ? left + width800 - (800.0f - r.x) : left + r.x, r.y, r.w, r.h};
}

int buttonAt(float x, float y, float width800, bool noCamp) {
	const hud::Rect rs[3] = {{737, 537, 48, 48}, {689, 537, 48, 48}, {15, 525, 92, 60}};
	for (int i = 0; i < 3; ++i) {
		if (i == 2 && noCamp) continue;
		if (anchored(rs[i], width800).contains(x, y)) return i;
	}
	return -1;
}

std::string dayLine(float gtime, const std::string& dayWord) {
	const int mins = int(std::fmod(gtime, 24.0f) * 60.0f);
	char buf[96];
	std::snprintf(buf, sizeof(buf), "%s  %d,  %d:%02d", dayWord.c_str(), int(gtime / 24.0f) + 1, mins / 60, mins % 60);
	return buf;
}
}  // namespace travel

namespace objectives {
hud::Rect rowRect(int k) { return {60.0f, 30.0f + 24.0f * float(k), 300.0f, 24.0f}; }

Picture picture(int sx, int sy) {
	const float w = float(std::max(sx, 1)), h = float(std::max(sy, 1)), m = std::max(w, h);
	Picture p;
	const float hw = w / m * 150.0f, hh = h / m * 150.0f;
	p.rect = {PicX - hw, PicY - hh, hw * 2.0f, hh * 2.0f};
	p.uv[0] = 0.0f;
	p.uv[1] = 256.0f * (1.0f - h / m);
	p.uv[2] = 256.0f * w / m;
	p.uv[3] = 256.0f;
	return p;
}

Vec2 zonePoint(const Vec2& p, int sx, int sy) {
	const float w = float(std::max(sx, 1)) * 32.0f, h = float(std::max(sy, 1)) * 32.0f, m = std::max(w, h);
	return {PicX + (p.x - w * 0.5f) * 300.0f / m, PicY - (p.y - h * 0.5f) * 300.0f / m};
}

Vec2 edgeDir(const Vec2& p, int sx, int sy) {
	const float w = float(std::max(sx, 1)), h = float(std::max(sy, 1));
	const float dx = (p.x - w * 16.0f) / (w * 32.0f), dy = (p.y - h * 16.0f) / (h * 32.0f);
	if (std::fabs(dx) <= std::fabs(dy)) return dy <= 0.0f ? Vec2{0, 1} : Vec2{0, -1};
	return dx > 0.0f ? Vec2{1, 0} : Vec2{-1, 0};
}

std::array<Vec2, 3> triangle(const Vec2& at, const Vec2& dir, float scale) {
	// Vector2.orthogonal(): (y, -x).
	const Vec2 side{dir.y, -dir.x};
	return {at, Vec2{at.x + (dir.x * 20.0f - side.x * 10.0f) * scale, at.y + (dir.y * 20.0f - side.y * 10.0f) * scale},
		Vec2{at.x + (dir.x * 20.0f + side.x * 10.0f) * scale, at.y + (dir.y * 20.0f + side.y * 10.0f) * scale}};
}

std::vector<Entrance> entrances(const daylight::Zone& z, const std::function<bool(int, float&)>& ok, bool travel, int& selected) {
	std::vector<Entrance> out;
	selected = -1;
	float best = 1e30f;
	for (size_t i = 0; i < z.exits.size(); ++i) {
		const daylight::ZoneExit& ex = z.exits[i];
		if (ex.to.empty() || ex.to == "none" || !ex.hasDeploy) continue;
		Entrance e;
		e.n = int(i) + 1;
		const Vec2 c{ex.deploy[0], ex.deploy[1]};
		e.at = zonePoint(c, z.sectorsX, z.sectorsY);
		e.dir = edgeDir(c, z.sectorsX, z.sectorsY);
		e.ok = ok(e.n, e.hours);
		if (travel && e.ok && e.hours < best) {
			best = e.hours;
			selected = int(out.size());
		}
		out.push_back(e);
	}
	return out;
}

static const std::string& displayZone(const play::QuestVar& q, const QuestZones& archiveZones) {
	const auto it = archiveZones.find(q.zone);
	return q.zone == q.quest && it != archiveZones.end() ? it->second : q.zone;
}

QuestZones questRows(const std::vector<std::pair<std::string, float>>& vars, const std::string& zone, const QuestZones& archiveZones) {
	QuestZones out;
	for (const auto& [k, v] : vars) {
		const play::QuestVar q = play::questVar(k);
		if (!q.valid || q.objective >= 0 || std::fabs(v) <= 1e-6f || displayZone(q, archiveZones) != zone) continue;
		// An explicit campaign key wins if a mod defines both forms.
		if (q.zone == zone || !out.count(q.quest)) out[q.quest] = q.zone;
	}
	return out;
}

std::vector<std::string> browseZones(const std::vector<std::pair<std::string, float>>& vars, const std::function<std::string(const std::string&)>& allodOf,
	const std::string& allod, const std::string& lastQuest, const QuestZones& archiveZones, bool filterByAllod) {
	std::vector<std::string> out;
	for (const auto& [k, v] : vars) {
		const play::QuestVar q = play::questVar(k);
		if (!q.valid || q.objective >= 0 || std::fabs(v - 1.0f) > 1e-6f) continue;
		const std::string& z = displayZone(q, archiveZones);
		if (std::find(out.begin(), out.end(), z) != out.end() || (filterByAllod && allodOf(z) != allod)) continue;
		out.push_back(z);
	}
	if (out.empty() && !lastQuest.empty())
		for (const auto& [k, v] : vars) {
			const play::QuestVar q = play::questVar(k);
			if (q.valid && q.objective < 0 && q.quest == lastQuest) {
				out.push_back(displayZone(q, archiveZones));
				break;
			}
		}
	return out;
}

std::vector<Vec2> areaPoints(const std::vector<Vec2>& campaignPlaces, const std::vector<Vec2>& archivePlaces, int sectorsX, int sectorsY) {
	std::vector<Vec2> out;
	for (const Vec2& point : campaignPlaces.empty() ? archivePlaces : campaignPlaces) out.push_back(zonePoint(point, sectorsX, sectorsY));
	return out;
}

std::vector<Line> description(const play::QuestDoc& doc, float exp, float money, const Labels& labels, const std::map<int, float>& states) {
	std::vector<Line> out;
	out.push_back({{doc.text, 0xe4d7a7u}});
	if (exp > 0.0f) out.push_back({{labels.exp + " " + std::to_string(int(exp)), 0xffffffu}});
	if (money > 0.0f) out.push_back({{labels.money + " " + std::to_string(int(money)), 0xffffffu}});
	for (const auto& [n, o] : doc.objectives) {
		const auto it = states.find(n);
		const int st = it == states.end() ? 0 : int(it->second);
		if (st == 0) continue;
		Line title{{o.title, 0xffb331u}};
		if (st == 2) title.push_back({labels.completed, 0x74dc01u});
		if (st == 3) title.push_back({labels.failed, 0xff6048u});
		out.push_back(title);
		out.push_back({});
		out.push_back({{o.text, 0xe4d7a7u}});
		out.push_back({});
	}
	return out;
}

HitAt hit(float x, float y, bool travel, bool canTravel, bool browse, int top, int count, const std::vector<Entrance>& es, const std::vector<Vec2>& areas) {
	if (!travel) {
		if (CloseRect.contains(x, y)) return {Hit::Close};
		if (browse && PrevRect.contains(x, y)) return {Hit::Prev};
		if (browse && NextRect.contains(x, y)) return {Hit::Next};
	} else {
		if (canTravel && OkRect.contains(x, y)) return {Hit::Ok};
		if (BackRect.contains(x, y)) return {Hit::Back};
	}
	for (int k = 0; k < Rows; ++k)
		if (top + k < count && rowRect(k).contains(x, y)) return {Hit::Row, top + k};
	for (size_t i = 0; i < es.size(); ++i) {
		const Vec2 c{es[i].at.x + es[i].dir.x * 10.0f, es[i].at.y + es[i].dir.y * 10.0f};
		if (hud::Rect{c.x - 10.0f, c.y - 10.0f, 20.0f, 20.0f}.contains(x, y)) return {Hit::Entrance, int(i)};
	}
	for (const Vec2& a : areas)
		if (hud::Rect{a.x - 10.0f, a.y - 10.0f, 20.0f, 20.0f}.contains(x, y)) return {Hit::Area};
	return {};
}
}  // namespace objectives

namespace hud {
DeathNoticeLayout deathNotice(float titleH, float messageH, float hintH, int buttons) {
	constexpr float X = 245, W = 310, Top = 112, BtnW = 92, BtnH = 20;
	DeathNoticeLayout l;
	const float by = Top + 6 + titleH + 2 + messageH + hintH + 6;
	const int n = std::max(buttons, 1);
	const float gap = n > 1 ? (W - 20 - BtnW * float(n)) / float(n - 1) : 0.0f;
	for (int i = 0; i < buttons; ++i) l.buttons.push_back({X + 10 + float(i) * (BtnW + gap), by, BtnW, BtnH});
	l.panel = {X, Top, W, by + BtnH + 7 - Top};
	l.frame = {X - 5, Top - 5, W + 10, l.panel.h + 10};
	l.title = {X + 10, Top + 6, W - 20, titleH};
	l.message = {X + 10, Top + 8 + titleH, W - 20, messageH};
	l.hint = {X + 10, by - 6 - hintH + 2, W - 20, hintH};
	return l;
}

int deathNoticeHit(const DeathNoticeLayout& l, float x, float y) {
	for (size_t i = 0; i < l.buttons.size(); ++i) {
		if (l.buttons[i].contains(x, y)) return int(i);
	}
	return -1;
}

bool deathNoticeTakes(const DeathNoticeLayout& l, float x, float y) { return l.frame.contains(x, y); }

int messageBoxHit(const MessageBoxLayout& l, bool okOnly, float x, float y) {
	if (l.ok.contains(x, y))
		return 1;
	return !okOnly && l.cancel.contains(x, y) ? 0 : -1;
}
}  // namespace hud
}  // namespace ei
