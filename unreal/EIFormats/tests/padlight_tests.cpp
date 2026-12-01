#include "../EIFormats_padlight.h"
#include "ei_test.h"
using namespace ei::padlight;

EI_TEST_CASE(testPadLightReports, "pad_light: PadInput.health_colour and SDL's DualSense / DualShock 4 light bar reports") {
	// health_colour: green at full, yellow at half, red near empty, dim when fallen; 0.05 steps.
	const Rgb full = healthColour(1.0f), half = healthColour(0.5f), low = healthColour(0.1f), dead = healthColour(0.0f);
	CHECK(near(full.r, 0.1f, 1e-4f) && near(full.g, 0.9f, 1e-4f) && near(full.b, 0.15f, 1e-4f));
	CHECK(near(half.r, 1.0f, 1e-4f) && near(half.g, 0.75f, 1e-4f) && near(half.b, 0.05f, 1e-4f));
	CHECK(near(low.r, 1.0f, 1e-4f) && near(low.g, 0.25f, 1e-4f) && near(low.b, 0.05f, 1e-4f));  // 0.1 + 0.65 * 0.2 = 0.23 -> 0.25
	CHECK(near(dead.r, 0.15f, 1e-4f) && dead.g == 0.0f && dead.b == 0.0f);
	CHECK(healthColour(2.0f) == full && healthColour(-1.0f) == dead);
	// The pads with a light bar.
	CHECK(padOf(0x054C, 0x0CE6) == Pad::DualSense && padOf(0x054C, 0x09CC) == Pad::DualShock4);
	CHECK(padOf(0x045E, 0x0B13) == Pad::None && padOf(0x054C, 0x1234) == Pad::None);
	// SDL_crc32's check value.
	const char* nine = "123456789";
	CHECK(crc32(0, reinterpret_cast<const uint8_t*>(nine), 9) == 0xCBF43926u);
	const Rgb c{1.0f, 0.5f, 0.0f};
	// DualSense USB: report 0x02, 48 bytes, light bar enable only, colour at 45..47.
	const auto usb5 = report(Pad::DualSense, false, c);
	CHECK(usb5.size() == 48 && usb5[0] == 0x02 && usb5[1] == 0x00 && usb5[2] == 0x04);
	CHECK(usb5[45] == 255 && usb5[46] == 128 && usb5[47] == 0);
	// DualSense Bluetooth: report 0x31, 78 bytes, the same effects two bytes in, CRC over 0xA2 + 74 bytes.
	const auto bt5 = report(Pad::DualSense, true, c);
	CHECK(bt5.size() == 78 && bt5[0] == 0x31 && bt5[1] == 0x02 && bt5[3] == 0x04 && bt5[46] == 255 && bt5[47] == 128);
	const uint8_t header = 0xA2;
	const uint32_t crc5 = crc32(crc32(0, &header, 1), bt5.data(), 74);
	CHECK(bt5[74] == uint8_t(crc5) && bt5[75] == uint8_t(crc5 >> 8) && bt5[76] == uint8_t(crc5 >> 16) && bt5[77] == uint8_t(crc5 >> 24));
	// DualShock 4 USB: report 0x05, 32 bytes, flags 0x02, colour at 6..8, rumble bytes untouched.
	const auto usb4 = report(Pad::DualShock4, false, c);
	CHECK(usb4.size() == 32 && usb4[0] == 0x05 && usb4[1] == 0x02 && usb4[4] == 0 && usb4[5] == 0);
	CHECK(usb4[6] == 255 && usb4[7] == 128 && usb4[8] == 0);
	// DualShock 4 Bluetooth: report 0x11, 78 bytes, colour at 8..10, sealed.
	const auto bt4 = report(Pad::DualShock4, true, c);
	CHECK(bt4.size() == 78 && bt4[0] == 0x11 && bt4[1] == 0xC4 && bt4[3] == 0x02 && bt4[8] == 255 && bt4[9] == 128 && bt4[10] == 0);
	const uint32_t crc4 = crc32(crc32(0, &header, 1), bt4.data(), 74);
	CHECK(bt4[74] == uint8_t(crc4) && bt4[77] == uint8_t(crc4 >> 24));
	CHECK(report(Pad::None, false, c).empty());
}
