#pragma once
// WikiCampArt.gd: the camp's sprites cut for the wiki's workshop pages. Coordinates are in the
// original 256-unit sheet; the picture may be larger (the 800-unit sheets).
#include "EIFormats.h"

namespace ei::wiki::campart {
// The first mip as RGBA rows from the top (Image.flip_y of the stored lower-left picture).
inline Image crop(const GameData& game, const char* name, int x, int y, int w, int h) {
	const Image source = game.loadImage(name);
	Image out;
	if (!source.valid() || source.mips.empty() || w <= 0 || h <= 0) return out;
	const Bytes& pixels = source.mips[0];
	if (pixels.size() < size_t(source.width) * source.height * 4) return out;
	const float factor = float(source.width) / 256.0f;
	Bytes cut(size_t(w) * h * 4);
	for (int row = 0; row < h; ++row) {
		for (int column = 0; column < w; ++column) {
			// Nearest sample of the scaled sheet; the picture's rows run bottom up.
			const int sx = std::min(source.width - 1, int((x + column + 0.5f) * factor));
			const int sy = std::min(source.height - 1, int((y + row + 0.5f) * factor));
			const size_t from = size_t(source.height - 1 - sy) * source.width * 4 + size_t(sx) * 4;
			for (int c = 0; c < 4; ++c) cut[(size_t(row) * w + column) * 4 + c] = pixels[from + c];
		}
	}
	out.width = w;
	out.height = h;
	out.mips.push_back(std::move(cut));
	return out;
}

inline void blit(Image& target, const Image& tile, int atX, int atY, bool flipX = false, bool flipY = false) {
	Bytes& into = target.mips[0];
	const Bytes& from = tile.mips[0];
	for (int y = 0; y < tile.height; ++y) {
		for (int x = 0; x < tile.width; ++x) {
			const int tx = atX + x, ty = atY + y;
			if (tx < 0 || ty < 0 || tx >= target.width || ty >= target.height) continue;
			const int sx = flipX ? tile.width - 1 - x : x, sy = flipY ? tile.height - 1 - y : y;
			for (int c = 0; c < 4; ++c) into[(size_t(ty) * target.width + tx) * 4 + c] = from[(size_t(sy) * tile.width + sx) * 4 + c];
		}
	}
}

// WikiCampArt.panel: 200 x 400, the sheet's tile with its edges and corners.
inline Image panel(const GameData& game) {
	Image out;
	const Image tile = crop(game, "campinfo", 14, 14, 100, 100);
	if (!tile.valid()) return out;
	out.width = 200;
	out.height = 400;
	out.mips.emplace_back(size_t(200) * 400 * 4, uint8_t(0));
	for (int x = 0; x < 2; ++x) for (int y = 0; y < 4; ++y) blit(out, tile, x * 100, y * 100);
	const Image edge = crop(game, "campinfo", 233, 76, 21, 100);
	for (int y = 0; y < 4; ++y) {
		blit(out, edge, 179, y * 100);
		blit(out, edge, 0, y * 100, true);
	}
	const Image top = crop(game, "campinfo", 154, 2, 100, 30);
	blit(out, top, 100, 0);
	blit(out, top, 0, 0, true);
	blit(out, top, 0, 370, true, true);
	blit(out, top, 100, 370, false, true);
	return out;
}
// WikiWorkbench.frame: 400 x 400, the four quadrants of an interface board (camp1..camp4).
inline Image board(const GameData& game, const std::string& family) {
	Image out;
	out.width = 400;
	out.height = 400;
	out.mips.emplace_back(size_t(400) * 400 * 4, uint8_t(0));
	for (int quadrant = 0; quadrant < 4; ++quadrant) {
		const Image part = crop(game, (family + std::to_string(quadrant + 1)).c_str(), 28, 28, 200, 200);
		if (!part.valid()) return Image{};
		blit(out, part, (quadrant % 2) * 200, (quadrant / 2) * 200);
	}
	return out;
}
}  // namespace ei::wiki::campart
