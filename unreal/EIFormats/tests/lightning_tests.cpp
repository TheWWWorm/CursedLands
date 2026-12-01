// The lightning bolt geometry (EIFormats_lightning.h) against the remake's
// FxLightning / LightningGeometryKernel rules, with synthetic noise tables.
#include "../EIFormats_lightning.h"
#include "ei_test.h"

#include <cstring>

using namespace ei::lightning;

namespace {
// A constant randi() that counts its draws.
Rand constant(uint32_t value, int& count) {
	return [value, &count]() { ++count; return value; };
}
// A scripted randi() stream that repeats `values`.
Rand script(std::vector<uint32_t> values, int& count) {
	return [values, &count]() { return values[size_t(count++) % values.size()]; };
}
// A varied randi() stream (Knuth multiplicative hash of the draw number).
Rand varied(int& count) {
	return [&count]() { return uint32_t(++count) * 2654435761u; };
}
bool nearV(ei::Vec3 p, float x, float y, float z, float eps = 1e-3f) {
	return near(p.x, x, eps) && near(p.y, y, eps) && near(p.z, z, eps);
}
Key key(int first, int second, float wx, float wy) {
	Key k;
	k.first = first; k.second = second; k.wx = wx; k.wy = wy;
	return k;
}
}  // namespace

EI_TEST_CASE(testLightningSetup, "lightning setup") {
	// _amp and the main width: param > 0 / 0 / < 0 (the weather bolt -7).
	CHECK(near(amplitude(2.0), 1.5f) && near(amplitude(0.0), 2.0f) && near(amplitude(WeatherParam), 1.0f));
	CHECK(near(float(mainWidth(2.0)), 2.0f) && near(float(mainWidth(0.0)), 4.0f) && near(float(mainWidth(-7.0)), 10.5f));
	// _key: (u2, u2) normalised to the amplitude, then the two coarse tables r % 16.
	int n = 0;
	Key k = newKey(script({0xC0000000u, 0x40000000u, 37, 18}, n), 1.5f);
	CHECK(n == 4 && k.first == 5 && k.second == 2);
	CHECK(near(k.wx, 1.0606602f) && near(k.wy, -1.0606602f));
	// A (near) zero direction is (amplitude, 0).
	n = 0;
	k = newKey(script({0x80000000u, 0x80000000u, 3, 20}, n), 2.0f);
	CHECK(k.first == 3 && k.second == 4 && near(k.wx, 2.0f) && near(k.wy, 0.0f));
	// Seven sub-bolts: the main bolt, then the six BRANCH_F branches; 181 draws.
	n = 0;
	const ei::Vec3 a{0, 0, 0}, b{10, 0, 0};
	std::vector<Bolt> bolts = newBolts(a, b, 2.0, constant(0x80000000u, n));
	CHECK(n == 181 && bolts.size() == 7);
	CHECK(near(bolts[0].f, 0.0f) && near(float(bolts[0].width), 2.0f) && near(bolts[0].band, 0.0f));
	const float f[7] = {0.0f, 0.2f, 0.3f, 0.5f, 0.8f, 0.9f, 0.9f};
	for (int i = 0; i < 7; ++i) CHECK(near(bolts[i].f, f[i]));
	// Branch width (0.7 + u01 x 0.8) x |param| x 0.5 with u01 = 0.5.
	CHECK(near(float(bolts[1].width), 1.1f) && near(float(bolts[6].width), 1.1f));
	CHECK(near(bolts[1].keys[0][0].wx, 1.5f) && bolts[1].keys[1][2].first == 0);
	n = 0;
	bolts = newBolts(a, b, -7.0, constant(0x80000000u, n));
	CHECK(n == 181 && near(float(bolts[0].width), 10.5f) && near(float(bolts[3].width), 3.85f));
	CHECK(near(bolts[0].keys[0][0].wx, 1.0f));
	// Param 0: six full-length bolts shifted by (u2, u2, u2) x 0.05 x L, width
	// 2.45 + u01 x 2.8, band (r & 3) x 0.25; 199 draws.
	n = 0;
	bolts = newBolts(a, b, 0.0, constant(0xC0000002u, n));
	CHECK(n == 199 && bolts.size() == 7);
	CHECK(near(float(bolts[0].width), 4.0f) && nearV(bolts[0].shift, 0, 0, 0) && near(bolts[0].band, 0.5f));
	for (int i = 1; i < 7; ++i) {
		CHECK(near(bolts[i].f, 0.0f) && near(float(bolts[i].width), 4.55f));
		CHECK(nearV(bolts[i].shift, 0.25f, 0.25f, 0.25f));
	}
	CHECK(near(bolts[2].keys[0][1].wx, 1.4142135f) && near(bolts[2].keys[0][1].wy, 1.4142135f));
}

