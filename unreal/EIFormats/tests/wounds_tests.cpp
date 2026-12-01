// Wound marks (game/unit_wounds.gd): part levels, layer names, the native
// composer and the ARGB4444 layer, and the encoded source-over blend.
#include "../EIFormats_wounds.h"
#include "ei_test.h"

#include <cstring>

using namespace ei;
using namespace ei::wounds;

namespace {
play::Body body(std::array<float, 6> fractions, float max = 20.0f) {
	play::Body b;
	b.empty = false;
	for (size_t i = 0; i < 6; ++i) {
		b.parts[i].state = 3;
		b.parts[i].max = max;
		b.parts[i].cur = fractions[i] * max;
	}
	return b;
}

Bytes header(int w, int h, const char tag[4]) {
	Bytes b(mmp::DATA_OFFSET, 0);
	auto put = [&](size_t at, uint32_t v) {
		for (int k = 0; k < 4; ++k) b[at + k] = uint8_t(v >> (8 * k));
	};
	put(0, mmp::MAGIC);
	put(4, uint32_t(w));
	put(8, uint32_t(h));
	std::memcpy(b.data() + 16, tag, 4);
	return b;
}
}  // namespace

EI_TEST_CASE(testWoundLevels, "wound levels by part health") {
	// 1, 0.8 -> 0; 0.5 -> 1; 0.3 -> 2; 1 / max -> 3; 0.74 -> 1.
	Levels lv = levels(body({1.0f, 0.8f, 0.5f, 0.3f, 0.05f, 0.74f}), true);
	CHECK(lv[0] == 0 && lv[1] == 0 && lv[2] == 1 && lv[3] == 2 && lv[4] == 3 && lv[5] == 1);
	// 0.75 is unwounded; 0.33 is level 2.
	lv = levels(body({0.75f, 0.33f, 1, 1, 1, 1}), true);
	CHECK(lv[0] == 0 && lv[1] == 2);
	// Creatures: both arms take the worse arm, both legs the worse leg.
	lv = levels(body({1, 1, 0.5f, 0.3f, 1.0f, 0.05f}), false);
	CHECK(lv[2] == 2 && lv[3] == 2 && lv[4] == 3 && lv[5] == 3);
	// Armour cover zeroes characters' parts; absent parts (state 0) stay 0.
	lv = levels(body({0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f}), true, 0x1u | 0x30u);
	CHECK(lv[0] == 0 && lv[1] == 2 && lv[4] == 0 && lv[5] == 0);
	play::Body absent = body({0.1f, 1, 1, 1, 1, 1});
	absent.parts[0].state = 0;
	CHECK(levels(absent, true)[0] == 0);
	play::Body plain;
	CHECK(levels(plain, true) == Levels{});
}

EI_TEST_CASE(testWoundLayerNames, "wound layer names per unit kind") {
	const Levels lv{1, 0, 2, 0, 3, 0};
	const auto human = layerNames("unhuma", lv, true);
	CHECK(human.size() == 3 && human[0] == "unhumahdw1" && human[1] == "unhumalhw2" && human[2] == "unhumallw3");
	const Levels creature{0, 0, 2, 2, 1, 1};
	const auto other = layerNames("unmogo", creature, false);
	CHECK(other.size() == 4 && other[0] == "unmogohw2" && other[1] == "unmogohw2" && other[2] == "unmogolw1" && other[3] == "unmogolw1");
}

EI_TEST_CASE(testWoundNativeComposer, "wound native composer and ARGB4444") {
	// PNT3, 8 px wide: a skip dword of 16 bytes (the first block), then a
	// block whose BGRA pixels land in the second block as RGBA.
	Bytes d = header(8, 1, "PNT3");
	const uint8_t skip[4] = {16, 0, 0, 0};
	d.insert(d.end(), skip, skip + 4);
	const uint8_t block[16] = {10, 20, 200, 255, 0, 0, 128, 128, 0, 0, 0, 0, 1, 2, 3, 4};
	d.insert(d.end(), block, block + 16);
	std::vector<uint8_t> dst(32, 0);
	blendNative(dst, d.data() + mmp::DATA_OFFSET, d.size() - mmp::DATA_OFFSET, true, true);
	CHECK(dst[0] == 0 && dst[15] == 0);
	CHECK(dst[16] == 200 && dst[17] == 20 && dst[18] == 10 && dst[19] == 255);
	CHECK(dst[20] == 128 && dst[23] == 128);
	// The native add saturates: src + dst x (255 - a) >> 8.
	std::vector<uint8_t> over(16, 200);
	const uint8_t half[16] = {100, 100, 100, 128, 100, 100, 100, 128, 100, 100, 100, 128, 100, 100, 100, 128};
	blendNative(over, half, 16, true, false);
	CHECK(over[0] == uint8_t(100 + ((200 * 127) >> 8)));
	std::vector<uint8_t> full(16, 200);
	const uint8_t opaque[16] = {250, 0, 0, 0, 250, 0, 0, 255, 250, 0, 0, 255, 250, 0, 0, 255};
	// Unpacked: the first pixel takes the second pixel's alpha (255 here).
	blendNative(full, opaque, 16, false, false);
	CHECK(full[0] == 250 && full[1] == 0);
	// The composed layer is truncated to 4 bits per channel and mipped.
	const Image img = composeLayerFiles({Bytes{}, d});
	CHECK(img.valid() && img.width == 8 && img.mips.size() == 4);
	if (img.valid()) CHECK(img.rgba()[16] == (200 >> 4) * 17 && img.rgba()[17] == (20 >> 4) * 17);
	// A layer of another size is skipped.
	Bytes small = header(4, 1, "PNT3");
	const uint8_t red[16] = {0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255};
	small.insert(small.end(), red, red + 16);
	const Image two = composeLayerFiles({d, small});
	CHECK(two.valid() && two.width == 8 && two.rgba()[0] == 0);
	CHECK(!composeLayerFiles({Bytes{}}).valid());
}

EI_TEST_CASE(testWoundBlendOver, "wound encoded source-over blend") {
	const auto o = blendOver({0.5f, 0.5f, 0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 0.5f});
	CHECK(near(o[0], 0.75f) && near(o[1], 0.25f) && near(o[3], 1.0f));
	const auto clear = blendOver({0.2f, 0.3f, 0.4f, 1.0f}, {1.0f, 1.0f, 1.0f, 0.0f});
	CHECK(near(clear[0], 0.2f) && near(clear[2], 0.4f));
	// Over a transparent texel the wound keeps its colour and alpha.
	const auto hole = blendOver({0.2f, 0.3f, 0.4f, 0.0f}, {0.6f, 0.1f, 0.1f, 0.4f});
	CHECK(near(hole[0], 0.6f) && near(hole[3], 0.4f));
}
