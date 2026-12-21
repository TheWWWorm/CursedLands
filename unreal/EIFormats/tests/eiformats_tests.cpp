// Synthetic regression tests for EIFormats. They need no original game data:
// each case writes the bytes of a tiny authored file and checks the decoded
// result against the behaviour of the matching GDScript decoder.
#include "../EIFormats.h"
#include "../EIScript.h"
#include "../EIFormats_wounds.h"
#include "../EIFormats_codec.h"
#include "../EIFormats_spells.h"
#include "ei_test.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <map>
#include <algorithm>
#include <string>
#include <vector>

using namespace ei;


struct Writer {
	Bytes b;
	Writer& u8(uint8_t v) { b.push_back(v); return *this; }
	Writer& i8(int8_t v) { b.push_back(uint8_t(v)); return *this; }
	Writer& u16(uint16_t v) { u8(v & 0xFF); return u8(v >> 8); }
	Writer& u32(uint32_t v) { for (int i = 0; i < 4; ++i) u8(uint8_t(v >> (i * 8))); return *this; }
	Writer& f32(float f) { uint32_t v; std::memcpy(&v, &f, 4); return u32(v); }
	Writer& str(const std::string& s) { b.insert(b.end(), s.begin(), s.end()); return *this; }
	Writer& bytes(const Bytes& o) { b.insert(b.end(), o.begin(), o.end()); return *this; }
};

static Bytes makeRes(const std::vector<std::pair<std::string, Bytes>>& files) {
	Writer w;
	w.u32(ResArchive::MAGIC).u32(uint32_t(files.size())).u32(0).u32(0);
	std::vector<uint32_t> offsets;
	for (auto& f : files) { offsets.push_back(uint32_t(w.b.size())); w.bytes(f.second); }
	uint32_t table = uint32_t(w.b.size());
	std::string names;
	for (size_t i = 0; i < files.size(); ++i) {
		w.u32(0).u32(uint32_t(files[i].second.size())).u32(offsets[i]).u32(0).u16(uint16_t(files[i].first.size())).u32(uint32_t(names.size()));
		names += files[i].first;
	}
	w.str(names);
	uint32_t namesLen = uint32_t(names.size());
	std::memcpy(&w.b[8], &table, 4);
	std::memcpy(&w.b[12], &namesLen, 4);
	return w.b;
}

static void testResArchive() {
	auto arc = ResArchive::fromBytes(makeRes({{"Dir\\First.TXT", {1, 2, 3}}, {"second.mp", {9}}}));
	CHECK(arc != nullptr);
	if (!arc) return;
	CHECK(arc->has("dir/first.txt"));
	CHECK(arc->has("DIR/FIRST.txt"));
	CHECK(arc->read("dir/first.txt") == Bytes({1, 2, 3}));
	CHECK(arc->namesWithSuffix(".mp") == std::vector<std::string>{"second.mp"});
	Bytes broken = makeRes({{"a", {1}}});
	broken[8] = 0xFF;  // table beyond the end
	CHECK(ResArchive::fromBytes(broken) == nullptr);
}

static Bytes mmpHeader(int w, int h, const char tag[4], uint32_t sizeField, uint32_t bits) {
	Writer m;
	m.u32(mmp::MAGIC).u32(w).u32(h).u32(sizeField).str(std::string(tag, 4)).u32(bits);
	while (m.b.size() < mmp::DATA_OFFSET) m.u8(0);
	return m.b;
}

static void testMmp() {
	// DXT1, c0 <= c1: index 3 is transparent black, as Godot's decompressor.
	Writer d;
	d.bytes(mmpHeader(4, 4, "DXT1", 1, 4));
	d.u16(0x001F).u16(0xF800).u32(0xFFFFFFF0);  // blue, red; pixels 0,1 idx 0, rest idx 3
	Image img = mmp::decode(d.b);
	CHECK(img.valid() && img.width == 4);
	if (img.valid()) {
		const auto& p = img.rgba();
		CHECK(p[0] == 0 && p[1] == 0 && p[2] == 255 && p[3] == 255);
		CHECK(p[2 * 4 + 3] == 0);
		CHECK(img.hasTransparency());
	}
	// DXT3 colour block is always four-colour; explicit 4-bit alpha.
	Writer d3;
	d3.bytes(mmpHeader(4, 4, "DXT3", 1, 8));
	d3.u32(0x0000000F).u32(0).u16(0x001F).u16(0xF800).u32(0xFFFFFFFF);
	Image i3 = mmp::decode(d3.b);
	CHECK(i3.valid());
	if (i3.valid()) {
		CHECK(i3.rgba()[3] == 255 && i3.rgba()[7] == 0);
		CHECK(i3.rgba()[2 * 4 + 3] == 0 && i3.rgba()[2 * 4 + 0] > 100);  // idx 3 = 1/3 c0 + 2/3 c1, not black
	}
	// Raw 4444 with masks (a, r, g, b): one pixel 0xF8C4.
	Writer r;
	r.u32(mmp::MAGIC).u32(1).u32(1).u32(0).u32(0x4444).u32(16);
	uint32_t masks[4][3] = {{0xF000, 12, 4}, {0x0F00, 8, 4}, {0x00F0, 4, 4}, {0x000F, 0, 4}};
	for (auto& m : masks) r.u32(m[0]).u32(m[1]).u32(m[2]);
	while (r.b.size() < mmp::DATA_OFFSET) r.u8(0);
	r.u16(0xF8C4);
	Image ir = mmp::decode(r.b);
	CHECK(ir.valid());
	if (ir.valid()) {
		const auto& p = ir.rgba();
		CHECK(p[0] == 136 && p[1] == 204 && p[2] == 68 && p[3] == 255);
	}
	// 8888 stores rows bottom-up.
	Writer e;
	e.u32(mmp::MAGIC).u32(1).u32(2).u32(0).u8(0x88).u8(0x88).u8(0).u8(0).u32(32);
	uint32_t m8[4][3] = {{0xFF000000, 24, 8}, {0x00FF0000, 16, 8}, {0x0000FF00, 8, 8}, {0x000000FF, 0, 8}};
	for (auto& m : m8) e.u32(m[0]).u32(m[1]).u32(m[2]);
	while (e.b.size() < mmp::DATA_OFFSET) e.u8(0);
	e.u32(0xFF0000FF).u32(0xFFFF0000);  // stored row 0 blue, row 1 red
	Image ie = mmp::decode(e.b);
	CHECK(ie.valid() && ie.rgba()[0] == 255 && ie.rgba()[2] == 0);
	// PNT3: a pixel, then a run of 4 zero bytes, then a pixel.
	Writer pn;
	pn.bytes(mmpHeader(3, 1, "PNT3", 12, 0));
	pn.u8(10).u8(20).u8(30).u8(255).u32(4).u8(1).u8(2).u8(3).u8(128);
	Image ip = mmp::decode(pn.b);
	CHECK(ip.valid());
	if (ip.valid()) {
		const auto& p = ip.rgba();
		CHECK(p[0] == 30 && p[1] == 20 && p[2] == 10 && p[3] == 255);
		CHECK(p[4 + 3] == 0);
		CHECK(p[8] == 3 && p[11] == 128);
	}
	mmp::generateMips(ip);
	CHECK(ip.mips.size() == 2);
	CHECK(mmp::decode(Bytes(10, 0)).valid() == false);
}

// A PNG with its image data in stored deflate blocks (no compressor needed), chunk CRCs from the codec.
static Bytes makePng(int w, int h, int depth, int colour, int interlace, const Bytes& filtered,
                     const Bytes& palette = {}, const Bytes& trns = {}) {
	Bytes png = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
	auto chunk = [&](const char* type, const Bytes& body) {
		const uint32_t n = uint32_t(body.size());
		for (int s = 24; s >= 0; s -= 8) png.push_back(uint8_t(n >> s));
		Bytes typed(type, type + 4);
		typed.insert(typed.end(), body.begin(), body.end());
		png.insert(png.end(), typed.begin(), typed.end());
		const uint32_t crc = codec::crc32(typed);
		for (int s = 24; s >= 0; s -= 8) png.push_back(uint8_t(crc >> s));
	};
	Bytes ihdr;
	for (int v : {w, h})
		for (int s = 24; s >= 0; s -= 8) ihdr.push_back(uint8_t(uint32_t(v) >> s));
	ihdr.insert(ihdr.end(), {uint8_t(depth), uint8_t(colour), 0, 0, uint8_t(interlace)});
	chunk("IHDR", ihdr);
	if (!palette.empty()) chunk("PLTE", palette);
	if (!trns.empty()) chunk("tRNS", trns);
	Bytes z = {0x78, 0x01, 0x01};  // zlib header, one final stored block
	const uint16_t n = uint16_t(filtered.size());
	z.insert(z.end(), {uint8_t(n), uint8_t(n >> 8), uint8_t(~n), uint8_t(uint16_t(~n) >> 8)});
	z.insert(z.end(), filtered.begin(), filtered.end());
	z.insert(z.end(), {0, 0, 0, 1});  // adler32, not checked
	// Two IDAT chunks: the stream continues across them.
	chunk("IDAT", Bytes(z.begin(), z.begin() + 5));
	chunk("IDAT", Bytes(z.begin() + 5, z.end()));
	chunk("IEND", {});
	return png;
}

static void testPngTextures() {
	// CL-206: a mod's PNG under an MMP entry decodes like Godot's mmp_texture.gd, row 0 at the top.
	// RGBA8 2x2: row 0 unfiltered, row 1 Sub then the row above's pixels by Up are exercised separately.
	Bytes rgba = {0, 255, 0, 0, 255, 0, 255, 0, 128,  1, 0, 0, 255, 255, 0, 0, 0, 0};
	Image a = mmp::decode(makePng(2, 2, 8, 6, 0, rgba));
	CHECK(mmp::isPng(makePng(2, 2, 8, 6, 0, rgba)));
	CHECK(a.valid() && a.width == 2 && a.height == 2);
	if (a.valid()) {
		const auto& p = a.rgba();
		CHECK(p[0] == 255 && p[1] == 0 && p[2] == 0 && p[3] == 255);  // top left red
		CHECK(p[4] == 0 && p[5] == 255 && p[6] == 0 && p[7] == 128);
		CHECK(p[8] == 0 && p[9] == 0 && p[10] == 255 && p[11] == 255);  // Sub: blue
		CHECK(p[12] == 0 && p[13] == 0 && p[14] == 255 && p[15] == 255);  // Sub adds the left pixel
	}
	// Up and Paeth filters on RGB8 1x2.
	Image up = mmp::decode(makePng(1, 2, 8, 2, 0, {0, 10, 20, 30, 2, 1, 2, 3}));
	CHECK(up.valid() && up.rgba()[4] == 11 && up.rgba()[5] == 22 && up.rgba()[6] == 33 && up.rgba()[7] == 255);
	Image pa = mmp::decode(makePng(1, 2, 8, 2, 0, {0, 10, 20, 30, 4, 1, 2, 3}));
	CHECK(pa.valid() && pa.rgba()[4] == 11);  // Paeth of (0, 10, 0) picks the pixel above
	// Palette, 1 bit, with transparency for index 0: 0b10 -> index 1 then index 0.
	Image pal = mmp::decode(makePng(2, 1, 1, 3, 0, {0, 0x80}, {1, 2, 3, 200, 100, 50}, {0}));
	CHECK(pal.valid() && pal.rgba()[0] == 200 && pal.rgba()[2] == 50 && pal.rgba()[3] == 255 && pal.rgba()[7] == 0);
	// 16-bit grey keeps the high byte; 4-bit grey scales to 0..255.
	Image g16 = mmp::decode(makePng(1, 1, 16, 0, 0, {0, 0xab, 0xcd}));
	CHECK(g16.valid() && g16.rgba()[0] == 0xab && g16.rgba()[3] == 255);
	Image g4 = mmp::decode(makePng(2, 1, 4, 0, 0, {0, 0xf0}));
	CHECK(g4.valid() && g4.rgba()[0] == 255 && g4.rgba()[4] == 0);
	// Adam7 3x3 grey 8: passes 1 (0,0), 4 (2,0)... rows listed per pass, each with a None filter byte.
	// Pass 1: (0,0); pass 4: (2,0); pass 5: (0,2) (2,2); pass 6: (1,0) | (1,2); pass 7: row 1 (0..2).
	Bytes adam = {0, 1,  0, 3,  0, 7, 9,  0, 2,  0, 8,  0, 4, 5, 6};
	Image ad = mmp::decode(makePng(3, 3, 8, 0, 1, adam));
	CHECK(ad.valid());
	if (ad.valid()) {
		const int want[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
		for (int i = 0; i < 9; ++i) CHECK(ad.rgba()[size_t(i) * 4] == want[i]);
	}
	// A damaged chunk CRC or a missing IEND gives an invalid image, not garbage.
	Bytes bad = makePng(2, 2, 8, 6, 0, rgba);
	bad[bad.size() - 20] ^= 0xff;
	CHECK(!mmp::decode(bad).valid());
	Bytes cut = makePng(2, 2, 8, 6, 0, rgba);
	cut.resize(cut.size() - 12);
	CHECK(!mmp::decode(cut).valid());
	// Through a mod overlay: the PNG file under an MMP entry reads and decodes as a texture.
	auto dir = std::filesystem::temp_directory_path() / "ei_png_override_test";
	std::filesystem::create_directories(dir);
	{
		std::ofstream f(dir / "skin.png", std::ios::binary);
		const Bytes png = makePng(2, 2, 8, 6, 0, rgba);
		f.write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
	}
	auto arc = ResArchive::fromBytes(makeRes({{"skin.mmp", Bytes(4, 0)}}));
	CHECK(arc != nullptr);
	if (arc) {
		auto overrides = std::make_shared<std::map<std::string, std::string>>();
		(*overrides)["skin.mmp"] = (dir / "skin.png").string();
		arc->overrides = overrides;
		Image o = mmp::decode(arc->read("SKIN.mmp"));
		CHECK(o.valid() && o.width == 2 && o.rgba()[0] == 255);
		// CL-205: marked flip_vertical, the same file decodes upside down: the blue bottom row comes first.
		arc->flipped = std::make_shared<std::set<std::string>>(std::set<std::string>{"skin.mmp"});
		Image f = mmp::decode(arc->read("skin.mmp"));
		CHECK(f.valid() && f.rgba()[0] == 0 && f.rgba()[2] == 255 && f.rgba()[8] == 255 && f.rgba()[11] == 255);
		CHECK(arc->readOriginal("skin.mmp").size() == 4);
	}
	std::filesystem::remove_all(dir);
}

static Bytes makeMpr(bool liquid) {
	Writer mp;
	mp.u32(Terrain::MP_MAGIC).f32(65535.0f).u32(1).u32(1).u32(2).u32(256).u32(16).u32(64).u16(1).u16(0).u16(0);
	CHECK(mp.b.size() == 38);
	mp.u32(4).f32(0.1f).f32(0.2f).f32(0.3f).f32(0.5f).f32(0).f32(2.0f).f32(0);
	while (mp.b.size() < 38 + 44) mp.u8(0);
	Writer sec;
	sec.u32(Terrain::SEC_MAGIC).u8(liquid ? 1 : 0);
	for (int layer = 0; layer < (liquid ? 2 : 1); ++layer)
		for (int i = 0; i < 33 * 33; ++i) {
			int x = i % 33, y = i / 33;
			uint32_t n = (1000u << 22) | (1000u << 11) | 1000u;  // (0, 0, 1)
			sec.i8(layer == 0 && i == 0 ? 126 : 0).i8(0).u16(uint16_t(layer == 0 ? x * 10 + y : 500)).u32(n);
		}
	for (int t = 0; t < 256; ++t) sec.u16(t == 0 ? uint16_t((1 << 14) | (1 << 6) | 5) : 0);
	if (liquid) {
		for (int t = 0; t < 256; ++t) sec.u16(0);
		for (int t = 0; t < 256; ++t) sec.u16(t == 17 ? 0 : Terrain::NO_LIQUID);
	}
	return makeRes({{"test.mp", mp.b}, {"test000000.sec", sec.b}});
}

static void testTerrain() {
	auto arc = ResArchive::fromBytes(makeMpr(true));
	CHECK(arc != nullptr);
	if (!arc) return;
	auto t = Terrain::load(*arc, "TEST");
	CHECK(t != nullptr);
	if (!t) return;
	CHECK(t->sectorsX == 1 && t->gridWidth() == 33);
	CHECK(t->materials.size() == 1 && t->materials[0].type == 4);
	CHECK(t->sectors.size() == 1 && t->missingSectors == 0);
	const auto& land = t->sectors[0].land;
	CHECK(land.positions.size() == 16 * 16 * 9);
	CHECK(land.indices.size() == 16 * 16 * 24);
	CHECK(near(land.positions[0].x, 0.5f));  // 126 / 252 jitter
	CHECK(near(t->heightAt(2.0f, 3.0f), 23.0f));
	CHECK(near(t->heightAt(2.5f, 3.0f), 28.0f));
	// Tile 0: rotation 1, atlas 1, tile 5 (column 1, row 1 of a 4x4 atlas).
	CHECK(land.atlas[0] == 1);
	// Rotation 1 maps grid corner 0 to k = 2: u = 64 + 64 - 8, v = 64 + 8.
	CHECK(near(land.uv[0].x, 120.0f / 256.0f) && near(land.uv[0].y, 1.0f - 72.0f / 256.0f));
	// Triangle order of the Godot arrays: c, b, a, b, c, e.
	CHECK(land.indices[0] == 3 && land.indices[1] == 1 && land.indices[2] == 0 && land.indices[5] == 4);
	const auto& water = t->sectors[0].water;
	CHECK(water.positions.size() == 9);
	CHECK(near(water.positions[0].z, 500.0f));
	CHECK(near(water.colors[0].a, 0.5f));
	// Material type 4 takes the land vertex x / y.
	CHECK(near(water.positions[0].x, 2.0f) && near(water.positions[0].y, 2.0f));
	auto dry = ResArchive::fromBytes(makeMpr(false));
	auto td = Terrain::load(*dry, "test", false);
	CHECK(td && td->sectors.empty() && near(td->heightAt(1, 1), 11.0f));
}

static Writer record(uint32_t id, const Bytes& body) {
	Writer w;
	w.u32(id).u32(uint32_t(body.size() + 8)).bytes(body);
	return w;
}

static void testMob() {
	Writer obj;
	obj.bytes(record(0xB006, Writer().str("TreeA").u8(0).b).b);
	obj.bytes(record(0xB007, Writer().str("Tree00").b).b);
	obj.bytes(record(0xB009, Writer().f32(10).f32(20).f32(1).b).b);
	obj.bytes(record(0xB00A, Writer().f32(2).f32(0).f32(0).f32(0).b).b);  // normalised to identity
	Writer parts;
	parts.u32(2);
	parts.bytes(Writer().u32(0).u32(8 + 2).str("Hd").b);
	parts.bytes(Writer().u32(0).u32(8 + 2).str("bd").b);
	obj.bytes(record(0xB00D, parts.b).b);
	obj.bytes(record(0xBBBF0003, Writer().str("fire.wav").b).b);  // a torch's sound field
	Writer unit;
	unit.bytes(record(0xB006, Writer().str("unhuma").b).b);
	// The aggression field declares 4 bytes but stores one (zone8).
	Writer logic;
	logic.u32(0xBBBC000E).u32(12).u8(1);
	logic.bytes(record(0xBBBC0004, Writer().f32(5).b).b);
	logic.bytes(record(0xBBBC0003, Writer().u32(1).b).b);
	logic.bytes(record(0xBBBC0005, Writer().f32(7).f32(8).f32(0).b).b);
	logic.bytes(record(0xBBBC0002, Writer().u8(0).b).b);  // not cyclic
	// Patrol points: one with a glance north-east (wait 12, rest, turn 5), one plain.
	Writer action;
	action.bytes(record(0xBBBE0001, Writer().f32(11).f32(21).f32(0).b).b);
	action.bytes(record(0xBBBE0002, Writer().u16(12).u16(0).b).b);
	action.bytes(record(0xBBBE0003, Writer().f32(5).b).b);
	action.bytes(record(0xBBBE0004, Writer().u8(1).b).b);
	Writer point1;
	point1.bytes(record(0xBBBD0001, Writer().f32(10.2f).f32(20.1f).f32(0).b).b);
	point1.bytes(record(0xBBBE0000, action.b).b);
	point1.bytes(record(0xBBBE0000, record(0xBBBE0002, Writer().u16(3).u16(0).b).b).b);  // no look point
	logic.bytes(record(0xBBBD0000, point1.b).b);
	logic.bytes(record(0xBBBD0000, record(0xBBBD0001, Writer().f32(-3.3f).f32(4).f32(0).b).b).b);
	unit.bytes(record(0xBBBC0000, logic.b).b);
	// A second descriptor (alarm 1) does not replace the unit's own fields.
	unit.bytes(record(0xBBBC0000, record(0xBBBC0003, Writer().u32(3).b).b).b);
	unit.bytes(record(0xB011, Writer().u8(4).b).b);
	unit.bytes(record(0xB016, Writer().str("SaveHerb").b).b);  // OBJ_QUEST_INFO
	Writer armors;
	armors.u32(1).bytes(Writer().u32(0).u32(8 + 11).str("Mail.Bronze").b);
	unit.bytes(record(0xBBBB0009, armors.b).b);
	unit.bytes(record(0xBBBB0008, Writer().u32(0).b).b);  // an empty weapon list still overrides
	Writer quick, quest;
	quick.u32(2).bytes(Writer().u32(0).u32(8 + 6).str("Potion").b).bytes(Writer().u32(0).u32(8 + 4).str("Wand").b);
	quest.u32(1).bytes(Writer().u32(0).u32(8 + 3).str("Key").b);
	unit.bytes(record(0xBBBB0006, quick.b).b);
	unit.bytes(record(0xBBBB0005, quest.b).b);
	Writer spells;  // CL-638: UNIT_SPELLS, the record's own spell list
	spells.u32(1).bytes(Writer().u32(0).u32(8 + 13).str("Lightning{e2}").b);
	unit.bytes(record(0xBBBB0007, spells.b).b);
	unit.bytes(record(0xB009, Writer().f32(1).f32(2).f32(3).b).b);
	Writer light;
	light.bytes(record(0xAA04, Writer().f32(4).f32(5).f32(6).b).b);
	light.bytes(record(0xAA07, Writer().f32(1).f32(0.5f).f32(0).b).b);
	Writer section;
	section.bytes(record(0xB001, obj.b).b);
	section.bytes(record(0xBBBB0000, unit.b).b);
	section.bytes(record(0xAA01, light.b).b);
	// SOUND records: a randomized source of two waves, and one with defaults.
	Writer snd;
	snd.bytes(record(0xCC03, Writer().f32(30).f32(40).f32(2).b).b);
	snd.bytes(record(0xCC04, Writer().u32(5).b).b).bytes(record(0xCC0B, Writer().u32(25).b).b);
	snd.bytes(record(0xCC06, Writer().u32(800).b).b).bytes(record(0xCC07, Writer().u32(4000).b).b);
	snd.bytes(record(0xCC0A, Writer().u32(2).bytes(Writer().u32(0).u32(8 + 5).str("a.wav").b).bytes(Writer().u32(0).u32(8 + 5).str("b.wav").b).b).b);
	snd.bytes(record(0xCC0D, Writer().u8(1).b).b).bytes(record(0xCC05, Writer().str("Birds").b).b);
	section.bytes(record(0xCC01, snd.b).b);
	section.bytes(record(0xCC01, record(0xCC0A, Writer().u32(1).bytes(Writer().u32(0).u32(8 + 5).str("c.wav").b).b).b).b);
	Writer fof;
	for (int i = 0; i < 1024; ++i) fof.u32(i == 4 * 32 + 0 ? 2 : i % 33 == 0 ? 0 : 1);
	Writer file;
	file.bytes(record(0xB000, section.b).b);
	file.bytes(record(0xDDDDDDD1, record(0xDDDDDDD2, fof.b).b).b);
	Mob m = Mob::load(file.b);
	CHECK(m.diplomacy.size() == 1024 && m.relation(4, 0) == 2 && m.relation(0, 4) == 1 && m.relation(3, 3) == 0);
	CHECK(Mob().relation(1, 2) == 1 && Mob().relation(2, 2) == 0);  // no table: other sides neutral
	CHECK(m.objects.size() == 2);
	CHECK(m.sounds.size() == 2);
	if (m.sounds.size() == 2) {
		const MobSound& a = m.sounds[0];
		CHECK(near(a.position.x, 30) && near(a.position.z, 2) && a.inner == 5 && a.outer == 25 && a.minMs == 800 && a.maxMs == 4000);
		CHECK((a.waves == std::vector<std::string>{"a.wav", "b.wav"}) && a.random == 1 && a.name == "Birds");
		const MobSound& b = m.sounds[1];
		CHECK(b.inner == 10 && b.outer == 15 && b.minMs == 1500 && b.maxMs == 3000 && b.random == 0 && b.waves.size() == 1);
	}
	if (m.objects.size() == 2) {
		CHECK(m.objects[0].torchSound == "fire.wav" && m.objects[1].torchSound.empty());
		CHECK(m.objects[0].kind == "OBJECT" && m.objects[0].templ == "treea" && m.objects[0].texture == "tree00");
		CHECK(near(m.objects[0].position.y, 20) && near(m.objects[0].rotation.w, 1));
		CHECK((m.objects[0].parts == std::vector<std::string>{"hd", "bd"}));
		const MobObject& u = m.objects[1];
		CHECK(u.kind == "UNIT" && near(u.position.z, 3) && u.player == 4 && m.objects[0].player == -1);
		CHECK(u.questInfo == "SaveHerb" && m.objects[0].questInfo.empty());
		// quest_lights.gd: the suffix after the second dot; 0 keeps, 1 shows, others remove.
		CHECK(play::questLightInfo("q.zone1.SaveHerb") == "SaveHerb" && play::questLightInfo("q.zone1.a.2") == "a.2" && play::questLightInfo("q.zone1").empty());
		CHECK(play::questLightFor(0.0f) == play::QuestLight::Keep && play::questLightFor(1.0f) == play::QuestLight::Show);
		CHECK(play::questLightFor(2.0f) == play::QuestLight::Remove && play::questLightFor(3.0f) == play::QuestLight::Remove && play::questLightFor(0.5f) == play::QuestLight::Remove);
		CHECK(u.hasLogic && u.logicModel == 1 && u.aggression == 1 && near(u.guardRadius, 5));
		// The second descriptor (alarm 1) is kept, not merged.
		CHECK(u.logics.size() == 2 && u.logics[0].logicModel == 1 && u.logics[1].logicModel == 3 && u.logics[1].guardPoints.empty());
		CHECK(u.hasGuardPoint && near(u.guardPoint.x, 7) && near(u.guardPoint.y, 8));
		CHECK(u.hasArmors && (u.armors == std::vector<std::string>{"mail.bronze"}) && u.hasWeapons && u.weapons.empty());
		CHECK((u.quickItems == std::vector<std::string>{"potion", "wand"}) && (u.questItems == std::vector<std::string>{"key"}));
		CHECK(m.objects[0].quickItems.empty() && m.objects[0].questItems.empty());
		CHECK((u.spells == std::vector<std::string>{"lightning{e2}"}) && m.objects[0].spells.empty());
		CHECK(!u.cyclic && u.guardPoints.size() == 2 && m.objects[0].guardPoints.empty() && m.objects[0].cyclic);
		if (u.guardPoints.size() == 2) {
			CHECK(u.guardPoints[0].actions.size() == 2 && u.guardPoints[1].actions.empty());
			CHECK(u.guardPoints[0].actions[0].wait == 12 && u.guardPoints[0].actions[0].flag == 1 && u.guardPoints[0].actions[0].hasLook);
			// ai.gd _patrol_points: cell centres, glance directions, reversed return walk.
			std::vector<play::PatrolPoint> route = play::patrolRoute(u);
			CHECK(route.size() == 4);
			if (route.size() == 4) {
				CHECK(near(route[0].at.x, 10.25f) && near(route[0].at.y, 20.25f) && near(route[1].at.x, -3.25f) && near(route[1].at.y, 4.25f));
				CHECK(route[0].glances.size() == 2 && near(route[0].glances[0].angle, std::atan2(0.9f, 0.8f), 1e-3f));
				CHECK(route[0].glances[0].ticks == 12 && route[0].glances[0].rest && near(route[0].glances[0].turnSpeed, 5));
				CHECK(near(route[0].glances[1].angle, 0) && route[0].glances[1].ticks == 3 && !route[0].glances[1].rest);
				CHECK(near(route[2].at.x, -3.25f) && near(route[3].at.x, 10.25f) && route[3].glances.size() == 2);
			}
		}
		CHECK(!m.objects[0].hasArmors && !m.objects[0].hasWeapons);
	}
	CHECK(m.lights.size() == 1 && near(m.lights[0].position.z, 6) && near(m.lights[0].color.g, 0.5f) && near(m.lights[0].radius, 10));
	// Script decryption: XOR with the LCG stream (mob_reader.gd decrypt()).
	Writer enc;
	uint32_t key = 12345;
	enc.u32(key);
	const char* text = "GS";
	uint32_t k = key;
	for (int i = 0; i < 2; ++i) {
		uint32_t k1 = (k * 13u) << 4, k2 = (k1 + k) << 8;
		k = k + (k2 - k) * 4u + 2531011u;
		enc.u8(uint8_t(text[i] ^ ((k >> 16) & 0xFF)));
	}
	CHECK(mobDecrypt(enc.b, 0, enc.b.size()) == "GS");
}

static Bytes makeFig8(float offset) {
	// One vertex block (4 lanes), 8 morph variants; variant v moves x by v.
	Writer f;
	f.str("FIG8").u32(1).u32(1).u32(3).u32(3).u32(3).u32(0).u32(0).u32(7).u32(2);
	for (int i = 0; i < 8 * 10; ++i) f.f32(0);  // bounds
	for (int axis = 0; axis < 3; ++axis)
		for (int v = 0; v < 8; ++v)
			for (int lane = 0; lane < 4; ++lane) f.f32(axis == 0 ? offset + lane + v : axis == 1 ? float(lane == 1) : 0.0f);
	for (int lane = 0; lane < 4; ++lane) f.f32(0);  // nx
	for (int lane = 0; lane < 4; ++lane) f.f32(0);  // ny
	for (int lane = 0; lane < 4; ++lane) f.f32(1);  // nz
	for (int lane = 0; lane < 4; ++lane) f.f32(0);
	f.f32(0).f32(0).f32(1).f32(0).f32(0).f32(1);
	f.u16(0).u16(1).u16(2);
	for (int c = 0; c < 3; ++c) f.u16(uint16_t(c)).u16(uint16_t(c)).u16(uint16_t(c));
	return f.b;
}

static void testFig() {
	Fig f = fig::parse(makeFig8(0));
	CHECK(f.valid() && f.n == 8 && f.material == 7);
	FigMesh m = fig::build(f, {0, 0, 0});
	CHECK(m.positions.size() == 3 && m.indices.size() == 3);
	if (m.positions.size() == 3) {
		CHECK(near(m.positions[2].x, 2) && near(m.positions[1].y, 1));
		CHECK(near(m.normals[0].z, 1) && near(m.uv[1].x, 1));
		CHECK(m.indices[0] == 0 && m.indices[1] == 2 && m.indices[2] == 1);  // EI winding reversed
	}
	// Complexion (x, y, z): variants 0..7 are blended trilinearly.
	FigMesh full = fig::build(f, {1, 1, 1});
	CHECK(full.positions.size() == 3 && near(full.positions[0].x, 7));
	FigMesh half = fig::build(f, {0, 0, 0.5f});
	CHECK(near(half.positions[0].x, 2));  // lerp(variant 0, variant 4)
	std::vector<float> bone(24);
	for (int v = 0; v < 8; ++v) bone[v * 3 + 2] = float(v);
	CHECK(near(fig::bonePos(bone, {0, 1, 0}).z, 1) && near(fig::bonePos(bone, {1, 0, 1}).z, 6));
	CHECK(!fig::parse(Bytes{'F', 'I', 'G', '8'}).valid());
	// A zero stored normal: up by default; on its side under real-time path tracing, where Godot's normal encoding leaves it.
	Fig zero = f;
	std::fill(zero.data.begin() + zero.nOff, zero.data.begin() + zero.uvOff, uint8_t(0));
	CHECK(near(fig::build(zero, {0, 0, 0}).normals[0].z, 1));
	const FigMesh traced = fig::build(zero, {0, 0, 0}, fig::TracedZeroNormal);
	CHECK(near(traced.normals[0].y, 1) && near(traced.normals[0].z, 0));
	CHECK(near(fig::build(f, {0, 0, 0}, fig::TracedZeroNormal).normals[0].z, 1));  // a stored normal stays
}

static void testModel() {
	Writer lnk;
	lnk.u32(2).u32(4).str("BODY").u32(0).u32(4).str("head").u32(4).str("body");
	Bytes mod = makeRes({{"statue", lnk.b}, {"body", makeFig8(0)}, {"head", makeFig8(10)}});
	std::vector<float> bodyBone(24, 0), headBone(24, 0);
	for (int v = 0; v < 8; ++v) { bodyBone[v * 3 + 2] = 1; headBone[v * 3 + 2] = 2; }
	Bytes bodyB(96), headB(96);
	std::memcpy(bodyB.data(), bodyBone.data(), 96);
	std::memcpy(headB.data(), headBone.data(), 96);
	Bytes bon = makeRes({{"body", bodyB}, {"head", headB}});
	auto figures = ResArchive::fromBytes(makeRes({{"statue.mod", mod}, {"statue.bon", bon}}));
	CHECK(figures != nullptr);
	if (!figures) return;
	FigModel model = fig::loadModel(*figures, "Statue");
	CHECK(model.parts.size() == 2);
	if (model.parts.size() != 2) return;
	CHECK(model.parts[0].name == "body" && model.parts[1].parent == "body" && model.parts[1].hasFig);
	CHECK(model.parts[1].bone.size() == 24);
}

EI_TEST_CASE(testGipathOgreSkullBelt, "AUD-4cf32f2: the Gipath ogre takes the early ogre's skull-belt hips") {
	// A model whose hips the early ogre (unmoog) replaces: unmoog1 only, and only with the same material and group.
	Writer lnk;
	lnk.u32(2).u32(2).str("bd").u32(0).u32(2).str("hp").u32(2).str("bd");
	const auto named = [&](const char* file, const Bytes& hips) { return makeRes({{file, lnk.b}, {"bd", makeFig8(0)}, {"hp", hips}}); };
	const Bytes early = makeFig8(50);
	Bytes otherMaterial = early;
	otherMaterial[32] = 8;  // the FIG8 header's material (7 in makeFig8)
	const auto hipsX = [](const ResArchive& figures, const char* templ, const char* part) {
		for (const auto& p : fig::loadModel(figures, templ).parts)
			if (p.name == part && p.hasFig) return fig::build(p.fig, {0, 0, 0}).positions.at(0).x;
		return -1.0f;
	};
	const auto figures = ResArchive::fromBytes(makeRes({{"unmoog1.mod", named("unmoog1", makeFig8(0))},
		{"unmoog2.mod", named("unmoog2", makeFig8(0))}, {"unmoog.mod", named("unmoog", early)}}));
	CHECK(figures != nullptr);
	if (!figures) return;
	CHECK(near(hipsX(*figures, "unmoog1", "hp"), 50));  // the early ogre's hips (before: its own, 0)
	CHECK(near(hipsX(*figures, "unmoog1", "bd"), 0));   // every other part its own
	CHECK(near(hipsX(*figures, "unmoog2", "hp"), 0));   // the Hadagan ogre keeps its hips
	CHECK(near(hipsX(*figures, "unmoog", "hp"), 50));
	const auto mismatched = ResArchive::fromBytes(makeRes({{"unmoog1.mod", named("unmoog1", makeFig8(0))},
		{"unmoog.mod", named("unmoog", otherMaterial)}}));
	CHECK(mismatched && near(hipsX(*mismatched, "unmoog1", "hp"), 0));  // another material: no swap
}

static Bytes makeTrack(const std::vector<Quat>& rot, const std::vector<Vec3>& pos) {
	Writer t;
	t.u32(uint32_t(rot.size()));
	for (const Quat& q : rot) t.f32(q.w).f32(q.x).f32(q.y).f32(q.z);
	t.u32(uint32_t(pos.size()));
	for (const Vec3& p : pos) t.f32(p.x).f32(p.y).f32(p.z);
	return t.b;
}

static void testAnimation() {
	// Changing gait halfway through the old cycle should start the new
	// cycle halfway through too, even after the animation clock has wrapped.
	CHECK(near(ei::anim::cycleTimeForGaitChange(2.5f, 1.0f, 0.6f), 0.3f));
	CHECK(near(ei::anim::cycleTimeForGaitChange(0.45f, 0.6f, 1.2f), 0.9f));
	CHECK(ei::anim::cycleTimeForGaitChange(1.0f, 0.0f, 1.2f) == 0);
	constexpr float PI_F = 3.14159265f;
	const float h = std::sqrt(0.5f);
	const Quat z90{h, 0, 0, h}, x90{h, h, 0, 0};
	Bytes body = makeTrack({{1, 0, 0, 0}, z90}, {{0, 0, 1}, {0, 0, 3}});
	Bytes head = makeTrack({x90, x90}, {});
	Bytes clipBytes = makeRes({{"body", body}, {"head", head}, {"tiny", Bytes{1, 2}}});
	AnimClip idle = anim::parseClip("CIDLE", clipBytes);
	CHECK(idle.loop && idle.name == "cidle" && idle.tracks.size() == 2);  // short tracks are ignored
	CHECK(near(idle.length, 1.0f / anim::FPS));
	AnimClip once = anim::parseClip("uattack", clipBytes);
	CHECK(!once.loop);
	// Keys are slerped: half way between identity and 90 degrees about z is 45.
	Quat mid = anim::sampleRot(once.tracks["body"], 0.5f);
	CHECK(near(mid.w, std::cos(PI_F / 8)) && near(mid.z, std::sin(PI_F / 8)));
	CHECK(near(anim::samplePos(once.tracks["body"], 0.5f).z, 2));
	// Composition: W_head = K_head * W_body; the root translation is scaled
	// by the height factor and replaces the root's bone offset.
	FigModel model;
	model.parts.resize(2);
	model.parts[0].name = "body";
	model.parts[1].name = "head";
	model.parts[1].parent = "body";
	std::vector<Vec3> pos;
	std::vector<Quat> rot;
	anim::pose(model, {-1, 0}, {{5, 5, 5}, {2, 0, 0}}, &once, once.length, 2.0f, pos, rot);
	CHECK(pos.size() == 2 && near(pos[0].z, 6) && near(pos[0].x, 0));
	CHECK(near(pos[1].x, 0) && near(pos[1].y, 2) && near(pos[1].z, 6));  // bone rotated by the body
	Vec3 up = rotate(rot[1], {0, 1, 0});  // z90 first, then x90
	CHECK(near(up.x, -1) && near(up.y, 0) && near(up.z, 0));
	// Without a clip every part keeps its rest offsets.
	anim::pose(model, {-1, 0}, {{0, 0, 1}, {0, 0, 2}}, nullptr, 0, 1, pos, rot);
	CHECK(near(pos[1].z, 3) && near(rot[1].w, 1));
	// Looping clips wrap; one past the end is the first key again.
	anim::pose(model, {-1, 0}, {{0, 0, 0}, {0, 0, 0}}, &idle, idle.length * 1.0001f + idle.length, 1, pos, rot);
	CHECK(near(pos[0].z, 1, 1e-2f));
	// AUD-2776ce1: a cross-fade blends the parts' keys, then composes them, so an attachment keeps its length. Two
	// clips whose root faces 90 degrees apart, a child 1 m out: blending the composed positions put it 0.707 m away.
	{
		AnimClip still, turned;
		still.length = turned.length = 1.0f;
		still.tracks["body"].rot = {Quat{}};
		turned.tracks["body"].rot = {z90};
		std::vector<Vec3> blended, a, b;
		std::vector<Quat> blendedRot, aRot, bRot;
		const std::vector<int> parent{-1, 0};
		const std::vector<Vec3> bone{{0, 0, 0}, {1, 0, 0}};
		anim::poseBlend(model, parent, bone, &turned, 0, &still, 0, 0.5f, 1, blended, blendedRot);
		const float length = std::sqrt(blended[1].x * blended[1].x + blended[1].y * blended[1].y + blended[1].z * blended[1].z);
		CHECK(near(length, 1.0f, 1e-5f));
		CHECK(near(blended[1].x, std::cos(PI_F / 4), 1e-5f) && near(blended[1].y, std::sin(PI_F / 4), 1e-5f));
		// The ends are the clips' own poses.
		anim::pose(model, parent, bone, &turned, 0, 1, a, aRot);
		anim::pose(model, parent, bone, &still, 0, 1, b, bRot);
		anim::poseBlend(model, parent, bone, &turned, 0, &still, 0, 0.0f, 1, blended, blendedRot);
		CHECK(near(blended[1].x, a[1].x) && near(blended[1].y, a[1].y) && near(blendedRot[1].z, aRot[1].z));
		anim::poseBlend(model, parent, bone, &turned, 0, &still, 0, 1.0f, 1, blended, blendedRot);
		CHECK(near(blended[1].x, b[1].x) && near(blended[1].y, b[1].y) && near(blendedRot[1].w, bRot[1].w));
		// A root's translation blends too: halfway between two clips' root keys.
		still.tracks["body"].pos = {{0, 0, 1}};
		turned.tracks["body"].pos = {{0, 0, 3}};
		anim::poseBlend(model, parent, bone, &turned, 0, &still, 0, 0.5f, 2, blended, blendedRot);
		CHECK(near(blended[0].z, 4) && near(blended[1].z, 4));
	}

	Writer adb;
	adb.str("ADB").u8(0).u32(0);
	while (adb.b.size() < 0x20) adb.u8(0);
	adb.f32(1).f32(2).f32(3);
	CHECK(near(anim::heightScale(adb.b, 0.5f), 1.0f) && near(anim::heightScale(adb.b, 1.0f), 1.5f));
	CHECK(near(anim::heightScale(Bytes{}, 0.5f), 1.0f));
	// Clip records: 88 bytes each from 0x2C; the count at offset 4 limits them.
	Writer adbClips;
	adbClips.str("ADB").u8(0).u32(3);
	while (adbClips.b.size() < 0x2C) adbClips.u8(0);
	for (int i = 0; i < 2; ++i) {
		size_t base = adbClips.b.size();
		adbClips.str(i ? "CRUN" : "cwalk01");
		while (adbClips.b.size() < base + 0x14) adbClips.u8(0);
		adbClips.u32(i ? 0x100000 : 0x140000).u32(0).u32(uint32_t(i ? -3 : 7)).u32(i ? 30 : 24).f32(i ? 2.5f : 1.25f);
		while (adbClips.b.size() < base + 0x40) adbClips.u8(0);
		adbClips.u32(uint32_t(i ? -1 : 9)).u32(i ? 0 : 6);  // hit frame, sound frame (0x44)
		adbClips.u32(i ? 0 : 3).u32(i ? 0 : 1).u32(0).u32(4);  // sounds (0x48): 3, 1, then the list ends
		while (adbClips.b.size() < base + 88) adbClips.u8(0);
	}
	std::vector<anim::AdbClip> clips = anim::parseAdb(adbClips.b);  // the third record is missing
	CHECK(clips.size() == 2);
	if (clips.size() == 2) {
		CHECK(clips[0].name == "cwalk01" && clips[0].code == 0x140000 && clips[0].weight == 7 && near(clips[0].speed, 1.25f));
		CHECK(clips[1].name == "crun" && clips[1].weight == -3 && near(clips[1].speed, 2.5f));
		CHECK(clips[0].frames == 24 && clips[0].hitFrame == 9 && clips[1].frames == 30 && clips[1].hitFrame == -1);
		CHECK(clips[0].soundFrame == 6 && clips[0].sounds[0] == 3 && clips[0].sounds[1] == 1 && clips[0].sounds[3] == 4);
		CHECK(clips[1].soundFrame == 0 && clips[1].sounds[0] == 0);
	}
	// The blow lands trunc(hit frame / anim speed) ticks in, at least 1.
	CHECK(anim::hitTicks(9, 1) == 9 && anim::hitTicks(9, 2) == 4 && anim::hitTicks(0, 1) == 1);
	CHECK(anim::hitTicks(9, 0) == 9 && anim::hitTicks(-1, 1) == -1);
	CHECK(anim::parseAdb(Bytes{'A', 'D', 'X'}).empty());
	// rate = mps * 15 / (height_k * speed * FPS): a clip of speed 1.25 plays at
	// its normal rate at 1.25 * FPS / 15 m/s (height factor 1).
	const float natural = 1.25f * anim::FPS / 15.0f;
	CHECK(near(anim::moveRate(natural, 1.0f, 1.25f), 1.0f));
	CHECK(near(anim::moveRate(natural, 2.0f, 1.25f), 0.5f) && near(anim::moveRate(2 * natural, 1.0f, 1.25f), 2.0f));
	CHECK(near(anim::moveRate(3.0f, 1.0f, 0.0f), 1.0f));  // a clip without a speed plays at its normal rate

	CHECK(unitBodyPart("bd", true) && !unitBodyPart("bd", false));
	CHECK(!unitBodyPart("rh3.pike00", true) && !unitBodyPart("baserh3", true) && !unitBodyPart("bwparta", true));
	CHECK(!unitBodyPart("quiver", true) && !unitBodyPart("l_shell", true) && !unitBodyPart("crbow01part", true));
	CHECK(anim::idleClip({"cattack", "cidle01", "cidle02"}) == "cidle01");
	CHECK(anim::idleClip({"cwalk", "cidlex"}) == "cidlex" && anim::idleClip({"cwalk"}).empty());
}

// A database field: id byte, then length*2 in one byte, or an odd byte
// starting a u32 of length*2 + 1 (database.gd _id_len).
static Bytes dbField(uint8_t id, const Bytes& body) {
	Writer w;
	w.u8(id);
	if (body.size() * 2 < 256) w.u8(uint8_t(body.size() * 2));
	else w.u32(uint32_t(body.size() * 2 + 1));
	return w.bytes(body).b;
}

static void testDatabase() {
	{
		// AUD-8046d1d: a folder that does not open as a game leaves the process's ai.reg tuning alone.
		const ei::play::Tuning kept = ei::play::tuning();
		ei::play::Tuning sentinel = kept;
		sentinel.followMinDist = 123.25f;
		ei::play::setTuning(sentinel);
		ei::GameData rejected;
		std::string why;
		CHECK(!rejected.open("ei-missing-root-for-tuning-check", &why));
		CHECK(ei::play::tuning().followMinDist == 123.25f);
		ei::play::setTuning(kept);
	}
	// units.udb: hit_locations (empty), race_models, monster_prototypes.
	Writer race;
	race.bytes(dbField(0, Writer().str("Goblin").b));
	race.bytes(dbField(1, Writer().u32(0x32).b));
	race.bytes(dbField(6, Writer().f32(200).b));
	race.bytes(dbField(7, Writer().f32(0.466666698455811f).f32(0.160000011324883f).b));
	race.bytes(dbField(8, Writer().f32(0.5f).b));
	race.bytes(dbField(11, Writer().f32(0).f32(0).f32(2).b));  // attack: piercing x2
	race.bytes(dbField(30, Writer().str("UnMoGo").b));         // mask (ids 18-29 unused)
	race.bytes(dbField(34, Writer().str("monsters\\goblin").b));  // sfx_path
	race.bytes(dbField(35, Writer().bytes(dbField(0, Writer().str("steps\\grass").b)).bytes(dbField(0, Writer().str("steps\\sand").b)).b));
	race.bytes(dbField(36, Writer().f32(2).b));                // anim_speeds[0]
	race.bytes(dbField(37, Writer().u32(30).b));               // idle_sound_p
	race.bytes(dbField(38, Writer().u32(60).b));               // attack_sound_p
	Writer defence;
	for (int t = 0; t < 7; ++t) defence.f32(t == 2 ? 0.5f : 1.0f);
	race.bytes(dbField(39, defence.b));
	Writer proto;
	proto.bytes(dbField(0, Writer().str("Goblin Scout").b));
	proto.bytes(dbField(1, Writer().str("goblin").b));
	proto.bytes(dbField(5, Writer().f32(0.2f).b));   // complexion_x
	proto.bytes(dbField(6, Writer().f32(0.7f).b));   // complexion_y
	proto.bytes(dbField(9, Writer().f32(20).b));     // hp
	proto.bytes(dbField(11, Writer().f32(4).b));     // absorption
	proto.bytes(dbField(13, Writer().f32(1).b));     // tuning_move
	proto.bytes(dbField(15, Writer().f32(12).b));    // to_hit
	proto.bytes(dbField(19, Writer().f32(7).b));     // damage_min
	proto.bytes(dbField(20, Writer().f32(6).b));     // damage_max (a range)
	proto.bytes(dbField(24, Writer().f32(3.5f).b));  // peripheral_skills
	proto.bytes(dbField(25, Writer().f32(8.5f).f32(4).b));  // senses
	proto.bytes(dbField(26, Writer().f32(0.6f).b));  // detection: sight only
	Writer wears;
	wears.bytes(dbField(0, Writer().str("Helm").b)).bytes(dbField(0, Writer().str("Mail").b));
	proto.bytes(dbField(32, wears.b));
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	Writer file;
	file.bytes(table({}));
	file.bytes(table({race.b}));
	Writer scout;  // the same race with its own sound folder (unknown2)
	scout.bytes(dbField(0, Writer().str("Goblin Shaman").b)).bytes(dbField(1, Writer().str("goblin").b));
	scout.bytes(dbField(8, Writer().str("monsters\\shaman").b));
	file.bytes(table({proto.b, Writer().bytes(dbField(0, Writer().str("Second").b)).b, scout.b}));
	Bytes udb = dbField(0, file.b);
	Database db;
	db.parseFile(udb, {{"hit_locations", "SffUU", "name,resist,resist2,unknown,unknown2"},
		{"race_models", "SUFFUUFfFUUf222222            SssFSsfUUfUUIUSBFUUUU",
		 "name,type_id,health_regen,mana_regen,language,locomotion,vision_arc,speeds,attack_distance,ai_stay,ai_lie,attack,head,torso,left_arm,right_arm,left_leg,right_leg,mask,textures,textures2,model_shift,sfx_path,steps_path,anim_speeds,idle_sound_p,attack_sound_p,defence"},
		{"monster_prototypes", "SSIUIFFFSFFFFFFFFFUFFFFFFff33sfssSFFFFFUFUSF",
		 "name,base_race,unknown,skin,hair,complexion_x,complexion_y,complexion_z,unknown2,hp,mana,absorption,tuning_actions,tuning_move,attack_range,to_hit,parry,weapon_weight,weapon_type_id,damage_min,damage_max,general_skills,steal_skills,tame_skills,peripheral_skills,senses,detection,loot,rare_loot,items,skills,spells,wears"},
		{"npcs", "S", "name"}});  // missing trailing section: skipped
	CHECK(db.table("monster_prototypes").size() == 3 && db.table("hit_locations").empty() && db.table("npcs").empty());
	CHECK(db.find("monster_prototypes", "GOBLIN SCOUT") && !db.find("monster_prototypes", "nobody"));
	play::UnitStats s = play::unitStats(db, "goblin scout");
	CHECK(s.found && s.race == "goblin" && s.figure == "unmogo" && s.character);
	CHECK(near(s.animSpeed, 2));
	CHECK(near(s.hp, 20) && near(s.toHit, 12) && near(s.parry, 5) && near(s.damageMin, 7) && near(s.damageMax, 13));
	CHECK(near(s.complexion.x, 0.7f) && near(s.complexion.y, 0.2f) && near(s.complexion.z, 0.5f));  // remake order
	CHECK(near(s.walk, 1.454f, 1e-3f) && near(s.run, 4.362f, 1e-3f) && near(s.sight, 8.5f) && near(s.visionArc, 200));
	CHECK(near(s.reach, 1.4f) && near(s.armour[2], 2) && near(s.armour[0], 4) && near(s.damageTypes[2], 2) && near(s.damageTypes[0], 0));
	CHECK((s.wears == std::vector<std::string>{"Helm", "Mail"}));
	play::UnitStats none = play::unitStats(db, "Second");  // no race: fallback speeds 0.4 / 0.16
	CHECK(none.found && near(none.hp, 10) && near(none.walk, 1.454f, 1e-3f) && near(none.damageTypes[2], 1));
	CHECK(!play::unitStats(db, "missing").found);
	CHECK(near(s.killExperience, 1) && s.baseLevel == 1 && s.altitude == 0.0f);  // no fields: experience and level 1, on the ground
	CHECK(s.detonation == 0.0f);  // no detonation field: steps shake nothing
	// UnitFog: senses (8.5, 4): night sight 4 %, no life sense; detection (0.6):
	// sight 0.6, the others 1; no detection: 1. peripheral_skills 3.5 m, else 0.
	CHECK(near(s.nightSight, 4.0f) && near(s.lifeSense, 0.0f) && near(s.lifeDetect, 1.0f));
	CHECK(near(s.sightDetect, 0.6f) && near(s.hearingDetect, 1.0f) && near(s.peripheral, 3.5f));
	CHECK(near(none.nightSight, 100.0f) && near(none.lifeSense, 0.0f));
	CHECK(near(none.sightDetect, 1.0f) && near(none.peripheral, 0.0f));
	// UnitSounds: the race's voice folder, step folders and voice chances; a
	// prototype's own folder (unknown2) replaces the race's.
	CHECK(s.voiceDir == "monsters\\goblin" && s.idleSoundP == 30 && s.attackSoundP == 60);
	CHECK((s.stepsPath == std::vector<std::string>{"steps\\grass", "steps\\sand"}) && none.stepsPath.empty());
	const play::UnitStats shaman = play::unitStats(db, "Goblin Shaman");
	CHECK(shaman.voiceDir == "monsters\\shaman" && shaman.idleSoundP == 30);

	// A hero (ensure_hero + hero_stats) through Database::load on a database.res.
	Writer hero;
	hero.bytes(dbField(0, Writer().str("Hero Test").b)).bytes(dbField(1, Writer().str("Goblin").b));
	hero.bytes(dbField(19, Writer().f32(1).b)).bytes(dbField(20, Writer().f32(1).b));
	hero.bytes(dbField(33, Writer().str("Knife.Bronze").b));  // weapon
	hero.bytes(dbField(43, Writer().f32(35).b));              // experience (the kill reward)
	hero.bytes(dbField(35, Writer().f32(2).b)).bytes(dbField(41, Writer().u32(9).b));  // altitude, base_level
	hero.bytes(dbField(27, Writer().bytes(dbField(0, Writer().f32(40).b)).bytes(dbField(1, Writer().f32(1).b))
		.bytes(dbField(2, Writer().f32(5).b)).bytes(dbField(3, Writer().f32(12).b)).b));  // loot
	hero.bytes(dbField(29, Writer().bytes(dbField(0, Writer().str("Skin [2]").b)).b));    // items
	Writer unitsFile;
	unitsFile.bytes(table({})).bytes(table({race.b})).bytes(table({hero.b}));
	Writer npc;
	npc.bytes(dbField(0, Writer().str("hero test").b)).bytes(dbField(2, Writer().f32(80.5f).b)).bytes(dbField(3, Writer().f32(25).b)).bytes(dbField(4, Writer().f32(30).b));
	npc.bytes(dbField(5, Writer().f32(17).b));  // int 17 (a Kania Paladin's)
	npc.bytes(dbField(7, Bytes{10, 3, 0, 0, 0, 0}));  // skills2: melee 10, archery 3
	unitsFile.bytes(table({npc.b}));
	Writer knife;
	knife.bytes(dbField(0, Writer().str("Knife").b)).bytes(dbField(1, Writer().str("Dagger").b));
	knife.bytes(dbField(21, Writer().u32(27).b)).bytes(dbField(24, Writer().f32(5).b)).bytes(dbField(25, Writer().f32(3).b));
	knife.bytes(dbField(26, Writer().f32(0).f32(1).f32(0).f32(0).f32(0).f32(0).f32(0).b));
	knife.bytes(dbField(29, Writer().f32(4).b)).bytes(dbField(30, Writer().f32(2).b));
	Writer bronze;
	bronze.bytes(dbField(0, Writer().str("Bronze").b)).bytes(dbField(10, Writer().f32(1.5f).b));
	Writer itemsFile;
	itemsFile.bytes(table({bronze.b})).bytes(table({knife.b})).bytes(table({}));
	auto res = ResArchive::fromBytes(makeRes({{"units.udb", dbField(0, unitsFile.b)}, {"items.idb", dbField(0, itemsFile.b)}}));
	CHECK(res != nullptr);
	if (res) {
		Database full = Database::load(*res);
		play::UnitStats h = play::heroStats(full, "Hero Test");
		CHECK(h.found && h.armed && h.melee == 10 && near(h.str, 25) && near(h.dex, 30));
		CHECK(near(h.damageMin, 7.5f) && near(h.damageMax, 12) && near(h.damageTypes[1], 1) && near(h.damageTypes[2], 0));
		CHECK(near(h.toHit, 19) && near(h.parry, 17) && near(h.actions, 16) && near(h.weaponActions, 27) && near(h.reach, 1.3f));
		// PAR-8026d70: the row's 80.5 is booked x 1.04^(17 - 25) (BuildNpcStats 0x513da0 -> 0x523960), 58.82, not
		// as it stands; the pools follow the booked total.
		const float booked = float(80.5 * std::pow(1.04, -8.0));
		CHECK(near(booked, 58.8209f, 1e-3f) && near(h.totalExperience, booked) && near(h.intel, 17));
		CHECK(near(h.hp, play::basePool(booked, 25)) && near(h.mana, play::basePool(booked, 30, true)) && near(h.killExperience, 35));
		CHECK(near(play::unitStats(full, "Hero Test").killExperience, 35));
		CHECK(play::unitStats(full, "Hero Test").baseLevel == 9 && near(play::unitStats(full, "Hero Test").altitude, 2));
		CHECK((h.items == std::vector<std::string>{"Skin [2]"}) && near(h.loot[0], 40) && near(h.loot[2], 5) && near(h.loot[3], 12) && h.rareLoot[3] == 0);
		play::UnitStats bare = play::heroStats(full, "Goblin Scout");  // no such prototype here
		CHECK(!bare.found);
	}
	// base_pool = attr / 25 * 30 * 1.1^(log(max(exp, 1) / 50) / log(1.61)).
	CHECK(near(play::basePool(0, 25), 13.7120f, 1e-3f) && near(play::basePool(50, 25), 30) && near(play::basePool(80.5f, 50), 66));
}

static void testExperience() {
	// PAR-7d9c4ba: a hero's level from its total experience (CUnitServer::Level 0x556760, ai.reg Consider Modifier 200,
	// Log Base 1.61); before, every party unit was level 1.
	CHECK(play::unitLevel(271) == 1 && play::unitLevel(1000) == 3 && play::unitLevel(10000) == 8 && play::unitLevel(100000) == 13);
	CHECK(play::unitLevel(200) == 0 && play::unitLevel(100) == -1 && play::unitLevel(322) == 1);
	// A zero total is the FPU's integer indefinite, as game.exe's; the 32-bit gap keeps it from ever counting as weaker.
	CHECK(play::unitLevel(0) == std::numeric_limits<int>::min() && play::unitLevel(-5) == std::numeric_limits<int>::min());
	CHECK(play::levelGap(7, play::unitLevel(0)) < 0 && play::levelGap(7, 1) == 6);
	// The party split: equal float32 shares, nothing for an empty party.
	CHECK(near(play::partyShare(10, 1), 10) && near(play::partyShare(10, 3), 3.3333333f) && play::partyShare(10, 0) == 0);
	// sp_full_xp: 1 everyone the whole amount, 2 only the main hero.
	CHECK(near(play::partyShareFor(10, 3, 0, true), 3.3333333f) && near(play::partyShareFor(10, 3, 1, false), 10));
	CHECK(near(play::partyShareFor(10, 3, 2, true), 10) && near(play::partyShareFor(10, 3, 2, false), 3.3333333f));
	CHECK(play::partyShareFor(10, 0, 1, true) == 0 && near(play::partyShareFor(10, 1, 2, false), 10));
	// Int 25: the share itself; the debt is paid off first.
	play::Experience e;
	e.total = 100;
	e.debt = 4;
	CHECK(near(play::gainExperience(e, 10, 25), 6) && near(e.exp, 6) && near(e.total, 106) && e.debt == 0);
	// Int 30: x 1.04^5.
	float gained = 0;
	CHECK(near(play::gainExperience(e, 10, 30, &gained), 12.1665290f, 1e-4f) && near(e.exp, 18.1665290f, 1e-4f) && near(gained, 12.1665290f, 1e-4f));
	// A gain smaller than the debt only lowers it; Int 20 gives less.
	play::Experience owed;
	owed.debt = 20;
	CHECK(play::gainExperience(owed, 10, 25, &gained) == 0 && near(owed.debt, 10) && owed.total == 0 && near(gained, 10));
	CHECK(near(play::gainExperience(owed, 20, 20), 20 * 0.8219271f - 10, 1e-4f) && owed.debt == 0);
	play::Experience low;
	CHECK(near(play::gainExperience(low, 20, 20), 20 * 0.8219271f, 1e-4f));
	// The pool refresh: base_pool for a positive total, 0 for none.
	CHECK(near(play::experiencePool(50, 25), 30) && near(play::experiencePool(80.5f, 50), 66) && play::experiencePool(0, 25) == 0);
	CHECK(near(play::experiencePool(106, 25), play::basePool(106, 25)));
	// Flying numbers: 3 s life, experience 0.5 s late, drift and fade.
	CHECK(!play::flyingNumber(0.2f, true).visible && play::flyingNumber(0.2f, false).visible && !play::flyingNumber(3.1f, false).visible);
	const play::FlyingNumber f = play::flyingNumber(2.0f, true);
	CHECK(f.visible && near(f.t, 0.5f) && f.dx == 60 && f.dy == -50 && near(f.alpha, 127.0f / 255.0f));
	CHECK(play::flyingNumber(3.5f, true).visible && !play::flyingNumber(3.6f, true).visible);
	// Hit numbers: the health fraction lost x max HP, truncated.
	CHECK(play::hitNumber(20, 15, 20) == 5 && play::hitNumber(20, 20, 20) == 0 && play::hitNumber(7.9f, 0, 20) == 7 && play::hitNumber(5, 0, 0) == 0);
	// GitHub #254: health is shown rounded (halves to even); a live unit (above 0.5) never shows 0.
	CHECK(play::shownHp(0.6f) == 1 && play::shownHp(0.5f) == 0 && play::shownHp(1.5f) == 2 && play::shownHp(2.5f) == 2);
	CHECK(play::shownHp(-3.0f) == 0 && play::shownHp(30.4f) == 30 && !play::dyingHp(0.51f) && play::shownHp(0.51f) == 1);
	// The wolf: 31 max, hits to 8.7, 2.6 and 0.3 (dead). The truncated float numbers showed 22 + 6 + 2 = 30.
	CHECK(play::hitNumber(31, 8.7f, 31) == 22 && play::hitNumber(8.7f, 2.6f, 31) == 6 && play::hitNumber(2.6f, 0.3f, 31) == 2);
	// Over the shown health (31, 9, 3, 0) they add up to the 31 the panel showed.
	CHECK(play::shownHitNumber(31, 8.7f, 31) == 22 && play::shownHitNumber(8.7f, 2.6f, 31) == 6 && play::shownHitNumber(2.6f, 0.3f, 31) == 3);
	CHECK(play::shownHitNumber(10.2f, 10.0f, 20) == 0);  // a fraction that leaves the shown health shows 0
}

static void testLoot() {
	// Stack specs (Items.from_spec).
	CHECK(play::parseStack(" Material.Thick [2] ").id == "material.thick" && play::parseStack("Material.Thick [2]").count == 2);
	CHECK(play::parseStack("Knife.Bronze").id == "knife.bronze" && play::parseStack("Knife.Bronze").count == 1);
	CHECK(play::parseStack("money [0]").count == 1 && play::parseStack("money [25]").count == 25);
	CHECK(play::parseStack("Spell Container [Fireball 2]").id == "spell:fireball2");
	CHECK(play::parseStack("Sword.Steel[weak {it}]").id == "sword.steel|weak{it}");
	CHECK(play::parseStack("Prototype.Fireball").id == "keystone:fireball" && play::parseStack("modifier.e1 [3]").id == "rune:e1");
	CHECK(play::parseStack("modifier.e1 [3]").count == 3);

	// Items.roll_loot: items (stack counts), map quick / quest items, then the gold as game.exe's CHoover::CollectLoot
	// (0x461cb0, PAR-14dbdfa) rolls it: per roll round-half-even(min), or the truncated float in [min, max) when
	// max > min, kept when the percent 1..100 is within the chance; both rolls summed into one money item if above 0.
	play::UnitStats s;
	s.items = {"Material.Thick [2]", "Knife.Bronze", " "};
	s.loot = {50, 1, 3, 9};
	s.rareLoot = {100, 1, 2, 2};
	auto seq = [](std::vector<float> v) {
		return [v, i = size_t(0)]() mutable { return v[i++ % v.size()]; };
	};
	// loot: amount int(3 + 0.5 x 6) = 6, percent 50 <= 50 kept; rare: amount 2, kept.
	std::vector<std::string> got = play::rollLoot(s, {"Potion"}, {"Key"}, seq({0.5f, 0.49f, 0.0f}));
	CHECK((got == std::vector<std::string>{"material.thick", "material.thick", "knife.bronze", "potion", "key", "money [8]"}));
	// percent 51 > 50: the loot roll is lost, the rare one stays.
	CHECK(play::rollLoot(s, {}, {}, seq({0.5f, 0.5f, 0.0f})).back() == "money [2]");
	const auto gold = [&](std::array<float, 4> roll, std::vector<float> v) { return play::lootGold(roll, seq(v)); };
	// [1, 5): 1..4, never 5 (UE drew 1..5 inclusive).
	CHECK(gold({100, 1, 1, 5}, {0.0f, 0.0f}) == 1);
	CHECK(gold({100, 1, 1, 5}, {0.9999f, 0.0f}) == 4);
	CHECK(gold({100, 1, 1, 5}, {1.0f, 0.0f}) == 4);
	// min 0 can give 0 (UE gave at least 1).
	CHECK(gold({100, 1, 0, 2}, {0.1f, 0.0f}) == 0);
	// max 0 with min > 0 pays the rounded minimum, half to even (UE paid nothing).
	CHECK(gold({100, 1, 2.5f, 0}, {0.0f}) == 2);
	CHECK(gold({100, 1, 3.5f, 0}, {0.0f}) == 4);
	CHECK(gold({100, 1, 3.4f, 3.4f}, {0.0f}) == 3);
	// chance 0 never pays; chance 100 always does.
	CHECK(gold({0, 1, 5, 5}, {0.0f}) == 0);
	CHECK(gold({100, 1, 5, 5}, {0.99999f}) == 5);
	// The sum is clamped at 0 and no money item is made for it.
	s.items.clear();
	s.loot = {100, 1, -5, -5};
	s.rareLoot = {100, 1, 3, 3};
	CHECK(play::rollLoot(s, {}, {}, seq({0.0f})).empty());
	s.loot = {0, 0, 0, 0};
	s.rareLoot = {0, 0, 0, 0};
	CHECK(play::rollLoot(s, {}, {}, seq({0.0f})).empty());

	// Item names from texts.res (Items.title / type_text / log_text).
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	auto row = [](std::initializer_list<std::pair<int, Bytes>> fields) {
		Writer w;
		for (const auto& [id, b] : fields) w.bytes(dbField(uint8_t(id), b));
		return w.b;
	};
	auto str = [](const char* t) { return Writer().str(t).b; };
	const Bytes bronze = row({{0, str("Bronze")}, {1, str("metal")}});
	const Bytes iron = row({{0, str("Iron")}, {1, str("metal")}});
	const Bytes knife = row({{0, str("Knife")}, {1, str("Dagger")}, {3, str("metal")}, {15, Bytes{1}}});
	const Bytes club = row({{0, str("Club")}, {1, str("Hammer")}, {3, str("metal")}});  // fixed (not deconstructable)
	const Bytes helm = row({{0, str("Helm")}, {1, str("Helm")}, {3, str("metal")}});
	const Bytes potion = row({{0, str("Potion")}, {3, str("None")}});
	const Bytes wand = row({{0, str("Wand")}, {3, str("wood")}, {21, Writer().u32(5).b}});
	const Bytes key = row({{0, str("Key")}});
	const Bytes material = row({{0, str("Material")}});
	const Bytes skin = row({{0, str("Skin")}});
	Writer items;
	items.bytes(table({bronze, iron})).bytes(table({knife, club})).bytes(table({helm})).bytes(table({potion, wand}))
		.bytes(table({key})).bytes(table({material, skin}));
	auto txt = [](const char* t) { return Bytes(t, t + std::strlen(t)); };
	auto res = ResArchive::fromBytes(makeRes({{"items.idb", dbField(0, items.b)}}));
	auto texts = ResArchive::fromBytes(makeRes({
		{"weapon knife bronze", txt("Bronze knife\r\nA short blade.")},
		{"weapon club iron", txt("Iron club")},
		{"litem skin", txt("Skin\nA hide.")},
		{"material thick", txt(" Thick leather \n")},
		{"matshort bronze", txt("brz")},
		{"string item_weapon", txt("Weapon")},
		{"string item_armor_upper", txt("Head armour")},
		{"string item_potion", txt("Potion")},
		{"string item_wand", txt("Wand")},
		{"string item_loot", txt("Loot")},
		{"string item_material", txt("Material")},
		{"string format_item1", txt("%s: %s")},
		{"string format_item2", txt("%d x %s: %s")},
	}));
	CHECK(res && texts);
	if (!res || !texts) return;
	GameData g;
	g.db = std::make_shared<Database>(Database::load(*res));
	g.texts = std::move(texts);
	g.codePage = 1252;
	CHECK(play::itemKind(*g.db, "knife.bronze") == "weapon" && play::itemKind(*g.db, "material.thick") == "material");
	CHECK(play::itemKind(*g.db, "skin") == "loot" && play::itemKind(*g.db, "potion") == "quick" && play::itemKind(*g.db, "key") == "quest");
	CHECK(play::itemKind(*g.db, "spell:x") == "spell" && play::itemKind(*g.db, "rune:e1") == "rune" && play::itemKind(*g.db, "nothing").empty());
	CHECK(play::itemTitle(g, "Knife.Bronze") == "Bronze knife");    // "<prefix> <base> <material>"
	CHECK(play::itemTitle(g, "skin") == "Skin");                     // "<prefix> <base>"
	CHECK(play::itemTitle(g, "material.thick") == "Thick leather");  // "material <m>"
	CHECK(play::itemTitle(g, "knife.iron") == "Knife (Iron)");       // no text, no matshort
	CHECK(play::itemTitle(g, "club") == "Iron club");                // fixed: its material type's text
	CHECK(play::itemTitle(g, "helm") == "Head armour");              // fixed, no text: the type line
	CHECK(play::itemTitle(g, "old boot.bronze") == "Old Boot (brz)");
	CHECK(play::itemTypeText(g, "potion") == "Potion" && play::itemTypeText(g, "wand") == "Wand" && play::itemTypeText(g, "key").empty());
	CHECK(play::itemLogText(g, "knife.bronze") == "Weapon: Bronze knife");
	CHECK(play::itemLogText(g, "skin", 3) == "3 x Loot: Skin");

	// The corpse reach: 0.4 + 0.05 + 0.3 x (0.5 + 0.05).
	CHECK(near(play::lootReach(0.4f, 0.5f), 0.615f, 1e-5f));
	// The loot clip: AC_SPECIAL, modifier 48 (bows 52), weapon bits, no state.
	CHECK(anim::adbCode("loot", 0x10000, 4) == (0x40000u | 48u * 0x400000u | 4u));
	CHECK(anim::adbCode("loot", 0, 32) == (0x40000u | 52u * 0x400000u | 32u));
}

static void testRanged() {
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	auto row = [](std::initializer_list<std::pair<int, Bytes>> fields) {
		Writer w;
		for (const auto& [id, b] : fields) w.bytes(dbField(uint8_t(id), b));
		return w.b;
	};
	auto str = [](const char* t) { return Writer().str(t).b; };
	auto f = [](float v) { return Writer().f32(v).b; };
	auto u = [](uint32_t v) { return Writer().u32(v).b; };
	const Bytes race = row({{0, str("Human")}, {8, f(0.4f)}});  // attack_distance 0.4: melee reach 1.3
	const Bytes toad = row({{0, str("Toad")}, {1, str("Human")}, {14, f(8)}});
	const Bytes club = row({{0, str("Clubman")}, {1, str("Human")}, {14, f(2)}});
	const Bytes archer = row({{0, str("Archer")}, {1, str("Human")}, {14, f(8)}, {18, u(8)}, {33, str("Bow.Oak")}});
	const Bytes second = row({{0, str("Second")}, {1, str("Human")}, {18, u(8)}, {33, str("None")}, {42, str("Sword")}});
	const Bytes bare = row({{0, str("Bare")}, {1, str("Human")}, {14, f(9)}, {18, u(8)}});
	const Bytes hero = row({{0, str("Bowman")}, {1, str("Human")}, {14, f(0.5f)}, {33, str("Bow")}});
	const Bytes heroBare = row({{0, str("Fist")}, {1, str("Human")}, {14, f(0.5f)}});
	const Bytes heroWeak = row({{0, str("Weak")}, {1, str("Human")}, {14, f(0.5f)}, {33, str("Sword")}});
	Writer units;
	units.bytes(table({})).bytes(table({race})).bytes(table({toad, club, archer, second, bare, hero, heroBare, heroWeak}));
	units.bytes(table({row({{0, str("Bowman")}, {4, f(30)}, {7, Bytes{12, 20, 0, 0, 0, 0}}}),
		row({{0, str("Fist")}, {4, f(30)}, {7, Bytes{12, 20, 0, 0, 0, 0}}}),  // dex 30, melee 12, archery 20
		row({{0, str("Weak")}, {4, f(10)}, {7, Bytes{2, 0, 0, 0, 0, 0}}})}));  // dex 10, melee 2
	const auto n = [](uint32_t v) { return Writer().u32(v).b; };
	// Field 21: the weapon's attack interval ("actions"), field 8 its weight.
	const Bytes bow = row({{0, str("Bow")}, {1, str("Bow")}, {8, f(2)}, {21, n(40)}, {23, f(16)}, {24, f(3)}, {25, f(2)}});
	const Bytes sword = row({{0, str("Sword")}, {1, str("Sword")}, {8, f(3)}, {21, n(22)}, {23, f(0.2f)}, {24, f(5)}, {25, f(3)}});
	Writer items;
	items.bytes(table({row({{0, str("Oak")}}), row({{0, str("Mith")}, {10, f(2)}})})).bytes(table({bow, sword})).bytes(table({}));  // Mith: damage x 2
	auto res = ResArchive::fromBytes(makeRes({{"units.udb", dbField(0, units.b)}, {"items.idb", dbField(0, items.b)}}));
	CHECK(res != nullptr);
	if (!res) return;
	Database db = Database::load(*res);
	// Monster tables: attack range over 3 m shoots from it.
	const play::UnitStats t = play::unitStats(db, "Toad");
	CHECK(t.ranged && near(t.reach, 8) && near(t.range, 8));
	const play::UnitStats c = play::unitStats(db, "Clubman");
	CHECK(!c.ranged && near(c.reach, 2) && near(c.range, 2));
	// Item weapons: the held weapon decides (natural range dropped).
	const play::UnitStats a = play::unitStats(db, "Archer");
	CHECK(a.weaponTypeId == 8 && a.ranged && near(a.reach, 16) && near(a.range, 16));
	const play::UnitStats s2 = play::unitStats(db, "Second");  // "None" skipped: the second weapon
	CHECK(!s2.ranged && near(s2.reach, 1.5f) && near(s2.range, 0.2f));
	const play::UnitStats b = play::unitStats(db, "Bare");  // no weapon: melee reach, no range
	CHECK(!b.ranged && near(b.reach, 1.3f) && b.range == 0);
	// The map's UNIT_WEAPONS replace the prototype's.
	play::UnitStats m = play::unitStats(db, "Archer");
	const std::vector<std::string> mapSword = {"Sword.Oak"};
	play::heldWeapon(db, m, &mapSword);
	CHECK(!m.ranged && near(m.reach, 1.5f));
	// PAR-131fbc5: a held item times the unit's attacks by its own actions (decompile 0x54d960), and its weight is the
	// held weight; before, the prototype's tuning_actions stayed (armed false, no weapon actions).
	CHECK(a.armed && near(a.weaponActions, 40) && near(a.heldWeaponWeight, 2));
	CHECK(m.armed && near(m.weaponActions, 22) && near(m.heldWeaponWeight, 3));
	CHECK(!b.armed && !t.armed && !c.armed);  // no item: the prototype's own interval
	// A map record's editor equipment counts only when its stats import.
	const std::vector<std::string> noArmors;
	const play::MapUnitKit own = play::mapUnitKit(db, "Archer", noArmors, mapSword, false);
	CHECK(own.found && own.weapons.size() == 1 && own.weapons[0] != "sword.oak");
	// PAR-9b0c6af: an importing record's lists replace the prototype's kit (477b00 releases it first): the record's
	// sword alone, not the prototype's bow beside it; a record with no weapon is unarmed.
	const play::MapUnitKit added = play::mapUnitKit(db, "Archer", noArmors, mapSword, true);
	CHECK(added.found && added.weapons.size() == 1 && added.weapons[0] == "sword.oak");
	CHECK(play::mapUnitKit(db, "Archer", noArmors, {}, true).weapons.empty());
	// CL-638: the importing record's spells replace the prototype's (lower case); a record without them casts none;
	// a record that does not import keeps the prototype's.
	const play::MapUnitKit cast = play::mapUnitKit(db, "Archer", noArmors, mapSword, true, {"Lightning{E2}", " "});
	CHECK(cast.ownSpells && cast.spells == std::vector<std::string>{"lightning{e2}"});
	CHECK(play::mapUnitKit(db, "Archer", noArmors, {}, true).ownSpells && play::mapUnitKit(db, "Archer", noArmors, {}, true).spells.empty());
	CHECK(!play::mapUnitKit(db, "Archer", noArmors, mapSword, false, {"lightning{e2}"}).ownSpells);
	const std::vector<std::string> fiveWeapons(5, "Sword.Oak");
	CHECK(play::mapUnitKit(db, "Archer", noArmors, fiveWeapons, true).weapons.size() == 4);
	CHECK(!play::mapUnitKit(db, "Nobody", noArmors, mapSword, true).found);
	play::UnitStats natural = play::unitStats(db, "Toad");  // not an item weapon: unchanged
	play::heldWeapon(db, natural, &mapSword);
	CHECK(natural.ranged && near(natural.reach, 8) && !natural.armed);
	// Heroes: a bow uses archery and has no parry; unarmed keeps the prototype's range.
	const play::UnitStats h = play::heroStats(db, "Bowman");
	CHECK(h.ranged && h.archery == 20 && h.melee == 12 && near(h.reach, 16) && near(h.toHit, 25) && h.parry == 0);
	// ACC-24b89a2: unarmed, game.exe 0x555ada uses the prototype's to_hit and parry (default 5), not melee 12 +
	// (dex 30 - 25) = 17 as before.
	const play::UnitStats fist = play::heroStats(db, "Fist");
	CHECK(!fist.ranged && near(fist.toHit, 5) && near(fist.parry, 5) && near(fist.reach, 1.3f) && near(fist.range, 0.5f));
	// ACC-24b89a2: game.exe 0x555a00 sets no floor: melee 2 + (dex 10 - 25) + the sword's attack 0 / defence 0 is
	// -13 for both (before: floored at 1); the hit roll keeps its own floor of 0.
	const play::UnitStats weak = play::heroStats(db, "Weak");
	CHECK(weak.armed && near(weak.toHit, -13) && near(weak.parry, -13));
	CHECK(play::hitRoll(int(weak.toHit), 0.0f, 0, {0, 0}) == 0.0f && play::hitProbability(5, int(weak.parry), 0.0f, {0, 0}) == 1.0);
	// GH-312: a spell in the weapon ("|spell{...}", the raw "[spell {...}]") or its wear ("@lost~spent") keeps the
	// material's damage (before: the material read as "mith|acid{it}", not found, so the bare 5..8).
	for (const char* id : {"sword.mith", "sword.mith|acid{it;e2}", "Sword.Mith[acid {it;e2}]", "sword.mith@1.5~2", "sword.mith|acid{it}@1.5"}) {
		const std::vector<std::string> held{id};
		const play::UnitStats k = play::heroStats(db, "Fist", nullptr, &held);
		CHECK(k.armed && near(k.damageMin, 10) && near(k.damageMax, 16));
	}
	// Arrows (AUD-e7f0860, 67aa70): 1.3333334 m of planar distance a logic tick, z scaled alike, arriving once the
	// planar distance is under a step.
	const float arrowTick = play::LogicTick;
	const play::MissileStep s = play::missileStep({0, 0, 0}, {10, 0, 0}, arrowTick);
	CHECK(!s.arrived && near(s.at.x, 1.3333334f) && near(s.at.y, 0));
	const play::MissileStep end = play::missileStep({8.7f, 0, 0}, {10, 0, 0}, arrowTick);
	CHECK(end.arrived && near(end.at.x, 10));
	CHECK(!play::missileStep({8.6f, 0, 0}, {10, 0, 0}, arrowTick).arrived);
	const play::MissileStep diag = play::missileStep({0, 0, 0}, {3, 4, 5}, arrowTick);
	CHECK(!diag.arrived && near(diag.at.x, 0.8f) && near(diag.at.y, 1.0666667f) && near(diag.at.z, 1.3333334f));
	CHECK(play::missileStep({0, 0, 0}, {1, 0, 30}, arrowTick).arrived);  // planar arrival: the height does not count
	// 30 m apart, one step a tick: the arrow arrives on the 23rd (the remake's 28 m/s did on the 20th).
	{
		decltype(play::MissileStep::at) at{0, 0, 0};
		int ticks = 0;
		for (bool arrived = false; !arrived && ticks < 100; ++ticks) {
			const play::MissileStep step = play::missileStep(at, {30, 0, 0}, arrowTick);
			at = step.at;
			arrived = step.arrived;
		}
		CHECK(ticks == 23);
	}
}

static void testBody() {
	// race_models parts through Database::load: [type, sever mask, size, lethality].
	auto row = [](std::initializer_list<std::pair<int, Bytes>> fields) {
		Writer w;
		for (const auto& [id, b] : fields) w.bytes(dbField(uint8_t(id), b));
		return w.b;
	};
	auto part = [](const char* type, uint32_t sever, float size, float lethal) {
		return Writer().bytes(dbField(0, Writer().str(type).b)).bytes(dbField(1, Writer().u32(sever).b))
			.bytes(dbField(2, Writer().f32(size).b)).bytes(dbField(3, Writer().f32(lethal).b)).b;
	};
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	// Head 0.5 (lethal 1.01), torso 1 (1.01), arms 0.4 (0.1, cut by type 0), legs 0.5 (0.15).
	const Bytes race = row({{0, Writer().str("Human").b}, {7, Writer().f32(0.4f).f32(0.16f).b},
		{12, part("skull", 0, 0.5f, 1.01f)}, {13, part("torso", 0, 1, 1.01f)}, {14, part("arm", 1, 0.4f, 0.1f)},
		{15, part("arm", 1, 0.4f, 0.1f)}, {16, part("leg", 0, 0.5f, 0.15f)}, {17, part("leg", 0, 0.5f, 0.15f)}});
	const Bytes proto = row({{0, Writer().str("Man").b}, {1, Writer().str("Human").b}, {9, Writer().f32(40).b}, {13, Writer().f32(1.5f).b}});
	Writer units;
	units.bytes(table({})).bytes(table({race})).bytes(table({proto}));
	auto res = ResArchive::fromBytes(makeRes({{"units.udb", dbField(0, units.b)}}));
	CHECK(res != nullptr);
	if (!res) return;
	Database db = Database::load(*res);
	const play::UnitStats s = play::unitStats(db, "Man");
	CHECK(s.parts[0].type == 0 && s.parts[1].type == 1 && s.parts[2].type == 2 && s.parts[5].type == 3);
	CHECK(near(s.parts[0].size, 0.5f) && near(s.parts[0].lethal, 1.01f) && s.parts[2].sever == 1 && s.parts[4].sever == 0);
	CHECK(near(s.raceRun, 0.4f) && near(s.raceWalk, 0.16f) && near(s.tuningMove, 1.5f));

	play::Body b = play::makeBody(s.parts, 40);
	CHECK(!b.empty && near(b.parts[1].max, 40) && near(b.parts[0].max, 20) && near(b.parts[2].max, 16) && b.parts[3].state == 3);
	CHECK(near(play::bodyHp(b), 40));
	// A leg loses its own damage: health falls by the lost fraction x lethality x max.
	CHECK(!play::hurtPart(b, 4, 5));
	CHECK(near(b.parts[4].cur, 15) && near(play::bodyHp(b), 40 - 0.25f * 0.15f * 40));
	CHECK(near(play::woundFactor(b, 3), 1) && !play::legsBlockRunning(b));  // 75 %: no factor yet
	play::hurtPart(b, 4, 6);  // 9 / 20: below half
	CHECK(near(play::woundFactor(b, 3), 0.5f) && play::legsBlockRunning(b) && near(play::woundFactor(b, 2), 1));
	play::hurtPart(b, 4, 10);  // below 0: disabled, the factor 0.33
	CHECK(b.parts[4].state == 2 && near(play::woundFactor(b, 3), 0.33f));
	CHECK(near(play::bodyHp(b), 40 - 0.15f * 40, 1e-3f));  // a part below 0 counts as all lost
	// Severing: below -5 x max, or a type at least the max that the mask names.
	std::array<float, 7> cut{};
	cut[0] = 16;
	CHECK(play::hurtPart(b, 2, 1, &cut) && b.parts[2].state == 1 && near(b.parts[2].cur, -80));
	cut[0] = 0;
	cut[2] = 30;  // type 2 is not in the leg's mask
	CHECK(!play::hurtPart(b, 5, 1, &cut) && b.parts[5].state == 3);
	CHECK(play::hurtPart(b, 5, 200) && b.parts[5].state == 1);  // 19 - 200 < -100
	CHECK(!play::hurtPart(b, 2, 5));  // a severed part takes nothing more
	// The hit table moves to an intact neighbour: slot 8 is the left arm (severed) -> right arm.
	CHECK(play::bodyHitPart(b, 8) == 3 && play::bodyHitPart(b, 17) == 1 && play::bodyHitPart(b, 0) == 0);
	// Whole-body damage by lethality over the parts that still take it, then healing.
	play::Body w = play::makeBody(s.parts, 40);
	play::bodyDamage(w, 10);
	CHECK(near(play::bodyHp(w), 30, 1e-3f));
	play::healBody(w, 10);
	CHECK(near(play::bodyHp(w), 40, 1e-3f) && w.parts[0].state == 3);
	play::hurtPart(w, 0, 25);  // the head below 0: disabled
	CHECK(w.parts[0].state == 2 && play::dyingHp(play::bodyHp(w)));  // lethality 1.01 kills
	play::healBody(w, 30);
	CHECK(w.parts[0].state == 3 && w.parts[0].cur > 0);
	// Original 0x5254b0: split a typed whole hit over attached parts before
	// applying the damage type's sever threshold in 0x525070.
	const play::Body whole = play::makeBody({play::PartSpec{}, {1, 0, 1, 0.75f},
		{2, 1u << 3, 0.2f, 0.25f}, {}, {}, {}}, 100);
	play::Body threshold = whole, below = whole, layered = whole, otherType = whole;
	play::bodyDamage(threshold, 100, 3);
	play::bodyDamage(below, 99, 3);
	CHECK(threshold.parts[2].state == 1 && below.parts[2].state == 3);
	play::bodyDamageParts(layered, {0, 0, 100, 0, 0, 0}, 3);
	play::bodyDamageParts(otherType, {0, 0, 100, 0, 0, 0}, 4);
	CHECK(layered.parts[2].state == 1 && otherType.parts[2].state == 2);
	CHECK(near(play::bodyHp(layered), 75) && near(play::bodyHp(otherType), 75));
	play::healBody(layered, 25);
	play::healBody(otherType, 25);
	CHECK(layered.parts[2].state == 1 && otherType.parts[2].state == 3);
	// A new maximum keeps each part's ratio.
	play::Body m = play::makeBody(s.parts, 40);
	play::hurtPart(m, 1, 10);
	play::setBodyMaxHp(m, 80);
	CHECK(near(m.parts[1].max, 80) && near(m.parts[1].cur, 60) && near(m.parts[0].max, 40) && near(m.parts[0].cur, 40));
	// No torso: plain health.
	CHECK(play::makeBody({}, 10).empty && play::bodyHitPart(play::makeBody({}, 10), 0) == 1);
	CHECK(play::dyingHp(0.5f) && !play::dyingHp(0.51f));
	// The severed mask and the hidden chains (the hair under the head, a hand under its arm).
	CHECK(play::severedMask(b) == ((1 << 2) | (1 << 5)) && play::severedMask(m) == 0);
	FigModel fm;
	for (const char* n : {"bd", "hd", "hr", "lh1", "lh2", "lh3", "rh1", "ll1", "rl1", "rl2"}) fm.parts.push_back({n, ""});
	const std::vector<int> par = {-1, 0, 1, 0, 3, 4, 0, 0, 0, 8};
	const std::vector<bool> cutArm = play::severedParts(fm, par, 1 << 2);
	CHECK(!cutArm[0] && !cutArm[1] && cutArm[3] && cutArm[4] && cutArm[5] && !cutArm[6] && !cutArm[9]);
	const std::vector<bool> cutHead = play::severedParts(fm, par, (1 << 0) | (1 << 1) | (1 << 5));
	CHECK(cutHead[1] && cutHead[2] && !cutHead[0] && cutHead[8] && cutHead[9] && !cutHead[7]);  // the torso bit hides nothing
	CHECK(play::severedParts(fm, par, 0) == std::vector<bool>(10, false));
	const play::LimbThrow lt = play::limbThrow({0, 1}, 0.5f, 0, 1);
	CHECK(near(lt.velocity.x, 0) && near(lt.velocity.y, 2.7f) && near(lt.velocity.z, 1.2f) && near(lt.spin, 9));
	// Combat.last_types: what armour left per type.
	std::array<float, 7> types{}, armour{}, left{};
	types[1] = 1;
	types[2] = 0.5f;
	armour[1] = 2;
	CHECK(near(play::absorb(10, types, armour, {}, 0, &left), 13) && near(left[1], 8) && near(left[2], 5) && left[0] == 0);
}

static void testStances() {
	// race_models speeds [run, walk, sneak, crawl] through Database::load.
	auto row = [](std::initializer_list<std::pair<int, Bytes>> fields) {
		Writer w;
		for (const auto& [id, b] : fields) w.bytes(dbField(uint8_t(id), b));
		return w.b;
	};
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	const Bytes four = row({{0, Writer().str("Human").b}, {7, Writer().f32(0.4f).f32(0.16f).f32(0.1f).f32(0.06f).b}});
	const Bytes two = row({{0, Writer().str("Wolf").b}, {7, Writer().f32(0.5f).f32(0.2f).b}});
	const Bytes man = row({{0, Writer().str("Man").b}, {1, Writer().str("Human").b}, {9, Writer().f32(40).b}});
	const Bytes wolf = row({{0, Writer().str("Wolfy").b}, {1, Writer().str("Wolf").b}, {9, Writer().f32(20).b}});
	Writer units;
	units.bytes(table({})).bytes(table({four, two})).bytes(table({man, wolf}));
	auto res = ResArchive::fromBytes(makeRes({{"units.udb", dbField(0, units.b)}}));
	CHECK(res != nullptr);
	if (!res) return;
	Database db = Database::load(*res);
	const play::UnitStats h = play::unitStats(db, "Man"), w = play::unitStats(db, "Wolfy");
	CHECK(h.stanceSpeeds && near(h.raceSneak, 0.1f) && near(h.raceCrawl, 0.06f) && !w.stanceSpeeds);
	// _move_base: the stance's own speed, else run / walk.
	CHECK(near(play::stanceRaceSpeed(h, play::StanceKneel, true), 0.1f) && near(play::stanceRaceSpeed(h, play::StanceCrawl, false), 0.06f));
	CHECK(near(play::stanceRaceSpeed(h, play::StanceStand, true), 0.4f) && near(play::stanceRaceSpeed(h, play::StanceStand, false), 0.16f));
	CHECK(near(play::stanceRaceSpeed(w, play::StanceCrawl, false), 0.2f));
	CHECK(play::moveSpeed(play::stanceRaceSpeed(h, play::StanceCrawl, false), 1) < play::moveSpeed(play::stanceRaceSpeed(h, play::StanceKneel, false), 1));
	// Gaits.
	CHECK(play::gaitOf(play::StanceCrawl, true) == 0 && play::gaitOf(play::StanceKneel, false) == 1);
	CHECK(play::gaitOf(play::StanceStand, false) == 2 && play::gaitOf(play::StanceStand, true) == 3);
	for (int g = 0; g < 4; ++g) CHECK(play::gaitOf(play::stanceOfGait(g), g == 3) == g);
	// Visibility, noise, hearing, the eye.
	CHECK(near(play::visFactor(play::StanceCrawl, false), 0.5f) && near(play::visFactor(play::StanceKneel, true), 1.125f));
	// Peripheral vision: the front half circle, strictly inside the range.
	CHECK(play::peripheralSees(2.0f, 3.5f, 1.5f) && play::peripheralSees(2.0f, 3.5f, -1.5f));
	CHECK(!play::peripheralSees(2.0f, 3.5f, 1.6f) && !play::peripheralSees(3.5f, 3.5f, 0.0f) && !play::peripheralSees(0.5f, 0.0f, 0.0f));
	CHECK(near(play::moveNoise("run", play::StanceStand), 2) && near(play::moveNoise("walk", play::StanceKneel), 0.2f));
	CHECK(near(play::moveNoise("crawl", play::StanceCrawl, 0.5f), 0.2f) && play::moveNoise("idle", play::StanceStand) == 0);
	CHECK(near(play::hearFactor(true, play::StanceStand), 0.5f) && near(play::hearFactor(true, play::StanceKneel), 1));
	CHECK(near(play::eyeOffset(1, play::StanceStand, false), 1.8f) && near(play::eyeOffset(1, play::StanceKneel, false), 1.26f));
	CHECK(near(play::eyeOffset(1, play::StanceStand, true), 0.36f) && near(play::eyeOffset(1, play::StanceCrawl, false), 0.36f));
	// The ADB state, and the crawl clip: a walk lying down; no running on knees.
	CHECK(play::stanceState(play::StanceCrawl, 0x10000) == 0x30000 && play::stanceState(play::StanceKneel, 0x10000) == 0x20000);
	CHECK(play::stanceState(play::StanceStand, 0x10000) == 0x10000);
	CHECK(anim::adbCode("crawl", 0x10000) == (anim::AC_WALK | 0x30000 | anim::STAGE_CYCLE));
	CHECK(anim::adbCode("run", 0x30000) == (anim::AC_WALK | 0x30000 | anim::STAGE_CYCLE));
	// Posture classes: a 1.8 m man stands in 3, kneels in 2, crawls in 1.
	CHECK(play::moveClass(0.5f, float(1.8 * 0.20000000298023224)) == 1 && play::moveClass(0.5f, float(1.8 * 0.6000000238418579)) == 2);
	CHECK(play::moveClass(0.5f, 1.8f) == 3);
}

static void testTheft() {
	auto row = [](std::initializer_list<std::pair<int, Bytes>> fields) {
		Writer w;
		for (const auto& [id, b] : fields) w.bytes(dbField(uint8_t(id), b));
		return w.b;
	};
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	// steal_skills is monster_prototypes field 22; npcs dex 4 and skills (bytes) 6.
	const Bytes race = row({{0, Writer().str("Human").b}});
	const Bytes goblin = row({{0, Writer().str("Goblin").b}, {1, Writer().str("Human").b}, {22, Writer().f32(2.6f).b}});
	const Bytes trader = row({{0, Writer().str("Trader").b}, {1, Writer().str("Human").b}, {22, Writer().f32(40).b}});
	const Bytes hero = row({{0, Writer().str("Hero").b}, {1, Writer().str("Human").b}});
	const Bytes npcTrader = row({{0, Writer().str("Trader").b}, {4, Writer().f32(30).b}, {6, Bytes{7, 1, 2}}});
	const Bytes npcHero = row({{0, Writer().str("Hero").b}, {4, Writer().f32(28).b}, {6, Bytes{4}}});
	Writer units;
	units.bytes(table({})).bytes(table({race})).bytes(table({goblin, trader, hero})).bytes(table({npcTrader, npcHero}));
	auto res = ResArchive::fromBytes(makeRes({{"units.udb", dbField(0, units.b)}}));
	CHECK(res != nullptr);
	if (!res) return;
	Database db = Database::load(*res);
	const play::UnitStats g = play::unitStats(db, "Goblin"), t = play::unitStats(db, "Trader"), h = play::heroStats(db, "Hero");
	// A monster: round(steal_skills); a character: Dex - 25 + Use/Steal, not its steal_skills.
	CHECK(near(play::stealValue(g, false), 3) && !g.npcRow);
	CHECK(t.npcRow && t.science == 7 && near(play::stealValue(t, false), 12));
	CHECK(near(play::stealValue(h, true), 7));  // Dex 28 - 25 + 4
	// PAR-3344b50: an unkeyed map unit of the Trader prototype is no character: round(steal_skills), not Dex - 25 + 7.
	CHECK(near(play::stealValue(t, false, false), 40) && near(play::stealValue(h, true, false), 7));
	CHECK(play::stealWorks(7, 3) && !play::stealWorks(7, 7) && !play::stealWorks(7, 12));
	// ACC-2457ef6: the danger's nearby reach is the larger of sight and hearing.
	CHECK(play::dangerReach(10, 12, 5) && play::dangerReach(5, 0, 5) && !play::dangerReach(13, 12, 5));
	CHECK(near(play::stealReach(0.5f, 0.45f), 1.55f));
	// Pockets (game.exe 0x531400): a carried (quest-bag) item first, one per theft; then one belt item per theft,
	// drawn among the filled slots; then the rest at once (WorldServer::Loot).
	std::vector<std::string> pockets = {"money*3", "fang", "potion", "elixir", "letter", "ring"};
	const std::vector<std::string> quest = {"Letter", "Ring"};
	std::vector<std::string> belt = {"Potion", "Elixir"};
	std::vector<int> asked;
	const auto pickLast = [&asked](int n) { asked.push_back(n); return n - 1; };
	play::Theft a = play::stealFrom(pockets, quest, belt, false, pickLast);
	CHECK(a.taken == std::vector<std::string>{"letter"} && !a.emptied && pockets.size() == 5 && asked.empty());
	play::Theft b = play::stealFrom(pockets, quest, belt, false, pickLast);
	CHECK(b.taken == std::vector<std::string>{"ring"} && pockets.size() == 4);
	// Before: the third theft took the whole pocket, belt and money together.
	play::Theft c = play::stealFrom(pockets, quest, belt, false, pickLast);
	CHECK(c.taken == std::vector<std::string>{"elixir"} && !c.emptied && pockets.size() == 3);
	CHECK(asked == std::vector<int>{2});
	belt = {"Potion"};  // the caller clears the robbed slot
	play::Theft d = play::stealFrom(pockets, quest, belt, false, pickLast);
	CHECK(d.taken == std::vector<std::string>{"potion"} && !d.emptied && pockets.size() == 2);
	CHECK(asked == (std::vector<int>{2, 1}));
	belt.clear();
	play::Theft e = play::stealFrom(pockets, quest, belt, false, pickLast);
	CHECK(e.emptied && e.taken == (std::vector<std::string>{"money*3", "fang"}) && pockets.empty());
	// Looted: nothing more (the carried items and the belt are still searched first).
	std::vector<std::string> rest = {"fang"};
	CHECK(play::stealFrom(rest, {}, {}, true, pickLast).taken.empty() && rest.size() == 1);
	std::vector<std::string> beltOnly = {"fang", "potion"};
	CHECK(play::stealFrom(beltOnly, {}, {"potion"}, true, pickLast).taken == std::vector<std::string>{"potion"});
	// The steal clip: AC_SPECIAL modifier 20, no weapon bits.
	CHECK(anim::adbCode("steal", 0x10000, 32) == (0x40000u | 20u * 0x400000u));
}

static void testRegen() {
	// race_models health_regen 2, mana_regen 3 (fields 2 and 3).
	auto row = [](std::initializer_list<std::pair<int, Bytes>> fields) {
		Writer w;
		for (const auto& [id, b] : fields) w.bytes(dbField(uint8_t(id), b));
		return w.b;
	};
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	const Bytes race = row({{0, Writer().str("Human").b}, {2, Writer().f32(0.01f).b}, {3, Writer().f32(0.05f).b}});
	const Bytes proto = row({{0, Writer().str("Man").b}, {1, Writer().str("Human").b}, {9, Writer().f32(40).b}});
	Writer units;
	units.bytes(table({})).bytes(table({race})).bytes(table({proto}));
	auto res = ResArchive::fromBytes(makeRes({{"units.udb", dbField(0, units.b)}}));
	CHECK(res != nullptr);
	if (!res) return;
	Database db = Database::load(*res);
	const play::UnitStats s = play::unitStats(db, "Man");
	CHECK(near(s.healthRegen, 0.01f) && near(s.manaRegen, 0.05f));
	CHECK(near(play::RegenSeconds, 0.825f));
	// Idle: health and stamina; busy: health only; the stamina option while busy: the health amount.
	const play::Regen idle = play::regenStep(40, 60, s.healthRegen, s.manaRegen, true);
	CHECK(near(idle.health, 0.4f) && near(idle.stamina, 3));
	const play::Regen busy = play::regenStep(40, 60, s.healthRegen, s.manaRegen, false);
	CHECK(near(busy.health, 0.4f) && busy.stamina == 0);
	CHECK(near(play::regenStep(40, 60, s.healthRegen, s.manaRegen, false, true).stamina, 0.4f));
	CHECK(near(play::regenStep(40, 60, s.healthRegen, s.manaRegen, true, false, 0.5f).health, 0.2f));
	// Running: max / 150 per 55 ms tick; out of stamina stops a hero running.
	CHECK(near(play::runStaminaDrain(60, 0.055f), 0.4f) && near(play::runStaminaDrain(60, 1.1f), 8));
	CHECK(play::staminaBlocksRun(true, 60, 0) && !play::staminaBlocksRun(true, 60, 1) && !play::staminaBlocksRun(false, 60, 0));
	CHECK(!play::staminaBlocksRun(true, 0, 0));
	// AUD-01a3052 (547890): only a negative result is "out of stamina"; a positive remainder runs on, and an
	// empty pool at entry ends the run without a word. 150 max stamina: one point (x 1.00000005) a tick.
	{
		const auto Small = play::runStaminaStep(1.0005f, 150, 0.055f);
		CHECK(!Small.exhausted && !Small.walk && Small.mana > 0.0f && Small.mana < 0.001f);  // before: snapped to 0 with the ack
		const auto Empty = play::runStaminaStep(0.0f, 150, 0.055f);
		CHECK(!Empty.exhausted && Empty.walk && Empty.mana == 0.0f);
		const auto Crossing = play::runStaminaStep(0.5f, 150, 0.055f);
		CHECK(Crossing.exhausted && Crossing.walk && Crossing.mana == 0.0f);
		const auto Last = play::runStaminaStep(1.0f, 150, 0.055f);  // the last point goes just below 0
		CHECK(Last.exhausted && Last.mana == 0.0f);
		const auto Ran = play::runStaminaStep(40.0f, 150, 0.055f);
		CHECK(!Ran.exhausted && !Ran.walk && near(Ran.mana, 39.0f));
		// A full pool says it on its 150th tick.
		float M = 150.0f;
		int T = 0;
		for (bool Out = false; !Out && T < 200; ++T) { const auto S = play::runStaminaStep(M, 150, 0.055f); Out = S.exhausted; M = S.mana; }
		CHECK(T == 150);
	}
	// Healing a wounded body brings disabled parts back once above 0.
	std::array<play::PartSpec, 6> specs{};
	for (size_t i = 0; i < 6; ++i) specs[i] = {int(i), 0u, i == 1 ? 1.0f : 0.5f, 0.2f};
	play::Body b = play::makeBody(specs, 40);
	play::hurtPart(b, 4, 25);  // the left leg below 0: disabled
	const float before = play::bodyHp(b);
	for (int i = 0; i < 40; ++i) play::healBody(b, idle.health);
	CHECK(play::bodyHp(b) > before && b.parts[4].state == 3);
}

static void testPerks() {
	auto row = [](std::initializer_list<std::pair<int, Bytes>> fields) {
		Writer w;
		for (const auto& [id, b] : fields) w.bytes(dbField(uint8_t(id), b));
		return w.b;
	};
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	auto str = [](const char* t) { return Writer().str(t).b; };
	auto f = [](float v) { return Writer().f32(v).b; };
	auto i = [](int v) { return Writer().u32(uint32_t(v)).b; };
	auto strs = [](std::initializer_list<const char*> items) {
		Writer w;
		for (const char* s : items) w.bytes(dbField(0, Writer().str(s).b));
		return w.b;
	};
	// perks.pdb perks: code 1, modifier 19.
	auto perk = [&](const char* code, int mod) { return row({{0, str(code)}, {1, str(code)}, {19, i(mod)}}); };
	Writer perks;
	perks.bytes(table({})).bytes(table({perk("sword1", 5), perk("sword2", 10), perk("health1", 20), perk("quickness1", 10),
		perk("dex1", 3), perk("bow1", 7), perk("night1", 50), perk("fire1", 2), perk("illusion1", 3), perk("enchantments1", 4)}));
	const Bytes race = row({{0, str("Human")}, {8, f(0.4f)}});
	const Bytes hero = row({{0, str("Swordsman")}, {1, str("Human")}, {33, str("Sword")}});
	const Bytes plain = row({{0, str("Plain")}, {1, str("Human")}, {33, str("Sword")}});
	const Bytes archer = row({{0, str("Archer")}, {1, str("Human")}, {33, str("Bow")}});
	// npcs: experience 2, str 3, dex 4, skills2 7 (melee 12, archery 20), perks 8.
	auto npc = [&](const char* name, std::initializer_list<const char*> ps) {
		return row({{0, str(name)}, {2, f(500)}, {3, f(30)}, {4, f(30)}, {7, Bytes{12, 20, 0, 0, 0, 0}}, {8, strs(ps)}});
	};
	Writer units;
	units.bytes(table({})).bytes(table({race})).bytes(table({hero, plain, archer}))
		.bytes(table({npc("Swordsman", {"Sword1", "Sword2", "Health1", "Quickness1", "Dex1", "Night1"}), npc("Plain", {}),
			npc("Archer", {"Bow1", "Fire1", "Illusion1", "Enchantments1"})}));
	const Bytes sword = row({{0, str("Sword")}, {1, str("Sword")}, {24, f(5)}, {25, f(3)}, {29, f(5)}, {30, f(3)}});
	const Bytes bow = row({{0, str("Bow")}, {1, str("Bow")}, {23, f(16)}, {24, f(3)}, {25, f(2)}, {29, f(4)}});
	Writer items;
	items.bytes(table({})).bytes(table({sword, bow})).bytes(table({}));
	auto res = ResArchive::fromBytes(makeRes({{"units.udb", dbField(0, units.b)}, {"items.idb", dbField(0, items.b)},
		{"perks.pdb", dbField(0, perks.b)}}));
	CHECK(res != nullptr);
	if (!res) return;
	Database db = Database::load(*res);
	CHECK(db.table("perks").size() == 10);
	// GitHub #135: 0x527eb0's perk is the subtype's after its remap (divination -> illusion, healing and domination ->
	// enchantments); the hint's five rows are fire, lightning, acid, sense and astral, Int 20 - 25 with no skill.
	{
		play::Training t;
		t.perks = {"illusion1", "enchantments1"};
		CHECK(near(float(spells::knowledge(db, t, 30, "divination")), 8) && near(float(spells::knowledge(db, t, 30, "illusion")), 8));
		CHECK(near(float(spells::knowledge(db, t, 30, "healing")), 9) && near(float(spells::knowledge(db, t, 30, "domination")), 9));
		CHECK(near(float(spells::knowledge(db, t, 30, "fire")), 5) && spells::perkSubtype("acid") == "acid");
		const play::UnitStats arc = play::heroStats(db, "Archer");
		CHECK(near(arc.knowledge[0], -3) && near(arc.knowledge[1], -5) && near(arc.knowledge[2], -5));
		CHECK(near(arc.knowledge[3], -2) && near(arc.knowledge[4], -1));
	}
	const play::UnitStats h = play::heroStats(db, "Swordsman"), p = play::heroStats(db, "Plain"), a = play::heroStats(db, "Archer");
	// Perks.best: the family's best rank; the rank digits are not part of the family.
	CHECK(near(play::perkBest(db, h.perks, "sword"), 10) && near(play::perkBest(db, h.perks, "bow"), 0));
	CHECK(play::perkBest(db, {"sword2"}, "swor") == 0 && play::weaponPerk("Hammer") == "bludgeon" && play::weaponPerk("staff").empty());
	// Dex 30 + 3; Attack = melee 12 + 8 + 5 + sword 10, Defence = 12 + 8 + 3 + 10.
	CHECK(near(h.dex, 33) && near(h.toHit, 35) && near(h.parry, 33));
	CHECK(near(p.dex, 30) && near(p.toHit, 22) && near(p.parry, 20));
	// Health +20 %, quickness +10 % on Dex x 0.2 + 10.
	CHECK(near(h.hp, p.hp * 1.2f, 1e-3f) && near(h.healthPerk, 20) && near(h.mana, p.mana * (33.0f / 30.0f), 1e-3f));
	CHECK(near(h.actions, (33 * 0.2f + 10) * 1.1f, 1e-4f) && near(p.actions, 16));
	// A bow perk adds Attack only (archers have no parry).
	CHECK(near(a.toHit, 20 + 5 + 4 + 7) && a.parry == 0);
	// Backstab: from behind (within 60 degrees of the back), melee heroes, calm targets.
	CHECK(play::backstabs(true, false, {1, 0}, {5, 0}, {4, 0}) && play::backstabs(true, false, {1, 0}, {5, 0}, {4, 0.5f}));
	CHECK(!play::backstabs(true, false, {1, 0}, {5, 0}, {6, 0}) && !play::backstabs(true, false, {1, 0}, {5, 0}, {5, 1}));
	CHECK(!play::backstabs(true, true, {1, 0}, {5, 0}, {4, 0}) && !play::backstabs(false, false, {1, 0}, {5, 0}, {4, 0}));
	CHECK(!play::backstabs(true, false, {1, 0}, {5, 0}, {5, 0}));
	// AUD-8091e63 (530a60): the rear test is three-dimensional. 0.4 m behind, 0.55 m aside: 0.588 on level
	// ground, a backstab; 0.6 m above it the dot is 0.441, none (before: the XY test still gave one).
	CHECK(play::backstabs(true, false, {1, 0}, {0, 0, 0}, {-0.4f, 0.55f, 0}));
	CHECK(!play::backstabs(true, false, {1, 0}, {0, 0, 0}, {-0.4f, 0.55f, 0.6f}));
	CHECK(play::backstabs(true, false, {1, 0}, {0, 0, 0}, {-0.4f, 0, 0.6f}));  // straight behind, 0.554
	CHECK(near(play::backstabFactor(0), 3) && near(play::backstabFactor(200), 5) && near(play::backstabFactor(700), 10));
	// The night-vision perk: + its % of the night sight (senses[1], 100 by default).
	CHECK(near(h.nightSight, 150) && near(p.nightSight, 100));
	// Load: Str 30 x 12; the sword weighs 1 without a weight field.
	CHECK(near(h.maxLoad, 360) && near(h.load, 1) && play::runRefusal(h.load, h.maxLoad, false) == 0);
	CHECK(play::runRefusal(400, 360, true) == 2 && play::runRefusal(10, 360, true) == 1);
	// ACC-a21dc30: each item once (game.exe 0x5307b0 never reads a stack's count), and a spell container a spell (at
	// most the 8 spell slots; the "spell container" weighs 1 without a record here).
	CHECK(near(play::itemWeight(db, "nothing"), 1) && near(play::equipmentWeight(db, {"sword[3]", "bow"}), 2));
	CHECK(near(play::equipmentWeight(db, {"sword"}, 3), 4) && near(play::equipmentWeight(db, {}, 12), 8));
	// Vitality / spirit: their % on the regeneration.
	CHECK(near(play::regenStep(40, 60, 0.01f, 0.05f, true, false, 1, 50, 100).health, 0.6f));
	CHECK(near(play::regenStep(40, 60, 0.01f, 0.05f, true, false, 1, 50, 100).stamina, 6));
	// XpRules._pool with the health perk.
	CHECK(near(play::experiencePool(500, 30, 20), play::experiencePool(500, 30) * 1.2f, 1e-3f));
}

static void testAim() {
	CHECK(play::aimPenalty(0) == 25 && play::aimPenalty(1) == 0 && play::aimPenalty(4) == 10 && play::aimPenalty(-1) == 0 && play::aimPenalty(7) == 0);
	// The penalty lowers the roll, kept >= 0.
	CHECK(near(play::hitRoll(30, 0, 0, {}, play::aimPenalty(0)), 5) && play::hitRoll(10, 0, 0, {}, play::aimPenalty(0)) == 0);
	std::array<play::PartSpec, 6> specs{};
	for (size_t i = 0; i < 6; ++i) specs[i] = {int(i), 0u, i == 1 ? 1.0f : 0.5f, 0.2f};
	play::Body b = play::makeBody(specs, 40);
	CHECK(play::aimedPart(b, 0, 0) == 0 && play::aimedPart(b, 4, 0) == 4);
	CHECK(play::aimedPart(b, -1, 8) == play::bodyHitPart(b, 8) && play::aimedPart(b, 9, 8) == play::bodyHitPart(b, 8));
	play::hurtPart(b, 2, 500);  // the left arm severed
	CHECK(b.parts[2].state == 1 && play::aimedPart(b, 2, 0) == -1);
	CHECK(play::aimAfterBlow(b, 2) == -1 && play::aimAfterBlow(b, 0) == 0 && play::aimAfterBlow(b, -1) == -1);
	play::hurtPart(b, 0, 21);  // the head below 0: disabled, still struck when aimed
	CHECK(b.parts[0].state == 2 && play::aimedPart(b, 0, 0) == 0 && play::aimAfterBlow(b, 0) == -1);
	CHECK(play::aimedPart(play::makeBody({}, 10), 0, 0) == 1);  // no torso: the body
	// AUD-fdbd701, 0x54f970 / 0x525070: an unaimed arrow's part is fixed at launch; severed in flight, it does nothing.
	play::Body f = play::makeBody(specs, 40);
	uint32_t armRoll = 0;
	while (play::hitPart(armRoll) != 2 && armRoll < 1000) ++armRoll;
	const int launched = play::strikePart(f, -1, armRoll);
	CHECK(launched == 2 && play::strikePart(f, 4, armRoll) == 4);
	play::hurtPart(f, 2, 500);
	CHECK(play::aimedPart(f, launched, 0) == -1 && play::aimedPart(f, -1, armRoll) >= 0 && play::aimedPart(f, -1, armRoll) != 2);
}

static void testHostility() {
	// Villagers of side 3 (friends of side 4), a far villager, a side-5 stranger, the party (side 0).
	std::vector<play::HostilityUnit> u(6);
	u[0] = {3, {0, 0}};
	u[1] = {3, {5, 0}};
	u[2] = {4, {10, 0}};
	u[3] = {3, {30, 0}};
	u[4] = {5, {2, 0}};
	u[5] = {0, {1, 1}, false, 0};
	auto rel = [](int a, int b) { return a == b || (a + b == 7 && a != b && (a == 3 || a == 4)) ? 0 : 1; };
	play::Hostility h;
	CHECK(play::helpRadius(-1) == 7 && play::helpRadius(7) == 7 && play::helpRadius(12) == 12);
	// A failed theft: villager 0 hates the party.
	CHECK(h.hate(u, 0, 0, true) && play::Hostility::hates(u[0], 0) && !h.hate(u, 0, 0, true));
	h.tick(u, rel);  // villager 1 (5 m) is offered side 0; the stranger and the far villager are not
	CHECK(h.pending.size() == 1 && h.pending[0].unit == 1 && h.pending[0].ticks == 30);
	CHECK(!play::Hostility::hates(u[1], 0) && u[1].claims == std::vector<int>{0} && u[4].claims.empty());
	for (int t = 0; t < 30; ++t) h.tick(u, rel);
	CHECK(!play::Hostility::hates(u[1], 0));  // the 31st tick
	h.tick(u, rel);
	CHECK(play::Hostility::hates(u[1], 0));
	// It travels on: villager 1 marks, side 4 at 5 m from it is a friend.
	h.tick(u, rel);
	for (int t = 0; t < 31; ++t) h.tick(u, rel);
	CHECK(play::Hostility::hates(u[2], 0) && !play::Hostility::hates(u[3], 0) && !play::Hostility::hates(u[4], 0));
	// A dead receiver's claim is dropped.
	std::vector<play::HostilityUnit> v(2);
	v[0] = {3, {0, 0}};
	v[1] = {3, {1, 0}};
	play::Hostility g;
	g.hate(v, 0, 9, true);
	g.tick(v, rel);
	v[1].dead = true;
	for (int t = 0; t < 40; ++t) g.tick(v, rel);
	CHECK(g.pending.empty() && !play::Hostility::hates(v[1], 9));
	// The party shares its mask.
	std::vector<play::HostilityUnit> p(5);
	p[0] = {0, {0, 0}, false, 0};
	p[1] = {0, {50, 0}, false, 0};
	p[2] = {2, {1, 0}};
	const int64_t guest = int64_t(1) << 34;
	p[3] = {0, {1, 0}, false, guest};
	p[4] = {0, {60, 0}, false, guest};
	play::Hostility q;
	CHECK(q.hate(p, 0, 2, true) && play::Hostility::hates(p[1], 2) && !play::Hostility::hates(p[2], 2));
	CHECK(!play::Hostility::hates(p[3], 2) && !play::Hostility::hates(p[4], 2));
	CHECK(q.hate(p, 3, 7, true) && play::Hostility::hates(p[4], 7));
	CHECK(!play::Hostility::hates(p[0], 7) && !play::Hostility::hates(p[1], 7) && !play::Hostility::hates(p[2], 7));
	// Damage passes a marked unit's hostility on at once.
	std::vector<play::HostilityUnit> w(2);
	w[0] = {3, {0, 0}};
	w[1] = {3, {2, 0}};
	play::Hostility d;
	d.hate(w, 0, 6, true);
	CHECK(d.propagate(w, 0, rel) && d.pending.size() == 1 && d.pending[0].unit == 1 && !d.propagate(w, 0, rel));
	CHECK(!d.propagate(w, 1, rel) && d.marked.empty());
}

static void testCorpseQueue() {
	// ai.gd _notice_corpse / _investigate_corpses: two bodies seen in one scan.
	play::Suspicion s;
	const Vec2 a{10, 10}, b{20, 10};
	CHECK(play::suspect(s, a, play::CorpseSuspicion, -3, 100) && !play::suspect(s, b, play::CorpseSuspicion, -3, 100));
	// The first is taken at once (its own point: equal level, kept), not yet active.
	CHECK(play::corpseQueueOpen(s, 101) && play::takeCorpse(s, a, 101) && s.corpse && !s.active && s.pos.x == 10);
	// Under way (entered): the second waits.
	s.active = true;
	CHECK(!play::corpseQueueOpen(s, 150));
	// A hit's suspicion of 1000 replaces the point (no longer a body's) and
	// holds the queue while above 800.
	CHECK(play::suspect(s, {5, 5}, play::HitSuspicion, -2, 150) && !s.corpse && s.active);
	CHECK(!play::corpseQueueOpen(s, 200) && play::corpseQueueOpen(s, 250));
	// At 800 an equal level keeps the hit's point; a tick later the second body
	// is taken: a new investigation, entered again.
	CHECK(!play::takeCorpse(s, b, 250) && play::takeCorpse(s, b, 251) && s.corpse && !s.active && s.pos.x == 20 && s.l0 == play::CorpseSuspicion);
	// A higher suspicion keeps its point: the body stays queued.
	play::Suspicion h;
	play::suspect(h, {0, 0}, 900, -3, 0);
	CHECK(!play::takeCorpse(h, a, 0) && !h.corpse && h.pos.x == 0);
	// No suspicion: open, and the body is taken.
	play::Suspicion none;
	CHECK(play::corpseQueueOpen(none, 0) && play::takeCorpse(none, b, 0) && none.corpse);
	// A revenge target out of notice is dropped; a hostile one, one of the
	// unit's own side, one still noticed or a party unit's target is kept.
	CHECK(play::dropsLostTarget(true, 3, 5, false, false));
	CHECK(!play::dropsLostTarget(true, 3, 5, true, false) && !play::dropsLostTarget(true, 3, 3, false, false));
	CHECK(!play::dropsLostTarget(true, 3, 5, false, true) && !play::dropsLostTarget(false, 0, 5, false, false));
	// The mark survives a save and load.
	play::SavedSuspicion rec;
	play::Suspicion back;
	CHECK(play::saveSuspicion(s, 260, rec) && rec.corpse && play::restoreSuspicion(back, rec, 5) && back.corpse);
}

static void testSuspicion() {
	CHECK(play::motivations(0, 0).corpse == false && play::motivations(4, 0).suspicion == false);
	CHECK(play::motivations(4, 0).player && !play::motivations(4, 0).fight && !play::motivations(0, 0).player && !play::motivations(1, 0).player);
	CHECK(play::motivations(1, 0).suspicion && play::motivations(2, 1).fight && play::motivations(3, 1).corpse);
	CHECK(!play::motivations(1, 2).suspicion && play::motivations(1, 2).corpse && !play::motivations(1, 3).fight);
	CHECK(play::motivations(0, 3, true).suspicion);
	// 5d2390 (AUD-26df1bc): Revenge keeps its living attacker; Aggression, or no living target, takes any.
	CHECK(play::rechoiceConsiders(true, true, true) && !play::rechoiceConsiders(true, true, false));
	CHECK(play::rechoiceConsiders(true, false, false) && play::rechoiceConsiders(false, true, false));
	play::Suspicion s;
	CHECK(play::suspect(s, {10, 0}, 900, -3, 100) && near(play::suspicionLevel(s, 110), 870));
	// A lower or equal point does not replace it; a higher one does.
	CHECK(!play::suspect(s, {20, 0}, 800, -3, 110) && !play::suspect(s, {20, 0}, 870, -3, 110) && s.pos.x == 10);
	CHECK(play::suspect(s, {20, 0}, 1000, -2, 110) && s.pos.x == 20 && s.t0 == 110);
	{
		// 5d1e90 (AUD-810ea6b): a higher suspicion at the same point keeps the fading minimum; elsewhere it restarts.
		play::Suspicion q;
		CHECK(play::suspect(q, {10, 0}, 900, -3, 100));
		q.m = 200;
		CHECK(play::suspect(q, {10, 0}, 1000, -3, 110) && q.m == 200 && q.l0 == 1000);
		q.m = 200;
		CHECK(play::suspect(q, {12, 0}, 1100, -3, 111) && q.m == 1100);
	}
	// It takes over at once above 150.
	CHECK(play::suspicionStep(s, 111, 20, false) == play::SuspicionStep::Enter && s.active);
	uint32_t r = 0;
	auto rnd = [&r]() { return r++ * 2654435761u; };
	play::suspicionGo(s, s.pos, 111, rnd);
	CHECK(s.busy && near(s.m, 998) && !s.look.empty() && s.look.size() <= 4);
	for (const play::SuspicionGlance& g : s.look) CHECK(g.ticks >= 10 && g.ticks <= 40 && g.yaw >= 0 && g.yaw < 6.3f);
	// Far from the point: M follows P (-2 a tick).
	CHECK(play::suspicionStep(s, 121, 20, false) == play::SuspicionStep::Active && near(s.m, 978));
	// Within 5 m of it while busy: -5 a tick more.
	CHECK(play::suspicionStep(s, 131, 1, false) == play::SuspicionStep::Active && near(s.m, 928));
	// A failed idle walk: -50 (not while busy).
	s.busy = false;
	play::suspicionStep(s, 132, 1, true);
	CHECK(near(s.m, 878));
	// Ends below -50.
	s.m = -40;
	CHECK(play::suspicionStep(s, 133, 1, false) == play::SuspicionStep::Active);
	s.busy = true;
	CHECK(play::suspicionStep(s, 136, 1, false) == play::SuspicionStep::End && !s.has);
	// An inactive one below 150 waits and is dropped below -50.
	play::Suspicion w;
	play::suspect(w, {0, 0}, 100, -3, 0);
	CHECK(play::suspicionStep(w, 1, 0, false) == play::SuspicionStep::None && w.has);
	CHECK(play::suspicionStep(w, 60, 0, false) == play::SuspicionStep::End && !w.has);
	// Sounds: villagers 0-2 (side 3, friends of 4), a goblin 3 (side 5), the hero 4.
	std::vector<play::Listener> u(5);
	u[0] = {3, {0, 0, 0}, false, false, 10};
	u[1] = {3, {5, 0, 0}, false, false, 10};
	u[2] = {4, {9, 0, 0}, false, false, 10};
	u[3] = {5, {6, 0, 0}, false, false, 10};
	u[4] = {0, {3, 0, 0}, false, true, 10};
	auto rel = [](int a, int b) { return a == b || (a + b == 7 && (a == 3 || a == 4)) ? 0 : a == 5 || b == 5 ? 2 : 1; };
	std::vector<play::DelayedSound> q;
	play::callForHelp(q, u, 0, {3, 0}, 4, 7, rel);  // 1 at 5 m; 2 at 9 m too far; the goblin and hero not friends
	CHECK(q.size() == 1 && q[0].unit == 1 && q[0].ticks == 26 && q[0].threat == 4);
	play::callForHelp(q, u, 0, {4, 0}, 4, 7, rel);  // replaces the waiting one
	CHECK(q.size() == 1 && q[0].at.x == 4);
	for (int t = 0; t < 26; ++t) CHECK(play::soundTick(q).empty());
	const std::vector<play::DelayedSound> due = play::soundTick(q);
	CHECK(due.size() == 1 && due[0].unit == 1 && q.empty());
	// Noise: the goblin hears the hero (hostile) when hearing x loudness > distance.
	auto enemy = [&](int o, int src) { return rel(u[size_t(o)].side, u[size_t(src)].side) == 2 || (o == 0 && src == 4); };
	{
		// A step in a populated field must only query diplomacy for possible hearers.
		auto crowd = std::vector<play::Listener>(413, u[0]);
		for (auto& listener : crowd) listener.pos = {75, 0, 0};
		crowd[0].pos = {0, 0, 0};
		crowd[7].pos = {4, 0, 0};
		crowd[12].pos = {3, 0, 0};
		crowd[33].pos = {0, 0, 10};  // exactly at hearing range
		crowd[63].pos = {2, 0, 0};
		crowd[63].suspicion = play::HelpSuspicion;
		crowd[201].pos = {5, 0, 0};
		std::vector<int> queried;
		std::vector<play::DelayedSound> sounds;
		const int heard = play::noiseEvent(sounds, crowd, 0, 1, [&](int listener, int source) {
			queried.push_back(listener);
			return source == 0 && listener != 12;
		});
		CHECK(heard == 2 && sounds.size() == 2 && sounds[0].unit == 7 && sounds[1].unit == 201);
		CHECK((queried == std::vector<int>{7, 12, 201}));
	}
	{
		// PAR-2103cfa: a fireball's blast is the hero's noise at the landing point. At loudness 0.15 (hearing 10 x
		// 0.15 = 1.5 m) the goblin, 3 m from the hero, does not hear the hero's own spot, but hears a blast at 7 m,
		// 1 m from it, and comes to the blast point after the blast's 4 ticks.
		std::vector<play::DelayedSound> blast;
		CHECK(play::noiseEvent(blast, u, 4, 0.15f, enemy) == 0);  // from the hero: 1.5 < 3 m
		CHECK(play::noiseEventAt(blast, u, 4, {7, 0, 0}, 0.15f, enemy, play::BlastNoiseTicks) == 1);
		CHECK(blast.size() == 1 && blast[0].unit == 3 && blast[0].at.x == 7 && blast[0].ticks == play::BlastNoiseTicks);
		// noiseEvent is the noise at the source's own place.
		std::vector<play::DelayedSound> a, b;
		CHECK(play::noiseEvent(a, u, 4, 0.5f, enemy) == play::noiseEventAt(b, u, 4, u[4].pos, 0.5f, enemy));
		CHECK(a.size() == b.size() && a[0].unit == b[0].unit && a[0].at.x == b[0].at.x);
	}
	CHECK(play::noiseEvent(q, u, 4, 0.2f, enemy) == 0);   // 10 x 0.2 = 2 < 3 m
	CHECK(play::noiseEvent(q, u, 4, 0.5f, enemy) == 2);   // the goblin (3 m) and villager 0 (3 m, hates it)
	CHECK(q.size() == 2 && q[0].unit == 0 && q[1].unit == 3 && q[0].threat == -1 && q[0].at.x == 3);
	u[3].suspicion = 900;  // busy with a suspicion of 900: deaf to it
	q.clear();
	CHECK(play::noiseEvent(q, u, 4, 0.5f, enemy) == 1 && q[0].unit == 0);
	u[3].suspicion = -1e30f;
	u[3].pos = {6, 0, 4};  // 5 m in 3D
	q.clear();
	CHECK(play::noiseEvent(q, u, 4, 0.45f, enemy) == 1 && q[0].unit == 0);  // 4.5 < 5 for the goblin
	{
		// AUD-5ce4f43: the 50 m query is strict. With a 60 m reach the goblin hears at 49.99 m, not at 50 or 50.01 m;
		// a 50 m reach at 49.99 m still hears (the inner hearing test is its own).
		auto far = u;
		far[0].dead = true;
		auto at = [&](float d, float loud) { far[3].pos = {3 + d, 0, 0}; std::vector<play::DelayedSound> fq; return play::noiseEvent(fq, far, 4, loud, enemy); };
		CHECK(at(49.99f, 6.0f) == 1 && at(50.0f, 6.0f) == 0 && at(50.01f, 6.0f) == 0);
		CHECK(at(49.99f, 5.0f) == 1 && at(50.0f, 5.0f) == 0);
	}
	// Saved suspicions: the ages of t0 / last, rebased on the loading tick;
	// the level, the walk and the glances left carry over.
	play::Suspicion live;
	play::SavedSuspicion none;
	CHECK(!play::saveSuspicion(live, 100, none));
	CHECK(play::suspect(live, {3, 4}, 1000, -2, 100));
	live.active = true;
	live.busy = true;
	live.dest = {5, 6};
	live.m = 700;
	live.last = 130;
	live.look = {{1.5f, 20}, {-0.5f, 30}};
	play::SavedSuspicion rec;
	CHECK(play::saveSuspicion(live, 150, rec) && rec.age0 == 50 && rec.ageLast == 20 && rec.look.size() == 2);
	play::Suspicion back;
	CHECK(play::restoreSuspicion(back, rec, 40));
	CHECK(back.has && back.active && back.busy && back.t0 == -10 && back.last == 20 && back.dest.x == 5 && back.look[1].ticks == 30);
	CHECK(play::suspicionLevel(back, 40) == play::suspicionLevel(live, 150) && back.m == 700);
	rec.l0 = std::nanf("");
	CHECK(!play::restoreSuspicion(back, rec, 40) && !back.has);
}

static void testFear() {
	CHECK(play::motivations(1, 0).fear == 0 && play::motivations(1, 2).fear == 0 && play::motivations(1, 3).fear == 1);
	CHECK(play::motivations(0, 3).fear == -1 && play::motivations(1, 0, true).fear == -1 && !play::motivations(1, 3).fight);
	CHECK(play::kites(true, 1, false, false, 1) && !play::kites(true, 6, false, false, 1) && !play::kites(true, 1, true, false, 1));
	CHECK(!play::kites(true, 1, false, true, 1) && !play::kites(true, 1, false, false, 0.5f) && !play::kites(false, 1, false, false, 1));
	auto mid = [](float lo, float hi) { return (lo + hi) * 0.5f; };
	auto ok = [](ei::Vec2 spot, ei::Vec2& end) { end = spot; return true; };
	auto no = [](ei::Vec2, ei::Vec2&) { return false; };
	// A kiter with the threat 5 m away: within 7 m (not fighting), the spot 5 m straight away.
	play::FearState s;
	play::FearInput in;
	in.kiter = in.threat = true;
	in.pos = {0, 0};
	in.threatPos = {5, 0};
	CHECK(play::fearPriority(s, in, mid, ok) == 15000 && s.hasSpot && near(s.spot.x, -5) && near(s.spot.y, 0));
	CHECK(near(s.j, 3));
	// Fighting: within 4 m only; 5 m away it is the noticed 3000.
	in.fighting = true;
	CHECK(play::fearPriority(s, in, mid, ok) == 3000 && !s.hasSpot);
	in.threatPos = {3, 0};
	CHECK(play::fearPriority(s, in, mid, no) == 3000);  // no walkable spot
	in.fleeing = true;
	CHECK(play::fearPriority(s, in, mid, no) == 15000);  // already fleeing
	in.fleeing = false;
	in.fighting = false;
	in.walking = true;
	int priorityDraws = 0, spotQueries = 0;
	const auto draw = [&](float lo, float hi) { ++priorityDraws; return mid(lo, hi); };
	const auto rejectSpot = [&](ei::Vec2 spot, ei::Vec2& end) { ++spotQueries; return no(spot, end); };
	CHECK(play::fearPriority(s, in, draw, rejectSpot) == play::FearKite);
	CHECK(priorityDraws == 0 && spotQueries == 0 && !s.hasSpot);
	CHECK(play::fearStep(s, in, 0, mid).walk);  // an ordinary walk is not a committed Fear retreat
	in.walking = false;
	CHECK(play::fearPriority(s, in, draw, rejectSpot) == play::FearNoticed);
	CHECK(priorityDraws == 2 && spotQueries == 1);
	// PAR-e75bf61: standing in a lasting spell area is fear priority 350 (FearDanger), except for a flier (5d2960);
	// a remembered shelter point in danger still counts for any unit.
	{
		play::FearState f;
		play::FearInput fi;
		fi.pos = {1, 1};
		fi.danger = [](ei::Vec2 p) { return p.x < 3.0f; };
		CHECK(play::fearPriority(f, fi, mid, ok) == play::FearDanger && f.hasDanger);
		play::FearState g;
		fi.flier = true;
		CHECK(play::fearPriority(g, fi, mid, ok) != play::FearDanger && !g.hasDanger);
		CHECK(!play::fearDanger(g, fi));
		g.hasDanger = true;
		g.danger = {2, 2};
		CHECK(play::fearPriority(g, fi, mid, ok) == play::FearDanger);
	}
	// The attacker's distance widens r.
	play::FearState a;
	play::FearInput b;
	b.threat = true;
	b.threatPos = {2, 0};
	b.attackerDist = 12;
	CHECK(play::fearPriority(a, b, mid, ok) == 3000 && near(a.r, 18));
	CHECK(play::fearTakesOver(3000, true, true, 0) && !play::fearTakesOver(3000, false, true, 0) && play::fearTakesOver(15000, false, true, 0));
	// Fleeing: 5 m straight away (the spread's rolls in the middle), j doubles.
	const float j0 = a.j;
	play::FearMove m = play::fearStep(a, b, 0, mid);
	CHECK(m.walk && near(m.dest.x, -5) && near(m.dest.y, 0) && near(a.j, j0 * 2));
	b.fleeing = true;
	CHECK(!play::fearStep(a, b, 0, mid).walk);
	// A suspicion of 1000 at 4 m: 166 (above 150), cleared by Fear(0); not beyond r.
	play::FearState c;
	play::FearInput d;
	d.suspicion = true;
	d.suspicionLevel = 1000;
	d.suspicionPos = {4, 0};
	CHECK(play::fearPriority(c, d, mid, ok) == 166 && play::fearTakesOver(166, true, false, 0) && !play::fearTakesOver(166, true, true, 0));
	m = play::fearStep(c, d, 0, mid);
	CHECK(m.walk && m.clearSuspicion && m.point.x == 4);
	CHECK(!play::fearStep(c, d, 1, mid).clearSuspicion);
	d.suspicionPos = {40, 0};
	CHECK(play::fearPriority(c, d, mid, ok) == -1000);
	{
		// AUD-34ba622, 5d2960: the radius test adds the unit's own height squared (the original fixtures
		// fear/suspicion_point_height_*: a point 3 m away, r = 10; 9 m up still fears, 12 m up does not).
		play::FearState h9, h12;
		play::FearInput u;
		u.suspicion = true;
		u.suspicionLevel = 900;
		u.pos = {5, 5};
		u.suspicionPos = {8, 5};
		u.z = 9.0f;
		CHECK(play::fearPriority(h9, u, mid, ok) == 150);
		u.z = 12.0f;
		CHECK(play::fearPriority(h12, u, mid, ok) == -1000);
		u.fearOn = true;  // a current Fear keeps it at any height
		CHECK(play::fearPriority(h12, u, mid, ok) == 150);
	}
	// Nothing: r eases back towards 10.
	play::FearState e;
	e.r = 41;
	CHECK(play::fearPriority(e, {}, mid, ok) == -1000 && near(e.r, 40));
	// Danger cells: acid fog of radius 2.2568 at (10, 10) reaches the cells of
	// 12.5 m but not 13 m; until 8 s. A wall of half span (-1.5, 0) there is
	// clipped on one side only (the signed plane): 9 m in, 11 m out.
	CHECK(play::dangerFistp(19.5f) == 20 && play::dangerFistp(24.5f) == 24 && play::dangerFistp(25.5f) == 26 && play::dangerFistp(-0.5f) == 0);
	std::vector<play::Danger> dz(1);
	dz[0].at = {10, 10};
	dz[0].radius = 2.2568f;
	dz[0].until = 8.0;
	CHECK(play::dangerAt(dz, {10, 10}, 1.0, 400, 400) && play::dangerAt(dz, {12.5f, 10}, 1.0, 400, 400) && !play::dangerAt(dz, {13, 10}, 1.0, 400, 400));
	CHECK(!play::dangerAt(dz, {10, 10}, 8.0, 400, 400) && !play::dangerAt(dz, {10, 10}, 1.0, 20, 20));
	dz[0].wall = true;
	dz[0].span = {-1.5f, 0, 0};
	CHECK(play::dangerAt(dz, {10, 9}, 1.0, 400, 400) && !play::dangerAt(dz, {10, 11}, 1.0, 400, 400));
	CHECK(play::dangerAt(dz, {11.5f, 10}, 1.0, 400, 400) && !play::dangerAt(dz, {12, 10}, 1.0, 400, 400));
	// Fear in a danger cell: 350, the point kept; fleeing from its own spot.
	dz[0].wall = false;
	play::FearState f;
	play::FearInput g;
	g.pos = {10, 10};
	g.danger = [&dz](ei::Vec2 p) { return play::dangerAt(dz, p, 1.0, 400, 400); };
	CHECK(play::fearPriority(f, g, mid, ok) == 350 && f.hasDanger && f.danger.x == 10);
	// AUD-e39456e (5d53b0: the current motivation + 100, strict greater): danger beats an active Suspection only
	// when 350 > M + 100 (the original harness's danger_vs_suspection_m250..m349 stay Suspection).
	CHECK(play::fearTakesOver(350, true, false, 0) && play::fearTakesOver(350, true, true, 249) && !play::fearTakesOver(350, true, true, 250));
	CHECK(!play::fearTakesOver(350, true, true, 349) && play::fearTakesOver(350, true, true, -1e30f));
	// A current Fear holds while level / 6 + 100 > 150 (fear_hold_mode2_level1000: kept down to a level above 300).
	CHECK(play::fearTakesOver(51, true, false, -1e30f, true) && !play::fearTakesOver(50, true, false, -1e30f, true));
	CHECK(!play::fearTakesOver(100, true, false, -1e30f) && play::fearTakesOver(151, true, false, -1e30f));
	CHECK(play::fearTakesOver(100, true, true, -1e30f, true) && play::fearTakesOver(100, true, true, 200, true) && !play::fearTakesOver(100, true, true, 201, true));
	CHECK(!play::fearTakesOver(100, false, false, -1e30f, true));  // a foe to fight: Aggression's choice
	m = play::fearStep(f, g, 0, mid);
	CHECK(m.walk && m.point.x == 10 && near(m.dest.x, 10) && near(m.dest.y, 10));
	g.pos = {20, 10};  // out of it, the kept point still dangerous
	CHECK(play::fearPriority(f, g, mid, ok) == 350);
	m = play::fearStep(f, g, 0, mid);
	CHECK(m.hasPoint && m.point.x == 10 && !m.walk);  // beyond r (10 m): not fled
	dz[0].until = 0.5;  // the fog over
	CHECK(play::fearPriority(f, g, mid, ok) == -1000 && !f.hasDanger);
}

static void testAlarms() {
	// Guards 0 (raises alarm 2 when alerted), 1 (uses descriptor 2), 2 (has none), the hero 3.
	std::vector<play::AlarmUnit> u(4);
	u[0].cond = {0, 0, 0};
	u[0].raise = {2, 0, 0};
	u[0].use = {0, 0, 0};
	u[1].cond = {0, 0, 0};
	u[1].raise = {0, 0, 0};
	u[1].use = {0, 0, 1};
	u[2].cond = {1};
	u[2].raise = {0};
	u[2].use = {0};
	u[3].party = true;
	u[3].use = {1, 1, 1};
	std::vector<ei::Vec2> pos = {{1, 2}, {5, 5}, {9, 9}, {0, 0}};
	play::AlarmWorld w;
	w.alert(u, 0);
	w.alert(u, 0);
	w.alert(u, 1);  // alerted, raises nothing: no countdown
	CHECK(u[0].alerted && u[1].alerted && w.waiting == std::vector<int>{0});
	for (int t = 0; t < 74; ++t) CHECK(w.tick(u, pos, t).empty());
	CHECK(u[0].left == 1 && !w.alarms[2].on);
	const std::vector<int> s = w.tick(u, pos, 74);
	CHECK(w.alarms[2].on && w.alarms[2].pos.x == 1 && w.alarms[2].time == 74 && w.waiting.empty());
	CHECK(s == std::vector<int>{1} && u[1].logicIdx == 2 && !u[1].alerted && u[1].left == 75 && u[0].logicIdx == 0);
	// Raised already: not again unless forced; alarm 0 forced clears all and switches everyone back.
	CHECK(w.invoke(u, 2, {3, 3}, false, 80).empty() && w.alarms[2].pos.x == 1);
	CHECK(w.invoke(u, 0, {0, 0}, true, 90) == (std::vector<int>{0, 1, 2}) && !w.alarms[2].on && w.alarms[0].on && u[1].logicIdx == 0);
	// A dead or un-alerted unit leaves the countdown.
	play::AlarmWorld v;
	v.alert(u, 0);
	u[0].dead = true;
	CHECK(v.tick(u, pos, 1).empty() && v.waiting.empty());
	CHECK(u[2].currentCond() == 1 && u[2].currentRaise() == 0 && play::AlarmUnit{}.currentRaise() == 0);
}

static void testWitness() {
	// A side-0 killer, its victim (side 3), friends of the victim (3, 4), a stranger (5), the killer's friend (0).
	std::vector<play::HostilityUnit> u(6);
	u[0] = {0, {0, 0}, false, 0};
	u[1] = {3, {1, 0}};
	u[2] = {3, {5, 0}};
	u[3] = {4, {8, 0}};
	u[4] = {5, {2, 0}};
	u[5] = {3, {40, 0}};
	auto rel = [](int a, int b) { return a == b || (a + b == 7 && (a == 3 || a == 4)) ? 0 : 1; };
	// Unit 2 sees the victim, unit 3 only the killer, unit 5 nothing; the stranger sees both.
	auto sees = [](int o, int watched) { return (o == 2 && watched == 1) || (o == 3 && watched == 0) || o == 4; };
	play::Hostility h;
	const std::vector<int> seen = h.seenMurder(u, 1, 0, rel, sees);
	CHECK(seen == (std::vector<int>{2, 3}));
	CHECK(play::Hostility::hates(u[2], 0) && play::Hostility::hates(u[3], 0) && !play::Hostility::hates(u[4], 0) && !play::Hostility::hates(u[5], 0));
	CHECK(!play::Hostility::hates(u[1], 0));  // the victim does not witness its own murder
	// A hate, not an attack: marked through the changed mask only.
	CHECK(h.marked == (std::vector<int>{2, 3}));
	// A killer of the victim's own side is a friend: noticed, not hated.
	std::vector<play::HostilityUnit> v(3);
	v[0] = {3, {0, 0}};
	v[1] = {3, {1, 0}};
	v[2] = {3, {2, 0}};
	play::Hostility g;
	CHECK(g.seenMurder(v, 1, 0, rel, [](int, int) { return true; }) == std::vector<int>{2} && v[2].mask.empty());
	CHECK(g.seenMurder(v, 1, 1, rel, [](int, int) { return true; }).empty());
}

static void testSaves() {
	// body_state / apply_body: fractions and states survive a new maximum.
	std::array<play::PartSpec, 6> specs{};
	const float sizes[6] = {0.5f, 1, 0.4f, 0.4f, 0.5f, 0.5f};
	const int kinds[6] = {0, 1, 2, 2, 3, 3};
	for (size_t i = 0; i < 6; ++i) specs[i] = {kinds[i], 1u, sizes[i], 0.1f};
	play::Body b = play::makeBody(specs, 40);
	play::hurtPart(b, 1, 10);    // torso 30 / 40
	play::hurtPart(b, 2, 200);   // left arm severed
	play::hurtPart(b, 4, 30);    // left leg disabled: -10 / 20
	const std::array<play::SavedPart, 6> st = play::bodyState(b);
	CHECK(near(st[1].fraction, 0.75f) && st[1].state == 3 && st[2].state == 1 && st[4].state == 2 && near(st[4].fraction, -0.5f));
	CHECK(near(st[0].fraction, 1) && st[0].state == 3);
	// Restored onto a fresh body with twice the maximum.
	play::Body r = play::makeBody(specs, 80);
	CHECK(play::applyBodyState(r, st));
	CHECK(near(r.parts[1].cur, 60) && r.parts[2].state == 1 && r.parts[4].state == 2 && near(r.parts[4].cur, -20));
	CHECK(play::severedMask(r) == (1 << 2) && near(play::bodyHp(r) / 80, play::bodyHp(b) / 40, 1e-3f));
	// A part the race lacks (state 0) is skipped; a body without a torso takes nothing.
	std::array<play::PartSpec, 6> noHead = specs;
	noHead[0] = {};
	play::Body h = play::makeBody(noHead, 40);
	CHECK(play::applyBodyState(h, st) && h.parts[0].state == 0 && h.parts[2].state == 1);
	play::Body plain = play::makeBody({}, 10);
	CHECK(!play::applyBodyState(plain, st));
	// An unsaved body (no max) keeps fraction 1.
	CHECK(near(play::bodyState(plain)[3].fraction, 1) && play::bodyState(plain)[3].state == 0);
}

static void testWear() {
	auto row = [](std::initializer_list<std::pair<int, Bytes>> fields) {
		Writer w;
		for (const auto& [id, b] : fields) w.bytes(dbField(uint8_t(id), b));
		return w.b;
	};
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	auto str = [](const char* t) { return Writer().str(t).b; };
	auto f = [](float v) { return Writer().f32(v).b; };
	auto absorption = [](float scale, float slash) {  // [scale, 7 type factors]: slashing only
		Writer w;
		w.f32(scale).f32(0).f32(slash).f32(0).f32(0).f32(0).f32(0).f32(0);
		return w.b;
	};
	// Plate (outer) 3 slashing, shirt (inner) 2, a helm; durability x material 1.5.
	const Bytes iron = row({{0, str("Iron")}, {8, f(1.5f)}});
	const Bytes plate = row({{0, str("Plate")}, {1, str("plate")}, {12, f(10)}, {21, absorption(1, 3)}, {22, absorption(1, 1)}});
	const Bytes shirt = row({{0, str("Shirt")}, {1, str("shirt")}, {12, f(4)}, {21, absorption(1, 2)}});
	const Bytes helm = row({{0, str("Helm")}, {1, str("helm")}, {12, f(0)}, {21, absorption(1, 5)}});
	const Bytes sword = row({{0, str("Sword")}, {1, str("Sword")}, {12, f(20)}, {24, f(5)}, {25, f(1)}});
	// Boots and gloves whose two absorption rows differ (row 0: 7, row 1: 4 slashing).
	const Bytes boots = row({{0, str("Boots")}, {1, str("boots")}, {12, f(4)}, {21, absorption(1, 7)}, {22, absorption(1, 4)}});
	const Bytes gloves = row({{0, str("Gloves")}, {1, str("gloves")}, {12, f(4)}, {21, absorption(1, 7)}, {22, absorption(1, 4)}});
	Writer items;
	items.bytes(table({iron})).bytes(table({sword})).bytes(table({plate, shirt, helm, boots, gloves}));
	auto res = ResArchive::fromBytes(makeRes({{"items.idb", dbField(0, items.b)}}));
	CHECK(res != nullptr);
	if (!res) return;
	Database db = Database::load(*res);
	CHECK(near(play::itemMaxDurability(db, "plate.iron"), 15) && near(play::itemMaxDurability(db, "plate"), 10));
	CHECK(near(play::itemMaxDurability(db, "sword"), 20) && play::itemMaxDurability(db, "nothing") == 0);
	CHECK(!play::itemBroken(db, "shirt", 3.4f) && play::itemBroken(db, "shirt", 3.6f) && !play::itemBroken(db, "helm", 100));
	CHECK(play::itemBroken(db, "shirt", 3.5f));  // AUD-d572e38: exactly half a point left rounds to 0 (before: lround's 1)
	const std::vector<std::string> worn = {"helm", "shirt", "plate.iron"};
	// Torso: plate (index 2) outer, then the shirt (index 1).
	const std::vector<play::WornLayer> torso = play::wornLayerItems(db, worn, 1);
	CHECK(torso.size() == 2 && torso[0].items == std::vector<int>{2} && torso[1].items == std::vector<int>{1});
	CHECK(near(torso[0].sum[1], 3) && near(torso[1].sum[1], 2));
	// Arms: the plate's second set.
	const std::vector<play::WornLayer> arms = play::wornLayerItems(db, worn, 2);
	CHECK(arms.size() == 2 && near(arms[0].sum[1], 1));
	// A blow of 10 slashing, natural armour 1: 9 -> 6 past the plate -> 4 past the shirt.
	std::array<float, 7> types{}, armour{};
	types[1] = 1;
	armour[1] = 1;
	play::Wear w;
	std::array<float, 7> left{};
	CHECK(near(play::absorbWear(10, types, armour, torso, 0, &left, &w), 4) && near(left[1], 4));
	CHECK(w.armors.size() == 2 && near(w.armors[2], 6) && near(w.armors[1], 4) && near(w.weapon, 6));
	// It matches the plain absorb.
	CHECK(near(play::absorb(10, types, armour, {torso[0].sum, torso[1].sum}), 4));
	// A blow the plate stops: only the plate wears (by 0), the shirt is not reached.
	play::Wear w2;
	CHECK(play::absorbWear(3, types, armour, torso, 0, nullptr, &w2) == 0 && w2.armors.count(1) == 0 && near(w2.weapon, 3));
	// The optional armour formula (armor_formula 1): 20 % of the incoming 3 gets
	// through; the plate wears by it and the weapon by the 2.4 absorbed.
	CHECK(play::armorMinimumFraction(0) == 0.0f && play::armorMinimumFraction(1) == 0.2f && play::armorMinimumFraction(2) == 0.0f);
	play::Wear w3;
	CHECK(near(play::absorbWear(3, types, armour, torso, play::armorMinimumFraction(1), nullptr, &w3), 0.6f));
	CHECK(near(w3.armors[2], 0.6f) && w3.armors.count(1) == 0 && near(w3.weapon, 2.4f));
	// A broken shirt takes no part.
	const std::vector<float> lost = {0, 4, 0};
	const std::vector<play::WornLayer> torn = play::wornLayerItems(db, worn, 1, &lost);
	CHECK(torn.size() == 1 && torn[0].items == std::vector<int>{2});
	// ACC-8b0c51a: leggings, pants, boots and gloves have no first slot in the original's kArmourCoverage
	// (0073E048), so every slot they cover reads the second row (absorption2), here 4, never row 0's 7.
	const std::vector<std::string> limbs = {"boots", "gloves"};
	const std::vector<play::WornLayer> legs = play::wornLayerItems(db, limbs, 3);
	CHECK(legs.size() == 1 && near(legs[0].sum[1], 4));
	const std::vector<play::WornLayer> hands = play::wornLayerItems(db, limbs, 2);
	CHECK(hands.size() == 1 && near(hands[0].sum[1], 4));
	CHECK(play::wornLayers(db, limbs, 3).size() == 1 && near(play::wornLayers(db, limbs, 3)[0][1], 4));
	CHECK(near(play::wornLayers(db, limbs, 2)[0][1], 4));
}

static void testClipsAndCombat() {
	// ADB picks: goblin-like codes (combat state 0x10000, weapon bit 0x20 only).
	std::vector<anim::AdbClip> adb = {
		{"uattack01", 0x03890020, 100, 0}, {"uattack03", 0x02890020, 60, 0},
		{"udeath01", 0x061d007f, 100, 0}, {"cidle01", 0x8059007f, 100, 0}, {"uattack11", 0x01890000, 100, 0},
	};
	auto all = [](const std::string&) { return true; };
	uint32_t seq = 0;
	auto rng = [&seq]() { return seq++; };
	CHECK(anim::adbCode("idle") == (anim::AC_IDLE | anim::STAGE_CYCLE | anim::MOD_1));
	CHECK(anim::adbCode("run", 0x20000) == (anim::AC_WALK | 0x20000 | anim::STAGE_CYCLE) && anim::adbCode("dance") == 0);
	// The unarmed query takes the only unarmed attack clip.
	CHECK(anim::adbPick(adb, anim::adbCode("attack", 0x10000), true, true, all, rng) == "uattack11");
	adb.pop_back();
	// No unarmed clip: the fallback takes any clip of the same state, action and stage.
	const std::string a = anim::adbPick(adb, anim::adbCode("attack", 0x10000), true, true, all, rng);
	CHECK(a == "uattack01" || a == "uattack03");
	CHECK(anim::adbPick(adb, anim::adbCode("attack", 0x10000), false, true, all, rng).empty());
	CHECK(anim::adbPick(adb, anim::adbCode("death", 0x10000), true, true, all, rng) == "udeath01");
	CHECK(anim::adbPick(adb, anim::adbCode("death", 0x10000), true, true, [](const std::string&) { return false; }, rng).empty());
	// Bow (0x20) attack: both clips match; a roll of 61+ drops the weight-60 clip.
	uint32_t vals[] = {80, 1, 0}, vi = 0;
	auto fixed = [&]() { return vals[vi++ % 3]; };
	CHECK(anim::adbPick(adb, anim::adbCode("attack", 0x10000, 0x20), true, true, all, fixed) == "uattack01");
	// Stance changes (unit_model.gd cross, unit.gd _posture_of / _has_neutral).
	CHECK(anim::crossCode(anim::ST_NEUTRAL, anim::ST_WARRY, 0x20) == (0x20u | anim::AC_CROSS | 3u * anim::MOD_1));
	CHECK(anim::crossCode(anim::ST_LIE, anim::ST_ATTACK, 0) == (0x30000u | anim::AC_CROSS | 2u * anim::MOD_1));
	CHECK(anim::crossCode(anim::ST_WARRY, 0x18000, 0) == 0);
	CHECK(anim::postureOf(anim::ST_NEUTRAL) == 2 && anim::postureOf(anim::ST_ATTACK) == 2 && anim::postureOf(anim::ST_WARRY) == 1);
	CHECK(anim::postureOf(anim::ST_LIE) == 0 && anim::postureOf(anim::ST_REST) == 4);
	CHECK(!anim::hasNeutral(adb));
	std::vector<anim::AdbClip> human = adb;
	human.push_back({"nidle01", 0x80580000, 100, 0});
	human.push_back({"ucross03", 0x00e40000, 100, 0});  // neutral -> warry, unarmed
	CHECK(anim::hasNeutral(human));
	CHECK(anim::adbPick(human, anim::crossCode(anim::ST_NEUTRAL, anim::ST_WARRY, 0), true, false, all, rng) == "ucross03");
	CHECK(anim::adbPick(human, anim::crossCode(anim::ST_NEUTRAL, anim::ST_LIE, 0), false, false, all, rng).empty());
	// Standing: relaxed unless alert (monsters always attack), resting when not alert.
	CHECK(anim::standingState(false, false, true) == anim::ST_NEUTRAL && anim::standingState(true, false, true) == anim::ST_ATTACK);
	CHECK(anim::standingState(false, false, false) == anim::ST_ATTACK && anim::standingState(false, true, true) == anim::ST_REST);
	CHECK(anim::standingState(true, true, true) == anim::ST_ATTACK);
	// Idle, every change crosses; moving, only a posture change (not neutral <-> attack).
	CHECK(anim::crosses(anim::ST_NEUTRAL, anim::ST_ATTACK, false) && !anim::crosses(anim::ST_NEUTRAL, anim::ST_ATTACK, true));
	CHECK(anim::crosses(anim::ST_ATTACK, anim::ST_WARRY, true) && !anim::crosses(anim::ST_ATTACK, anim::ST_ATTACK, false));
	CHECK(anim::adbPick(human, anim::crossCode(anim::ST_NEUTRAL, anim::ST_ATTACK, 0), false, false, all, rng).empty());
	human.push_back({"ucross02", 0x00a40000, 100, 0});  // neutral -> attack, unarmed
	CHECK(anim::crossCode(anim::ST_NEUTRAL, anim::ST_ATTACK, 0) == (anim::AC_CROSS | 2u * anim::MOD_1));
	CHECK(anim::adbPick(human, anim::crossCode(anim::ST_NEUTRAL, anim::ST_ATTACK, 0), true, false, all, rng) == "ucross02");
	// Move cycles take their exact modifier (unhuma's records): a sound walk
	// never draws a limping one; the limp has its own; a posture without one
	// drops the modifier. Limp: modifier 1, or 2 at DamageLevel2Value (0.33).
	const std::vector<anim::AdbClip> walks{{"cwalk01", 0x80140000, 100, 0}, {"cwalk08", 0x80540000, 100, 0},
		{"cwalk06", 0x8094007f, 100, 0}, {"cwalk03", 0x8016007f, 100, 0}};
	for (int i = 0; i < 16; ++i)
		CHECK(anim::adbPickAction(walks, anim::adbCode("walk", 0, 0, 0), all, rng) == "cwalk01");
	CHECK(anim::adbPickAction(walks, anim::adbCode("walk", 0, 0, anim::MOD_1), all, rng) == "cwalk08");
	CHECK(anim::adbPickAction(walks, anim::adbCode("walk", 0, 0, 2 * anim::MOD_1), all, rng) == "cwalk06");
	CHECK(anim::adbPickAction(walks, anim::adbCode("walk", anim::ST_WARRY, 0x20, anim::MOD_1), all, rng) == "cwalk03");
	// A special action keeps its modifier (unit_model.gd pick): a loot without its own clip plays none, never
	// the hero's waking up (any AC_SPECIAL clip once the modifier was dropped). Kneeling loots take 53.
	const std::vector<anim::AdbClip> specials{{"uspecial22", 0x40000u | 48u * anim::MOD_1, 100, 0},
		{"uspecial01", 0x40000u | 30u * anim::MOD_1, 100, 0}, {"uspecial07", 0x40000u | 53u * anim::MOD_1, 100, 0}};
	CHECK(anim::adbPickAction(specials, anim::adbCode("loot"), all, rng) == "uspecial22");
	CHECK(anim::adbPickAction(specials, anim::adbCode("loot_kneel"), all, rng) == "uspecial07");
	CHECK(anim::adbCode("loot_kneel", 0, 0x20) == (0x40000u | 22u * anim::MOD_1 | 0x20u));
	const std::vector<anim::AdbClip> wakeOnly{{"uspecial01", 0x40000u | 30u * anim::MOD_1, 100, 0}};
	CHECK(anim::adbPickAction(wakeOnly, anim::adbCode("loot"), all, rng).empty());
	CHECK(anim::adbPickAction(wakeOnly, anim::adbCode("loot_kneel"), all, rng).empty());
	CHECK(anim::adbPickAction(wakeOnly, anim::adbCode("steal"), all, rng).empty());
	CHECK(play::limpModifier(1.0f, true) == 0 && play::limpModifier(0.5f, true) == 1 && play::limpModifier(0.33f, true) == 2);
	CHECK(play::limpModifier(0.33f, false) == 0);
	// Rest: one roll in 11; monsters only, not in combat stance.
	CHECK(play::restRoll(0) && play::restRoll(22) && !play::restRoll(5));
	CHECK(play::restsOnGlance(true, false, "unmogo") && !play::restsOnGlance(true, true, "unmogo"));
	CHECK(!play::restsOnGlance(true, false, "UNHUMA") && !play::restsOnGlance(false, false, "unmowo"));
	// Resting stands in ST_REST (crest), left by its cross (ucross02, rest -> attack).
	CHECK(anim::standingState(false, true, false) == anim::ST_REST);
	CHECK(anim::crossCode(anim::ST_REST, anim::ST_ATTACK, 0x7f) == (0x7fu | 0x8000u | anim::AC_CROSS | 2u * anim::MOD_1));
	CHECK(anim::crosses(anim::ST_ATTACK, anim::ST_REST, true));

	// Attack roll: Attack + 2k - (B + 1) must reach Defence; B = 40.
	CHECK(play::hitSpreadSteps(40) == 40 && play::hitSpreadSteps(2.5f) == 2 && play::hitSpreadSteps(3.5f) == 4);
	CHECK(near(play::hitRoll(20, 40, 0, {}), 0) && near(play::hitRoll(20, 40, 40, {}), 59) && near(play::hitRoll(20, 0, 7, {}), 20));
	CHECK(near(play::hitRoll(20, 40, 40, {}, 25), 34));
	CHECK(near(play::hitChance(5, 0, 40), 1) && near(play::hitChance(20, 20, 40), 20.0f / 41.0f));
	CHECK(near(play::hitChance(5, 100, 40), 0) && near(play::hitChance(61, 5, 40), 1));
	// Strike delay: base x 15 / actions, FISTP rounded.
	CHECK(play::strikeDelayTicks(55, 15, true) == 55 && play::strikeDelayTicks(50, 20, true) == 38 && play::strikeDelayTicks(55.7f, 15, true) == 55);
	{
		// GitHub #252, 54ca40: reach 1.5 m, 0.3 rad a tick (13 delays), the impact 8 ticks in.
		play::StrikeQuery q;
		q.at = {0, 0};
		q.heading = 0;
		q.turnPerTick = 0.3f;
		q.reach = 1.5f;
		q.hitTicks = 8;
		// In reach and in front, fleeing at 0.28 m a tick: struck now, with the turn in the escape limit
		// (54ca40: 1.5 + 0.5 + 0.5 x (6 + 8) x 52f920's speed, 2 x 0.28, = 5.92 m) it does not leave by the impact
		// (1.4 + 8 x 0.28 = 3.64 m); the old limit without the turn (3.12 m) let it escape. GH-294: the half-way
		// limit (3.96 m) let a 7.4 m/s villager (0.41 m a tick) leave a 1.2 m reach: 1.2 + 15 x 0.41 = 7.35 m
		// against 1.7 + 0.5 x 23 x 0.41 = 6.4 m.
		q.target = {1.4f, 0};
		q.targetMoving = true;
		q.targetSpeedPerTick = 0.28f;
		q.future = [](int t) { return Vec2{1.4f + 0.28f * float(t), 0}; };
		play::StrikePlan p = play::planStrike(q);
		CHECK(p.ok && p.delay == 0 && near(std::sqrt(p.limit2), 5.92f) && 3.64f * 3.64f < p.limit2);
		// Out of reach, coming in at 0.2 m a tick: struck before it is in reach, where it will be at the impact.
		q.target = {3.0f, 0};
		q.targetSpeedPerTick = 0.2f;
		q.future = [](int t) { return Vec2{3.0f - 0.2f * float(t), 0}; };
		p = play::planStrike(q);
		CHECK(p.ok && p.delay == 0 && near(p.point.x, 1.4f) && near(std::sqrt(p.limit2), 2.0f));
		// Just out of reach and fleeing at 0.30 m a tick: it recedes past (reach + 0.5) at once, no strike.
		q.target = {1.6f, 0};
		q.targetSpeedPerTick = 0.3f;
		q.future = [](int t) { return Vec2{1.6f + 0.3f * float(t), 0}; };
		CHECK(!play::planStrike(q).ok);
		// Standing in reach behind the unit: the strike waits for the turn (pi / 0.3 -> 10 + 1 ticks).
		q.target = {-1.0f, 0};
		q.targetMoving = false;
		p = play::planStrike(q);
		CHECK(p.ok && p.delay == 11);
		// A blocked line ends the search.
		q.clear = [](Vec2, int) { return false; };
		CHECK(!play::planStrike(q).ok);
		// Standing out of reach: nothing to strike.
		q.clear = nullptr;
		q.target = {2.0f, 0};
		CHECK(!play::planStrike(q).ok);
	}
	// Natural armour per type: max(0, D * f - armour).
	std::array<float, 7> types{0, 0, 1, 0, 0, 0, 0}, armour{4, 4, 2, 4, 4, 4, 4};
	CHECK(near(play::absorb(10, types, armour), 8) && near(play::absorb(1, types, armour), 0));
}

static void testTexts() {
	// Windows-1251: "Гоблин" (0xC3 0xEE 0xE1 0xEB 0xE8 0xED), Ё (0xA8); Windows-1252: "Größe", € (0x80).
	CHECK(text::toUtf8(Bytes{0xC3, 0xEE, 0xE1, 0xEB, 0xE8, 0xED, 0xA8}, 1251) == "\xD0\x93\xD0\xBE\xD0\xB1\xD0\xBB\xD0\xB8\xD0\xBD\xD0\x81");
	CHECK(text::toUtf8(Bytes{'G', 'r', 0xF6, 0xDF, 'e', 0x80, 0, 'x'}, 1252) == "Gr\xC3\xB6\xC3\x9F" "e\xE2\x82\xAC");
	// Windows-1250: "Zażółć gęślą jaźń" (0xBF ż, 0xF3 ó, 0xB3 ł, 0xE6 ć, 0xEA ę, 0x9C ś, 0xF1 ń) and "Łąka" (0xA3, 0xB9).
	CHECK(text::toUtf8(Bytes{'Z', 'a', 0xBF, 0xF3, 0xB3, 0xE6, ' ', 'g', 0xEA, 0x9C, 'l', 0xB9, ' ', 'j', 'a', 0x9F, 0xF1}, 1250) ==
		"Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87 g\xC4\x99\xC5\x9Bl\xC4\x85 ja\xC5\xBA\xC5\x84");
	CHECK(text::toUtf8(Bytes{0xA3, 0xB9, 'k', 'a', 0, 'x'}, 1250) == "\xC5\x81\xC4\x85ka");
	// The 1250 letters that differ from Latin-1 on 0xC0..0xFF: Ŕ Ă Ĺ (0xC0, 0xC3, 0xC5) and ŕ ă ĺ (0xE0, 0xE3, 0xE5); Á (0xC1) does not.
	CHECK(text::toUtf8(Bytes{0xC0, 0xC3, 0xC5, 0xE0, 0xE3, 0xE5, 0xC1}, 1250) == "\xC5\x94\xC4\x82\xC4\xB9\xC5\x95\xC4\x83\xC4\xBA\xC3\x81");
	Bytes ru(60, 0xE0), de(70, 'a');
	de.insert(de.end(), 50, 0xFC);  // 50 umlauts, still more ASCII letters than high bytes
	auto ruArc = ResArchive::fromBytes(makeRes({{"string 1", ru}, {"unit goblin_scout", Bytes{0xC3, 0xEE, '\r', '\n', 'x'}}}));
	auto deArc = ResArchive::fromBytes(makeRes({{"string 1", de}, {"pers Old Man", Bytes{' ', 'A', 'l', 't', ' ', '\n', 'b'}}}));
	auto enArc = ResArchive::fromBytes(makeRes({{"string 1", Bytes(80, 'a')}, {"string 2", Bytes(10, 0xE4)}}));
	CHECK(ruArc && deArc && enArc);
	if (!ruArc || !deArc || !enArc) return;
	CHECK(text::detectCodePage(*ruArc) == 1251 && text::detectLanguage(*ruArc, 1251) == "ru");
	CHECK(text::detectCodePage(*deArc) == 1252 && text::detectLanguage(*deArc, 1252) == "de");
	CHECK(text::detectCodePage(*enArc) == 1252 && text::detectLanguage(*enArc, 1252) == "en");  // fewer than 50 umlauts
	// A Polish edition: the Western page would show ¹ ³ ¿ for ą ł ż, so its own mark decides it.
	Bytes pl(20, 'a');
	pl.insert(pl.end(), {0xB9, 0xB3, 0xBF, 0xEA, 0x9C, 0xB9, 0xB3, 0xBF, 0xE6});
	auto plArc = ResArchive::fromBytes(makeRes({{"string 1", pl}, {"string 2", Bytes{'o', 0xB3, 0xE6}}}));
	CHECK(plArc);
	if (plArc) {
		CHECK(text::detectCodePage(*plArc) == 1250 && text::detectLanguage(*plArc, 1250) == "en");
	}
	// One pound sign in an English text is not an edition.
	Bytes pounds(80, 'a');
	pounds.insert(pounds.end(), {0xA3, 0xA3});
	auto poundArc = ResArchive::fromBytes(makeRes({{"string 1", pounds}}));
	CHECK(poundArc);
	if (poundArc) CHECK(text::detectCodePage(*poundArc) == 1252);
	GameData g;
	g.texts = std::move(ruArc);
	g.codePage = 1251;
	CHECK(g.unitTitle("Goblin Scout") == "\xD0\x93\xD0\xBE" && g.unitTitle("").empty() && g.unitTitle("Nobody").empty());
	g.texts = std::move(deArc);
	g.codePage = 1252;
	CHECK(g.unitTitle("Old Man") == "Alt");  // the "pers" entry, first line, trimmed
}

static void testWaterRules() {
	// alt 10 steps a metre; standing class 1.6 m = 16 steps: closed from 15, wading above 8.
	CHECK(play::waterCell(0.0f, 1.6f, 10) == play::Dry && play::waterCell(0.04f, 1.6f, 10) == play::Dry);
	CHECK(play::waterCell(0.05f, 1.6f, 10) == play::Shallow && play::waterCell(0.8f, 1.6f, 10) == play::Shallow);
	CHECK(play::waterCell(0.9f, 1.6f, 10) == play::Wading && play::waterCell(1.4f, 1.6f, 10) == play::Wading);
	CHECK(play::waterCell(1.5f, 1.6f, 10) == play::Closed && play::waterCell(9.0f, 1.6f, 10) == play::Closed);
	CHECK(play::waterCell(7.0f, 10.0f, 10) == play::Closed);  // 63 steps or more: closed for every class
	// Rect merging: an L of cells becomes two rectangles covering it exactly.
	const char* grid[] = {"##..", "##..", "###.", "...."};
	auto on = [&](int x, int y) { return grid[y][x] == '#'; };
	std::vector<play::CellRect> rects = play::mergeCells(4, 4, on);
	int covered = 0;
	bool inside = true;
	for (const play::CellRect& r : rects) {
		covered += (r.x1 - r.x0) * (r.y1 - r.y0);
		for (int y = r.y0; y < r.y1; ++y)
			for (int x = r.x0; x < r.x1; ++x) inside = inside && on(x, y);
	}
	CHECK(rects.size() == 2 && covered == 7 && inside);
	CHECK(play::mergeCells(3, 3, [](int, int) { return false; }).empty());
	CHECK(play::mergeCells(3, 3, [](int, int) { return true; }).size() == 1);
	// Bands by class clearance (alt 511 / 50 m = 10.22 steps per metre).
	const float alt = 511.0f / 50.0f;
	CHECK(play::waterBand(0, alt) == 0 && play::waterBand(0.1f, alt) == 1 && play::waterBand(0.98f, alt) == 2);
	CHECK(play::waterBand(1.5f, alt) == 3 && play::waterBand(2.5f, alt) == 5 && play::waterBand(5.0f, alt) == 6);
	CHECK(play::waterBand(6.2f, alt) == 7);  // 63 steps: closed to every walker
	for (int cls = 0; cls < 8; ++cls) {
		// A class crosses exactly the bands below its own closure.
		const float h = play::classWaterHeight(cls);
		const float justOpen = std::max(0.0f, h - 2.0f / alt);
		CHECK(cls == 0 || cls == 1 || play::waterBand(justOpen, alt) <= play::passableBands(cls));
	}
	CHECK(play::passableBands(0) == 7 && play::passableBands(1) == 0 && play::passableBands(3) == 2 && play::passableBands(7) == 6);
}

static void testPlayRules() {
	// Movement bytes round like FISTP: ties to even, capped at 255.
	CHECK(play::movementByte(8.5f, 1.0f) == 8 && play::movementByte(9.5f, 1.0f) == 10 && play::movementByte(300.0f, 1.0f) == 255);
	// Human Male bytes from tools/tests/fixtures/original_movement_speed.json: run 60, walk 20, factor 26.
	CHECK(play::movementByte(0.466666698455811f, 127.5f) == 60 && play::movementByte(0.160000011324883f, 127.5f) == 20);
	CHECK(play::movementByte(1.0f, 25.5f) == 26);
	CHECK(near(play::moveSpeed(0.160000011324883f, 1.0f), 1.4540f, 1e-3f));
	CHECK(near(play::moveSpeed(0.466666698455811f, 1.0f), 4.3620f, 1e-3f));
	// Ring formation: 0 at the point, 6 slots at 1.6 m, then 12 at 3.2 m.
	CHECK(near(play::groupOffset(0).x, 0) && near(play::groupOffset(0).y, 0));
	CHECK(near(play::groupOffset(1).x, 1.6f) && near(play::groupOffset(1).y, 0));
	CHECK(near(play::groupOffset(4).x, -1.6f) && near(play::groupOffset(4).y, 0, 1e-3f));
	CHECK(near(play::groupOffset(7).x, 3.2f) && near(play::groupOffset(7).y, 0));
	const Vec2 r2 = play::groupOffset(10);  // ring 2, slot 3 of 12: 90 degrees
	CHECK(near(r2.x, 0, 1e-3f) && near(r2.y, 3.2f));
	CHECK(near(play::groupOffset(19).x, 4.8f));
	// PAR-db92669, game.exe 0x66fd30: a move's member heads 1 m out from the movers' mean, along its own side.
	const Vec2 f = play::formationOffset({3.0f, 1.0f}, {1.0f, 1.0f}, 2);
	CHECK(near(f.x, 1.0f) && near(f.y, 0.0f));
	const Vec2 g = play::formationOffset({0.0f, 0.0f}, {3.0f, 4.0f}, 3);
	CHECK(near(g.x, -0.6f) && near(g.y, -0.8f));
	CHECK(near(play::formationOffset({5.0f, 5.0f}, {1.0f, 1.0f}, 1).x, 0.0f));  // a lone mover: the click
	CHECK(near(play::formationOffset({1.0f, 1.0f}, {1.0f, 1.0f}, 2).x, 0.0f));  // on the mean: the click
	CHECK(near(float(play::formationLimit(f)), 2.0f));
	// Deploy grid: 3 wide, 1.5 m apart, the first slot left of the centre.
	const Vec2 d0 = play::deploySlot({10, 20}, 0), d4 = play::deploySlot({10, 20}, 4);
	CHECK(near(d0.x, 8.5f) && near(d0.y, 20) && near(d4.x, 10) && near(d4.y, 21.5f));
	// Modern camera: pitch 9 degrees at 3 m, 72 at the far limit; about 50 at the default 24 m.
	CHECK(near(play::cameraPitch(3, 72), 9) && near(play::cameraPitch(72, 72), 72) && near(play::cameraPitch(200, 72), 72));
	CHECK(near(play::cameraZoomT(24, 72), 0.6543f, 1e-3f) && near(play::cameraPitch(24, 72), 50.22f, 0.05f));
	CHECK(near(play::cameraLift(3, 72), 1.5f) && near(play::cameraLift(72, 72), 0.3f));
}

// unit_model.gd gear_plan / Items.equipment_layer / UnitModel._compose_image.
static void testGear() {
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	auto strs = [](std::initializer_list<const char*> items) {
		Writer w;
		for (const char* s : items) w.bytes(dbField(0, Writer().str(s).b));
		return w.b;
	};
	Writer race;
	race.bytes(dbField(0, Writer().str("Human").b)).bytes(dbField(1, Writer().u32(0x32).b)).bytes(dbField(30, Writer().str("UnHuMa").b));
	Writer wolfRace;
	wolfRace.bytes(dbField(0, Writer().str("Wolf").b)).bytes(dbField(1, Writer().u32(0x10).b)).bytes(dbField(30, Writer().str("unanwo").b));
	wolfRace.bytes(dbField(31, strs({"Wolf00", "Wolf01"})));
	Writer lavaRace;  // CL-548: an Autochess rank's look race
	lavaRace.bytes(dbField(0, Writer().str("Elemental Lava").b)).bytes(dbField(1, Writer().u32(0x10).b)).bytes(dbField(30, Writer().str("unmoel").b));
	lavaRace.bytes(dbField(31, strs({"ElementalLava00", "ElementalLava01"})));
	Writer knight;
	knight.bytes(dbField(0, Writer().str("Knight").b)).bytes(dbField(1, Writer().str("human").b));
	knight.bytes(dbField(3, Writer().u32(5).b)).bytes(dbField(4, Writer().u32(1).b));  // skin 5, hair 1
	knight.bytes(dbField(32, strs({"Helm.Iron", "Mail.Bronze", "Greaves.Bronze", "Shirt"})));
	knight.bytes(dbField(33, Writer().str("Blade.Iron").b));
	Writer wolf;
	wolf.bytes(dbField(0, Writer().str("Wolf Grey").b)).bytes(dbField(1, Writer().str("wolf").b)).bytes(dbField(3, Writer().u32(1).b));
	Writer slinger;  // weapon_type_id 5: the goblin keeps its sling
	slinger.bytes(dbField(0, Writer().str("Slinger").b)).bytes(dbField(1, Writer().str("human").b)).bytes(dbField(18, Writer().u32(5).b));
	Writer units;
	units.bytes(table({})).bytes(table({race.b, wolfRace.b, lavaRace.b})).bytes(table({knight.b, wolf.b, slinger.b}));

	auto material = [](const char* name, const char* type, const char* code) {
		return Writer().bytes(dbField(0, Writer().str(name).b)).bytes(dbField(1, Writer().str(type).b)).bytes(dbField(2, Writer().str(code).b)).b;
	};
	auto item = [](const char* name, const char* type, uint32_t typeId, const char* materialType, uint32_t t1, uint32_t t2, uint32_t layerOrder) {
		Writer w;
		w.bytes(dbField(0, Writer().str(name).b)).bytes(dbField(1, Writer().str(type).b)).bytes(dbField(2, Writer().u32(typeId).b));
		w.bytes(dbField(3, Writer().str(materialType).b)).bytes(dbField(5, Writer().u32(t1).b)).bytes(dbField(6, Writer().u32(t2).b));
		if (layerOrder) w.bytes(dbField(24, Writer().u32(layerOrder).b));
		return w.b;
	};
	// Bronze resists piercing (type 2) at 0.5. Mail: scale 2, absorption 3 per
	// type in set 0 and 1 in set 1 (arms); the shirt 1 per type (sets 0 and 1).
	Bytes bronze = material("Bronze", "Metal", "br");
	Writer resist;
	for (int t = 0; t < 7; ++t) resist.f32(t == 2 ? 0.5f : 1.0f);
	bronze = Writer().bytes(bronze).bytes(dbField(11, resist.b)).b;
	auto absorption = [](float scale, float each) {
		Writer w;
		w.f32(scale);
		for (int t = 0; t < 7; ++t) w.f32(each);
		return w.b;
	};
	Bytes mail = Writer().bytes(item("Mail", "plate", 1, "Metal", 3, 1, 2))
		.bytes(dbField(21, absorption(2, 3))).bytes(dbField(22, absorption(1, 1))).b;
	Bytes shirt = Writer().bytes(item("Shirt", "shirt", 3, "Cloth", 1, 0, 0))
		.bytes(dbField(21, absorption(1, 1))).bytes(dbField(22, absorption(1, 1))).b;
	Writer items;
	items.bytes(table({bronze, material("Iron", "Metal", "ir")}));
	items.bytes(table({item("Blade", "sword", 0, "Metal", 4, 0, 0)}));
	items.bytes(table({item("Helm", "helm", 0, "Metal", 2, 1, 0), mail,
		Writer().bytes(item("Greaves", "leggings", 2, "Metal", 1, 1, 1)).bytes(dbField(23, Writer().u8(0).b)).b, shirt}));  // apply_wounds 0
	auto res = ResArchive::fromBytes(makeRes({{"units.udb", dbField(0, units.b)}, {"items.idb", dbField(0, items.b)}}));
	// Authored layers: bronze mail, a bronze helm only (the iron helm falls back to it).
	auto redress = ResArchive::fromBytes(makeRes({{"unhumapl_03.br.1.mmp", {1}}, {"unhumahl_02.br.1.mmp", {1}}}));
	CHECK(res && redress);
	if (!res || !redress) return;
	Database db = Database::load(*res);

	CHECK((gear::itemId("Mail.Bronze@3") == std::pair<std::string, std::string>{"mail", "bronze"}));
	CHECK((gear::itemId(" Knife |Fire") == std::pair<std::string, std::string>{"knife", ""}));

	FigModel model;
	auto add = [&](const char* name, const char* parent, bool fig = true) {
		FigModel::Part p;
		p.name = name;
		p.parent = parent;
		p.hasFig = fig;
		model.parts.push_back(p);
	};
	add("bd", "");
	add("hd", "bd");
	add("hr.01", "bd");  // the hair's link need not hang below the head
	add("hr.01.armor02", "bd");
	add("hd.armor02", "hd");
	add("bd.armor03", "bd");
	add("hp", "bd");
	add("hp.armor01", "hp");
	add("rh3", "bd");
	add("rh3.sword00", "rh3", false);  // the weapon's animated mount
	add("rh3.sword04", "rh3.sword00");
	add("quiver", "bd");

	gear::Unit unit;
	gear::Plan p = gear::plan(&db, redress.get(), model, "unhuma", "Knight", unit);
	CHECK(p.mask == "unhuma");
	CHECK(!p.commander);  // AUD-180158f: only an Arena LiA commander prototype marks it
	// UnitWounds: a character; the greaves (apply_wounds 0, type 2) hide the legs' wounds.
	CHECK(p.character && p.armors.size() >= 3);
	CHECK(wounds::armourCover(db, p.armors) == 0x30u);
	CHECK(wounds::armourCover(db, {"Mail.Bronze@1", "Helm |Fire"}) == 0u);
	CHECK((p.layers == std::vector<std::string>{"skin_05", "sh_01..0", "lg_01.br.1", "pl_03.br.1"}));
	CHECK(p.helmLayer == "hl_02.br.1" && p.weaponLayer == "sw_04.ir.0" && p.weaponType == "sword");
	// gfx_materials: skin first, the unmaterialled shirt Dull, bronze (Metal) plates; the helm and the iron blade metal.
	const std::array<float, 3> metal{0.95f, 0.40f, 0.85f}, dull{0.04f, 0.96f, 0.0f};
	CHECK(p.surfaces.size() == p.layers.size() && p.surfaces[0] == gear::SkinSurface && p.surfaces[1] == dull);
	CHECK(p.surfaces[2] == metal && p.surfaces[3] == metal && p.helmSurface == metal && p.weaponSurface == metal);
	CHECK(gear::equipmentSurface(nullptr) == dull);
	CHECK(p.hairPart == "hr.01.armor02");
	CHECK(p.meshFor["bd"] == "bd.armor03" && p.meshFor["hp"] == "hp.armor01" && p.meshFor["hd"] == "hd");
	CHECK(p.meshFor["hd.armor02"] == "hd.armor02" && p.meshFor["rh3.sword04"] == "rh3.sword04" && p.meshFor["rh3"] == "rh3");
	CHECK(!p.meshFor.count("quiver") && !p.meshFor.count("rh3.sword00"));
	CHECK((p.weaponParts == std::set<std::string>{"rh3.sword04"}) && (p.helmParts == std::set<std::string>{"hd.armor02"}));

	GameData none;
	UnitRig rig = buildUnitRig(none, model, "unhuma", {0, 0, 0}, p);
	CHECK(rig.parent[2] == 0);  // the plain hair is not drawn and keeps its link
	CHECK(rig.parent[3] == 1);
	auto drawnAt = [&](int link) {
		for (size_t i = 0; i < rig.drawn.size(); ++i)
			if (rig.drawn[i] == link) return int(i);
		return -1;
	};
	CHECK(drawnAt(0) >= 0 && rig.drawnFig[size_t(drawnAt(0))] == 5 && rig.drawnAtlas[size_t(drawnAt(0))] == 0);
	CHECK(drawnAt(3) >= 0 && rig.drawnAtlas[size_t(drawnAt(3))] == 1);   // hair under a helm: helm atlas
	CHECK(drawnAt(10) >= 0 && rig.drawnAtlas[size_t(drawnAt(10))] == 1);  // the blade
	CHECK(drawnAt(9) < 0 && drawnAt(2) < 0 && drawnAt(11) < 0);
	CHECK(rig.drawn.size() == rig.drawnFig.size() && rig.drawn.size() == rig.drawnAtlas.size());
	// AUD-8287463: the blade is the held weapon an unarmed clip hides; the helm and the hair are not.
	CHECK(rig.drawnWeapon.size() == rig.drawn.size());
	CHECK(rig.drawnWeapon[size_t(drawnAt(10))] == 1 && rig.drawnWeapon[size_t(drawnAt(3))] == 0 && rig.drawnWeapon[size_t(drawnAt(0))] == 0);
	{
		anim::AdbClip unarmed, sword;
		unarmed.code = 0x00140000u;  // walk action, no weapon bit
		sword.code = 0x00140004u;
		CHECK(!unarmed.armed() && sword.armed());
	}

	// Peaceful: no helm (the plain hair) and no weapon.
	unit.peaceful = true;
	gear::Plan calm = gear::plan(&db, redress.get(), model, "unhuma", "Knight", unit);
	CHECK(calm.hairPart == "hr.01" && calm.helmLayer.empty() && calm.weaponType.empty() && calm.weaponParts.empty());
	// The map's empty item lists override the prototype's.
	gear::Unit bare;
	bare.hasArmors = bare.hasWeapons = true;
	bare.hair = 3;
	gear::Plan naked = gear::plan(&db, redress.get(), model, "unhuma", "Knight", bare);
	CHECK((naked.layers == std::vector<std::string>{"skin_05"}) && naked.meshFor["bd"] == "bd" && naked.hairPart.empty());
	// Creatures: the race's texture list by skin, the map texture first.
	gear::Plan beast = gear::plan(&db, redress.get(), model, "unanwo", "Wolf Grey", gear::Unit{});
	CHECK((beast.layers == std::vector<std::string>{"wolf01"}));
	gear::Unit white;
	white.texture = "wolf02";
	CHECK((gear::plan(&db, redress.get(), model, "unanwo", "Wolf Grey", white).layers == std::vector<std::string>{"wolf02"}));
	// CL-548 (unit_model.gd create, gear_plan(.., race, ..)): an Autochess rank's look race dresses the figure with its
	// own mask and skins, at the prototype's skin index. A two-star lava elemental had worn the ice prototype's skin.
	gear::Unit lava;
	lava.race = "Elemental Lava";
	const gear::Plan looked = gear::plan(&db, redress.get(), model, "unmoel", "Wolf Grey", lava);
	CHECK(looked.mask == "unmoel");
	CHECK((looked.layers == std::vector<std::string>{"elementallava01"}));
	// Without a database: the body and the map texture, "default0" ignored.
	gear::Unit mapped;
	mapped.texture = "default0";
	gear::Plan plain = gear::plan(nullptr, nullptr, model, "unhuma", "Knight", mapped);
	CHECK((plain.layers == std::vector<std::string>{""}) && plain.meshFor.count("quiver") == 0 && plain.meshFor["bd"] == "bd");

	// Straight-alpha "over" at the largest size; a smaller layer is stretched.
	Image red;
	red.width = red.height = 2;
	red.mips.push_back(std::vector<uint8_t>(16, 0));
	for (int i = 0; i < 4; ++i) { red.mips[0][i * 4] = 200; red.mips[0][i * 4 + 3] = 255; }
	Image blue;
	blue.width = blue.height = 1;
	blue.mips.push_back({0, 0, 100, 128});
	Image clear;
	clear.width = clear.height = 1;
	clear.mips.push_back({255, 255, 255, 0});
	Image out = gear::composeImages({red, blue, clear, Image{}});
	CHECK(out.valid() && out.width == 2 && out.height == 2 && out.mips.size() == 2);
	if (out.valid()) {
		const auto& px = out.rgba();
		CHECK(px[0] == 100 && px[2] == 50 && px[3] == 255 && px[12] == 100);
	}
	CHECK(!gear::composeImages({}).valid());
	// The surface atlas: skin everywhere, each layer's alpha in its response
	// ("over"), stretched to the largest layer; nothing present: invalid.
	Image surf = gear::composeSurfaceImages({red, blue, clear}, {gear::SkinSurface, {1.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}});
	CHECK(surf.valid() && surf.width == 2 && surf.height == 2 && surf.mips.size() == 2);
	if (surf.valid()) {
		const auto& px = surf.rgba();
		// skin (20, 235, 0) under the half-opaque (255, 0, 255) layer; the clear layer adds nothing.
		CHECK(px[0] == 138 && px[1] == 117 && px[2] == 128 && px[3] == 255 && px[12] == 138);
	}
	CHECK(!gear::composeSurfaceImages({Image{}}, {gear::SkinSurface}).valid());

	// Goblins: the ranged prototype draws the sling, the others the pike; the
	// natural weapon's type selects the ADB weapon mask.
	FigModel goblin;
	for (const char* name : {"bd", "sling", "rh3", "rh3.pike00", "rh3.sword00"}) {
		FigModel::Part part;
		part.name = name;
		part.parent = std::string(name) == "bd" ? "" : "bd";
		part.hasFig = true;
		goblin.parts.push_back(part);
	}
	gear::Plan sling = gear::plan(&db, redress.get(), goblin, "unmogo", "Slinger", gear::Unit{});
	CHECK(sling.meshFor.count("sling") && !sling.meshFor.count("rh3.pike00") && !sling.meshFor.count("rh3.sword00"));
	CHECK(sling.weaponType == "bow" && gear::weaponBit(sling.weaponType) == 32);
	gear::Plan pike = gear::plan(&db, redress.get(), goblin, "unmogo", "Knight", gear::Unit{});
	CHECK(!pike.meshFor.count("sling") && pike.meshFor.count("rh3.pike00") && pike.weaponType == "sword");
	CHECK(gear::weaponBit("sword") == 1 && gear::weaponBit("crossbow") == 64 && gear::weaponBit("") == 0);

	// Combat.worn_layers / Items.armor_layer / Combat.absorb with layers.
	const std::array<float, 7> mailLayer = play::armorLayer(db, "Mail.Bronze");
	CHECK(near(mailLayer[0], 6) && near(mailLayer[2], 3) && near(play::armorLayer(db, "Mail.Bronze", 1)[2], 0.5f));
	CHECK(near(play::armorLayer(db, "Mail")[2], 6) && near(play::armorLayer(db, "Blade.Iron")[0], 0));
	const std::vector<std::string> wears{"Helm.Iron", "Mail.Bronze", "Shirt"};
	const auto torso = play::wornLayers(db, wears, 1);
	CHECK(torso.size() == 2 && near(torso[0][2], 3) && near(torso[1][2], 1));  // plate, then the shirt
	const auto arms = play::wornLayers(db, wears, 2);
	CHECK(arms.size() == 2 && near(arms[0][2], 0.5f) && near(arms[1][0], 1));
	const auto head = play::wornLayers(db, wears, 0);
	CHECK(head.size() == 1 && near(head[0][0], 0));  // a helm without absorption still counts as a layer
	CHECK(play::wornLayers(db, wears, 3).empty() && play::wornLayers(db, {}, 1).empty());
	const play::UnitStats knightHero = play::heroStats(db, "Knight");  // ensure_hero: the prototype wears
	CHECK(knightHero.worn[1].size() == 2 && knightHero.worn[3].size() == 1 && near(knightHero.worn[1][0][2], 3));
	// Piercing 10 against natural armour 2: 8, less 3 (plate) and 1 (shirt) = 4.
	const std::array<float, 7> pierce{0, 0, 1, 0, 0, 0, 0}, natural{0, 0, 2, 0, 0, 0, 0};
	CHECK(near(play::absorb(10, pierce, natural, torso), 4) && near(play::absorb(10, pierce, natural, {}), 8));
	CHECK(near(play::absorb(3, pierce, natural, torso), 0));
	CHECK(near(play::absorb(3, pierce, natural, torso, 0.2f), 0.6f));  // the optional 20 % floor
	CHECK(play::hitPart(0) == 0 && play::hitPart(2) == 1 && play::hitPart(19) == 5 && play::hitPart(20) == 0);
	CHECK(play::partGroup(0) == 0 && play::partGroup(1) == 1 && play::partGroup(3) == 2 && play::partGroup(4) == 3);

	// Movement classes (unit.gd _class_of / _measure_figure, nav_grid.gd CLASS_HEIGHT).
	CHECK(play::moveClass(0.5f, 0.5f) == 1 && play::moveClass(0.5f, 1.0f) == 2 && play::moveClass(0.5f, 1.5f) == 3);
	CHECK(play::moveClass(0.5f, 2.0f) == 4 && play::moveClass(1.0f, 1.7f) == 5 && play::moveClass(1.0f, 1.8f) == 6 && play::moveClass(2.0f, 1) == 7);
	CHECK(near(play::classHeight(3), 1.6f) && near(play::classHeight(5), 1.7f) && near(play::classWaterHeight(1), 0) && near(play::classWaterHeight(2), 1));
	auto boxFig = [](float cz, float hx, float hy, float hz) {
		Fig f;
		f.n = 8;
		Writer w;
		w.bytes(Bytes(40, 0));
		for (int v = 0; v < 8; ++v) w.f32(0).f32(0).f32(cz);
		for (int v = 0; v < 8; ++v) w.f32(-hx).f32(-hy).f32(-hz);
		for (int v = 0; v < 8; ++v) w.f32(hx).f32(hy).f32(hz);
		for (int v = 0; v < 8; ++v) w.f32(1);
		f.data = w.b;
		return f;
	};
	CHECK(play::figBox(boxFig(0.1f, 0.3f, 0.4f, 0.5f), {0.5f, 0.5f, 0.5f}).valid && near(play::figBox(boxFig(0.1f, 0.3f, 0.4f, 0.5f), {}).max.y, 0.4f));
	CHECK(!play::figBox(Fig{}, {}).valid);
	FigModel body;
	for (const char* name : {"bd", "hd"}) {
		FigModel::Part part;
		part.name = name;
		part.parent = std::string(name) == "hd" ? "bd" : "";
		part.hasFig = true;
		body.parts.push_back(part);
	}
	body.parts[0].fig = boxFig(0, 0.3f, 0.4f, 0.5f);  // chest width 0.5
	body.parts[1].fig = boxFig(0, 0.1f, 0.1f, 0.2f);  // head 0.8 m up: top at 1.0
	UnitRig bodyRig;
	bodyRig.parent = {-1, 0};
	bodyRig.bone = {{0, 0, 0}, {0, 0, 0.8f}};
	bodyRig.drawn = bodyRig.drawnFig = {0, 1};
	bodyRig.drawnAtlas = {0, 0};
	play::UnitStats walker;
	CHECK(play::standingClass(body, bodyRig, {}, walker, "unhuma") == 3);  // 1.5 m tall
	walker.headHeight = 1.4f;
	CHECK(play::standingClass(body, bodyRig, {}, walker, "unmotr") == 4);  // 2.1 m
	walker.character = true;
	CHECK(play::standingClass(body, bodyRig, {}, walker, "unhuma") == 3);  // characters at most 1.89 m
	walker.locomotion = 2;
	CHECK(play::standingClass(body, bodyRig, {}, walker, "unmosu") == 0);  // fliers
	play::UnitStats spider;
	spider.raceType = 0x33;
	CHECK(play::standingClass(body, bodyRig, {}, spider, "unmosp") == 5);  // twice as wide: 1.0 m
}

// The level script language and its scheduler (script_parser.gd, vm.gd).
struct ScriptHost : script::Host {
	std::map<int64_t, bool> alive;
	std::map<int64_t, std::pair<float, float>> at;
	std::vector<std::string> log;
	std::vector<std::string> changed;
	int busyRuns = 0;
	script::Value call(const std::string& name, const std::vector<script::Value>& a, bool& known) override {
		using script::Value;
		auto num = [&](size_t k) { return k < a.size() ? script::VM::num(a[k]) : 0.f; };
		if (name == "GetObject") return alive.count(int64_t(num(0))) ? Value::object(int64_t(num(0))) : Value();
		if (name == "IsAlive") return Value::number(!a.empty() && a[0].kind == Value::Obj && alive.count(a[0].obj) && alive.at(a[0].obj) ? 1.f : 0.f);
		if (name == "GetX") return Value::number(!a.empty() && at.count(a[0].obj) ? at[a[0].obj].first : 0.f);
		if (name == "Trace") { log.push_back(script::VM::text(a.empty() ? Value() : a[0])); return Value(); }
		if (name == "Kill") { if (!a.empty()) alive[a[0].obj] = false; return Value(); }
		if (name == "MoveToPoint") { busyRuns = 3; return Value(); }
		known = false;
		return Value();
	}
	bool valid(int64_t o) const override { return alive.count(o) > 0; }
	bool busy(int64_t) const override { return const_cast<ScriptHost*>(this)->busyRuns-- > 0; }
	void varChanged(const std::string& key) override { changed.push_back(key); }
};

// vm.gd QStart / QObj* / QFinish and _check_quest_objectives (z12q1's own
// registration, its object ids changed).
struct QuestHost : ScriptHost {
	std::map<int64_t, float> levers;
	std::vector<std::string> completed;
	script::Value call(const std::string& name, const std::vector<script::Value>& a, bool& known) override {
		using script::Value;
		if (name == "GetY") return Value::number(!a.empty() && at.count(a[0].obj) ? at[a[0].obj].second : 0.f);
		if (name == "GetLeverState") return Value::number(!a.empty() && levers.count(a[0].obj) ? levers[a[0].obj] : 0.f);
		if (name == "QuestComplete") { completed.push_back(script::VM::text(a.size() > 1 ? a[1] : Value())); return Value(); }
		return ScriptHost::call(name, a, known);
	}
};

static void testMergeScript() {
	using script::VM;
	// vm.gd _merge_script: a quest's Watch and gN clash with the zone's and
	// are renamed (gN only as a whole word: gNx stays), its own names stay.
	script::Program zone = script::Program::parse(R"q(GlobalVars ( gN : float )
DeclareScript Watch ( )
Script Watch
(
	if ( 1 )
	then ( Trace( "zone" ) KillScript( ) )
)
WorldScript
(
	gN = 1
	Watch( )
)
)q");
	const char* quest = R"q(GlobalVars ( gN : float, gNx : float, gQ : group )
DeclareScript Watch ( )
DeclareScript Mine ( )
Script Watch
(
	if ( 1 )
	then ( Trace( "quest" ) KillScript( ) )
)
Script Mine
(
	if ( 1 )
	then ( Trace( "mine" ) KillScript( ) )
)
WorldScript
(
	gN = 5
	gNx = 7
	Watch( )
	Mine( )
)
)q";
	CHECK(script::mergeScript(zone, quest, "z1q1", "q:z1q1").empty());
	// SideQuests.all: the zone map is the line after "#res".
	CHECK(play::sideQuestMap("#map\r\nfoo\r\n #RES \r\nZone12 12\r\n") == "zone12" && play::sideQuestMap("#res") == "" && play::sideQuestMap("") == "");
	CHECK(zone.scripts.count("Watch") && zone.scripts.count("Watch_z1q1") && zone.scripts.count("Mine") && !zone.scripts.count("Mine_z1q1"));
	CHECK(zone.globals.count("gN_z1q1") && zone.globals.count("gNx") && zone.globals.count("gQ") && zone.extraWorlds.size() == 1);
	ScriptHost host;
	VM vm(std::move(zone), &host);
	vm.start();
	for (int i = 0; i < 4; ++i)
		vm.tick(0.055f);
	CHECK(VM::num(vm.globals["gN"]) == 1 && VM::num(vm.globals["gN_z1q1"]) == 5 && VM::num(vm.globals["gNx"]) == 7);
	CHECK(std::count(host.log.begin(), host.log.end(), "zone") == 1 && std::count(host.log.begin(), host.log.end(), "quest") == 1
		&& std::count(host.log.begin(), host.log.end(), "mine") == 1);
}

static void testAddMob() {
	using script::VM;
	// vm.gd _add_mob: once per zone, the name compared ignoring case.
	CHECK(script::mobAdded({"Zone7Chest.mob"}, "zone7chest.MOB") && !script::mobAdded({"Zone7Chest.mob"}, "Zone7Altar.mob") && !script::mobAdded({}, "a.mob"));
	// world.gd new_uid: exact float32 ids (steps of 128 above 2^30) that no taken id rounds to.
	CHECK(script::distinctId(1500000000, {}) == 1500000128 && script::distinctId(1500000000, {1500000128}) == 1500000256);
	CHECK(script::distinctId(1500000000, {1500000100}) == 1500000256 && script::distinctId(5, {6}) == 7);
	// The zone's running WorldScript (a side quest's too, mid-Sleep) and two
	// AddMob scripts merged while it runs. Shared globals keep their values
	// (gA 3); a clashing script name gets "_<mob>"; each mob's WorldScript
	// starts once, and the quest thread's body survives the merges.
	script::Program zone = script::Program::parse(R"q(GlobalVars ( gA : float, gArmy : group )
DeclareScript Watch ( )
Script Watch
(
	if ( IsEqual( gA, 9 ) )
	then ( Trace( "zone watch" ) KillScript( ) )
)
WorldScript
(
	gA = 3
	Watch( )
)
)q");
	CHECK(script::mergeScript(zone, "WorldScript\n(\n\tSleep( 6 )\n\tTrace( \"quest late\" )\n)\n", "z7q1", "q:z7q1").empty());
	const char* mob = R"q(GlobalVars ( gA : float, gArmy : group, gNew : float )
DeclareScript Watch ( )
Script Watch
(
	if ( IsEqual( gNew, 1 ) )
	then ( Trace( "mob watch" ) KillScript( ) )
)
WorldScript
(
	Trace( "mob world" )
	gNew = gA
	Watch( )
	gA = 9
)
)q";
	ScriptHost host;
	VM vm(std::move(zone), &host);
	vm.start();
	vm.tick(0.055f);
	CHECK(VM::num(vm.globals["gA"]) == 3 && !vm.globals.count("gNew"));
	CHECK(vm.addWorld(mob, "zone7chest", "m:zone7chest.mob").empty());
	CHECK(vm.globals.count("gNew") && VM::num(vm.globals["gA"]) == 3 && vm.program().scripts.count("Watch_zone7chest"));
	CHECK(vm.addWorld("WorldScript\n(\n\tTrace( \"second\" )\n)\n", "zone7letter", "m:zone7letter.mob").empty());
	CHECK(vm.program().extraWorlds.size() == 3 && vm.program().extraWorlds[1].first == "m:zone7chest.mob");
	for (int i = 0; i < 10; ++i)
		vm.tick(0.055f);
	auto count = [&host](const char* s) { return std::count(host.log.begin(), host.log.end(), s); };
	CHECK(count("mob world") == 1 && count("second") == 1 && count("quest late") == 1);
	CHECK(VM::num(vm.globals["gNew"]) == 3 && VM::num(vm.globals["gA"]) == 9);
	CHECK(count("mob watch") == 0 && count("zone watch") == 1);
	// Merged before start: started with the zone's, not twice.
	script::Program early = script::Program::parse("WorldScript\n(\n\tTrace( \"zone\" )\n)\n");
	ScriptHost host2;
	VM vm2(std::move(early), &host2);
	CHECK(vm2.addWorld("WorldScript\n(\n\tTrace( \"early\" )\n)\n", "e", "m:e.mob").empty());
	vm2.start();
	for (int i = 0; i < 3; ++i)
		vm2.tick(0.055f);
	CHECK(std::count(host2.log.begin(), host2.log.end(), "early") == 1 && std::count(host2.log.begin(), host2.log.end(), "zone") == 1);
}

static void testQuestRecorder() {
	using script::VM;
	const char* text = R"q(GlobalVars ( Heroes : group, AllMonsters : group )
WorldScript
(
	QStart( "Z12q1" )
	AddRectToArea( 1, 70, 183, 88, 207 )
	QObjArea( 1 )
	QObjUse( "GetObject(20)", 1 )
	QObjKillGroup( "AllMonsters" )
	QFinish( )
	QObjArea( 2 )
	AddObject( Heroes, GetObject( 1 ) )
	AddObject( AllMonsters, GetObject( 5 ) )
)
)q";
	QuestHost host;
	host.alive = {{1, true}, {5, true}, {20, true}};
	host.at[1] = {0, 0};
	VM vm(script::Program::parse(text), &host);
	vm.start();
	vm.tick(0.055f);  // WorldScript runs on the first tick, the check after it
	CHECK(vm.quests.size() == 1 && vm.quests[0].id == "z12q1" && vm.quests[0].objs.size() == 3 && vm.quests[0].defined && vm.questRecording.empty());
	CHECK(VM::objectiveCondition(vm.quests[0].objs[0]) == "Any( i, Heroes, IsInArea( 1.000000, GetX(i), GetY(i) ) )");
	CHECK(VM::objectiveCondition(vm.quests[0].objs[1]) == "IsEqual( GetLeverState(GetObject(20)), 1.000000 )");
	vm.tick(0.055f);
	CHECK(vm.questObjectivesMet == 0 && vm.vars.empty());
	// In the area: the first objective, q.z12q1.z12q1.1 = 2 and .2 = 1.
	host.at[1] = {80, 190};
	vm.tick(0.055f);
	CHECK(vm.questObjectivesMet == 1 && vm.vars["q.z12q1.z12q1.1"] == 2 && vm.vars["q.z12q1.z12q1.2"] == 1);
	// In order: the monsters dying first does not skip the lever.
	host.alive[5] = false;
	vm.tick(0.055f);
	CHECK(vm.questObjectivesMet == 1);
	host.levers[20] = 1;
	vm.tick(0.055f);
	CHECK(vm.questObjectivesMet == 2 && vm.vars["q.z12q1.z12q1.2"] == 2 && vm.vars["q.z12q1.z12q1.3"] == 1);
	vm.tick(0.055f);
	CHECK(vm.questObjectivesMet == 3 && vm.vars["q.z12q1.z12q1.3"] == 2 && !vm.vars.count("q.z12q1.z12q1.4") && host.completed.empty());
	// The tick after the last: QuestComplete(0, id) and q.<id>.<id> = 2, once.
	vm.tick(0.055f);
	vm.tick(0.055f);
	CHECK(host.completed.size() == 1 && host.completed[0] == "z12q1" && vm.vars["q.z12q1.z12q1"] == 2 && vm.quests[0].finished);
	// A load restarts the script over the saved record: QStart keeps it and
	// the objectives (already defined) are not added again.
	QuestHost host2;
	host2.alive = {{1, true}, {5, true}, {20, true}};
	VM again(script::Program::parse(text), &host2);
	again.quests = {vm.quests[0]};
	again.quests[0].finished = false;
	again.quests[0].objs[2].done = false;
	again.quests[0].cur = 2;
	again.start();
	again.tick(0.055f);
	CHECK(again.quests.size() == 1 && again.quests[0].objs.size() == 3 && again.quests[0].objs[0].done);
	again.tick(0.055f);
	CHECK(again.questObjectivesMet == 0);
	host2.alive[5] = false;
	again.tick(0.055f);
	again.tick(0.055f);
	CHECK(again.questObjectivesMet == 1 && host2.completed.size() == 1);
}

// AUD-001c8ea: the recording buffer as the original's executed cases (docs/original-parity-quest-commands.md): a fresh
// QStart before QFinish clears it, each QFinish compiles a chain, objectives after a QFinish join the next one, no cap.
static void testQuestReregistration() {
	using script::VM;
	const auto run = [](const char* body) {
		const std::string text = std::string("GlobalVars ( Heroes : group )\nWorldScript\n(\n") + body + "\n)\n";
		static QuestHost host;
		host = QuestHost();
		VM vm(script::Program::parse(text), &host);
		vm.start();
		vm.tick(0.055f);
		return vm.quests;
	};
	// restart_same_quest: the second QStart's objectives replace the abandoned recording (before: appended to it).
	auto q = run("\tQStart( \"m1\" )\n\tQObjKillUnit( \"GetObject(5)\" )\n\tQStart( \"m1\" )\n\tQObjArea( 3 )\n\tQFinish( )");
	CHECK(q.size() == 1 && q[0].objs.size() == 1 && q[0].objs[0].kind == "QObjArea" && q[0].defined);
	// Changing the name also replaces the unfinished recording, never an already compiled chain.
	q = run("\tQStart( \"kept\" )\n\tQObjArea( 1 )\n\tQFinish( )\n\tQStart( \"old\" )\n\tQObjArea( 2 )\n"
		"\tQStart( \"new\" )\n\tQObjArea( 3 )\n\tQFinish( )");
	CHECK(q.size() == 2 && q[0].id == "kept" && q[0].defined && q[1].id == "new" && q[1].defined);
	// second_registration_same_quest: a fresh registration after QFinish compiles its own chain (before: none).
	q = run("\tQStart( \"m2\" )\n\tQObjArea( 1 )\n\tQFinish( )\n\tQStart( \"m2\" )\n\tQObjArea( 2 )\n\tQFinish( )");
	CHECK(q.size() == 2 && q[0].objs.size() == 1 && q[1].objs.size() == 1 && q[1].objs[0].arg != q[0].objs[0].arg && q[1].defined);
	// objectives_after_finish: they join the retained buffer, which the next QFinish compiles (2 objectives).
	q = run("\tQStart( \"m3\" )\n\tQObjArea( 1 )\n\tQFinish( )\n\tQObjArea( 2 )\n\tQFinish( )");
	CHECK(q.size() == 2 && q[0].objs.size() == 1 && q[1].objs.size() == 2 && q[1].objs[0].arg == q[0].objs[0].arg && q[1].objs[1].arg != q[0].objs[0].arg && q[1].id == "m3");
	// seventeen_objectives: the 17th is kept (before: capped at 16).
	std::string many = "\tQStart( \"m4\" )\n";
	for (int i = 1; i <= 17; ++i) many += "\tQObjArea( " + std::to_string(i) + " )\n";
	many += "\tQFinish( )";
	q = run(many.c_str());
	CHECK(q.size() == 1 && q[0].objs.size() == 17 && q[0].objs[16].arg != q[0].objs[15].arg);
	// A repeated identical registration (a reload's script) adds no second chain.
	q = run("\tQStart( \"m5\" )\n\tQObjArea( 1 )\n\tQFinish( )\n\tQStart( \"m5\" )\n\tQObjArea( 1 )\n\tQFinish( )");
	CHECK(q.size() == 1);
}

static void testScript() {
	using script::Program;
	using script::Value;
	using script::VM;
	CHECK(script::nameId("merc1") == 1000059184);
	CHECK(script::nameId("OrcC") == 1000012327);
	CHECK(script::roundEven(2.5f) == 2 && script::roundEven(3.5f) == 4 && script::roundEven(2.51f) == 3 && script::roundEven(-0.5f) == 0);
	CHECK(script::roundEven(0x1p31f) == INT32_MIN && script::roundEven(-0x1p32f) == INT32_MIN);
	CHECK(script::roundEven(2147483520.0f) == 2147483520);
	CHECK(near(script::randomValue(10, 0x80000000u), 5));
	const char* text = R"(// a comment
GlobalVars ( gGuards : group, gBoss : object, gN : float )
DeclareScript Watch ( u : object, n : float )
DeclareScript Count ( )
DeclareScript Once ( )
Script Watch
(
	if ( IsAlive( u ) IsGreater( n, 1 ) )
	then
	(
		Trace( "watch" )
		Kill( u )
	)
)
Script Count ( )
(
	if ( IsLess( gN, 3 ) )
	then ( gN = Add( gN, 1 ) Trace( "count" ) )
	if ( IsEqual( gN, 3 ) )
	then ( Trace( "three" ) KillScript( ) )
)
Script Once
(
	if ( 1 )
	then ( KillScript( ) Sleep( 4 ) Trace( "slept" ) SleepUntil( IsGreater( gN, 2 ) ) Trace( "woke" ) MoveToPoint( gBoss, 1, 2 ) SleepUntilIdle( gBoss ) Trace( "idle" ) )
)
WorldScript
(
	gBoss = GetObject( 7 )
	AddObject( gGuards, GetObject( 5 ) )
	AddObject( gGuards, GetObject( 6 ) )
	AddObject( gGuards, GetObject( 5 ) )
	For( g, gGuards ) ( Watch( g, 2 ) )
	Watch( gBoss, 1 )
	Count( )
	Once( )
	AddRectToArea( 1, 0, 0, 10, 10 )
	AddRoundToArea( 2, 20, 20, 2 )
	GSSetVar( 0, "q.key", 2 )
	GSSetVar( 0, "q.key", 2 )
	Trace( Any( x, gGuards, IsEqual( x, gBoss ) ) )
	Trace( Every( x, gGuards, IsAlive( x ) ) )
	Trace( Div( Random( 0 ), 1 ) )
	Bogus( 1 )
)
)";
	Program p = Program::parse(text);
	CHECK(p.errors.empty());
	CHECK(p.globals.size() == 3 && p.globals["gGuards"] == "group");
	CHECK(p.scripts.size() == 3 && p.scripts["Watch"].params == std::vector<std::string>({"u", "n"}));
	CHECK(p.scripts["Count"].blocks.size() == 2 && p.scripts["Count"].blocks[0].conds.size() == 1);
	CHECK(p.world.size() == 16 && p.world[4].kind == script::Stmt::For && p.world[4].name == "g");
	CHECK(p.world[0].kind == script::Stmt::Set && p.world[0].expr.kind == script::Node::Call);
	Program bad = Program::parse("Script X ( if ( 1 ) then ( = ) ) Garbage");
	CHECK(!bad.errors.empty());

	ScriptHost host;
	host.alive = {{5, true}, {6, true}, {7, true}};
	VM vm(p, &host);
	CHECK(vm.globals["gGuards"].kind == Value::Group && vm.globals["gBoss"].kind == Value::Null);
	vm.start();
	vm.tick(script::Poll);  // WorldScript runs; the spawned triggers are polled at once
	CHECK(vm.globals["gGuards"].group == std::vector<int64_t>({5, 6}));
	CHECK(vm.spawned == 5);  // two guards, the boss, Count, Once
	CHECK(vm.unknownCalls["Bogus"] == 1);
	CHECK(vm.vars["q.key"] == 2 && host.changed == std::vector<std::string>({"q.key"}));
	{
		// A snippet machine on the zone machine's campaign variables.
		VM side(Program::parse("WorldScript\n(\nGSSetVar(0, \"q.side\", Add(GSGetVar(0, \"q.key\"), 1))\n)\n"), &host);
		side.sharedVars = &vm.vars;
		side.start();
		side.tick(script::Poll);
		CHECK(vm.vars["q.side"] == 3);
		CHECK(side.vars.empty());
		CHECK(host.changed.back() == "q.side");
	}
	{
		// 004ba010, 004b41e0 case 0xc5. Generated quest conditions
		// read these same handles even outside the Lua call frame.
		Program areaProgram = Program::parse(R"(
WorldScript
(
	AddRectToArea( 1.5, 1, 2, 3, 4 )
	AddRoundToArea( 2.5, 0, 0, 1 )
	AddRoundToArea( 3.75, 4, 5, 1 )
	DeleteArea( 3.5 )
	GSSetVar( 0, "q.inside", IsInArea(1.75, 3, 4) )
)
)");
		CHECK(areaProgram.errors.empty());
		ScriptHost areaHost;
		VM area(areaProgram, &areaHost);
		area.start();
		area.tick(script::Poll);
		CHECK(area.vars["q.inside"] == 1 && area.areas.size() == 1);
		CHECK(area.inArea(2, 3, 4) && area.inArea(2, 0, 0));
		CHECK(!area.inArea(2, .28f, .96f) && area.inArea(2, .28f, .95f));
		CHECK(!area.inArea(4, 4, 5));
	}
	CHECK(vm.inArea(1, 10, 10) && vm.inArea(1, 0, 5) && !vm.inArea(1, 10.01f, 5));
	CHECK(vm.inArea(2, 21.9f, 20) && !vm.inArea(2, 22, 20) && !vm.inArea(3, 0, 0));
	// Any / Every and the pure builtins, then the triggers polled newest first:
	// Once (sleeps), Count (gN 0 -> 1), the boss's Watch (n 1: false), the guards.
	const std::vector<std::string> first = {"0.0", "1.0", "0.0", "count", "watch", "watch"};
	CHECK(host.log == first);
	CHECK(!host.alive[5] && !host.alive[6] && host.alive[7]);
	// The guards' Watch instances stay (no KillScript) but their units died.
	for (int k = 0; k < 4; ++k)
		vm.tick(script::Poll);
	CHECK(std::count(host.log.begin(), host.log.end(), "count") == 3);
	CHECK(std::count(host.log.begin(), host.log.end(), "three") == 1);
	CHECK(std::count(host.log.begin(), host.log.end(), "watch") == 2);
	// Sleep(4): four more thread runs. Then SleepUntil(gN > 2) holds already.
	CHECK(std::count(host.log.begin(), host.log.end(), "slept") == 1);
	CHECK(std::count(host.log.begin(), host.log.end(), "woke") == 1);
	CHECK(std::count(host.log.begin(), host.log.end(), "idle") == 0);  // the boss walks
	for (int k = 0; k < 2; ++k)
		vm.tick(script::Poll);
	CHECK(std::count(host.log.begin(), host.log.end(), "idle") == 0);  // busy for three runs
	vm.tick(script::Poll);
	CHECK(std::count(host.log.begin(), host.log.end(), "idle") == 1);
	// KillScript disposed Count and (in its first slice) Once: a trigger whose
	// conditions hold starts a new body on every poll otherwise.
	for (int k = 0; k < 10; ++k)
		vm.tick(script::Poll);
	CHECK(std::count(host.log.begin(), host.log.end(), "three") == 1);
	CHECK(std::count(host.log.begin(), host.log.end(), "slept") == 1);
	size_t triggers = 0;
	for (auto& inst : vm.instancesNow())
		triggers += inst->frames.empty() && !inst->killed;
	CHECK(triggers == 3);  // the three Watch instances
	// An event handler and its renamed copy.
	Program ev = Program::parse("DeclareScript OnHit ( u : object ) Script OnHit ( if ( u ) then ( Trace( \"a\" ) ) ) "
		"Script OnHit_q1 ( if ( 1 ) then ( Trace( \"b\" ) KillScript( ) ) ) Script OnHitter ( if ( 1 ) then ( Trace( \"c\" ) ) )");
	ScriptHost h2;
	h2.alive = {{5, true}};
	VM v2(ev, &h2);
	v2.fireEvent("OnHit", {Value::object(5)});
	v2.tick(script::Poll);
	CHECK(h2.log == std::vector<std::string>({"b", "a"}));
}

// Levers (levers.gd LeverSystem, figure.gd morph, mob_reader.gd LEVER_*).
static void testLevers() {
	play::Lever l;
	l.states = 3;
	CHECK(play::leverSetState(l, -1) == 1 && play::leverSetState(l, -1) == 2 && play::leverSetState(l, -1) == 2);  // stops at the last
	l.cycled = true;
	CHECK(play::leverSetState(l, -1) == 0);  // a cycled lever wraps
	CHECK(play::leverSetState(l, 7) == 2 && play::leverSetState(l, -5 + 5) == 0);
	l.state = 1;
	CHECK(near(play::leverTarget(l), 0.5f));
	play::Lever one;
	one.states = 1;
	CHECK(play::leverSetState(one, -1) == 0 && play::leverTarget(one) == 0.0f);
	CHECK(play::leverSwitchTicks(-10, 25) == 25 && play::leverSwitchTicks(4, 25) == 4);
	// The first whole tick shows the start, tick ticks + 1 the target.
	CHECK(near(play::leverMorphT(0, 1, 10, 1), 0) && near(play::leverMorphT(0, 1, 10, 6), 0.5f) && play::leverMorphT(0, 1, 10, 11) == 1.0f);
	// levers.ldb: switch_time and switch_sound by template; defaults without a row or a database.
	Writer gateRow;
	gateRow.bytes(dbField(0, Writer().str("gate01").b)).bytes(dbField(4, Writer().u32(25).b));
	gateRow.bytes(dbField(6, Writer().str("objects\\gate.wav").b));
	Writer rows;
	rows.bytes(dbField(0, gateRow.b));
	Database ldb;
	ldb.parseFile(dbField(0, dbField(0, rows.b)), {{"levers", "SfIFTSSS", "name,place,unknown,scale,switch_time,material,switch_sound,text"}});
	const play::LeverRow g = play::leverRow(&ldb, "GATE01");
	CHECK(near(g.switchTicks, 25) && g.switchSound == "objects\\gate.wav");
	const play::LeverRow none = play::leverRow(&ldb, "chest02");
	CHECK(near(none.switchTicks, 10) && none.switchSound.empty() && play::leverRow(nullptr, "gate01").switchSound.empty());
	CHECK(play::leverMorphT(1, 0, 0, 0) == 0.0f && play::leverMorphT(0, 1, 10, 0) < 0.0f);  // before it, slightly away
	// The use lock: [1, 0, 0] anyone, [0, 0, 0] never by hand, [8, N, 0] the
	// quest item with script id N, [5, 0, 22] a Use value of 22 (rounded to even).
	CHECK(play::leverUsable(l) && play::leverScienceOk({1, 0, 0}, -3, {}));
	// GH-365: GCage on River and Islands (zone7.mob). Only cagekey00 enables a plain click.
	const std::vector<int32_t> cage{8, 48, 0};
	CHECK(play::leverKeyFits(cage, {35, 48}) && play::leverScienceOk(cage, -3, {35, 48}));
	CHECK(!play::leverKeyFits(cage, {35}) && !play::leverScienceOk(cage, 99, {35}));
	CHECK(!play::leverKeyFits({8, 0, 0}, {0}) && !play::leverKeyFits({1, 48, 0}, {48}));
	CHECK(!play::leverKeyFits({8, 48}, {48}) && play::leverScienceOk({9, 48, 70}, 70, {}));
	// The use approach: the navigable point within reach + 3 m; arrived there, or within reach + 0.2 m.
	CHECK(near(play::useApproachSearch(1.22f), 4.22f) && play::useApproachArrived(4.2f, 1.22f, true) && !play::useApproachArrived(4.3f, 1.22f, true));
	CHECK(play::useApproachArrived(1.4f, 1.22f, false) && !play::useApproachArrived(1.5f, 1.22f, false));
	play::Lever gate;
	gate.science = {0, 0, 0};
	CHECK(!play::leverUsable(gate) && !play::leverScienceOk({0, 0, 0}, 50, {}));
	gate.science = {1, 0, 0};
	gate.enabled = false;
	CHECK(!play::leverUsable(gate));
	CHECK(!play::leverScienceOk({8, 31, 0}, 50, {}) && !play::leverScienceOk({8, 31, 0}, 50, {30}) && play::leverScienceOk({8, 31, 0}, 0, {30, 31}));
	// SetScience: zone11's DriadCaveDoor1 (0, 0, 1, 0, 0, 0) opens to any Use;
	// all zero locks it to scripts; flags 1|8 with an id and a value.
	const double unlock[4] = {1, 0, 0, 0}, scriptsOnly[4] = {0, 0, 0, 0}, keyed[4] = {1, 0, 0, 2.5};
	CHECK((play::scriptScience(0, 0, unlock) == std::vector<int32_t>{1, 0, 0}) && play::leverScienceOk(play::scriptScience(0, 0, unlock), 0, {}));
	CHECK((play::scriptScience(0, 0, scriptsOnly) == std::vector<int32_t>{0, 0, 0}) && !play::leverScienceOk(play::scriptScience(0, 0, scriptsOnly), 99, {}));
	CHECK((play::scriptScience(31.9, 40.7, keyed) == std::vector<int32_t>{9, 31, 40}) && play::leverScienceOk(play::scriptScience(31.9, 40.7, keyed), 0, {31}));
	CHECK(!play::leverScienceOk(play::scriptScience(31.9, 40.7, keyed), 39, {}) && play::leverScienceOk(play::scriptScience(31.9, 40.7, keyed), 40, {}));
	CHECK(play::leverScienceOk({5, 0, 22}, 22, {}) && !play::leverScienceOk({5, 0, 22}, 21.4f, {}) && play::leverScienceOk({5, 0, 22}, 21.5f, {}));
	CHECK(play::leverScienceOk({5, 0, 22}, 22.5f, {}) && !play::leverScienceOk({5, 0, 21}, 20.5f, {}) && play::leverScienceOk({5, 0, 0}, -7, {}));  // ties to even; lock 0: anyone
	CHECK(!play::leverScienceOk({5, 0, 22}, -30, {}));  // signed: a negative Use value opens nothing
	CHECK(play::leverScienceOk({}, 0, {}));
	CHECK(anim::adbCode("science", 0, 0) == (0x40000u | 21u * 0x400000u));  // the use clip: AC_SPECIAL, USE_MOD 21

	// The .mob record.
	Writer leverRec;
	leverRec.bytes(record(0xB006, Writer().str("Gate").u8(0).b).b);  // OBJTEMPLATE
	leverRec.bytes(record(0xB002, Writer().u32(77).b).b);            // NID
	leverRec.bytes(record(0xBBAC0002, Writer().u8(1).b).b);
	leverRec.bytes(record(0xBBAC0003, Writer().u8(3).b).b);
	leverRec.bytes(record(0xBBAC0004, Writer().u8(1).b).b);
	leverRec.bytes(record(0xBBAC0007, Writer().u8(1).b).b);
	leverRec.bytes(record(0xBBAC0006, Writer().u32(5).u32(0).u32(22).b).b);
	Writer file;
	file.bytes(record(0xB000, record(0xBBAC0000, leverRec.b).b).b);
	Mob m = Mob::load(file.b);
	CHECK(m.objects.size() == 1);
	if (m.objects.size() == 1) {
		const MobObject& o = m.objects[0];
		CHECK(o.kind == "LEVER" && o.nid == 77 && o.templ == "gate" && o.leverState == 1 && o.leverStates == 3 && o.leverCycled && o.leverDoor);
		CHECK(o.leverScience == std::vector<int32_t>({5, 0, 22}));
	}
	CHECK(MobObject().leverStates == 2 && MobObject().leverScience.empty());

	// The figure at t is the lerp of t = 0 and 1, exact along the morph axis.
	FigModel model;
	model.parts.resize(2);
	model.parts[0].name = "base";
	model.parts[0].hasFig = true;
	model.parts[0].fig = fig::parse(makeFig8(0));
	model.parts[0].bone.assign(24, 0);
	model.parts[1].name = "bar";
	model.parts[1].parent = "base";
	model.parts[1].hasFig = true;
	model.parts[1].fig = fig::parse(makeFig8(3));
	model.parts[1].bone.resize(24);
	for (int v = 0; v < 8; ++v) {
		model.parts[0].bone[v * 3 + 2] = 0.5f;
		model.parts[1].bone[v * 3 + 0] = float(v);  // the bar's offset moves with every axis
		model.parts[1].bone[v * 3 + 2] = float(v % 2) * 2.0f;
	}
	const Vec3 c{0.25f, 0.5f, 0.75f};
	std::vector<LeverPart> lever = leverFigure(model, {}, c);
	CHECK(lever.size() == 2);
	std::vector<LeverPart> onlyBar = leverFigure(model, {"bar"}, c);
	CHECK(onlyBar.size() == 1 && onlyBar[0].part == "bar" && onlyBar[0].material == 7);
	bool exact = lever.size() == 2;
	for (size_t k = 0; exact && k < 2; ++k) {
		const float t = 0.6f;
		const FigMesh at = leverMeshAt(lever[k], t);
		const Vec3 cc{t, c.y, c.z};
		const FigMesh ref = fig::build(model.parts[k].fig, cc);
		Vec3 off = fig::bonePos(model.parts[k].bone, cc);
		if (k == 1) {
			const Vec3 b = fig::bonePos(model.parts[0].bone, cc);
			off = {off.x + b.x, off.y + b.y, off.z + b.z};
		}
		exact = at.positions.size() == ref.positions.size();
		for (size_t i = 0; exact && i < ref.positions.size(); ++i)
			exact = near(at.positions[i].x, ref.positions[i].x + off.x) && near(at.positions[i].y, ref.positions[i].y + off.y)
				&& near(at.positions[i].z, ref.positions[i].z + off.z) && near(at.normals[i].z, ref.normals[i].z);
	}
	CHECK(exact);
}

// The level script's item and quest builtins (vm.gd _quest_item_name,
// Session._quest_item_key, _quest_complete, Items.from_spec).
static void testScriptItems() {
	auto table = [](const std::vector<Bytes>& rows) {
		Writer body;
		for (const Bytes& r : rows) body.bytes(dbField(0, r));
		return dbField(0, body.b);
	};
	auto row = [](std::initializer_list<std::pair<int, Bytes>> fields) {
		Writer w;
		for (const auto& [id, b] : fields) w.bytes(dbField(uint8_t(id), b));
		return w.b;
	};
	auto str = [](const char* t) { return Writer().str(t).b; };
	Writer items;
	items.bytes(table({})).bytes(table({row({{0, str("Knife")}})})).bytes(table({})).bytes(table({}))
		.bytes(table({row({{0, str("Witch Key")}, {21, Writer().u32(31).b}}), row({{0, str("Map")}, {21, Writer().u32(7).b}})}))
		.bytes(table({}));
	Writer quests;
	quests.bytes(table({row({{0, str("q.gz1.q1")}, {1, Writer().f32(230.0f).b}}), row({{0, str("q.gz1.q2")}})}));
	auto res = ResArchive::fromBytes(makeRes({{"items.idb", dbField(0, items.b)}, {"quests.qdb", dbField(0, quests.b)}}));
	CHECK(res != nullptr);
	if (!res) return;
	const Database db = Database::load(*res);
	CHECK(play::questItemByScriptId(db, 31) == "witch key" && play::questItemByScriptId(db, 7) == "map");
	CHECK(play::questItemByScriptId(db, 8) == "8");  // no row: the number as text
	CHECK(play::questItemKey(db, " Witch Key") == "witch key" && play::questItemKey(db, "MAP") == "map");
	CHECK(play::questItemKey(db, "Unknown Thing ") == "unknown thing");
	CHECK(play::itemKind(db, "witch key") == "quest" && play::itemKind(db, "knife") == "weapon");
	CHECK(near(play::questExperience(db, "Q.GZ1.Q1"), 230.0f) && play::questExperience(db, "q.gz1.q2") == 0.0f);
	CHECK(play::questExperience(db, "q.none") == 0.0f);
	// AUD-f7f149f: a record with no experience is still a quest; an unknown id is not.
	CHECK(play::questKnown(db, "Q.GZ1.Q1") && play::questKnown(db, "q.gz1.q2") && !play::questKnown(db, "q.none"));
	// GiveItem specs: "name[n]" a count, "base[mods]" an enchanted id.
	CHECK(play::parseStack("Potion[3]").id == "potion" && play::parseStack("Potion[3]").count == 3);
	CHECK(play::parseStack(" Map ").id == "map" && play::parseStack("Map").count == 1);
	CHECK(play::parseStack("Sword[fire 2]").id == "sword|fire2");
}

// The quest journal (journal_panel.gd _parse / quest_entries, game_hud.gd _quest_note).
static void testJournal() {
	const play::QuestDoc d = play::parseQuestDoc(" The Witch \n Find the  witch.\nShe lives east.\n#subobj 1\nTalk to her\nAt the hut.\n\n#subobj  2 \nBring the key\n");
	CHECK(d.title == "The Witch" && d.text == "Find the  witch. She lives east.");
	CHECK(d.objectives.size() == 2 && d.objectives.at(1).title == "Talk to her" && d.objectives.at(1).text == "At the hut.");
	CHECK(d.objectives.at(2).title == "Bring the key" && d.objectives.at(2).text.empty());
	CHECK(play::parseQuestDoc("").title.empty() && play::parseQuestDoc("").objectives.empty());

	const play::QuestVar q = play::questVar("q.gz1g.q0g");
	CHECK(q.valid && q.zone == "gz1g" && q.quest == "q0g" && q.objective == -1);
	const play::QuestVar o = play::questVar("q.gz1g.q0g.3");
	CHECK(o.valid && o.quest == "q0g" && o.objective == 3);
	CHECK(!play::questVar("q.gz1g").valid && !play::questVar("q.a.b.c.d").valid && !play::questVar("apartyn1").valid);
	CHECK(!play::questVar("q.a.b.x").valid);

	const play::JournalEntries e = play::journalEntries({{"q.gz1g.q0g", 1}, {"q.gz1g.q0g.1", 2}, {"q.gz1g.q0g.2", 1},
		{"q.gz2g.q6g", 2}, {"q.gz3g.q1g", 0}, {"q.gz3g.q2g", 3}, {"other", 5}});
	// AUD-0e223df: a failed quest (3) is its own group, not completed (the original's DrawQuestList marks 2 and 3 apart).
	CHECK((e.active == std::vector<std::string>{"q0g"}) && (e.done == std::vector<std::string>{"q6g"}) && (e.failed == std::vector<std::string>{"q2g"}));
	CHECK(play::objectiveMark(0) == play::ObjectiveMark::Hidden && play::objectiveMark(1) == play::ObjectiveMark::Open);
	CHECK(play::objectiveMark(2) == play::ObjectiveMark::Completed && play::objectiveMark(3) == play::ObjectiveMark::Failed);
	CHECK(e.objectives.size() == 1 && e.objectives.at("q0g").at(1) == 2.0f && e.objectives.at("q0g").at(2) == 1.0f);

	CHECK(play::questNoteLabel(q, 1, 0) == "string combat_get_quest" && play::questNoteLabel(q, 2, 0) == "string combat_complete_quest");
	CHECK(play::questNoteLabel(q, 3, 0) == "string combat_failed_quest" && play::questNoteLabel(q, 0, 0) == "string combat_get_quest");
	CHECK(play::questNoteLabel(o, 2, 1) == "string combat_complete_subobj" && play::questNoteLabel(o, 1, 0).empty());  // not yet given
	CHECK(play::questNoteLabel(play::questVar("x"), 1, 1).empty());
	// AUD-3389430: in co-op/LMP the parent quest is not checked (before: the note was dropped there too).
	CHECK(play::questNoteLabel(o, 1, 0, true) == "string combat_get_subobj" && play::questNoteLabel(o, 1, 0, false).empty());
	CHECK(play::questNoteColor(o) == 0xffb331u && play::questNoteColor(q) == 0xeee331u);
	// Journal scrolling: 50 lines, 20 visible; the last page stays full.
	CHECK(play::journalScroll(-3, 50, 20) == 0 && play::journalScroll(12, 50, 20) == 12 && play::journalScroll(99, 50, 20) == 30);
	CHECK(play::journalScroll(5, 10, 20) == 0 && play::journalScroll(5, 10, 0) == 5);
	const play::ScrollThumb top = play::scrollThumb(0, 50, 20, 400, 24), end = play::scrollThumb(30, 50, 20, 400, 24);
	CHECK(top.top == 0 && top.height == 160 && end.top == 240 && end.height == 160);
	CHECK(play::scrollThumb(15, 50, 20, 400, 24).top == 120 && play::scrollThumb(0, 10, 20, 400, 24).height == 0);
	CHECK(play::scrollThumb(0, 1000, 20, 400, 24).height == 24 && play::scrollThumb(980, 1000, 20, 400, 24).top == 376);
	// AUD-226d081: a press on the track pages (19 lines), on the thumb nothing; a dragged thumb picks the first line.
	CHECK(play::scrollTrackPress(390, 0, 50, 20, 400, 24) == 19 && play::scrollTrackPress(390, 19, 50, 20, 400, 24) == 30);
	CHECK(play::scrollTrackPress(10, 30, 50, 20, 400, 24) == 11 && play::scrollTrackPress(10, 11, 50, 20, 400, 24) == 0);
	CHECK(play::scrollTrackPress(100, 0, 50, 20, 400, 24) == 0 && play::scrollTrackPress(300, 0, 10, 20, 400, 24) == 0);
	CHECK(play::scrollFirstAt(0, 50, 20, 400, 24) == 0 && play::scrollFirstAt(120, 50, 20, 400, 24) == 15);
	CHECK(play::scrollFirstAt(240, 50, 20, 400, 24) == 30 && play::scrollFirstAt(900, 50, 20, 400, 24) == 30 && play::scrollFirstAt(-5, 50, 20, 400, 24) == 0);
	CHECK(play::scrollFirstAt(100, 10, 20, 400, 24) == 0);
	// The quest sound: a completed quest 3, a failed change 1, else the value.
	CHECK(play::questSoundPriority(q, 2) == 3 && play::questSoundPriority(o, 2) == 2 && play::questSoundPriority(q, 3) == 1);
	CHECK(play::questSoundPriority(o, 1) == 1 && play::questSoundPriority(q, 0) == 0);
	CHECK(play::questSound(1) == "buttons\\quest.wav" && play::questSound(2) == "buttons\\subcomplete.wav");
	CHECK(play::questSound(3) == "buttons\\complete.wav" && play::questSound(0).empty() && play::questSound(9) == "buttons\\complete.wav");
}

// The day cycle (sky.gd light_dir_ei, lights.gd, gfx.gd fog_start / sun_day, campaign_map.gd).
static void testZoneTravel() {
	// CampaignMap.zone and Session.leave_zone's cases (zone 4's Hadagan camp
	// leaves to the village bz4g; zone20 to "EndofGame").
	const std::string mapTxt = "#zone gz4g Gipat game\n#res\nzone4\n#exit 1\nbz4g 2\n#deploy\n10 20 30 40\n"
		"#zone BZ4G Gipat brief\n#res\nbz4g bz4g-alt\n#exit 1\ngz4g 1\n#deploy\n100 50 120 70\n"
		"#zone gz4g_gz10g Gipat edge\n#res\nnone\n#zone gz6g Gipat game\n#res\nzone6\n#zone gz99g Gipat game\n";
	const daylight::Zone village = daylight::zoneById(mapTxt, "Bz4G");
	CHECK(village.found && village.id == "bz4g" && village.type == "brief" && village.mpr == "bz4g" && village.mob == "bz4g-alt");
	CHECK(daylight::zoneById(mapTxt, "gz4g").mob == "zone4" && daylight::zoneOfMap(mapTxt, "zone4").mob == "zone4");
	CHECK(!daylight::zoneById(mapTxt, "gz5g").found);
	CHECK(daylight::travelKind(village, "bz4g") == daylight::Travel::Direct);
	CHECK(daylight::travelKind(daylight::zoneById(mapTxt, "gz4g_gz10g"), "gz4g_gz10g") == daylight::Travel::WorldMap);
	CHECK(daylight::travelKind(daylight::zoneById(mapTxt, "EndofGame"), "EndofGame") == daylight::Travel::Ending);
	CHECK(daylight::travelKind(daylight::zoneById(mapTxt, "gz5g"), "gz5g") == daylight::Travel::Unknown);
	CHECK(daylight::travelKind(daylight::zoneById(mapTxt, "gz99g"), "gz99g") == daylight::Travel::Unknown);  // no #res
	// LeaveToZone(0, "bz4g", 0): exit index 0 is entrance 1, its #deploy centre.
	const Vec2 d = daylight::deployCentre(village, 0 + 1, 256, 256);
	CHECK(near(d.x, 110.0f) && near(d.y, 60.0f));
	const daylight::Zone z6 = daylight::zoneById(mapTxt, "gz6g");
	CHECK(daylight::zoneMap(z6, 0.0f) == "zone6" && daylight::zoneMap(z6, 1.0f) == "zone6_2" && daylight::zoneMap(village, 1.0f) == "bz4g");
}

static void testDaylight() {
	const daylight::Lights l = daylight::parseLights("[sunlight]\r\ntime00 = 63, 93, 157\ntime01=255,255,255\n time23 = 0 , 0 , 255 \nbogus = 1,2,3\ntime24 = 9,9,9\n\n[Ambient]\ntime12 = 128, 0, 0\n");
	const daylight::Rgb s0 = l.sample("sunlight", 0.0f);
	CHECK(near(s0.r, 63 / 255.0f) && near(s0.g, 93 / 255.0f) && near(s0.b, 157 / 255.0f));
	const daylight::Rgb half = l.sample("sunlight", 0.5f);
	CHECK(near(half.r, (63 + 255) / 510.0f) && near(half.b, (157 + 255) / 510.0f));
	const daylight::Rgb wrap = l.sample("sunlight", 23.5f);  // 23 -> 0
	CHECK(near(wrap.r, 31.5f / 255.0f) && near(wrap.b, (255 + 157) / 510.0f));
	CHECK(near(l.sample("sunlight", 24.0f).r, s0.r) && near(l.sample("sunlight", -1.0f).b, 1.0f));
	CHECK(near(l.sample("sunlight", 5.0f).g, 1.0f));               // unset keys are white
	CHECK(near(l.sample("ambient", 12.0f).r, 128 / 255.0f) && near(l.sample("ambient", 12.0f).g, 0.0f));  // section names lowercased
	CHECK(near(l.sample("sky", 3.0f).r, 1.0f));                     // no section: white
	{
		// unit.gd:533: the dragon of a village stands on its listening pose. cidle hung it 8 to 13 m up, out of the view.
		std::vector<anim::AdbClip> specials(4);
		specials[0].name = "cidle"; specials[0].code = anim::AC_IDLE;
		specials[1].name = "uspeak"; specials[1].code = 0x40000u | anim::MOD_1;
		specials[2].name = "unone"; specials[2].code = 0x40000u | 2u * anim::MOD_1;
		specials[3].name = "ubriefing02"; specials[3].code = 0x40000u | 2u * anim::MOD_1;
		const auto has = [](const std::string& n) { return n != "unone"; };
		CHECK(anim::adbSpecial(specials, 2, has) == "ubriefing02");
		CHECK(anim::adbSpecial(specials, 1, has) == "uspeak");
		CHECK(anim::adbSpecial(specials, 7, has).empty());
		CHECK(anim::usesVillageIdle("brief", "UNMODG") && !anim::usesVillageIdle("game", "unmodg") && !anim::usesVillageIdle("brief", "unhuma"));
	}
	CHECK(daylight::lightsFile("Gipat", false) == "config/lightsgipat.ini" && daylight::lightsFile("Ingos", true) == "config/lightscaveingos.ini");
	// LiA's second Gipat: Godot's capitalize() turns this into "Gipat 2" and finds no table, which leaves its 19 maps unlit. Unreal keeps the name whole.
	CHECK(daylight::lightsFile("gipat2", false) == "config/lightsgipat2.ini" && daylight::lightsFile("gipat2", true) == "config/lightscavegipat2.ini");

	const std::string mapTxt = "## #zone zone_name allod_name type\n#zone gz1g Gipat game // the first\n#res\nzone1 zone1\n#sky\nnormal\n"
		"#zone gz7k Ingos game\n#cage\n#res\nZone7 zone7b\n#sky\ncave // a cave\n#zone gz9h\n#res\nzone9\n";
	const daylight::Zone z1 = daylight::zoneOfMap(mapTxt, "zone1");
	CHECK(z1.found && z1.id == "gz1g" && z1.allod == "Gipat" && z1.sky == "normal" && z1.mpr == "zone1");
	const daylight::Zone z7 = daylight::zoneOfMap(mapTxt, "ZONE7");
	CHECK(z7.found && z7.allod == "Ingos" && z7.sky == "cave" && z7.cage && !z1.cage);
	CHECK(daylight::zoneOfMap(mapTxt, "zone9").allod == "Suslanger");  // no allod: by the id's letter
	CHECK(!daylight::zoneOfMap(mapTxt, "zone2").found && daylight::zoneOfMap(mapTxt, "zone2").allod == "Gipat");
	// A map without its own .mob plays its zone record's objects; one with a .mob keeps it.
	const auto none = [](const std::string&) { return false; };
	const auto all = [](const std::string&) { return true; };
	CHECK(daylight::mobOfMap(mapTxt, "Zone7", none) == "zone7b" && daylight::mobOfMap(mapTxt, "Zone7", all) == "Zone7");
	CHECK(daylight::mobOfMap(mapTxt, "zone9", none) == "zone9" && daylight::mobOfMap(mapTxt, "zone2", none) == "zone2");
	CHECK(daylight::allodOf("gz11k") == "Ingos" && daylight::allodOf("gz15h_2") == "Suslanger" && daylight::allodOf("gz1g") == "Gipat");

	const Vec3 noon = daylight::sunDirection(12.0f, false);  // elevation 60, azimuth pi
	CHECK(near(noon.x, -0.5f, 1e-4f) && near(noon.y, 0.0f, 1e-4f) && near(noon.z, -0.8660254f, 1e-4f));
	const Vec3 six = daylight::sunDirection(6.0f, false);  // elevation 37.5, azimuth pi / 2
	CHECK(near(six.x, 0.0f, 1e-4f) && near(six.y, std::cos(37.5f * 3.14159265f / 180.0f), 1e-4f));
	CHECK(near(daylight::sunDirection(0.0f, false).z, -std::sin(75.0f * 3.14159265f / 180.0f), 1e-4f));  // the moon at midnight
	CHECK(near(daylight::sunDirection(22.0f, false).z, -std::sin(52.5f * 3.14159265f / 180.0f), 1e-4f));
	CHECK(near(daylight::sunDirection(4.0f, false).z, daylight::sunDirection(3.9999f, false).z, 1e-3f));  // continuous at 4 h
	const Vec3 cave = daylight::sunDirection(12.0f, true);
	CHECK(cave.x == 0.5f && cave.y == 0.5f && near(cave.z, -0.70710677f));

	CHECK(daylight::fogStart(12, false) == 90 && daylight::fogStart(23, false) == 50 && daylight::fogStart(1, false) == 50);
	CHECK(near(daylight::fogStart(20, false), 70) && near(daylight::fogStart(4, false), 70) && daylight::fogStart(0, true) == 90);
	CHECK(daylight::sunDay({1, 1, 1}) == 1.0f && daylight::sunDay({63 / 255.0f, 93 / 255.0f, 157 / 255.0f}) == 0.0f);
	CHECK(near(daylight::sunDay({0.64f, 0.64f, 0.64f}), 0.5f, 1e-3f));
}

// The sky dome (sky.gd: the nask0sky.fig rings, the u mapping, the specular).
static void testSkyDome() {
	using namespace daylight;
	const sky::Dome d = sky::dome(4);
	const size_t columns = 6 * 5;
	CHECK(d.vertices.size() == columns * (sky::Rings + 2));  // 7 rings, the skirt ring, the zenith
	CHECK(d.indices.size() % 3 == 0 && d.indices.size() == size_t(6 * 4) * (6 + 1) * 6 + size_t(6 * 4) * 3);
	bool inRange = true;
	for (uint32_t i : d.indices) inRange &= i < d.vertices.size();
	CHECK(inRange);
	// Ring 2's first column: azimuth 0, radius 37.605, height 13.914 - 16.
	const sky::DomeVertex& v = d.vertices[2 * columns];
	CHECK(near(v.pos.x, 37.605f) && near(v.pos.y, 0.0f) && near(v.pos.z, 13.914f - 16.0f));
	CHECK(near(v.uv.x, 0.996f) && near(v.uv.y, 0.3336f) && near(v.fog, 0.5521f));
	CHECK(near(v.normal.z, -0.3048f) && v.normal.x < 0.0f && near(v.normal.x * v.normal.x + v.normal.z * v.normal.z, 1.0f, 1e-4f));
	// A sector's last column: 60 degrees, u 0.004; the next sector starts again at 0.996.
	const sky::DomeVertex& e = d.vertices[2 * columns + 4];
	CHECK(near(e.uv.x, 0.004f) && near(e.pos.y, 37.605f * std::sin(3.14159265f / 3.0f), 1e-3f));
	CHECK(near(d.vertices[2 * columns + 5].uv.x, 0.996f) && near(d.vertices[2 * columns + 5].pos.y, e.pos.y, 1e-3f));
	// Ring 0 shows the clear colour (fog 0); the skirt and the zenith too.
	CHECK(d.vertices[0].fog == 0.0f && d.vertices[7 * columns].fog == 0.0f && d.vertices[7 * columns].pos.z == -48.0f);
	CHECK(d.vertices[8 * columns].fog == 0.0f && d.vertices[8 * columns].pos.x == 0.0f && d.vertices[8 * columns].pos.z > 38.617f - 16.0f);
	// A noon light (travelling down and west) lights the inward normals facing it.
	const Vec3 noon = sunDirection(12.0f, false);
	const float lit = sky::specular(d.vertices[3 * columns].normal, noon);  // azimuth 0: faces -x, as the light travels
	const float k = (0.5f * std::sqrt(1.0f - 0.4721f * 0.4721f) + 0.8660254f * 0.4721f);
	CHECK(near(lit, k * k * 150.0f / 255.0f, 1e-4f));
	CHECK(sky::specular({0, 0, 1}, {0, 0, -1}) == 0.0f && near(sky::specular({0, 0, -1}, {0, 0, -1}), 150.0f / 255.0f));
	CHECK(near(sky::SpinPerSecond, 0.0060606f, 1e-6f));
}

// Fire and smoke emitters (fx_types.gd 0x2001 / 0x2003 / 0x2004, fx_emitter.gd update_sim).
static void testFx() {
	fx::Emitter e;
	CHECK(!fx::create(e, 0x2005, 7) && fx::create(e, 0x2001, 7));
	CHECK(e.cc == 88 && e.d0 == 6 && e.ec == 32 && e.dc == 15 && e.e4 == 1 && near(e.s, 0.8f) && e.texture == "tendrismoke");
	fx::scale(e, 2.0f);  // a torch of strength 2
	CHECK(near(e.s, 1.6f) && near(e.vmax.x, 0.4f) && near(e.a110, 0.6f) && near(e.k128, 2.0f) && near(e.d4, 2000.0f));
	const Vec3 at{10, 20, 3};
	CHECK(fx::update(e, at));
	CHECK(e.parts.size() >= 1 && e.parts.size() <= 6);  // six tries at 88 %, at least one
	bool spawnOk = true;
	for (const fx::Particle& p : e.parts) {
		const bool half = near(p.size, 0.8f), full = near(p.size, 1.6f);
		const float k = half ? 0.48f : 0.0f;  // a small one spreads wider
		spawnOk &= (half || full) && p.frame == 0 && p.life == 32 && p.color == fx::White && near(p.aux.z, 0.6f);
		spawnOk &= std::fabs(p.pos.x - 10.0f) <= (0.4f + k) * 0.5f + 1e-4f && p.pos.z >= 3.0f && p.pos.z <= 3.6f;
		spawnOk &= p.prevPos.x == p.pos.x && p.prevSize == p.size;
	}
	CHECK(spawnOk);
	// Fire frames: 0 .. 7 shrink by 0.85 and rise; the first two also drift.
	fx::Particle p0 = e.parts[0];
	CHECK(fx::update(e, at));
	const fx::Particle& p1 = e.parts[0];
	CHECK(p1.frame == 1 && near(p1.size, p0.size * 0.85f) && near(p1.pos.z, p0.pos.z + 0.6f) && near(p1.pos.x, p0.pos.x + p0.vel.x));
	CHECK(p1.prevPos.z == p0.pos.z && p1.prevFrame == 0);
	// Long run: the population settles; every particle dies by frame 15 or life 32.
	size_t most = 0;
	bool framesOk = true;
	for (int t = 0; t < 200; ++t) {
		framesOk &= fx::update(e, at);
		most = std::max(most, e.parts.size());
		for (const fx::Particle& p : e.parts) framesOk &= p.frame < 15 && (p.dead || p.life > 0);  // a dying one keeps its last state, not its life
	}
	CHECK(framesOk && most > 30 && most < 200);
	// 0x2003 (fire) stops at frame 8; 0x2004 (smoke) starts at frame 8.
	fx::Emitter fire, smoke;
	fx::create(fire, 0x2003, 3);
	fx::create(smoke, 0x2004, 3);
	bool fireOk = true;
	for (int t = 0; t < 60; ++t) {
		fx::update(fire, at);
		for (const fx::Particle& p : fire.parts) fireOk &= p.dead || p.frame <= 7;
	}
	fx::update(smoke, at);
	CHECK(fireOk && !smoke.parts.empty() && smoke.parts[0].frame == 8);
	// A stopped emitter ends once its particles are gone.
	fx::stop(e);
	int ticks = 0;
	while (fx::update(e, at) && ticks < 500) ++ticks;
	CHECK(ticks < 200 && e.parts.empty());

	const std::array<float, 4> r0 = fx::atlasRect(0), r6 = fx::atlasRect(6);
	CHECK(near(r0[0], 0.001953125f) && near(r0[1], 0.751953125f) && near(r0[2], 0.248046875f) && near(r0[3], 0.998046875f));
	CHECK(near(r6[0], 0.501953125f) && near(r6[1], 0.501953125f) && near(r6[3], 0.748046875f));
	fx::Particle q;
	q.prevPos = {0, 0, 0};
	q.pos = {2, 4, 6};
	q.prevSize = 1;
	q.size = -3;
	q.prevColor = 0x00ff0000u;
	q.color = 0xff0000ffu;
	q.prevFrame = 17;
	q.frame = 3;
	const fx::Sprite sp = fx::sprite(q, 0.5f);
	CHECK(near(sp.centre.x, 1) && near(sp.centre.z, 3) && near(sp.halfExtent, 1.0f * fx::SizeK) && sp.frame == 1);
	CHECK(near(sp.r, 0.5f) && near(sp.b, 0.5f) && near(sp.a, 0.5f) && sp.g == 0.0f);
}

static void testPools() {
	// A fresh pool is the blood mark of the same draws: r growing to 3 r.
	const marks::PrintRow row{0.8f, 300, 60};
	marks::PoolRecord rec = marks::poolRecord(row, 5.0f, 6.0f, 0.4f, (1 << 16) | 3, 7000u, 6u);
	CHECK(marks::validPool(rec) && rec.turn == 2 && near(rec.angle, float(7000 % 6283) * 0.001f));
	marks::Mark live = marks::blood(row, 5.0f, 6.0f, 0.4f, 1.2f, (1 << 16) | 3, false, 7000u, 6u);
	marks::Mark fresh = marks::restorePool(rec);
	CHECK(near(fresh.a, live.a) && near(fresh.grow, live.grow, 1e-6f) && fresh.growLeft == live.growLeft);
	CHECK(near(fresh.angle, live.angle) && near(fresh.spin, live.spin, 1e-9f) && fresh.turn == live.turn && fresh.blood == 1);
	// A saved pool comes back as the live one at its age: mid growth and grown.
	for (int age : {20, 100}) {
		marks::Mark aged = live;
		for (int i = 0; i < age; ++i) marks::update(aged);
		rec.age = age;
		marks::Mark back = marks::restorePool(rec);
		CHECK(back.life == aged.life && near(back.a, aged.a, 1e-4f) && near(back.angle, aged.angle, 1e-4f));
		CHECK(near(back.grow, aged.grow, 1e-6f) && near(marks::opacity(back), marks::opacity(aged)));
		marks::update(back);
		marks::update(aged);
		CHECK(near(back.a, aged.a, 1e-4f));
	}
	CHECK(near(marks::restorePool(rec).a, 1.2f, 1e-4f));
	// valid_pool rejects what a damaged save could hold.
	marks::PoolRecord bad = rec;
	bad.age = bad.life;
	CHECK(!marks::validPool(bad));
	bad = rec;
	bad.code = (1 << 16) | 1;  // a splatter cell
	CHECK(!marks::validPool(bad));
	bad = rec;
	bad.r = NAN;
	CHECK(!marks::validPool(bad));
	bad = rec;
	bad.alpha = 1.5f;
	CHECK(!marks::validPool(bad));

	CHECK(marks::validPoolSite(rec, 10, 10));
	CHECK(!marks::validPoolSite(rec, 5, 10));  // map's exclusive upper edge
	bad = rec;
	bad.angle = 1e30f;
	CHECK(!marks::validPoolSite(bad, 10, 10));

	marks::PoolLedgerRow rows[] = {{1, rec}, {4, rec}};
	CHECK(marks::validPoolLedger(7, 2, 4, 7, 2, -1, rows, 2));
	CHECK(marks::validPoolLedger(7, 2, 0, 7, 2, -1, nullptr, 0));
	CHECK(marks::validPoolLedger(7, 2, 5, 7, 2, 4, nullptr, 0));  // all pools removed
	CHECK(!marks::validPoolLedger(7, 2, 4, 7, 2, 4, rows, 2));  // repeated update
	CHECK(!marks::validPoolLedger(7, 2, 3, 7, 2, 4, rows, 1));
	CHECK(!marks::validPoolLedger(7, 2, 5, 7, 3, -1, rows, 2));  // same-world baseline changed
	CHECK(!marks::validPoolLedger(7, 2, 5, 8, 2, -1, rows, 2));
	CHECK(!marks::validPoolLedger(7, 2, 4, 7, 2, -1, rows, marks::MaxPoolLedger + 1));
	CHECK(!marks::validPoolLedger(7, 2, 4, 7, 2, -1, nullptr, 2));
	rows[1].id = 1;
	CHECK(!marks::validPoolLedger(7, 2, 4, 7, 2, -1, rows, 2));  // duplicate
	rows[1].id = 5;
	CHECK(!marks::validPoolLedger(7, 2, 4, 7, 2, -1, rows, 2));  // impossible ID
	rows[1].id = 4;
	rows[1].pool.age = rows[1].pool.life;
	CHECK(!marks::validPoolLedger(7, 2, 4, 7, 2, -1, rows, 2));
}

static void testFootprints() {
	// _passed: crossing a frame forward, and across the clip's wrap.
	CHECK(marks::passed(3.0f, 5.0f, 5.0f) && !marks::passed(3.0f, 5.0f, 3.0f) && marks::passed(3.0f, 5.0f, 4.0f));
	CHECK(marks::passed(18.0f, 2.0f, 1.0f) && marks::passed(18.0f, 2.0f, 19.0f) && !marks::passed(18.0f, 2.0f, 10.0f));
	// Step records are frame + 1; 1 ends the list, 0 / negatives are skipped.
	const std::array<int32_t, 4> steps = {5, 13, 1, 9};
	CHECK(marks::stepCrossed(steps, 2.0f, 4.5f) == 0);      // frame 4
	CHECK(marks::stepCrossed(steps, 10.0f, 12.0f) == 1);    // frame 12
	CHECK(marks::stepCrossed(steps, 6.0f, 9.0f) == -1);     // frame 8 is after the end marker
	CHECK(marks::stepCrossed(steps, 4.0f, 4.0f) == -1);     // no motion
	CHECK(marks::stepCrossed(steps, 14.0f, 5.0f) == 0);     // wrapped past frame 4
	CHECK(marks::stepCrossed(steps, 9.0f, 8.0f, true) == -1);  // backward between contacts
	CHECK(marks::stepCrossed(steps, 13.0f, 12.0f, true) == 1); // backward onto the second contact
	CHECK(marks::stepCrossed(steps, 1.0f, 14.0f, true) == -1); // backward wrap without a contact
	CHECK(marks::stepCrossed(steps, 1.0f, 11.0f, true) == 1);  // backward wrap across frame 12
	const std::array<int32_t, 4> skip = {0, 7, 0, 0};
	CHECK(marks::stepCrossed(skip, 5.0f, 6.5f) == 1);
	// Even steps are the left foot unless the race steps right first.
	CHECK(marks::stepLeft(0, false) && !marks::stepLeft(1, false) && !marks::stepLeft(0, true) && marks::stepLeft(1, true));

	// _sole_geometry: a foot facing +x (EI) 0.24 m long and 0.1 m wide on
	// the ground, an ankle 0.1 m up that does not count.
	std::vector<ei::Vec3> pts = {{1.0f, 2.0f, 0.0f}, {1.24f, 2.0f, 0.01f}, {1.0f, 2.1f, 0.02f}, {1.24f, 2.1f, 0.0f}, {1.1f, 2.05f, 0.1f}, {3.0f, 2.05f, 0.04f}};
	marks::Sole sole = marks::sole(pts, 2.0f, 0.0f);
	CHECK(sole.valid && near(sole.x, 1.12f, 1e-5f) && near(sole.y, 2.05f, 1e-5f));
	CHECK(near(sole.h, 0.12f, 1e-5f) && near(sole.w, 0.05f, 1e-5f) && near(sole.height, 0.0f));
	CHECK(near(sole.angle, 1.5707963f, 1e-6f));    // facing angle 0 + pi / 2
	// GitHub #145: the original's angle pi - acos(dir.y) (negated for dir.x < 0) for any facing, and the cell's
	// top, (sin, -cos)(angle), along the facing (the toe forward, not backward).
	for (int i = 0; i < 16; ++i) {
		const float t = 6.2831853f * float(i) / 16.0f + 0.1f, dx = std::cos(t), dy = std::sin(t);
		const float a = marks::sole(pts, dx, dy).angle;
		const float original = (dx < 0.0f ? -1.0f : 1.0f) * (3.1415927f - std::acos(dy));
		CHECK(near(std::sin(a), std::sin(original), 1e-4f) && near(std::cos(a), std::cos(original), 1e-4f));
		CHECK(near(std::sin(a) * dx - std::cos(a) * dy, 1.0f, 1e-4f));
	}
	// Tiny and huge soles clamp to (0.025..0.32, 0.045..0.46).
	std::vector<ei::Vec3> dot = {{0, 0, 0}};
	marks::Sole tiny = marks::sole(dot, 0.0f, 1.0f);
	CHECK(near(tiny.w, 0.025f) && near(tiny.h, 0.045f) && near(tiny.angle, 3.1415927f, 1e-6f));
	std::vector<ei::Vec3> slab = {{-2, -2, 0}, {2, 2, 0}};
	marks::Sole big = marks::sole(slab, 0.0f, 1.0f);
	CHECK(near(big.w, 0.32f) && near(big.h, 0.46f));
	CHECK(!marks::sole({}, 1.0f, 0.0f).valid);
	CHECK(near(marks::sole(dot, 0.0f, 0.0f).angle, 0.0f, 1e-6f));  // degenerate facing: Vector2.UP
	// GitHub #166: a foot 0.24 m long (rest y), 0.1 m wide, facing +x with its heel raised 0.06 m: only the toe is
	// within 3.5 cm of the ground, and the sole was 0.045 m long (the clamp). The print keeps the rest size, x the
	// figure's scale, under the whole foot.
	{
		const std::vector<ei::Vec3> rest = {{-0.05f, -0.12f, 0.0f}, {0.05f, 0.12f, 0.0f}};
		const std::vector<ei::Vec3> tilted = {{1.0f, 2.0f, 0.06f}, {1.0f, 2.1f, 0.06f}, {1.12f, 2.05f, 0.04f}, {1.24f, 2.0f, 0.0f}, {1.24f, 2.1f, 0.0f}};
		const marks::Sole toe = marks::sole(tilted, 1.0f, 0.0f);
		CHECK(toe.valid && near(toe.h, 0.045f) && near(toe.x, 1.24f, 1e-5f));  // before: a dot at the toe
		const marks::Sole p = marks::print(toe, tilted, rest, 1.0f, 1.0f);
		CHECK(near(p.h, 0.12f, 1e-5f) && near(p.w, 0.05f, 1e-5f));
		CHECK(near(p.x, 1.12f, 1e-5f) && near(p.y, 2.05f, 1e-5f) && near(p.angle, toe.angle) && near(p.height, toe.height));
		const marks::Sole flat = marks::print(marks::sole(pts, 2.0f, 0.0f), pts, rest, 1.0f, 1.0f);
		CHECK(near(flat.h, 0.12f, 1e-5f) && near(flat.w, 0.05f, 1e-5f));  // the same size flat or tilted
		CHECK(near(marks::print(toe, tilted, rest, 1.5f, 2.0f).h, 0.24f, 1e-5f) && near(marks::print(toe, tilted, rest, 1.5f, 2.0f).w, 0.075f, 1e-5f));
		CHECK(near(marks::print(toe, tilted, {}, 1.0f, 1.0f).h, 0.045f));  // no rest points: the contact as it was
	}

	// Pools give their blood to feet within (w + h) / 2 of their half-extent;
	// splatters do not.
	marks::Mark pool;
	pool.x = 10.0f;
	pool.y = 10.0f;
	pool.a = 0.5f;
	pool.blood = 2;
	marks::Mark splat = pool;
	splat.splash = true;
	splat.blood = 1;
	std::vector<const marks::Mark*> blood = {&splat, &pool};
	CHECK(marks::poolUnder(blood, 10.57f, 10.0f, 0.05f, 0.1f) == 2);
	CHECK(marks::poolUnder(blood, 10.6f, 10.0f, 0.05f, 0.1f) == -1);
	std::vector<const marks::Mark*> splats = {&splat};
	CHECK(marks::poolUnder(splats, 10.0f, 10.0f, 0.05f, 0.1f) == -1);

	// The print: no growth, the row's life; the cell by leg and type.
	const marks::PrintRow row{0.6f, 200, 50};
	marks::Mark print = marks::footprint(row, 1.0f, 2.0f, 0.05f, 0.12f, 0.5f, (1 << 16) | 9, -1);
	CHECK(print.foot && print.life == 200 && near(print.alpha0, 0.6f) && print.code == ((1 << 16) | 9) && print.blood == -1);
	marks::update(print);
	CHECK(near(print.a, 0.05f) && near(print.angle, 0.5f) && print.life == 199);
	auto cell = marks::footCell((1 << 16) | 9);   // left leg, type 9: column 1, row 1
	CHECK(near(cell[0], 0.0625f + 0.125f) && near(cell[1], 0.125f) && near(cell[2], 0.0625f) && near(cell[3], 0.125f));
	cell = marks::footCell(3);                     // right leg, type 3
	CHECK(near(cell[0], 0.375f) && cell[1] == 0.0f);

	// Bloody feet: a pool sets 4 + rand(4) more steps, then they dry.
	marks::Feet feet;
	marks::afterStep(feet, 2, 1);
	CHECK(feet.bloody == 2 && feet.left == 5);
	for (int i = 0; i < 5; ++i) marks::afterStep(feet, -1, 0);
	CHECK(feet.bloody == 2 && feet.left == 0);
	marks::afterStep(feet, -1, 0);
	CHECK(feet.bloody == -1);
}

static void testMarks() {
	// add_blood (ground_marks.gd): a prints.db row of alpha 0.8, life 300, fade 100.
	marks::PrintRow row{0.8f, 300, 100};
	const marks::PrintRow clear{0.0f, 300, 100}, brief{0.5f, 0, 100};
	CHECK(row.valid() && !clear.valid() && !brief.valid());
	const int code = (1 << 16) | 1;  // blood type 2, splatter cell 1
	marks::Mark m = marks::blood(row, 10.0f, 20.0f, 0.1f, 0.3f, code, true, 7000u, 6u);
	CHECK(m.life == 300 && m.fade == 100 && near(m.alpha0, 0.8f) && m.blood == 1 && m.splash && m.turn == 2);
	CHECK(m.growLeft == 45 && near(m.grow, 0.2f / 45.0f, 1e-7f));      // min(life / 2, 45)
	CHECK(near(m.angle, float(7000 % 6283) * 0.001f, 1e-6f));           // rand % round(TAU x 1000), / 1000
	CHECK(near(m.spin, float(3.141592653589793 / 180.0 * 0.1), 1e-8f));  // 30 degrees over the life
	// Fully shown until the fade starts: 1 - (1 - 0.8)^2.2.
	CHECK(near(marks::opacity(m), 1.0f - std::pow(0.2f, 2.2f), 1e-6f));
	// Growth: 45 ticks to 3 x... then still; it keeps turning.
	for (int i = 0; i < 45; ++i) marks::update(m);
	CHECK(near(m.a, 0.3f, 1e-5f) && near(m.b, 0.3f, 1e-5f) && m.life == 255);
	const float angle = m.angle;
	marks::update(m);
	marks::update(m);
	CHECK(near(m.a, 0.3f, 1e-5f) && m.grow == 0.0f && near(m.angle, angle + 2.0f * m.spin, 1e-5f));
	// The fade: half way through the last 100 ticks, half the alpha.
	while (m.life > 50) marks::update(m);
	CHECK(near(marks::opacity(m), 1.0f - std::pow(1.0f - 0.4f, 2.2f), 1e-5f));
	int left = 0;
	while (marks::update(m) > 0) ++left;
	CHECK(left == 49 && m.life == 0 && near(marks::opacity(m), 0.0f, 1e-6f));
	// A short life grows over life / 2 ticks (at least 1).
	const marks::PrintRow shortRow{0.5f, 10, 5}, tickRow{0.5f, 1, 1};
	CHECK(marks::blood(shortRow, 0, 0, 1, 2, 0, false, 0, 0).growLeft == 5);
	CHECK(marks::blood(tickRow, 0, 0, 1, 2, 0, false, 0, 0).growLeft == 1);
	// Footprints do not grow or turn.
	marks::Mark foot;
	foot.foot = true;
	foot.life = 10;
	foot.grow = 1.0f;
	foot.spin = 1.0f;
	marks::update(foot);
	CHECK(foot.angle == 0.0f && foot.life == 9);
	// bloodprints.mmp cells: a 2 x 2 block of 0.25 cells per blood type.
	auto cell = marks::bloodCell(0);
	CHECK(cell[0] == 0.0f && cell[1] == 0.0f && cell[2] == 0.25f);
	cell = marks::bloodCell(1);
	CHECK(cell[0] == 0.25f && cell[1] == 0.0f);
	cell = marks::bloodCell(3);  // pool cell 3 of type 1
	CHECK(cell[0] == 0.25f && cell[1] == 0.25f);
	cell = marks::bloodCell((3 << 16) | 2);  // type 4, pool cell 2
	CHECK(cell[0] == 0.5f && cell[1] == 0.75f);
	// hit: r0 = (w + h) / 2 x 0.3; the jitter spans [-R, R) in 2 cm steps.
	CHECK(near(marks::hitRadius(0.2f, 0.4f), 0.09f));
	CHECK(near(marks::hitJitter(0.5f, 0), -0.5f) && near(marks::hitJitter(0.5f, 49), 0.48f) && near(marks::hitJitter(0.5f, 50), -0.5f));
	CHECK(near(marks::hitJitter(3.0f, 99), 0.98f));  // R at most 1 m
	CHECK(near(marks::hitJitter(0.001f, 12345), -0.001f, 1e-6f));

	// terrain.gd _record_ground / mark_ground: the tile's type per 1 m cell.
	ei::Terrain t;
	t.sectorsX = t.sectorsY = 1;
	t.textureSize = 256;
	t.tileSize = 64;  // 16 tiles per atlas texture
	t.tileTypes.assign(40, 0);
	t.tileTypes[5] = 3;        // texture 0 tile 5
	t.tileTypes[16 + 2] = 6;   // texture 1 tile 2
	t.ground.assign(32 * 32, 0);
	t.liquidGround.assign(32 * 32, 255);
	uint16_t tex[256] = {};
	tex[0] = 5;                       // tile (0, 0): texture 0, tile 5
	tex[1 * 16 + 2] = (1 << 6) | 2;   // tile (2, 1): texture 1, tile 2
	t.recordGround(tex, nullptr, 0, 0, false);
	CHECK(t.ground[0] == 3 && t.ground[1] == 3 && t.ground[32] == 3 && t.ground[33] == 3 && t.ground[2] == 0);
	CHECK(t.ground[size_t(2 * 32 + 4)] == 6 && t.ground[size_t(3 * 32 + 5)] == 6);
	CHECK(t.markGround(0.4f, 1.4f) == 3 && t.markGround(4.6f, 2.5f) == 6);  // rounded to the nearest cell
	CHECK(t.markGround(-1.0f, 0.0f) == 8 && t.markGround(40.0f, 0.0f) == 8);
	// ground_type (the step sounds): truncated to the cell, 0 off the map.
	CHECK(t.groundType(4.9f, 2.9f) == 6 && t.groundType(4.6f, 1.9f) == 0 && t.groundType(1.9f, 1.9f) == 3);
	CHECK(t.groundType(-0.5f, 0.0f) == 0 && t.groundType(40.0f, 0.0f) == 0);
	uint16_t mats[256];
	std::fill(std::begin(mats), std::end(mats), ei::Terrain::NO_LIQUID);
	mats[0] = 0;
	t.recordGround(tex, mats, 0, 0, true);
	CHECK(t.liquidGround[0] == 3 && t.liquidGround[2] == 255);
	CHECK(t.markGround(0.0f, 0.0f) == 3);  // no water level recorded: the land's type
}

static void testBlood() {
	// fx_types.gd create 0x200f / 0x2031..0x2033: bone 7, F_EMIT | F_CARRIER
	// | F_BONE, one control marked "made by the first spawn", the frame by type.
	fx::Emitter e;
	CHECK(fx::create(e, 0x200f, 11));
	CHECK(e.flags == 0x13u && e.bone == 7 && e.texture == "rainsnow" && e.d0 == 10 && e.d8 == 300 && e.ec == 6);
	CHECK(e.cp.size() == 1 && e.cp[0].c == -100 && e.cp[0].d == 12);
	fx::Emitter last;
	CHECK(fx::create(last, 0x2033, 11) && last.cp[0].d == 15);
	// Without a carrier it never spawns and is finished at once.
	fx::Emitter orphan;
	fx::create(orphan, 0x2031, 5);
	CHECK(!fx::update(orphan, nullptr) && orphan.parts.empty());

	// ParticleFx.blood: size = part radius x 2.5, k118 = the lost fraction,
	// k11c = 1 / 30, offset (0, 0, 0.1) from the bone.
	fx::scale(e, 0.5f);
	e.k118 = 0.5f;
	e.k11c = 1.0f / 30.0f;
	e.ofs = {0.0f, 0.0f, 0.1f};
	fx::attach(e, true);
	ei::Vec3 bone{10.0f, 20.0f, 1.5f};
	CHECK(fx::update(e, &bone));
	// The first spawn makes round(k118 x 8) = 4 unit directions; d0 becomes 40
	// for the next ticks, but this tick tried the original 10 (spawn chance 100).
	CHECK(e.cp.size() == 4 && e.d0 == 40 && e.e4 == 4);
	bool dirs = true;
	for (const fx::Control& c : e.cp) dirs &= near(c.v.x * c.v.x + c.v.y * c.v.y + c.v.z * c.v.z, 1.0f, 1e-4f) && c.c == 0 && c.d == 12;
	CHECK(dirs);
	CHECK(e.parts.size() == 10u);
	CHECK(near(e.wp.x, 10.0f) && near(e.wp.y, 20.0f) && near(e.wp.z, 1.6f));
	bool spawn = true;
	for (const fx::Particle& p : e.parts) {
		const float speed = std::sqrt(p.aux.x * p.aux.x + p.aux.y * p.aux.y + p.aux.z * p.aux.z);
		// |velocity| = s / 6, or 1.5 x that one time in eight; the start is up to one step out.
		spawn &= (near(speed, 0.5f / 6.0f, 1e-4f) || near(speed, 0.75f / 6.0f, 1e-4f)) && p.frame == 12 && p.life == 6
			&& near(p.size, 1.0f / 30.0f) && p.color == fx::White && near(p.vel.x, 0.9f) && near(p.vel.y, 0.8f)
			&& std::fabs(p.pos.x - 10.0f) <= speed + 1e-4f && std::fabs(p.pos.z - 1.6f) <= speed + 1e-4f;
	}
	CHECK(spawn);
	// One step: move by the velocity, damp it by 0.9, fall s x 0.05, shrink 0.8.
	const fx::Particle before = e.parts[0];
	bone = {11.0f, 20.0f, 1.5f};  // the unit moved: so does the emitter
	CHECK(fx::update(e, &bone));
	const fx::Particle& after = e.parts[0];
	CHECK(near(after.pos.x, before.pos.x + before.aux.x, 1e-5f) && near(after.pos.z, before.pos.z + before.aux.z, 1e-5f));
	CHECK(near(after.aux.x, before.aux.x * 0.9f, 1e-6f) && near(after.aux.z, before.aux.z * 0.9f - 0.025f, 1e-6f));
	CHECK(near(after.size, before.size * 0.8f, 1e-7f) && after.life == 5 && (after.color >> 24) == 255u);
	CHECK(near(e.wp.x, 11.0f) && e.parts.size() == 50u);  // + 40 attempts
	// The alpha table fades the last ticks: life 3 -> 192, 2 -> 128.
	for (int i = 0; i < 3; ++i) fx::update(e, &bone);
	CHECK(e.parts[0].life == 2 && (e.parts[0].color >> 24) == 128u);
	// Tick 7: the controls pass 5, it stops and lets go where it is (ofs = wp).
	CHECK(e.hasCarrier && (e.flags & fx::Emit));
	fx::update(e, &bone);
	fx::update(e, &bone);
	CHECK(!e.hasCarrier && (e.flags & fx::Emit) == 0 && near(e.ofs.x, 11.0f) && near(e.ofs.z, 1.6f));
	ei::Vec3 away{50.0f, 50.0f, 0.0f};
	int ticks = 0;
	while (fx::update(e, &away) && ticks < 20) ++ticks;
	CHECK(near(e.wp.x, 11.0f) && e.parts.empty() && ticks < 8);
	// Cap: at most d8 = 300 live drops.
	fx::Emitter big;
	fx::create(big, 0x2032, 9);
	big.k118 = 1.0f;
	fx::attach(big, true);
	size_t most = 0;
	for (int i = 0; i < 6; ++i) {
		fx::update(big, &bone);
		most = std::max(most, big.parts.size());
	}
	CHECK(most <= 300u && big.cp.size() == 8u && big.parts[0].frame == 14);
	// The fire keeps its no-carrier path.
	fx::Emitter fire;
	fx::create(fire, 0x2001, 3);
	CHECK(fx::update(fire, ei::Vec3{1.0f, 2.0f, 3.0f}) && near(fire.wp.x, 1.0f) && !fire.parts.empty());
}

static void testWaves() {
	// Values from a float32-faithful model of ei/water_waves.gd (EIWaterWaves).
	const std::vector<float> g = waves::phaseGrid();
	CHECK(g.size() == 33u * 33u);
	double sum = 0;
	int nonZero = 0;
	float top = 0;
	for (float v : g) {
		sum += v;
		nonZero += v != 0.0f;
		top = std::max(top, v);
	}
	CHECK(near(float(sum), 897.303463f, 1e-3f));
	CHECK(nonZero == 652);
	CHECK(near(top, 3.94880748f, 1e-6f));
	CHECK(near(g[0], 0.612610579f, 1e-6f) && g[32] == g[0] && g[1056] == g[0] && g[1088] == g[0]);
	CHECK(near(g[5 * 33 + 7], 2.85797668f, 1e-6f));
	CHECK(g[17 * 33 + 20] == 0.0f);
	for (int i = 1; i < 32; ++i) {
		CHECK(g[size_t(i)] == g[size_t(1056 + i)]);  // the grid tiles
		CHECK(g[size_t(i * 33)] == g[size_t(i * 33 + 32)]);
	}
	// The 512-entry sine table at the nearest-even index.
	CHECK(waves::sine(0.0f) == 0.0f);
	CHECK(near(waves::sine(1.0f), 0.838224709f, 1e-7f));
	CHECK(near(waves::sine(-0.5f), -0.482183784f, 1e-7f));
	CHECK(near(waves::sine(3.0f), 0.146730468f, 1e-7f));
	CHECK(near(waves::sine(100.0f), -0.50353837f, 1e-7f));
	// The default state: force 0.4, amplitude 0.12, vertical wind (no gradient).
	waves::State w;
	CHECK(near(w.amplitude, 0.12f, 1e-7f) && w.gradX == 0.0f && w.gradY == 0.0f);
	w.advance(0.055 * 37 + 0.02);
	CHECK(w.ticks == 38);
	CHECK(near(w.phase, 4.06911564f, 1e-6f));
	CHECK(near(float(w.timeTicks()), 37.3636364f, 1e-5f));
	const ei::Vec3 a = waves::vertex(w, {123.25f, 45.5f, 7.0f}, 27, 14, 0, 1.0f, g[14 * 33 + 27]);
	CHECK(near(a.x, 122.93251f, 1e-5f) && near(a.y, 45.6045036f, 1e-5f) && near(a.z, 6.97590399f, 1e-5f));
	CHECK(near(waves::vertexSine(w, {123.25f, 45.5f, 7.0f}, 1.0f, g[14 * 33 + 27]), -0.803207517f, 1e-6f));
	const ei::Vec3 b = waves::vertex(w, {10.0f, 300.0f, 2.5f}, 10, 12, 0, 0.5f, g[12 * 33 + 10]);
	CHECK(near(b.x, 9.94774914f, 1e-5f) && near(b.y, 299.827759f, 1e-5f) && near(b.z, 2.51339841f, 1e-5f));
	// Type 4 (lava-like records) moves only negative-depth vertices, diagonally.
	const ei::Vec3 still = waves::vertex(w, {1, 2, 3}, 1, 2, 4, 1.0f, 0.5f);
	CHECK(still.x == 1.0f && still.y == 2.0f && still.z == 3.0f);
	const float s4 = waves::vertexSine(w, {1, 2, 3}, 1.0f, 0.5f);
	const ei::Vec3 diag = waves::vertex(w, {1, 2, 3}, 1, 2, 4, 1.0f, 0.5f, true);
	CHECK(near(diag.x - 1.0f, s4 * 0.12f, 1e-6f) && near(diag.y - 2.0f, s4 * 0.12f, 1e-6f) && diag.z == 3.0f);
	// Zero wave: no motion at all; no wind: no motion either.
	const ei::Vec3 calm = waves::vertex(w, {5, 6, 7}, 5, 6, 0, 0.0f, 1.0f);
	CHECK(calm.x == 5.0f && calm.y == 6.0f && calm.z == 7.0f);
	waves::State none(0.0f);
	none.advance(10.0);
	const ei::Vec3 flat = waves::vertex(none, {5, 6, 7}, 5, 6, 0, 1.0f, 1.0f);
	CHECK(flat.x == 5.0f && flat.y == 6.0f && flat.z == 7.0f);
	// Specular bytes: nearest even, none below 0, wrapped at 256.
	CHECK(waves::specular(-0.1f, 0.4f, 1.0f, 1.0f) == 0);
	CHECK(waves::specular(1.0f, 0.4f, 1.0f, 1.0f) == 20);
	CHECK(waves::specular(0.5f, 0.4f, 0.25f, 1.0f) == 2);   // 2.5 -> 2
	CHECK(waves::specular(0.75f, 0.4f, 0.25f, 1.0f) == 4);  // 3.75 -> 4
	CHECK(waves::specular(1.0f, 1.0f, 6.0f, 1.0f) == 44);   // 300 wraps
	// Amplitude scales with the force; the phase steps -(pi / 21) w per tick.
	waves::State strong(1.0f);
	CHECK(near(strong.amplitude, 0.3f, 1e-7f));
	strong.advance(0.055);
	CHECK(near(strong.phase, waves::Tau - 0.14959967f, 1e-6f));
}

static void testWind() {
	// FNV-1a 32 map seeds (weather_wind.gd map_seed).
	CHECK(wind::mapSeed("") == 0x811c9dc5u);
	CHECK(wind::mapSeed("zone1") == 0x130b0dc2u);
	CHECK(wind::mapSeed("zonemainmenunew") == 507382949u);
	// tools/tests/weather_wind.gd unsigned lattice oracle, incl. signed/high bits.
	CHECK(wind::lattice(0, 0) == 0.0f);
	CHECK(wind::lattice(1, -1) == 0.9963839054107666f);
	CHECK(wind::lattice(0xffffffffu, 4294967297LL) == 0.611850380897522f);
	CHECK(wind::lattice(0xb5297a4du, 73) == 0.3717341423034668f);
	CHECK(wind::lattice(0x811c9dc5u, -4294967297LL) == 0.12774348258972168f);
	// Quintic noise: lattice values at integers, the mean at a half cell.
	CHECK(wind::noise(1, -1.0f) == wind::lattice(1, -1));
	CHECK(near(wind::noise(1, -0.5f), 0.5f * (wind::lattice(1, -1) + wind::lattice(1, 0)), 1e-6f));

	// docs/validation/weather-wind-2026-10-09.json "ownership" frames: map
	// zone1, the default terrain WaveState (force f32(0.4), zero gradient),
	// clock ticks of 0.055 s. rain: one tick, world rain 1 (no fade); dry: the
	// next tick, no weather; cave: + advance(2) + one tick (39 + 0.02 / 0.055
	// ticks = 2.165 s), sky "cave" (sheltered).
	const uint32_t zone1 = wind::mapSeed("zone1");
	const wind::Frame rain = wind::sample(0.055, zone1, 0, 0, wind::DefaultForce, 1.0f);
	CHECK(near(rain.dirX, 0.886683f) && near(rain.dirY, -0.462378f) && near(rain.amplitude, 0.80441f) && near(rain.gust, 0.7f));
	const wind::Frame dry = wind::sample(0.11, zone1, 0, 0, wind::DefaultForce);
	CHECK(near(dry.dirX, 0.81892f) && near(dry.dirY, -0.573908f) && near(dry.amplitude, 0.5525f) && near(dry.gust, 0.1f));
	const wind::Frame cave = wind::sample(2.165, zone1, 0, 0, wind::DefaultForce, 0, 0, true);
	CHECK(near(cave.dirX, 0.818904f) && near(cave.dirY, -0.573931f) && near(cave.amplitude, 0.1105f) && near(cave.gust, 0.1f));
	CHECK(near(dry.phases[0], 0.11f * 0.6375f, 1e-6f) && near(dry.phases[1], 0.11f * 0.6375f * 0.47f, 1e-6f));
	CHECK(near(dry.phases[2], 0.11f * 0.85f, 1e-6f) && near(dry.phases[3], 0.11f * 2.6f, 1e-6f));
	// Independent float64 Python oracle of weather_wind.gd: a windy spell
	// (smoothstep inside its ramp) and the owners() sentinel (Vector2.LEFT,
	// force 0.2 below the 0.3 knee, rain 1).
	const wind::Frame spell = wind::sample(1000.0, zone1, 0, 0, wind::DefaultForce);
	CHECK(near(spell.dirX, 0.701334f) && near(spell.dirY, -0.712833f) && near(spell.amplitude, 0.779234f) && near(spell.gust, 0.464359f));
	CHECK(near(spell.phases[0], 2.898284f) && near(spell.phases[1], 4.315291f) && near(spell.phases[2], 1.769984f) && near(spell.phases[3], 5.044468f));
	const wind::Frame sentinel = wind::sample(4.0, 1, -1, 0, 0.2f, 1.0f);
	CHECK(near(sentinel.dirX, -0.953689f) && near(sentinel.dirY, -0.300794f) && near(sentinel.amplitude, 0.520804f) && near(sentinel.gust, 0.7f));
	// A ~zero gradient falls back to Vector2(1, -1).normalized().
	const wind::Frame tiny = wind::sample(4.0, 1, 1e-7f, 0, 0.2f, 1.0f);
	const wind::Frame fallback = wind::sample(4.0, 1, 1, -1, 0.2f, 1.0f);
	CHECK(tiny.dirX == fallback.dirX && tiny.dirY == fallback.dirY);

	// weather_wind.gd pure(): bounded unit direction and drive, phases
	// independent of weather, weather never weakens the drive, shelter ignores
	// precipitation, and every position keeps the 4 cm clearance.
	uint32_t state = 831090u;
	auto rnd = [&state] { state = state * 1664525u + 1013904223u; return float(state >> 8) / 16777216.0f; };
	bool bounded = true, phasesSame = true, stronger = true, indoors = true, clearance = true;
	for (int i = 0; i < 1000; ++i) {
		const double t = double(rnd()) * 604800.0;
		const float gx = rnd() * 2 - 1, gy = rnd() * 2 - 1, force = rnd(), wet = rnd(), snow = rnd();
		const wind::Frame f = wind::sample(t, zone1, gx, gy, force, wet, snow);
		const wind::Frame calm = wind::sample(t, zone1, gx, gy, force);
		bounded &= std::fabs(std::sqrt(f.dirX * f.dirX + f.dirY * f.dirY) - 1) < 1e-6f && f.amplitude >= 0 && f.amplitude <= 1 && f.gust >= 0 && f.gust <= 1;
		phasesSame &= std::memcmp(f.phases, calm.phases, sizeof f.phases) == 0;
		stronger &= f.amplitude >= calm.amplitude;
		const wind::Frame in = wind::sample(t, zone1, gx, gy, force, wet, snow, true), dryIn = wind::sample(t, zone1, gx, gy, force, 0, 0, true);
		indoors &= std::memcmp(&in, &dryIn, sizeof in) == 0;
		for (int k = 0; k < 4; ++k) {
			const float s = wind::sway(rnd() * 200 - 100, rnd() * 200 - 100, rnd() * 4, f);
			clearance &= std::fabs(s) <= 1.0001f && std::fabs(s * 0.04f * f.amplitude) <= 0.04000001f;
		}
	}
	CHECK(bounded && phasesSame && stronger && indoors && clearance);
	// Phase continuity across the travel wrap, an hour, a day and a week.
	bool continuous = true;
	for (double t : {6.283185307179586 / 0.6375, 3600.0, 86400.0, 604800.0}) {
		const wind::Frame a = wind::sample(t - 0.00001, zone1, 0, 0, 0.4f), b = wind::sample(t + 0.00001, zone1, 0, 0, 0.4f);
		for (int k = 0; k < 4; ++k)
			continuous &= std::fabs(std::sin(a.phases[k]) - std::sin(b.phases[k])) < 1e-4f && std::fabs(std::cos(a.phases[k]) - std::cos(b.phases[k])) < 1e-4f;
	}
	CHECK(continuous);
	// The SWAY formula at a known point: along = 0, phases 0, calm gust.
	wind::Frame still;
	still.gust = 0.1f;
	CHECK(near(wind::sway(0, 5, 0, still), 0.32f / 0.75f, 1e-6f));
	still.gust = 1;
	still.phases[0] = -1.5707963f;  // sin(+pi/2) = 1
	CHECK(near(wind::sway(0, 5, 0, still), (0.38f + 0.21f) / 0.75f, 1e-5f));

	// figure.gd sways() alpha cut-out samples. 2x2 RGBA8, row 0 = v 0: the
	// top row has alpha 127 | 128 (cut | kept: get_pixel().a < 0.5), the
	// bottom row 0 | 255.
	Image img;
	img.width = 2;
	img.height = 2;
	img.mips.push_back({0, 0, 0, 127, 0, 0, 0, 128, 0, 0, 0, 0, 0, 0, 0, 255});
	auto count = [&img](std::vector<Vec2> uv, std::vector<uint32_t> idx) { wind::SwayCount c; wind::countCutOut(c, img, uv, idx); return c; };
	wind::SwayCount c = count({{0.25f, 0.25f}, {0.25f, 0.25f}, {0.25f, 0.25f}}, {0, 1, 2});
	CHECK(c.total == 4 && c.cut == 4);
	c = count({{0.75f, 0.25f}, {0.75f, 0.25f}, {0.75f, 0.25f}}, {0, 1, 2});
	CHECK(c.total == 4 && c.cut == 0);
	c = count({{0.75f, 0.75f}, {0.75f, 0.75f}, {0.75f, 0.75f}}, {0, 1, 2});  // bottom right, opaque
	CHECK(c.total == 4 && c.cut == 0);
	c = count({{0.25f, 0.75f}, {0.25f, 0.75f}, {0.25f, 0.75f}}, {0, 1, 2});  // bottom left, alpha 0
	CHECK(c.total == 4 && c.cut == 4);
	// posmod 1: 1.25 -> 0.25 (cut), -0.25 -> 0.75 (kept), 1.0 -> texel 0.
	c = count({{1.25f, -0.75f}, {-0.25f, 0.25f}, {1.0f, 0.0f}}, {0, 0, 0, 1, 1, 1, 2, 2, 2});
	CHECK(c.total == 12 && c.cut == 8);
	// Barycentric weights (1/3, 0.6/0.2/0.2 per vertex): u = 0.3, 0.54, 0.18,
	// 0.18 -> texels 0, 1, 0, 0 on the top row.
	c = count({{0.9f, 0.1f}, {0, 0.1f}, {0, 0.1f}}, {0, 1, 2});
	CHECK(c.total == 4 && c.cut == 3);
	// Accumulation across parts; a trailing partial triangle and out-of-range
	// indices add nothing; no albedo adds nothing.
	c = count({{0.25f, 0.25f}}, {0, 0, 0, 0, 0});
	wind::countCutOut(c, img, {{0.75f, 0.25f}}, {0, 0, 0, 0, 0, 7});
	CHECK(c.total == 8 && c.cut == 4);
	wind::countCutOut(c, Image{}, {{0.25f, 0.25f}}, {0, 0, 0});
	CHECK(c.total == 8 && c.cut == 4);
	// >= 4 % of the samples cut out (or no samples at all).
	CHECK(wind::sways(wind::SwayCount{}));
	CHECK(wind::sways(wind::SwayCount{100, 4}) && !wind::sways(wind::SwayCount{100, 3}));
	CHECK(wind::sways(wind::SwayCount{25, 1}) && !wind::sways(wind::SwayCount{26, 1}));
}

static uint32_t floatBits(float f) {
	uint32_t v;
	std::memcpy(&v, &f, 4);
	return v;
}

static void testWeather() {
	// Zone weather type (Weather._init) and the map.txt record (campaign_map.gd _parse).
	CHECK(weather::zoneType("none") == 0 && weather::zoneType("Snow") == 2 && weather::zoneType("TORNADO") == 3);
	CHECK(weather::zoneType("rain") == 1 && weather::zoneType("") == 1 && weather::zoneType("fog") == 1);
	// tornado.gd: a start every 64th tick at (tick & 0x3f) == 3 in a game zone.
	{
		namespace tn = weather::tornado;
		std::vector<uint32_t> draws;
		size_t at = 0;
		auto rnd = [&] { return at < draws.size() ? draws[at++] : 0u; };
		tn::Probe probe;
		probe.ground = [](Vec2 p) { return p.x < 100.0f ? 3 : 2; };
		probe.wet = [](Vec2) { return false; };
		probe.maxStep = [](Vec2, Vec2) { return 0.5; };
		tn::State s;
		s.on = true;
		// x = y = 64 m; a step of about +40, 0 m; speed 0.096 + 0.12 x 0.2 = 0.12 (2^31 x 9.3132e-11).
		const uint32_t to40 = uint32_t((40.0 + 70.0) / 3.259629011913116e-08), to0 = uint32_t(70.0 / 3.259629011913116e-08);
		draws = {64u * 8388608u, 64u * 8388608u, to40, to0, 0x80000000u};
		CHECK(tn::tick(s, true, probe, rnd).added.empty() && tn::tick(s, true, probe, rnd).added.empty());
		const tn::Step first = tn::tick(s, true, probe, rnd);  // tick 3
		CHECK(first.added.size() == 1 && s.list.size() == 1 && at == 5);
		const tn::One t = s.list[0];
		CHECK(std::fabs(t.v.x - 0.12f) < 1e-3f && std::fabs(t.v.y) < 1e-3f && std::fabs(t.p.x - (64.0f + t.v.x)) < 1e-4f && t.age == 1);
		CHECK(std::abs(t.life - (int(std::llround(40.0 / 0.12)) - 1)) <= 1);
		// Not in a village (type != game), nor on ground 2 or under too steep a line.
		tn::State v;
		v.on = true;
		at = 0;
		for (int i = 0; i < 3; ++i) CHECK(tn::tick(v, false, probe, rnd).added.empty());
		CHECK(at == 0);
		tn::State far;
		far.on = true;
		at = 0;
		draws = {200u * 8388608u, 64u * 8388608u, to40, to0, 0};
		for (int i = 0; i < 3; ++i) tn::tick(far, true, probe, rnd);
		CHECK(far.list.empty() && at == 2);
		probe.maxStep = [](Vec2, Vec2) { return 1.0; };
		tn::State steep;
		steep.on = true;
		at = 0;
		draws = {64u * 8388608u, 64u * 8388608u, to40, to0, 0};
		for (int i = 0; i < 3; ++i) tn::tick(steep, true, probe, rnd);
		CHECK(steep.list.empty() && at == 4);
		// Hits while life > 20 on multiples of 8 (32 and 24); removed below 0; then nothing.
		tn::State run;
		tn::add(run, Vec2{10, 10}, Vec2{0.1f, 0}, 32);
		int hits = 0, removed = 0;
		for (int i = 0; i < 40; ++i) {
			const tn::Step st = tn::tick(run, true, probe, rnd);
			hits += int(st.hits.size());
			removed += int(st.removed.size());
		}
		CHECK(hits == 2 && removed == 1 && run.list.empty());
	}
	const std::string mapTxt = "#zone gz2g Gipat game\n#res\nzone2\n#weather\nSnow // cold\n"
		"#zone gz3g Gipat\n#res\nzone3\n#zone hub Gipat village\n#res\nhub\n#weather\nnone\n";
	const daylight::Zone z2 = daylight::zoneOfMap(mapTxt, "zone2");
	CHECK(z2.found && z2.type == "game" && z2.weather == "Snow" && weather::zoneType(z2.weather) == 2);
	const daylight::Zone z3 = daylight::zoneOfMap(mapTxt, "zone3");
	CHECK(z3.found && z3.type == "game" && z3.weather.empty() && weather::zoneType(z3.weather) == 1);
	const daylight::Zone hub = daylight::zoneOfMap(mapTxt, "hub");
	CHECK(hub.type == "village" && weather::zoneType(hub.weather) == 0);

	// host_tick with a scripted randi() stream.
	std::vector<uint32_t> draws;
	size_t drawn = 0;
	const std::function<uint32_t()> rand = [&]() { return drawn < draws.size() ? draws[drawn++] : 1u; };
	int countdown = 0;
	weather::Host h;
	draws = {5, 202};
	weather::HostStep s = weather::hostTick(h, countdown, 1, 3, true, rand);    // 5 % 101: no change
	CHECK(!s.changed && !s.strike && h.state == 0 && drawn == 1 && countdown == -1);
	s = weather::hostTick(h, countdown, 1, 4, true, rand);                       // not a run tick
	CHECK(!s.changed && drawn == 1 && countdown == -1);
	s = weather::hostTick(h, countdown, 1, 67, true, rand);                      // 202 % 101 == 0: rain
	CHECK(s.changed && s.fade == 20.0f && h.state == 1 && countdown == 10 && drawn == 2);
	CHECK(s.strike && h.lastStrike == 67);
	// The countdown blocks the next nine runs (no draws); strikes go on.
	int tick = 67;
	for (int i = 0; i < 9; ++i) {
		tick += 64;
		s = weather::hostTick(h, countdown, 1, tick, true, rand);
		CHECK(!s.changed && s.strike && h.lastStrike == tick);
	}
	CHECK(drawn == 2 && countdown == 1);
	draws.push_back(30);
	draws.push_back(62);
	tick += 64;
	s = weather::hostTick(h, countdown, 1, tick, true, rand);                    // 30 % 31: still raining
	CHECK(!s.changed && h.state == 1 && drawn == 3 && countdown == 0);
	tick += 64;
	s = weather::hostTick(h, countdown, 1, tick, true, rand);                    // 62 % 31 == 0: stop
	CHECK(s.changed && s.fade == 20.0f && h.state == 0 && countdown == 10 && drawn == 4 && !s.strike);
	// Strikes at least 0x14 ticks apart (last + 20 < tick).
	weather::Host spaced;
	spaced.state = 1;
	spaced.lastStrike = 111;
	int cd = 5;
	CHECK(!weather::hostTick(spaced, cd, 1, 131, true, rand).strike && spaced.lastStrike == 111);
	spaced.lastStrike = 110;
	CHECK(weather::hostTick(spaced, cd, 1, 131, true, rand).strike && spaced.lastStrike == 131);
	// Not a game zone: nothing runs (no draw, the shared countdown kept).
	cd = 0;
	const size_t before = drawn;
	CHECK(!weather::hostTick(spaced, cd, 1, 195, false, rand).strike && cd == 0 && drawn == before);
	// Types 0 / 3: no countdown and no draws.
	weather::Host none;
	CHECK(!weather::hostTick(none, cd, 0, 3, true, rand).changed && cd == 0 && drawn == before);
	CHECK(!weather::hostTick(none, cd, 3, 3, true, rand).changed && cd == 0 && drawn == before);
	// Snow: state 2 with a 40-tick fade, never a strike.
	weather::Host snow;
	draws.push_back(0);
	s = weather::hostTick(snow, cd, 2, 3, true, rand);
	CHECK(s.changed && s.fade == 40.0f && snow.state == 2 && !s.strike && cd == 10);
	draws.push_back(31);
	cd = 0;
	s = weather::hostTick(snow, cd, 2, 67, true, rand);
	CHECK(s.changed && s.fade == 40.0f && snow.state == 0);

	// randf (Godot 4.7, checked against seed(12345): randi 1321476956, 17539747 -> randf 0x3e9d8847, 0x3b85d152).
	CHECK(floatBits(weather::randf(1321476956u)) == 0x3e9d8847u && floatBits(weather::randf(17539747u)) == 0x3b85d152u);
	// _strike_at: x 0.5 x 508 + 2, y 2, ground - 5, top within +-2 m, 40 m up.
	draws = {0x80000000u, 0, 0xc0000000u, 0x40000000u, 4, 7};
	drawn = 0;
	const std::function<float(float, float)> ground = [](float x, float y) { return 10.0f + x * 0.01f + y; };
	weather::Strike st = weather::strike(rand, ground);
	CHECK(st.thunderOnly && st.sound == 4 && drawn == 6);
	CHECK(near(st.x, 256) && near(st.y, 2) && near(st.z, 9.56f) && near(st.tx, 257) && near(st.ty, 1) && near(st.tz, 49.56f));
	draws = {0, 0, 0, 0, 1, 5};
	drawn = 0;
	st = weather::strike(rand, ground);
	CHECK(!st.thunderOnly && st.sound == 3 && near(st.x, 2) && near(st.tx, 0) && near(st.z, 7.02f));
	CHECK(weather::strikeSound(st) == "nature\\lightning\\3.wav");
	st.thunderOnly = true;
	st.sound = 4;
	CHECK(weather::strikeSound(st) == "nature\\thunder\\4.wav" && weather::StrikeSoundMin == 60.0f && weather::StrikeSoundMax == 150.0f);

	// GitHub #227: the rain loop (0x4e3fc0 / 0x4e40b0) fades with the drops, stands full, fades out and stops.
	{
		weather::Shown v;
		weather::RainLoop l;
		CHECK(weather::rainVolume(l, v, 0) == 0.0f && !l.on);
		CHECK(std::string(weather::RainLoopSound) == "nature\\rain\\circle.wav");
		weather::onEvent(v, 1, 20, 100);
		CHECK(weather::onRainEvent(l, 1) && l.on);
		CHECK(near(weather::rainVolume(l, v, 100), 0.0f) && near(weather::rainVolume(l, v, 110), 0.5f));
		weather::tick(v, 121);
		CHECK(weather::rainVolume(l, v, 121) == 1.0f && l.on);
		// To none: fades out with the drops, stops once nothing is shown.
		weather::onEvent(v, 0, 20, 200);
		CHECK(!weather::onRainEvent(l, 0) && l.on);
		weather::tick(v, 210);
		CHECK(near(weather::rainVolume(l, v, 210), 0.5f) && l.on);
		weather::tick(v, 221);
		CHECK(v.shown == 0 && weather::rainVolume(l, v, 221) == 0.0f && !l.on);
		// Rain to snow stops it at once; a forced rain (no fade) is full at once.
		weather::onEvent(v, 1, 0, 300);
		weather::onRainEvent(l, 1);
		weather::tick(v, 300);
		CHECK(weather::rainVolume(l, v, 300) == 1.0f);
		weather::onEvent(v, 2, 40, 310);
		CHECK(!weather::onRainEvent(l, 2) && !l.on && weather::rainVolume(l, v, 320) == 0.0f);
	}

	// Client fade (on_event / tick) and the drop density (_process).
	weather::Shown w;
	CHECK(weather::density(w, 0) == 0);
	weather::onEvent(w, 1, 20, 100);
	CHECK(w.shown == 1 && w.target == 1);
	CHECK(weather::density(w, 100) == 0 && weather::density(w, 105) == 9 && weather::density(w, 110) == 32 && weather::density(w, 120) == 64);
	weather::tick(w, 115);
	CHECK(w.shown == 1 && w.fade == 20.0f);
	weather::tick(w, 120.5f);
	CHECK(w.shown == 1 && w.fade == 0.0f && weather::density(w, 121) == 64);
	weather::onEvent(w, 0, 20, 200);
	CHECK(w.shown == 1 && w.target == 0 && weather::density(w, 205) == 55 && weather::density(w, 210) == 32);
	weather::tick(w, 221);
	CHECK(w.shown == 0 && weather::density(w, 221) == 0);
	weather::onEvent(w, 2, 40, 0);
	CHECK(w.shown == 2 && weather::density(w, 10) == 9 && weather::density(w, 20) == 32);
	weather::Shown instant;
	weather::onEvent(instant, 2, 0, 5);
	CHECK(weather::density(instant, 5) == 64);
	// The wind's and clouds' precipitation (weather_wind.gd): the shown mode
	// only; fading in, fading out, and rain giving way to snow.
	CHECK(near(weather::precipitation(instant, 5, 2), 1.0f) && weather::precipitation(instant, 5, 1) == 0.0f);
	weather::Shown fade;
	CHECK(weather::precipitation(fade, 0, 1) == 0.0f);
	weather::onEvent(fade, 1, 20, 100);
	CHECK(near(weather::precipitation(fade, 110, 1), 0.5f) && near(weather::precipitation(fade, 125, 1), 1.0f));
	CHECK(near(weather::precipitation(fade, 105, 1), 0.1464466f) && weather::precipitation(fade, 105, 2) == 0.0f);
	weather::tick(fade, 121);
	weather::onEvent(fade, 2, 40, 200);
	CHECK(fade.shown == 1 && near(weather::precipitation(fade, 210, 1), 0.8535534f) && weather::precipitation(fade, 210, 2) == 0.0f);
	weather::onEvent(fade, 0, 20, 300);
	CHECK(near(weather::precipitation(fade, 315, 1), 0.1464466f));
	weather::tick(instant, 5);
	CHECK(instant.shown == 2);

	const std::array<int, 81> offs = weather::gridOffsets();
	CHECK(offs[0] == 40 && offs[1] == -40 && offs[2] == 39 && offs[78] == 1 && offs[79] == -1 && offs[80] == 0);

	// Snow curves: curve_coefficients(1) in Godot 4.7 (float32 bits).
	const std::array<weather::Curve, 5> curves = weather::snowCurves();
	struct Seg { int row, seg; uint32_t c[4]; };
	const Seg segs[] = {
		{0, 0, {0xbf41b259u, 0xbe566054u, 0x3d2162c8u, 0xbd2162c8u}},
		{0, 1, {0xbf774a6eu, 0xbe7eb906u, 0xbe2132e8u, 0x3df1b46cu}},
		{0, 60, {0x3e144ab3u, 0x3bbd6558u, 0xbdf55a13u, 0x3db399aau}},
		{0, 123, {0x3e586f12u, 0x3e45b5a0u, 0x3caad67eu, 0xbd138188u}},
		{0, 126, {0x3ec5c426u, 0xbe160fc8u, 0xbe0b299du, 0x3d8b299du}},
		{1, 0, {0xbf716183u, 0x3e0ba92cu, 0xbe1dfadfu, 0x3e1dfadfu}},
		{1, 1, {0xbf4e7738u, 0x3e94d206u, 0x3ecd06b2u, 0xbe7c1286u}},
		{1, 60, {0x3ef1c6feu, 0xbdac3c5fu, 0xbea9f6d2u, 0x3e0fd0b9u}},
		{1, 123, {0xbf0f4799u, 0x3dfa879eu, 0x3d7ecc84u, 0xbd811f14u}},
		{1, 126, {0xbea17f40u, 0x3daedddcu, 0xbdb2e840u, 0x3d32e840u}},
		{2, 0, {0x3ee37b1au, 0xbd7d1a50u, 0x3c1d34a0u, 0xbc1d34a0u}},
		{2, 1, {0x3ec3d7d0u, 0xbd9233bcu, 0xbe45a24eu, 0x3e3bcf04u}},
		{2, 60, {0x3f37dc9au, 0xbd6b30e8u, 0x3d8fbd85u, 0xbdfcdd21u}},
		{2, 123, {0xbe5f373au, 0x3e14549du, 0x3f033260u, 0xbea06ee4u}},
		{2, 126, {0x3e8c7cd2u, 0xbc2fc710u, 0xbdb24328u, 0x3d324328u}},
		{3, 0, {0xbf42d556u, 0xbd636a30u, 0x3cc5a4d0u, 0xbcc5a4d0u}},
		{3, 1, {0xbf510bf9u, 0xbda31e4cu, 0xbe15b60cu, 0x3dfa02e4u}},
		{3, 60, {0x3eadf216u, 0xbdbd203au, 0xbb0336f0u, 0xbd03d455u}},
		{3, 123, {0x3ef11d47u, 0xbcf10090u, 0xbed59f66u, 0x3e8df97du}},
		{3, 126, {0x3eb20fffu, 0xbdbee9efu, 0xbd8b8f7eu, 0x3d0b8f7eu}},
		{4, 0, {0xbf480260u, 0xbdd85a68u, 0xbdb6736cu, 0x3db6736cu}},
		{4, 1, {0xbf630dadu, 0xbc879bf0u, 0x3e02a536u, 0xbd1dae00u}},
		{4, 60, {0xbf9f290bu, 0x3ded0568u, 0x3e37f91au, 0xbdca5c0cu}},
		{4, 123, {0x3f3a6c48u, 0x3abe9700u, 0xbe52cd1cu, 0x3dd0ff6cu}},
		{4, 126, {0x3e11afbbu, 0xbe5db56cu, 0x3ea5102au, 0xbe25102au}},
	};
	for (const Seg& g : segs)
		for (int k = 0; k < 4; ++k) {
			const uint32_t got = floatBits(curves[size_t(g.row)][size_t(g.seg * 4 + k)]);
			if (got != g.c[k]) std::printf("  curve row %d segment %d c%d: 0x%08x\n", g.row, g.seg, k, unsigned(got));
			CHECK(got == g.c[k]);
		}
	const double absSums[5] = {105.497574896, 119.989712181, 121.703393973, 115.631583471, 104.711006717};
	for (size_t r = 0; r < 5; ++r) {
		double sum = 0;
		for (float v : curves[r]) sum += std::fabs(double(v));
		CHECK(std::fabs(sum - absSums[r]) < 1e-6);
		for (size_t k = 508; k < 512; ++k) CHECK(curves[r][k] == 0.0f);  // segment 127
	}
	CHECK(floatBits(weather::snowCurves(7)[3][42]) == 0x3ede6558u);
	CHECK(floatBits(weather::curve(curves[0], 12.375f)) == 0xbe8b2b85u);
	CHECK(floatBits(weather::curve(curves[4], 0.5f)) == 0xbf5861d4u);
	CHECK(near(weather::curve(curves[2], 123.9f), 0.09907004237175f, 1e-6f));
	CHECK(weather::curve(curves[1], 124.0f) == 0.0f && weather::curve(curves[1], -1.0f) == 0.0f);
	CHECK(near(weather::curve(curves[1], -0.5f), -1.06894195079803f, 1e-6f));  // int(-0.5) == 0

	// Drops: a CPU replica of the shader's vertex() run in Godot 4.7 (float32 per operation).
	struct DropRef { int mode, ox, oy; bool on; int frame; float x, y, z; };
	const DropRef drops[] = {
		{1, 40, 40, true, 0, 120.7656250f, 220.8593750f, 61.3125000f},   // wrapped above the camera + 30
		{1, -40, 3, true, 3, 80.5898438f, 202.2539063f, 5.6093750f},
		{1, 0, 0, true, 3, 100.2929688f, 200.1757813f, -1.5781250f},     // wrapped up, then jittered below 0
		{1, 5, -7, true, 2, 103.1015625f, 197.4609375f, 55.6562500f},
		{1, -3, -3, true, 1, 99.2539063f, 199.1523438f, 47.2656250f},
		{1, 1, 0, true, 2, 101.0234375f, 200.9140625f, 11.8437500f},
		{1, 0, 1, true, 2, 100.6015625f, 201.4609375f, 59.1562500f},
		{2, 40, 40, true, 1, 119.8559952f, 219.3469543f, 40.8481331f},
		{2, -40, 3, false, 2, 80.4012146f, 201.2726288f, 62.0055199f},   // above the camera + 30: skipped
		{2, 0, 0, false, 2, 99.7992401f, 200.0940399f, 55.9710503f},
		{2, 5, -7, false, 0, 101.7690430f, 196.2341461f, 40.0691833f},
		{2, -3, -3, false, 0, 99.0604858f, 199.5742493f, 73.8246689f},
		{2, 17, -22, false, 0, 108.8703766f, 188.8203583f, -13.0250015f},
		{2, 2, 30, true, 1, 100.6762619f, 215.3670959f, 41.7944641f},
	};
	const Vec3 cam{100.3f, 200.7f, 12.0f};
	const Vec3 still{0, 0, 0};
	for (const DropRef& r : drops) {
		const weather::Drop d = weather::drop(r.mode, r.ox, r.oy, cam, still, 1234.5f, 64);
		if (d.on != r.on || d.frame != r.frame || !near(d.x, r.x) || !near(d.y, r.y) || !near(d.z, r.z))
			std::printf("  drop m%d (%d, %d): on %d frame %d %.7f %.7f %.7f\n", r.mode, r.ox, r.oy, int(d.on), d.frame, d.x, d.y, d.z);
		CHECK(d.on == r.on && d.frame == r.frame);
		CHECK(near(d.x, r.x) && near(d.y, r.y) && near(d.z, r.z));
	}
	// Density: u = 210 (u & 63 = 18) needs density > 18.
	CHECK(!weather::drop(1, 5, -7, cam, still, 1234.5f, 18).on && weather::drop(1, 5, -7, cam, still, 1234.5f, 19).on);
	CHECK(!weather::drop(1, 5, -7, cam, still, 1234.5f, 0).on);
	// With wind: the camera point is projected along the fall to 40 m.
	const Vec3 cam2{30.0f, 40.0f, 70.0f};
	const Vec3 wind{0.2f, -0.1f, 0.0f};
	const weather::Drop rw = weather::drop(1, 12, 9, cam2, wind, 98765.25f, 64);
	CHECK(rw.on && rw.frame == 3 && near(rw.x, 62.9867172f) && near(rw.y, 31.1570320f) && near(rw.z, 68.4218750f));
	const weather::Drop sw = weather::drop(2, 12, 9, cam2, wind, 98765.25f, 64);
	CHECK(!sw.on && sw.frame == 3 && near(sw.x, 104.0963898f) && near(sw.y, 10.1841726f) && near(sw.z, 29.0330429f));
	// Rain triangle: base across the larger offset's axis, order by its sign (4e4240); tip 1 m up against the wind.
	const weather::Drop d0 = weather::drop(1, 40, 40, cam, still, 1234.5f, 64);
	std::array<Vec3, 3> c = weather::rainCorners(d0, 40, 40, still);        // |oy| >= |ox|, oy >= 1: x -/+ 0.033
	CHECK(near(c[0].x, d0.x - 0.033f) && near(c[1].x, d0.x + 0.033f) && c[0].y == d0.y && near(c[2].z, d0.z + 1) && c[2].x == d0.x);
	c = weather::rainCorners(d0, -40, 3, still);                             // |oy| < |ox|, ox < 0: y -/+ 0.033
	CHECK(near(c[0].y, d0.y - 0.033f) && near(c[1].y, d0.y + 0.033f) && c[0].x == d0.x);
	c = weather::rainCorners(d0, 0, 0, still);                               // oy < 1: x +/- 0.033
	CHECK(near(c[0].x, d0.x + 0.033f) && near(c[1].x, d0.x - 0.033f));
	c = weather::rainCorners(rw, 12, 9, wind);                               // wl = |(0.2, -0.1, -0.5)|
	CHECK(near(c[0].y, rw.y + 0.033f) && near(c[2].x, rw.x - 0.36514837f) && near(c[2].y, rw.y + 0.18257419f) && near(c[2].z, rw.z + 1));
}

// Arguments name cases to run: a case runs when its name contains one of them (native_tests.py NAME ...).
int main(int argc, char** argv) {
	const auto chosen = [&](const char* name) {
		if (argc < 2) return true;
		for (int i = 1; i < argc; ++i) if (std::strstr(name, argv[i])) return true;
		return false;
	};
	int ran = 0;
	const std::pair<const char*, std::function<void()>> cases[] = {
		{"res archive", testResArchive}, {"mmp textures", testMmp}, {"png textures", testPngTextures}, {"terrain", testTerrain},
		{"mob objects", testMob}, {"fig meshes", testFig}, {"mod packages", testModel},
		{"animation", testAnimation}, {"play rules", testPlayRules}, {"database", testDatabase}, {"experience", testExperience}, {"loot", testLoot}, {"ranged", testRanged}, {"body parts", testBody}, {"wear", testWear}, {"saves", testSaves}, {"stances", testStances}, {"theft", testTheft}, {"regen", testRegen}, {"perks", testPerks}, {"aim", testAim}, {"hostility", testHostility}, {"witness", testWitness}, {"suspicion", testSuspicion}, {"corpse queue", testCorpseQueue}, {"fear", testFear}, {"alarms", testAlarms}, {"script", testScript}, {"quest recorder", testQuestRecorder}, {"quest re-registration", testQuestReregistration}, {"merge script", testMergeScript}, {"add mob", testAddMob}, {"levers", testLevers}, {"scriptitems", testScriptItems}, {"journal", testJournal}, {"daylight", testDaylight}, {"zone travel", testZoneTravel}, {"skydome", testSkyDome}, {"fx", testFx}, {"wind", testWind}, {"waves", testWaves}, {"blood", testBlood}, {"marks", testMarks}, {"footprints", testFootprints}, {"pools", testPools}, {"weather", testWeather},
		{"clips and combat", testClipsAndCombat}, {"water rules", testWaterRules},
		{"texts", testTexts}, {"gear", testGear},
	};
	for (auto& [name, fn] : cases) {
		if (!chosen(name)) continue;
		++ran;
		int before = g_failures;
		fn();
		std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
	}
	// The per-feature files' EI_TEST_CASE cases (tests/*_tests.cpp), by name.
	std::vector<ei_test::Case> registered = ei_test::registry();
	std::sort(registered.begin(), registered.end(), [](const ei_test::Case& a, const ei_test::Case& b) { return std::strcmp(a.first, b.first) < 0; });
	for (const ei_test::Case& c : registered) {
		if (!chosen(c.first)) continue;
		++ran;
		int before = g_failures;
		c.second();
		std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", c.first);
	}
	if (ran == 0) {
		std::printf("No case matches the names given\n");
		return 2;
	}
	std::printf(g_failures ? "%d check(s) failed\n" : "All EIFormats tests passed\n", g_failures);
	return g_failures ? 1 : 0;
}

EI_TEST_CASE(testHitAbsorbWornStopped, "AUD-37f3d8f: worn protection's share is taken before the backstab and at the same floor") {
	std::array<float, 7> types{};
	types[1] = 1.0f;  // all crushing
	std::array<float, 7> armour{};
	armour[1] = 2.0f;
	play::WornLayer plate;
	plate.sum[1] = 3.0f;
	plate.items = {0};
	const std::vector<play::WornLayer> worn{plate};
	// 10 points, 2 natural, 3 worn, a 3x backstab: 5 gets through, 15 lands; the plate stopped 3 (before: 8 - 15 = -7).
	const play::HitAbsorb stab = play::absorbHit(10, types, armour, worn, 0.0f, 3.0f);
	CHECK(near(stab.damage, 15) && near(stab.armoured, 5) && near(stab.perType[1], 15) && near(stab.plain, 5) && near(stab.wornStopped, 3));
	const play::HitAbsorb plain = play::absorbHit(10, types, armour, worn, 0.0f, 1.0f);
	CHECK(near(plain.damage, 5) && near(plain.wornStopped, 3));
	// The 20 % floor: natural armour already stops a 2-point hit down to the floor, so the plate stops nothing more
	// (before: the floorless natural result 0 minus the floor's 0.4 gave -0.4).
	const float floorShare = play::armorMinimumFraction(1);
	const play::HitAbsorb floored = play::absorbHit(2, types, armour, worn, floorShare, 1.0f);
	CHECK(near(floored.damage, 2 * floorShare) && near(floored.wornStopped, 0) && near(floored.plain, 0));
	// No layers, no worn share; the weapon wear is the armour's whole absorption.
	const play::HitAbsorb bare = play::absorbHit(10, types, armour, {}, 0.0f, 3.0f);
	CHECK(near(bare.damage, 24) && bare.wornStopped == 0 && near(bare.wear.weapon, 2));
}

EI_TEST_CASE(testAbsorbHitPlainShortcut, "absorbHit plain equals the floorless pass, with or without a floor (AUD-bcfdec7)") {
    using namespace ei::play;
    const std::array<float, 7> types{0.6f, 0.4f, 0, 0, 0, 0, 0}, armour{3, 1, 0, 0, 0, 0, 0};
    WornLayer helm;
    helm.sum = {2, 2, 0, 0, 0, 0, 0};
    helm.items = {0};
    const std::vector<WornLayer> worn{helm};
    for (float damage : {1.0f, 6.0f, 20.0f, 80.0f})
        for (float floorAt : {0.0f, 0.1f, 0.25f}) {
            const HitAbsorb hit = absorbHit(damage, types, armour, worn, floorAt, 1.5f);
            const float plain = absorbWear(damage, types, armour, worn, 0.0f, nullptr, nullptr);
            const float armoured = absorbWear(damage, types, armour, worn, floorAt, nullptr, nullptr);
            const std::vector<WornLayer> none;
            const float natural = absorbWear(damage, types, armour, none, floorAt, nullptr, nullptr);
            CHECK(hit.plain == plain);
            CHECK(hit.armoured == armoured);
            CHECK(hit.wornStopped == std::max(0.0f, natural - armoured));
            CHECK(hit.damage == armoured * 1.5f);
            if (floorAt == 0.0f) CHECK(hit.plain == hit.armoured);
        }
}

EI_TEST_CASE(testLeverUseSpots, "levers.ldb use spots: game.exe's Lever::UseSpots turned by the lever (PAR-c087c61)") {
	// A one-sided gate: one spot {along 0, across -1}; a door with two {1, 5} and {-1, 5}, far scale 0.5.
	Writer gate;
	gate.bytes(dbField(0, Writer().str("stwa7").b)).bytes(dbField(1, Writer().f32(0).f32(-1).f32(0).f32(0).b));
	gate.bytes(dbField(2, Writer().u32(1).b)).bytes(dbField(3, Writer().f32(1).b));
	Writer door;
	door.bytes(dbField(0, Writer().str("stbuho15").b)).bytes(dbField(1, Writer().f32(1).f32(5).f32(-1).f32(5).b));
	door.bytes(dbField(2, Writer().u32(3).b)).bytes(dbField(3, Writer().f32(0.5f).b));
	Writer rows;
	rows.bytes(dbField(0, gate.b)).bytes(dbField(0, door.b));
	Database ldb;
	ldb.parseFile(dbField(0, dbField(0, rows.b)), {{"levers", "SfIFTSSS", "name,place,unknown,scale,switch_time,material,switch_sound,text"}});
	const play::LeverRow g = play::leverRow(&ldb, "stwa7"), d = play::leverRow(&ldb, "stbuho15");
	CHECK(g.spotCount == 1 && g.spots.size() == 4 && near(g.farScale, 1.0f));
	// Unturned: the spot lies along the lever's -y, its length 1 plus the user's 0.55 m.
	std::vector<Vec3> s = play::leverUseSpots(g, {10, 20, 3}, Quat{}, 0.0f, 0.55f);
	CHECK(s.size() == 1 && near(s[0].x, 10) && near(s[0].y, 20 - 1.55f) && near(s[0].z, 3));
	// A quarter turn about z (w = x... = cos 45, z = sin 45) turns -y into +x.
	const float h = std::sqrt(0.5f);
	s = play::leverUseSpots(g, {10, 20, 3}, Quat{h, 0, 0, h}, 0.0f, 0.55f);
	CHECK(s.size() == 1 && near(s[0].x, 11.55f) && near(s[0].y, 20));
	// Two spots kept of a count of 3; the phase blends the length towards far scale x length.
	s = play::leverUseSpots(d, {0, 0, 0}, Quat{}, 1.0f, 0.5f);
	const float len = std::sqrt(26.0f), dist = 0.5f * len + 0.5f;
	CHECK(s.size() == 2 && near(s[0].x, dist / len) && near(s[0].y, 5 * dist / len) && near(s[1].x, -dist / len));
	s = play::leverUseSpots(d, {0, 0, 0}, Quat{}, 0.5f, 0.5f);
	CHECK(near(s[0].y, 5 * (0.75f * len + 0.5f) / len));
	// No row or no spots: used from any side.
	CHECK(play::leverUseSpots(play::leverRow(&ldb, "chest02"), {0, 0, 0}, Quat{}, 0, 0.5f).empty());
	CHECK(near(play::UseSpotReach, 0.2f));
}

EI_TEST_CASE(testNamedNpcRowPools, "a named unit with an npcs row takes the row's attributes and experience (CL-650)") {
	CHECK(play::keyedPools(true, true) && !play::keyedPools(true, false) && !play::keyedPools(false, true));
	// The shipped data: every prototype with an npcs row gets the row's attributes and its booked experience.
	const char* env = std::getenv("EI_GAME");
	const std::string root = env ? env : "C:/projects/local/runtime/reference/evil-islands-en-native";
	ei::GameData game;
	if (!game.open(root) || !game.db) {
		std::printf("  SKIP base game data absent at %s\n", root.c_str());
		return;
	}
	int rows = 0;
	for (const DbRow& npc : game.db->table("npcs")) {
		const std::string name = Database::text(npc, "name");
		if (!game.db->find("monster_prototypes", name)) continue;
		const play::UnitStats s = play::unitStats(*game.db, name);
		const float intel = Database::number(npc, "int", 20);
		const float total = float(double(Database::number(npc, "experience", 0)) * std::pow(1.04, double(intel) - 25.0));
		CHECK(s.npcRow && near(s.npcStr, Database::number(npc, "str", 25)) && near(s.npcIntel, intel) && near(s.totalExperience, total));
		++rows;
	}
	CHECK(rows > 0);
	// Merc1's prototype grows past its prototype's health on the curve (the entry: 20 -> about 49).
	const DbRow* merc = nullptr;
	for (const DbRow& npc : game.db->table("npcs"))
		if (Database::text(npc, "name") == "Human Mercenary Warrior") merc = &npc;
	if (merc) {
		const play::UnitStats s = play::unitStats(*game.db, "Human Mercenary Warrior");
		const float pool = play::experiencePool(s.totalExperience, s.npcStr);
		std::printf("  Human Mercenary Warrior: prototype hp %.1f, curve %.2f\n", s.hp, pool);
		CHECK(pool > s.hp);
	}
}