EI_TEST_CASE(testLightningKeys, "lightning keys") {
	int n = 0;
	const Rand rand = varied(n);
	Lightning l = create({0, 0, 0}, {12, 0, 0}, 3.0, rand);
	CHECK(n == 181 && near(l.amp, 1.5f) && l.tick == 0 && l.until == -1);
	const Bolt before = l.bolts[3];
	for (int i = 0; i < 3; ++i) updateTick(l, rand);
	CHECK(n == 181 && l.tick == 3);
	// Tick 4: every bolt and axis drops key 0 and appends a new key (7 x 2 x 4 draws).
	updateTick(l, rand);
	CHECK(n == 181 + 56);
	for (int ax = 0; ax < 2; ++ax) {
		CHECK(l.bolts[3].keys[ax][0].first == before.keys[ax][1].first && near(l.bolts[3].keys[ax][0].wx, before.keys[ax][1].wx));
		CHECK(l.bolts[3].keys[ax][1].first == before.keys[ax][2].first && near(l.bolts[3].keys[ax][1].wy, before.keys[ax][2].wy));
		const Key& fresh = l.bolts[3].keys[ax][2];
		CHECK(near(std::sqrt(fresh.wx * fresh.wx + fresh.wy * fresh.wy), 1.5f) && fresh.first < 16 && fresh.second < 16);
	}
	for (int i = 0; i < 4; ++i) updateTick(l, rand);
	CHECK(n == 181 + 112 && l.tick == 8);
	// Each frame draws two fine tables per sub-bolt.
	NoiseTables tables{};
	const std::vector<Ribbon> r = ribbons(l, 0.5, tables, rand);
	CHECK(n == 181 + 112 + 14 && r.size() == 7);
	int m = 0;
	const std::array<int, 2> fine = fineTables(script({35, 0xFFFFFFFFu}, m));
	CHECK(m == 2 && fine[0] == 19 && fine[1] == 31);
}

