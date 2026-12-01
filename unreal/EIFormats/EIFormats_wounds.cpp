#include "EIFormats_wounds.h"

#include <algorithm>
#include <cstring>

namespace ei {
namespace wounds {
const std::array<const char*, 6>& partCodes(bool character) {
	static const std::array<const char*, 6> human{"hd", "bd", "lh", "rh", "ll", "rl"};
	static const std::array<const char*, 6> other{"hd", "bd", "h", "h", "l", "l"};
	return character ? human : other;
}

Levels levels(const play::Body& body, bool character, uint32_t cover) {
	Levels out{};
	if (body.empty) return out;
	for (size_t i = 0; i < 6; ++i) {
		const play::BodyPart& p = body.parts[i];
		if (p.state == 0 || p.max <= 0) continue;
		const float f = p.cur / p.max;
		if (f == 1.0f) continue;
		if (f <= 1.0f / p.max) out[i] = 3;
		else if (f <= 0.33f) out[i] = 2;
		else if (f < 0.75f) out[i] = 1;
	}
	if (character) {
		for (size_t i = 0; i < 6; ++i)
			if (cover & (1u << i)) out[i] = 0;
	} else {
		out[2] = out[3] = std::max(out[2], out[3]);
		out[4] = out[5] = std::max(out[4], out[5]);
	}
	return out;
}

uint32_t armourCover(const Database& db, const std::vector<std::string>& armors) {
	uint32_t cover = 0;
	for (const std::string& w : armors) {
		const DbRow* a = db.find("armors", gear::itemId(w).first);
		if (!a || Database::number(*a, "apply_wounds", 1) != 0) continue;
		switch (int(Database::number(*a, "type_id", -1))) {
		case 0: cover |= 1u; break;
		case 1: cover |= 0xEu; break;
		case 2: cover |= 0x30u; break;
		default: break;
		}
	}
	return cover;
}

std::vector<std::string> layerNames(const std::string& mask, const Levels& lv, bool character) {
	std::vector<std::string> out;
	const auto& codes = partCodes(character);
	for (size_t i = 0; i < 6; ++i)
		if (lv[i] != 0) out.push_back(mask + codes[i] + "w" + char('0' + lv[i]));
	return out;
}

static uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

void blendNative(std::vector<uint8_t>& dst, const uint8_t* src, size_t size, bool pnt3, bool bgra) {
	size_t at = 0, sp = 0;
	while (at + 16 <= dst.size() && sp + 4 <= size) {
		if (pnt3 && src[sp + 3] == 0) {
			const uint32_t skip = le32(src + sp);
			if (skip != 0) {
				at += skip;
				sp += 4;
				continue;
			}
		}
		if (sp + 16 > size) break;
		for (size_t pixel = 0; pixel < 4; ++pixel) {
			if (pnt3 && pixel == 0 && src[sp + 3] == 0) continue;
			const size_t from = sp + pixel * 4, to = at + pixel * 4;
			const int alpha = !pnt3 && pixel == 0 ? src[sp + 7] : src[from + 3];
			for (size_t c = 0; c < 4; ++c) {
				const size_t channel = bgra && c < 3 ? 2 - c : c;
				dst[to + c] = uint8_t(std::min(255, int(src[from + channel]) + ((int(dst[to + c]) * (255 - alpha)) >> 8)));
			}
		}
		at += 16;
		sp += 16;
	}
}

Image composeLayerFiles(const std::vector<Bytes>& files) {
	std::vector<uint8_t> pixels;
	int w = 0, h = 0;
	for (const Bytes& d : files) {
		if (d.empty()) continue;
		const Image img = mmp::decode(d);
		if (!img.valid()) continue;
		if (pixels.empty()) {
			w = img.width;
			h = img.height;
			pixels.assign(size_t(w) * h * 4, 0);
		} else if (img.width != w || img.height != h) {
			continue;  // "dimensions are incorrect"
		}
		const bool pnt3 = d.size() >= mmp::DATA_OFFSET && std::memcmp(d.data() + 16, "PNT3", 4) == 0;
		if (pnt3) blendNative(pixels, d.data() + mmp::DATA_OFFSET, d.size() - mmp::DATA_OFFSET, true, true);
		else blendNative(pixels, img.rgba().data(), img.rgba().size(), false, false);
	}
	if (pixels.empty()) return {};
	for (uint8_t& v : pixels) v = uint8_t((v >> 4) * 17);  // ARGB4444
	Image out;
	out.width = w;
	out.height = h;
	out.mips.push_back(std::move(pixels));
	mmp::generateMips(out);
	return out;
}

Image composeLayer(const GameData& data, const std::string& mask, const Levels& lv, bool character) {
	std::vector<Bytes> files;
	for (const std::string& name : layerNames(mask, lv, character)) {
		Bytes d;
		if (data.redress && data.redress->has(name + ".mmp")) d = data.redress->read(name + ".mmp");
		else if (data.textures && data.textures->has(name + ".mmp")) d = data.textures->read(name + ".mmp");
		files.push_back(std::move(d));
	}
	return composeLayerFiles(files);
}

std::array<float, 4> blendOver(const std::array<float, 4>& base, const std::array<float, 4>& wound) {
	const float a = wound[3] + base[3] * (1.0f - wound[3]);
	std::array<float, 4> out{0, 0, 0, a};
	for (size_t c = 0; c < 3; ++c)
		out[c] = (wound[c] * wound[3] + base[c] * base[3] * (1.0f - wound[3])) / std::max(a, 1e-8f);
	return out;
}
}  // namespace wounds
}  // namespace ei
