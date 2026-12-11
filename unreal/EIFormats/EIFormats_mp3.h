#pragma once
#include <cstddef>
#include <cstdint>

namespace ei {
namespace mp3 {
// An MPEG audio stream's length from its frame headers alone, without decoding (AUD-cabb7c9: a voiced phrase's
// length is known at once while its samples decode off the game thread). Frames are counted as the decoder walks
// them: an ID3v2 tag is skipped, a byte that does not start a frame is passed over, a free-format frame (bitrate 0)
// is not supported. samples is per channel.
struct Length {
	long long frames = 0, samples = 0;
	int rate = 0, channels = 0;
	double seconds() const { return rate > 0 ? double(samples) / rate : 0.0; }
};

struct Header {
	int bytes = 0, samples = 0, rate = 0, channels = 0;
};

// The frame header at p (4 bytes), or false.
inline bool header(const uint8_t* p, Header& out) {
	if (p[0] != 0xFF || (p[1] & 0xE0) != 0xE0) return false;
	const int version = (p[1] >> 3) & 3;  // 3 MPEG-1, 2 MPEG-2, 0 MPEG-2.5
	const int layer = (p[1] >> 1) & 3;    // 1 III, 2 II, 3 I
	const int bitrateIndex = p[2] >> 4, rateIndex = (p[2] >> 2) & 3, padding = (p[2] >> 1) & 1;
	if (version == 1 || layer == 0 || bitrateIndex == 0 || bitrateIndex == 15 || rateIndex == 3) return false;
	static const int kbps[2][3][15] = {
		{{0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448},
		 {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384},
		 {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320}},
		{{0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256},
		 {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160},
		 {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160}}};
	static const int rates[3][3] = {{44100, 48000, 32000}, {22050, 24000, 16000}, {11025, 12000, 8000}};
	const bool mpeg1 = version == 3;
	const int l = 3 - layer;  // 0 I, 1 II, 2 III
	const int bitrate = kbps[mpeg1 ? 0 : 1][l][bitrateIndex] * 1000;
	const int rate = rates[mpeg1 ? 0 : version == 2 ? 1 : 2][rateIndex];
	if (l == 0) {
		out.samples = 384;
		out.bytes = (12 * bitrate / rate + padding) * 4;
	} else {
		out.samples = l == 2 && !mpeg1 ? 576 : 1152;
		out.bytes = (l == 2 && !mpeg1 ? 72 : 144) * bitrate / rate + padding;
	}
	out.rate = rate;
	out.channels = (p[3] >> 6) == 3 ? 1 : 2;
	return out.bytes >= 4;
}

// The stream's frames from its headers; false when none is found.
inline bool length(const uint8_t* data, size_t size, Length& out) {
	out = Length();
	size_t at = 0;
	if (size >= 10 && data[0] == 'I' && data[1] == 'D' && data[2] == '3') {
		const size_t tag = (size_t(data[6] & 0x7F) << 21) | (size_t(data[7] & 0x7F) << 14) | (size_t(data[8] & 0x7F) << 7) | size_t(data[9] & 0x7F);
		at = 10 + tag + ((data[5] & 0x10) ? 10 : 0);
	}
	Header h;
	while (at + 4 <= size) {
		if (!header(data + at, h) || at + size_t(h.bytes) > size) {
			++at;
			continue;
		}
		if (out.frames == 0) {
			out.rate = h.rate;
			out.channels = h.channels;
		}
		++out.frames;
		out.samples += h.samples;
		at += size_t(h.bytes);
	}
	return out.frames > 0;
}
}  // namespace mp3
}  // namespace ei