EI_TEST_CASE(testLightningPoints, "lightning points") {
	CHECK(segmentCount(8.0) == 48 && segmentCount(9.99) == 48 && segmentCount(10.0) == 48);
	CHECK(segmentCount(12.0) == 60 && segmentCount(12.5) == 60 && segmentCount(13.0) == 64);
	CHECK(segmentCount(14.0) == 68 && segmentCount(14.5) == 72 && segmentCount(15.0) == 72 && segmentCount(40.0) == 72);
	// Quadratic B-spline weights of fmod(tick + frac, 4) / 4.
	std::array<double, 3> w = splineWeights(2, 0.0);
	CHECK(near(float(w[0]), 0.125f) && near(float(w[1]), 0.75f) && near(float(w[2]), 0.125f));
	w = splineWeights(4, 0.0);
	CHECK(near(float(w[0]), 0.5f) && near(float(w[1]), 0.5f) && near(float(w[2]), 0.0f));
	w = splineWeights(7, 0.5);
	CHECK(near(float(w[0]), 0.0078125f) && near(float(w[1]), 0.609375f) && near(float(w[2]), 0.3828125f));

	// Constant / ramp tables: coarse 1, 3, 4 = 1, 2, 4; fine 16 = 0.01 i, fine 17 = 0.5.
	NoiseTables tables{};
	for (int i = 0; i < TableSize; ++i) {
		tables[1][i] = 1.0f; tables[3][i] = 2.0f; tables[4][i] = 4.0f;
		tables[16][i] = 0.01f * float(i); tables[17][i] = 0.5f;
	}
	Bolt bolt;
	bolt.keys[0] = {key(1, 0, 1, 0), key(3, 0, 1, 0), key(4, 0, 1, 0)};
	bolt.keys[1] = {key(0, 0, 1, 1), key(0, 0, 1, 1), key(0, 0, 1, 1)};
	// d = (20, 0, 0): P = (0, -20, -1.332), Q = normalize(d x P) |P| = (0, 1.332, -20);
	// t 0.5: off0 = 0.125 + 0.75 x 2 + 0.125 x 4 + 0.01 i, off1 = 0.5.
	const ei::Vec3 a{1, 2, 3}, b{21, 2, 3};
	std::vector<ei::Vec3> p = points(a, b, bolt, 2, 0.0, tables, {16, 17});
	CHECK(p.size() == 73);
	CHECK(nearV(p[0], 1.0f, 2.0f - 20.0f * 2.125f + 0.666f, 3.0f - 1.332f * 2.125f - 10.0f));
	CHECK(nearV(p[10], 1.0f + 200.0f / 72.0f, -41.834f, 3.0f - 1.332f * 2.225f - 10.0f));
	CHECK(nearV(p[72], 21.0f, 2.0f - 20.0f * 2.845f + 0.666f, 3.0f - 1.332f * 2.845f - 10.0f));
	// Out-of-range fine table: nothing.
	CHECK(points(a, b, bolt, 2, 0.0, tables, {16, 32}).empty());

	// Branches start at b.lerp(a, f); shifted bolts move both ends.
	NoiseTables zero{};
	Bolt branch;
	branch.f = 0.2f;
	p = points(a, b, branch, 0, 0.0, zero, {16, 16});
	CHECK(p.size() == 49 && nearV(p[0], 17.0f, 2.0f, 3.0f) && nearV(p[48], 21.0f, 2.0f, 3.0f));
	Bolt shifted;
	shifted.shift = {0, 0, 1};
	p = points(a, b, shifted, 0, 0.0, zero, {16, 16});
	CHECK(p.size() == 73 && nearV(p[0], 1.0f, 2.0f, 4.0f) && nearV(p[72], 21.0f, 2.0f, 4.0f) && nearV(p[36], 11.0f, 2.0f, 4.0f));

	// The key shift is continuous: tick 3 frac -> 1 equals tick 4 after advanceKeys.
	NoiseTables ramp{};
	for (int t = 0; t < TableCount; ++t)
		for (int i = 0; i < TableSize; ++i) ramp[t][i] = std::sin(0.7f * float(t) + 0.05f * float(i)) * 0.1f;
	int n = 0;
	std::vector<Bolt> bolts = newBolts(a, b, 2.0, varied(n));
	const std::vector<ei::Vec3> late = points(a, b, bolts[0], 3, 0.99999, ramp, {20, 25});
	advanceKeys(bolts, 1.5f, varied(n));
	const std::vector<ei::Vec3> early = points(a, b, bolts[0], 4, 0.0, ramp, {20, 25});
	CHECK(late.size() == early.size());
	bool same = true;
	for (size_t i = 0; i < late.size(); ++i) same = same && nearV(late[i], early[i].x, early[i].y, early[i].z, 1e-3f);
	CHECK(same);
}

