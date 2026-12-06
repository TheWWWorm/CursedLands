#pragma once
// Bink 1 movies (movies/*.bik): the remake's ei/bink.gd EIBink (container and
// video) and ei/bink_audio.gd EIBinkAudio (RDFT / DCT audio). Both follow
// FFmpeg's libavformat/bink.c, libavcodec/bink.c, binkdsp.c and binkaudio.c
// (LGPL-2.1); the tables come from libavcodec/binkdata.h.
#include "EIFormats.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace ei {
namespace bink {
struct AudioTrack {
	int rate = 22050;
	int flags = 0;
	int channels = 1;
	bool dct = false;
	uint32_t id = 0;
};

// Bundle ids (FFmpeg enum Sources).
enum Bundle : int { B_TYPES, B_SUB, B_COLORS, B_PATTERN, B_XOFF, B_YOFF, B_INTRA_DC, B_INTER_DC, B_RUN, NB_SRC };
// _init_lengths: the bit length of each bundle's count field for a plane
// `w` pixels wide (at least 8) of `bw` 8x8 blocks.
std::array<int, NB_SRC> bundleBits(int w, int bw);
// binkdsp's IDCT of a natural-order 8x8 block into bytes (wrapping like
// FFmpeg's uint8_t), written (add false) or added.
void idct(const int32_t* block, uint8_t* dst, int stride, bool add);
// BT.601 limited range to RGB (the movie player's shader, in integers).
void yuvToRgb(int y, int u, int v, uint8_t& r, uint8_t& g, uint8_t& b);

// EIBink: open() parses the header and the frame index; decode() decodes
// the frames in order (inter frames use the previous picture).
class Movie {
public:
	bool open(Bytes file);
	int width = 0, height = 0, frameCount = 0, fpsNum = 25, fpsDen = 1;
	int revision = 0;  // the 4th signature byte ('f', 'i', ...)
	uint32_t videoFlags = 0;
	std::vector<AudioTrack> tracks;
	std::string error;  // the last decode problem (the frame is still produced)

	double fps() const { return double(fpsNum) / double(fpsDen > 0 ? fpsDen : 1); }
	bool keyframe(int i) const { return i >= 0 && i < frameCount && keys[i] != 0; }
	size_t frameSize(int i) const { return offsets[i + 1] - offsets[i]; }
	// Frame i's packet runs past the end of the file's bytes: decode(i) fails and keeps the picture.
	bool truncated(int i) const { return i >= 0 && i < frameCount && cut[size_t(i)] != 0; }
	// The audio packet of `track` in frame i (without its size field); empty
	// when the frame has none.
	Bytes audioPacket(int i, int track = 0) const;
	// Decodes frame i (in order); false when it had an error.
	bool decode(int i);
	// The current picture: plane 0 Y, 1 U, 2 V (half size), 3 alpha.
	const uint8_t* plane(int i) const { return cur[i].data(); }
	int stride(int i) const { return strides[i]; }
	// The current picture as BGRA (width x height x 4 bytes).
	void bgra(uint8_t* out) const;

private:
	Bytes file;
	std::vector<uint32_t> offsets;  // frameCount + 1
	std::vector<uint8_t> keys;
	std::vector<uint8_t> cut;  // per frame: its packet ends past the file's bytes
	std::array<std::vector<uint8_t>, 4> cur, prev;
	std::array<int, 4> strides{};
	bool alpha = false, swap = false, fatal = false;
	// Bit reader over the current packet (padded).
	std::vector<uint8_t> d;
	size_t p = 0;
	std::array<std::vector<int32_t>, NB_SRC> bd;
	std::array<int, NB_SRC> dec{}, ptr{}, len{};
	std::vector<uint16_t> trees;  // 32 trees x 128: (symbol << 4) | code length
	int colLast = 0;
	std::vector<int> coord;
	int coordStride = -1;
	std::array<int32_t, 64> blk{};
	std::array<int32_t, 64> ublock{};
	std::array<int, 128> cl{}, ml{};
	std::array<int, 64> cidx{}, nz{};
	int ccount = 0;

	uint32_t peek() const;
	int bits(int n);
	int bit();
	void readTree(int slot);
	int huff(int slot);
	int count(int b);
	void readBlockTypes(int b);
	void readValues(int b, bool isSigned);
	void readPatterns(int b);
	void readColors(int b);
	void readDcs(int b, int hasSign);
	void readRowBundles();
	void readDct(const int32_t* quant);
	void readResidue(int masks);
	void decodePlane(int idx, bool chroma);
	void align32() { if (p & 31) p += 32 - (p & 31); }
};

// EIBinkAudio: one packet per video frame -> interleaved 16-bit PCM.
class Audio {
public:
	Audio(const AudioTrack& track, int revision = 'i');
	int rate = 22050, channels = 1;
	bool supported = true;
	// Appends the packet's samples to `pcm`.
	void decode(const Bytes& packet, std::vector<int16_t>& pcm);

private:
	int n = 0, ov = 0, nb = 0, decodeChannels = 1;
	double root = 0.0;
	bool first = true, versionB = false, dct = false;
	std::vector<double> qt, prevSamples, coef, out, quant, re, im, tc, ts, wc, ws;
	std::vector<int> bands, rev;
	Bytes d;
	size_t p = 0;

	int bits(int n);
	double readFloat();
	bool decodeBlock(size_t nbits, std::vector<int16_t>& pcm);
	bool decodeCoefficients(size_t nbits);
	void inverseRdft();
	void inverseDct();
	void inverseFft();
};
// MoviePlayer.loop's clock (movie_player.gd: _clock = fmod(_clock, frames / fps)): a looping film started at start and
// sampled at now has every whole loop removed at once (AUD-d593d99, AUD-d98a33a: one loop was taken per tick, so a
// stall of several loops reset the decoder and decoded the same frames again on each following tick). periods: the
// loops folded; start: the new start; frame: the frame to show.
// The sound track is decoded ahead of the picture, not in one piece before the first frame (AUD-be158a4: the base
// intro's whole track, 14 MB of PCM, took about 100 ms on the game thread before anything showed). With frame `shown`
// on screen, the audio packets of every frame up to `lead` seconds later are due (the count from frame 0), at most
// the film's length; before the first frame (shown -1) the first `lead` seconds.
inline int audioFramesDue(int shown, double fps, int frameCount, double lead = 2.0) {
	if (frameCount <= 0) return 0;
	const int ahead = fps > 0 ? int(std::ceil(fps * lead)) : frameCount;
	return std::min(frameCount, std::max(shown, -1) + 1 + ahead);
}

struct LoopClock {
	double start = 0;
	int frame = 0;
	int periods = 0;
};
inline LoopClock foldLoop(double now, double start, int frames, double fps) {
	LoopClock c;
	c.start = start;
	if (frames <= 0 || fps <= 0) return c;
	const double duration = double(frames) / fps;
	const double elapsed = now - start;
	if (elapsed >= duration) {
		c.periods = int(elapsed / duration);
		c.start = start + double(c.periods) * duration;
	}
	c.frame = elapsed < 0 ? 0 : int((now - c.start) * fps);
	if (c.frame >= frames) {  // rounding at the boundary
		c.frame = 0;
		c.start += duration;
		++c.periods;
	}
	return c;
}
}  // namespace bink
}  // namespace ei
