#pragma once
// Wound marks on damaged body parts (game/unit_wounds.gd UnitWounds, the
// original figure's second texture stage). A level per body part from its
// health fraction picks the layers "<mask><part code>w<level>.mmp", composed
// by the original MMX composer over a transparent image and truncated to
// ARGB4444; the figure blends that layer source-over its skin in encoded
// (display) colour with the same UVs.
#include "EIFormats.h"

#include <array>
#include <string>
#include <vector>

namespace ei {
namespace wounds {
using Levels = std::array<uint8_t, 6>;

// Characters (race type 0x32) and other units: hd bd lh rh ll rl / hd bd h h l l.
const std::array<const char*, 6>& partCodes(bool character);

// UnitWounds.levels: f = cur / max of each present part (state != 0, max > 0);
// f == 1 -> 0, f <= 1 / max -> 3, f <= 0.33 -> 2, f < 0.75 -> 1, else 0.
// Characters zero the parts in Cover (bits 0..5, armourCover); other units
// take the worse of both arms and of both legs.
Levels levels(const play::Body& body, bool character, uint32_t cover = 0);

// The worn armours whose "apply_wounds" is 0 hide their part's wounds:
// type_id 0 (helm) the head, 1 (plate) torso and arms, 2 (leggings) the legs.
// Names may carry ".material", "|spell" or "@slot" suffixes.
uint32_t armourCover(const Database& db, const std::vector<std::string>& armors);

// The layer names (no extension) drawn for the levels, in part order;
// paired creature layers are listed twice, as in the original.
std::vector<std::string> layerNames(const std::string& mask, const Levels& lv, bool character);

// _blend_native: the native composer over 16-byte (four pixel) blocks. PNT3
// sources hold BGRA with a nonzero alpha-0 dword skipping that many bytes and
// a zero dword at a block start leaving the first pixel; dst = min(255,
// src + dst x (255 - a) >> 8). Unpacked RGBA sources use the second pixel's
// alpha for the first pixel, as the DLL does.
void blendNative(std::vector<uint8_t>& dst, const uint8_t* src, size_t size, bool pnt3, bool bgra);

// _compose_layer over the given layer files (empty entries are missing):
// RGBA8 at the first decodable layer's size, layers of another size skipped,
// truncated to ARGB4444 and given its own box mips. Invalid when none decodes.
Image composeLayerFiles(const std::vector<Bytes>& files);
// The layers read from redress.res, else textures.res. Invalid when no part
// is wounded or no layer is present.
Image composeLayer(const GameData& data, const std::string& mask, const Levels& lv, bool character);

// ei_unit_wound (unit_model.gd WOUND_FETCH): source-over in encoded colour;
// returns the encoded RGB and the alpha. Base/wound are 0..1 encoded values.
std::array<float, 4> blendOver(const std::array<float, 4>& baseEncoded, const std::array<float, 4>& wound);
}  // namespace wounds
}  // namespace ei