EI_TEST_CASE(testLightningRibbon, "lightning ribbon") {
	NoiseTables zero{};
	Bolt bolt;
	bolt.width = 2.5;
	bolt.band = 0.5f;
	const std::vector<ei::Vec3> p = points({0, 0, 0}, {10, 0, 0}, bolt, 0, 0.0, zero, {16, 16});
	CHECK(p.size() == 49);
	// param >= 0: tu repeats 0.6 per chord metre from 0, tv the bolt's band.
	Ribbon r = ribbon(p, bolt, 3.0);
	CHECK(r.points.size() == 49 && near(float(r.repeat), 6.0f) && near(float(r.width), 2.5f));
	CHECK(near(r.tv0, 0.5f) && near(r.tv1, 0.75f));
	CHECK(near(r.points[0].tu, 0.0f) && near(r.points[1].tu, 0.125f) && near(r.points[48].tu, 6.0f));
	// The bolt fades out over its end segments.
	CHECK(near(r.points[0].alpha, 0.0f) && near(r.points[48].alpha, 0.0f));
	CHECK(near(r.points[1].alpha, 1.0f) && near(r.points[47].alpha, 1.0f));
	// param < 0: no repeat, fixed tu 0.875, band 0.
	r = ribbon(p, bolt, -7.0);
	CHECK(near(float(r.repeat), 0.0f) && near(r.tv0, 0.0f) && near(r.tv1, 0.25f));
	CHECK(near(r.points[0].tu, 0.875f) && near(r.points[30].tu, 0.875f) && near(r.points[48].tu, 0.875f));
	// Half-width width x 15 x RHW pixels, RHW = 1 / (sin(pi/7) x depth).
	CHECK(near(float(ClipWScale), std::sin(3.14159265f / 7.0f)));
	CHECK(near(float(rhw(10.0)), 0.2304768f) && near(halfWidthPixels(2.0, 10.0), 6.914301f));
	const double tanHalf = std::tan(3.14159265358979 / 7.0);
	CHECK(near(halfWidthWorld(2.0, tanHalf, 1024.0), 0.065034f, 1e-5f));
	CHECK(near(halfWidthPixels(2.0, 25.0) * float(2.0 * 25.0 * tanHalf / 1024.0), halfWidthWorld(2.0, tanHalf, 1024.0), 1e-5f));
}

EI_TEST_CASE(testLightningStrip, "lightning strip") {
	// RHW 0.1, width 2: 3 px each side; ends use one segment, inner points both.
	const std::vector<ScreenPoint> in = {{0, 0, 5, 0.1f}, {10, 0, 5, 0.1f}, {20, 10, 5, 0.1f}};
	const std::vector<ScreenPoint> s = projectedStrip(in, 2.0);
	CHECK(s.size() == 6);
	CHECK(near(s[0].x, 0.0f) && near(s[0].y, -3.0f) && near(s[1].x, 0.0f) && near(s[1].y, 3.0f));
	CHECK(near(s[2].x, 11.341641f) && near(s[2].y, -2.683282f) && near(s[3].x, 8.658359f) && near(s[3].y, 2.683282f));
	CHECK(near(s[4].x, 22.121320f) && near(s[4].y, 7.878680f) && near(s[5].x, 17.878680f) && near(s[5].y, 12.121320f));
	CHECK(near(s[3].z, 5.0f) && near(s[3].w, 0.1f));
	// Coincident points: no offset.
	const std::vector<ScreenPoint> flat = projectedStrip({{4, 4, 1, 1}, {4, 4, 1, 1}}, 2.0);
	CHECK(near(flat[0].x, 4.0f) && near(flat[1].y, 4.0f));
	const std::vector<uint32_t> idx = stripIndices(3);
	const std::vector<uint32_t> expect = {0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5};
	CHECK(idx == expect);
}

