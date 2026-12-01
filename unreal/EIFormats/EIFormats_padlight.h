#pragma once
// Option pad_light (platform/pad_input.gd light / health_colour, game/pad_field.gd
// _light_poll): a DualSense's or DualShock 4's light bar follows the leader's health.
// Godot sets it through SDL (Input.set_joy_light); Unreal's GameInput has no light
// call, so the port writes SDL's own HID output reports (SDL_hidapi_ps5.c / _ps4.c):
// only the light bar's enable bit, so rumble and the player LEDs are left as they are.
// Header only.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ei::padlight {

struct Rgb {
	float r = 0, g = 0, b = 0;
	bool operator==(const Rgb& o) const { return r == o.r && g == o.g && b == o.b; }
	bool operator!=(const Rgb& o) const { return !(*this == o); }
};

inline float snap(float v) { return std::round(v / 0.05f) * 0.05f; }

// PadInput.health_colour: green, through yellow, to red; a fallen leader dims it.
inline Rgb healthColour(float share) {
	share = std::clamp(share, 0.0f, 1.0f);
	if (share <= 0.0f) return {0.15f, 0.0f, 0.0f};
	const auto lerp = [](Rgb a, Rgb b, float t) { return Rgb{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; };
	const Rgb red{1.0f, 0.1f, 0.05f}, yellow{1.0f, 0.75f, 0.05f}, green{0.1f, 0.9f, 0.15f};
	const Rgb c = share < 0.5f ? lerp(red, yellow, std::clamp(share * 2.0f, 0.0f, 1.0f)) : lerp(yellow, green, (share - 0.5f) * 2.0f);
	return {snap(c.r), snap(c.g), snap(c.b)};
}
// _light_poll without a leader: the HUD's dim bronze.
inline Rgb noLeader() { return {0.45f, 0.3f, 0.1f}; }

inline uint8_t byteOf(float v) { return uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); }

// Sony's vendor and the pads with a light bar.
constexpr uint16_t Sony = 0x054C;
enum class Pad { None, DualSense, DualShock4 };
inline Pad padOf(uint16_t vendor, uint16_t product) {
	if (vendor != Sony) return Pad::None;
	if (product == 0x0CE6 || product == 0x0DF2) return Pad::DualSense;  // DualSense, DualSense Edge
	if (product == 0x05C4 || product == 0x09CC || product == 0x0BA0) return Pad::DualShock4;  // DS4 v1, v2, wireless adapter
	return Pad::None;
}

// The CRC-32 Bluetooth reports carry (SDL_crc32: reflected, polynomial 0xEDB88320).
inline uint32_t crc32(uint32_t crc, const uint8_t* data, size_t size) {
	crc = ~crc;
	for (size_t i = 0; i < size; ++i) {
		crc ^= data[i];
		for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}
inline void sealBluetooth(std::vector<uint8_t>& report) {
	const uint8_t header = 0xA2;  // HID output over Bluetooth
	uint32_t crc = crc32(0, &header, 1);
	crc = crc32(crc, report.data(), report.size() - 4);
	for (int i = 0; i < 4; ++i) report[report.size() - 4 + i] = uint8_t(crc >> (8 * i));
}

// The output report setting only the light bar. bluetooth: the 78-byte report with its CRC.
inline std::vector<uint8_t> report(Pad pad, bool bluetooth, Rgb colour) {
	const uint8_t r = byteOf(colour.r), g = byteOf(colour.g), b = byteOf(colour.b);
	std::vector<uint8_t> out;
	if (pad == Pad::DualSense) {
		// DS5EffectsState_t: ucEnableBits2 0x04 lights the bar; ucLedRed / Green / Blue at 44..46.
		out.assign(bluetooth ? 78 : 48, 0);
		const size_t at = bluetooth ? 2 : 1;
		out[0] = bluetooth ? 0x31 : 0x02;
		if (bluetooth) out[1] = 0x02;
		out[at + 1] = 0x04;
		out[at + 44] = r;
		out[at + 45] = g;
		out[at + 46] = b;
	} else if (pad == Pad::DualShock4) {
		// 0x02 in the flags byte: light bar only (0x01 rumble and 0x04 flash are left alone).
		out.assign(bluetooth ? 78 : 32, 0);
		const size_t at = bluetooth ? 6 : 4;
		out[0] = bluetooth ? 0x11 : 0x05;
		if (bluetooth) {
			out[1] = 0xC4;  // HID + CRC, 4 ms
			out[3] = 0x02;
		} else {
			out[1] = 0x02;
			out[2] = 0x04;
		}
		out[at + 2] = r;
		out[at + 3] = g;
		out[at + 4] = b;
	}
	if (bluetooth && !out.empty()) sealBluetooth(out);
	return out;
}

}  // namespace ei::padlight