EI_TEST_CASE(testLightningGlow, "lightning glow") {
	const ei::Vec3 a{0, 0, 0}, b{20, 0, 0}, near2{2, 0, 0};
	CHECK(glowEnds(a, b, 2.0).size() == 1 && nearV(glowEnds(a, b, 2.0)[0], 20, 0, 0));
	CHECK(glowEnds(a, b, 0.0).size() == 2 && nearV(glowEnds(a, b, 0.0)[1], 0, 0, 0));
	CHECK(glowEnds(a, b, -7.0).empty());
	CHECK(near(glowSize(a, b, 2.0), 1.2f) && near(glowSize(a, b, 0.0), 2.2f));
	CHECK(near(glowSize(a, near2, 2.0), 0.5f) && near(glowSize(a, near2, 0.0), 0.22f));
	// x 0.3: phase fistp(4.5) = 4 (round half to even), frames advance two per slice.
	std::array<GlowSlice, GlowSlices> g = glowSlices({0.3f, 0, 0}, {0.3f, 0, 10}, 1.0f, 0);
	CHECK(near(g[0].uv[0], 0.0f) && near(g[0].uv[1], 0.5f) && near(g[0].uv[2], 0.25f) && near(g[0].uv[3], 0.75f));
	CHECK(near(g[1].uv[0], 0.5f) && near(g[1].uv[1], 0.5f));
	CHECK(near(g[5].uv[0], 0.5f) && near(g[5].uv[1], 0.0f));   // frame 14
	CHECK(near(g[6].uv[0], 0.25f) && near(g[6].uv[1], 0.75f));  // frame 16 mod 15 = 1
	CHECK(nearV(g[0].centre, 0.3f, 0, 0) && nearV(g[4].centre, 0.3f, 0, 0.5f));
	CHECK(near(g[0].extent, 1.0f) && near(g[4].extent, 0.8660254f) && near(g[4].halfSize, 0.9612165f));
	CHECK(near(g[0].halfSize, 1.1099162f) && near(g[7].alpha, 160.0f / 255.0f));
	// Negative x and the world tick: -4 + 100 mod 15 = 6.
	g = glowSlices({-0.3f, 0, 0}, {5, 0, 0}, 1.0f, 100);
	CHECK(near(g[0].uv[0], 0.5f) && near(g[0].uv[1], 0.5f) && near(g[7].uv[0], 0.25f) && near(g[7].uv[1], 0.5f));
	CHECK(nearV(g[2].centre, -0.3f + 0.25f, 0, 0));
	// The glow pass of a Lightning: 8 slices per glow end.
	int n = 0;
	const Lightning pos = create(a, b, 2.0, constant(1, n));
	const Lightning wall = create(a, b, 0.0, constant(1, n));
	const Lightning weather = create(a, b, -7.0, constant(1, n));
	CHECK(glows(pos, {0, 0, 10}, 0).size() == 8 && glows(wall, {0, 0, 10}, 0).size() == 16 && glows(weather, {0, 0, 10}, 0).empty());
	CHECK(nearV(glows(wall, {0, 0, 10}, 0)[8].centre, 0, 0, 0) && near(glows(wall, {0, 0, 10}, 0)[0].extent, 2.2f));
	CHECK(std::string(stripTexture(true)) == "demonlightning" && std::string(glowTexture(false)) == "smtglight");
}

EI_TEST_CASE(testLightningTables, "lightning tables") {
	ei::Bytes data(size_t(TableCount) * TableSize * 4);
	for (int t = 0; t < TableCount; ++t)
		for (int i = 0; i < TableSize; ++i) {
			const float v = float(t) * 1000.0f + float(i) * 0.5f;
			std::memcpy(&data[(size_t(t) * TableSize + i) * 4], &v, 4);
		}
	NoiseTables tables = decodeTables(data);
	CHECK(near(tables[0][0], 0.0f) && near(tables[15][399], 15199.5f) && near(tables[31][7], 31003.5f));
	// A short entry leaves the missing tables zero.
	data.resize(size_t(TableSize) * 4 * 2 + 100);
	tables = decodeTables(data);
	CHECK(near(tables[1][1], 1000.5f) && near(tables[2][0], 0.0f) && near(tables[31][399], 0.0f));
	CHECK(std::string(TablesEntry) == "lightning.dat" && std::string(TablesArchive) == "res/gfx.res");
	// add_bolt lifetime: max(1, round(secs / 0.055)) ticks, -1 forever.
	CHECK(untilTick(100, 0.3) == 105 && untilTick(100, -1.0) == -1 && untilTick(100, 0.01) == 101);
	Lightning l;
	l.until = 105;
	CHECK(!expired(l, 104) && expired(l, 105));
	l.until = -1;
	CHECK(!expired(l, 1000000));
}

EI_TEST_CASE(testLightningOneTickBoltIsDrawn, "GitHub #287: a one-tick bolt is drawn before it leaves") {
	// Celestial lightning: a bolt for one tick, made at world tick 100. The frame that made it crossed tick 101
	// before drawing; the bolt was expired there and removed undrawn.
	Lightning l;
	l.until = untilTick(100, 0.055);
	CHECK(l.until == 101 && expired(l, 101));
	CHECK(!removable(l, 101) && !removable(l, 140));  // kept until a frame has drawn it
	l.shown = true;
	CHECK(!removable(l, 100) && removable(l, 101));  // then its tick ends it
	l.until = -1;
	CHECK(!removable(l, 1000000));  // a bolt until Remove stays
}
