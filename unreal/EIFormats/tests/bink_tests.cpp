// Bink 1 movies (ei/bink.gd EIBink, ei/bink_audio.gd EIBinkAudio): a
// synthetic 16x16 movie written bit by bit (fill, skip and pattern blocks,
// swapped chroma planes, an audio track), the IDCT and the bundle lengths.
// The original movies are checked against FFmpeg with tools/bink_probe.cpp.
#include "../EIFormats_bink.h"
#include "ei_test.h"

#include <algorithm>
#include <cstring>

using namespace ei;

namespace {
struct BitWriter {
	Bytes b;
	size_t n = 0;
	void put(uint32_t v, int bits) {
		for (int k = 0; k < bits; ++k, ++n) {
			if ((n >> 3) >= b.size()) b.push_back(0);
			if ((v >> k) & 1) b[n >> 3] |= uint8_t(1 << (n & 7));
		}
	}
	void align32() {
		while (n & 31) put(0, 1);
	}
};

void put32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }

// One plane of a Bink 'i' frame: every bundle tree is the identity (vlc 0),
// all values come in the first block row. `types` / `colors` / `patterns`
// per block in order; the other bundles are empty.
void plane(BitWriter& w, int pw, int bw, const std::vector<int>& types, const std::vector<int>& colors,
	const std::vector<int>& patterns) {
	const auto len = bink::bundleBits(std::max(pw, 8), bw);
	for (int b = 0; b < bink::NB_SRC; ++b) {
		if (b == bink::B_COLORS) {
			for (int i = 0; i < 16; ++i) w.put(0, 4);
		}
		if (b != bink::B_INTRA_DC && b != bink::B_INTER_DC) w.put(0, 4);
	}
	// block types: listed one by one (the identity tree: 4 bits each)
	w.put(uint32_t(types.size()), len[bink::B_TYPES]);
	w.put(0, 1);
	for (int t : types) w.put(uint32_t(t), 4);
	w.put(0, len[bink::B_SUB]);
	w.put(uint32_t(colors.size()), len[bink::B_COLORS]);
	if (!colors.empty()) {
		w.put(0, 1);
		for (int c : colors) {
			w.put(uint32_t(c >> 4), 4);
			w.put(uint32_t(c & 15), 4);
		}
	}
	w.put(uint32_t(patterns.size()), len[bink::B_PATTERN]);
	for (int p : patterns) {
		w.put(uint32_t(p & 15), 4);
		w.put(uint32_t(p >> 4), 4);
	}
	for (int b : {bink::B_XOFF, bink::B_YOFF, bink::B_INTRA_DC, bink::B_INTER_DC, bink::B_RUN}) w.put(0, len[b]);
	w.align32();
}

// A frame packet: the audio packet, the chroma offset, Y, then the chroma
// planes in stream order (from 'h' on the first one is V).
Bytes frame(const Bytes& audio, const std::vector<int>& yTypes, const std::vector<int>& yColors, const std::vector<int>& yPatterns,
	const std::vector<int>& vTypes, const std::vector<int>& vColors, const std::vector<int>& uTypes, const std::vector<int>& uColors) {
	BitWriter w;
	w.put(0, 32);
	plane(w, 16, 2, yTypes, yColors, yPatterns);
	plane(w, 8, 1, vTypes, vColors, {});
	plane(w, 8, 1, uTypes, uColors, {});
	Bytes out;
	put32(out, uint32_t(audio.size()));
	out.insert(out.end(), audio.begin(), audio.end());
	out.insert(out.end(), w.b.begin(), w.b.end());
	return out;
}

Bytes movie(const std::vector<Bytes>& frames, int w = 16, int h = 16) {
	Bytes f{'B', 'I', 'K', 'i'};
	put32(f, 0);  // file size - 8, below
	put32(f, uint32_t(frames.size()));
	put32(f, 0);
	put32(f, 0);
	put32(f, uint32_t(w));  // width
	put32(f, uint32_t(h));  // height
	put32(f, 15);  // fps 15 / 1
	put32(f, 1);
	put32(f, 0);  // flags
	put32(f, 1);  // one audio track
	put32(f, 0);  // its largest decoded size
	f.push_back(uint8_t(22050 & 255));
	f.push_back(uint8_t(22050 >> 8));
	f.push_back(0);  // flags: mono, RDFT
	f.push_back(0);
	put32(f, 7);  // track id
	uint32_t at = uint32_t(f.size() + 4 * frames.size());
	for (size_t i = 0; i < frames.size(); ++i) {
		put32(f, at | (i == 2 ? 1u : 0u));  // frame 2 is a keyframe
		at += uint32_t(frames[i].size());
	}
	for (const Bytes& fr : frames) f.insert(f.end(), fr.begin(), fr.end());
	const uint32_t size = uint32_t(f.size() - 8);
	std::memcpy(&f[4], &size, 4);
	return f;
}

int px(const bink::Movie& m, int planeIdx, int x, int y) { return m.plane(planeIdx)[y * m.stride(planeIdx) + x]; }

bool blockIs(const bink::Movie& m, int x0, int y0, int v) {
	for (int y = y0; y < y0 + 8; ++y) {
		for (int x = x0; x < x0 + 8; ++x) {
			if (px(m, 0, x, y) != v) return false;
		}
	}
	return true;
}
}  // namespace

EI_TEST_CASE(binkSyntheticMovie, "bink synthetic movie") {
	// The audio packet: its decoded size, then one RDFT block whose only
	// coefficient is c0 = 3200 (power 23): x[t] = c0 root / 2, 100 in PCM.
	BitWriter a;
	a.put(0, 32);
	a.put(23, 5);
	a.put(3200, 23);
	a.put(0, 1);
	while (a.b.size() < 204) a.put(0, 8);
	const std::vector<int> fill{6, 6, 6, 6};
	const std::vector<int> skip{0, 0, 0, 0};
	std::vector<Bytes> frames;
	frames.push_back(frame(a.b, fill, {200, 50, 120, 16}, {}, {6}, {160}, {6}, {90}));
	frames.push_back(frame({}, skip, {}, {}, {0}, {}, {0}, {}));
	// a pattern block (rows 0x0F / 0xF0 of colours 10 / 250), the rest kept
	frames.push_back(frame({}, {8, 0, 0, 0}, {10, 250}, {0x0F, 0xF0, 0x0F, 0xF0, 0x0F, 0xF0, 0x0F, 0xF0}, {0}, {}, {0}, {}));
	bink::Movie m;
	CHECK(m.open(movie(frames)));
	CHECK(m.width == 16 && m.height == 16 && m.frameCount == 3 && m.revision == 'i');
	CHECK(near(float(m.fps()), 15.0f));
	CHECK(m.tracks.size() == 1 && m.tracks[0].rate == 22050 && m.tracks[0].channels == 1 && !m.tracks[0].dct && m.tracks[0].id == 7);
	CHECK(m.keyframe(0) && !m.keyframe(1) && m.keyframe(2));
	CHECK(m.stride(0) == 16 && m.stride(1) == 16);

	CHECK(m.decode(0));
	CHECK(blockIs(m, 0, 0, 200) && blockIs(m, 8, 0, 50) && blockIs(m, 0, 8, 120) && blockIs(m, 8, 8, 16));
	// from revision 'h' the first chroma plane in the stream is V
	CHECK(px(m, 1, 3, 3) == 90 && px(m, 2, 3, 3) == 160);
	std::vector<uint8_t> rgba(16 * 16 * 4);
	m.bgra(rgba.data());
	uint8_t r, g, b;
	bink::yuvToRgb(200, 90, 160, r, g, b);
	CHECK(rgba[0] == b && rgba[1] == g && rgba[2] == r && rgba[3] == 255);

	CHECK(m.decode(1));  // all skipped: the picture stays
	CHECK(blockIs(m, 0, 0, 200) && blockIs(m, 8, 8, 16) && px(m, 1, 7, 7) == 90 && px(m, 2, 0, 0) == 160);

	CHECK(m.decode(2));
	CHECK(blockIs(m, 8, 0, 50) && blockIs(m, 0, 8, 120));
	CHECK(px(m, 0, 0, 0) == 250 && px(m, 0, 3, 0) == 250 && px(m, 0, 4, 0) == 10 && px(m, 0, 7, 0) == 10);
	CHECK(px(m, 0, 0, 1) == 10 && px(m, 0, 4, 1) == 250 && px(m, 0, 7, 7) == 250);

	// the audio: one block of n - n / 16 = 960 samples; the second block
	// runs out of data and is dropped
	const Bytes pkt = m.audioPacket(0);
	CHECK(pkt.size() == 204);
	CHECK(m.audioPacket(1).empty());
	bink::Audio audio(m.tracks[0], m.revision);
	CHECK(audio.supported && audio.rate == 22050 && audio.channels == 1);
	std::vector<int16_t> pcm;
	audio.decode(pkt, pcm);
	CHECK(pcm.size() == 960);
	CHECK(!pcm.empty() && std::all_of(pcm.begin(), pcm.end(), [](int16_t s) { return s == 100; }));

	bink::Movie bad;
	CHECK(!bad.open(Bytes{'B', 'I', 'K', 'b', 0, 0}));
	CHECK(!bad.error.empty());
}

EI_TEST_CASE(binkTruncatedFrame, "bink truncated frame is refused (AUD-4d990ca)") {
	// Two frames, the second packet cut off the file: it opens with both entries, the first decodes, the second
	// is refused and the first picture stays (the clamped remainder decoded as a frame turned luma 200 into 90).
	const std::vector<int> fill{6, 6, 6, 6};
	std::vector<Bytes> frames;
	frames.push_back(frame({}, fill, {200, 50, 120, 16}, {}, {6}, {160}, {6}, {90}));
	frames.push_back(frame({}, fill, {30, 30, 30, 30}, {}, {6}, {100}, {6}, {100}));
	Bytes whole = movie(frames);
	bink::Movie intact;
	CHECK(intact.open(whole) && intact.decode(0) && intact.decode(1) && !intact.truncated(1));
	CHECK(blockIs(intact, 0, 0, 30));
	Bytes cutFile(whole.begin(), whole.end() - std::ptrdiff_t(frames[1].size()));
	bink::Movie m;
	CHECK(m.open(cutFile));
	CHECK(m.frameCount == 2 && !m.truncated(0) && m.truncated(1));
	CHECK(m.decode(0) && blockIs(m, 0, 0, 200));
	CHECK(!m.decode(1));
	CHECK(m.error == "truncated frame");
	CHECK(blockIs(m, 0, 0, 200) && blockIs(m, 8, 8, 16));
	// Half a packet left: still cut.
	Bytes half(whole.begin(), whole.end() - std::ptrdiff_t(frames[1].size() / 2));
	bink::Movie h;
	CHECK(h.open(half) && h.truncated(1) && h.decode(0) && !h.decode(1) && blockIs(h, 0, 0, 200));
}

EI_TEST_CASE(binkLoopFoldsEveryPeriod, "AUD-d593d99: a looping film folds every elapsed loop at once") {
	// A 25 fps four-second loop sampled 13 s after its start: three loops gone, frame 25.
	bink::LoopClock c = bink::foldLoop(13.0, 0.0, 100, 25.0);
	CHECK(c.periods == 3 && c.start == 12.0 && c.frame == 25);
	// The next tick is inside the same loop (before: the clock stayed loops behind and reset the decoder again).
	const bink::LoopClock next = bink::foldLoop(13.05, c.start, 100, 25.0);
	CHECK(next.periods == 0 && next.start == c.start && next.frame == 26);
	// Crdt's 20 s background resumed at 65 s: three loops and a quarter, frame 75 once.
	c = bink::foldLoop(65.0, 0.0, 300, 15.0);
	CHECK(c.periods == 3 && c.frame == 75 && bink::foldLoop(65.05, c.start, 300, 15.0).periods == 0);
	// An ordinary single wrap, and no wrap.
	c = bink::foldLoop(4.02, 0.0, 100, 25.0);
	CHECK(c.periods == 1 && c.start == 4.0 && c.frame == 0);
	c = bink::foldLoop(3.0, 0.0, 100, 25.0);
	CHECK(c.periods == 0 && c.start == 0.0 && c.frame == 75);
	CHECK(bink::foldLoop(5.0, 0.0, 0, 25.0).periods == 0);  // no frames: nothing folded
}

EI_TEST_CASE(binkAudioStreamsAhead, "AUD-be158a4: a film's sound track is decoded two seconds ahead of the picture") {
	using ei::bink::audioFramesDue;
	// Before the first frame: the first two seconds (15 fps: 30 packets), not the whole track.
	CHECK(audioFramesDue(-1, 15.0, 3000) == 30);
	CHECK(audioFramesDue(0, 15.0, 3000) == 31);
	CHECK(audioFramesDue(100, 15.0, 3000) == 131);
	// A fractional rate rounds the lead up; the end of the film caps it.
	CHECK(audioFramesDue(0, 29.97, 3000) == 61);
	CHECK(audioFramesDue(2990, 15.0, 3000) == 3000);
	CHECK(audioFramesDue(10, 15.0, 20) == 20);
	// No rate known: everything at once (as before); no frames: nothing.
	CHECK(audioFramesDue(-1, 0.0, 50) == 50);
	CHECK(audioFramesDue(-1, 15.0, 0) == 0);
}

EI_TEST_CASE(binkIdctAndBundles, "bink idct and bundle lengths") {
	int32_t block[64] = {};
	block[0] = 800;  // DC only: (800 + 127) >> 8 everywhere
	uint8_t out[8 * 10];
	std::memset(out, 7, sizeof(out));
	bink::idct(block, out, 10, false);
	CHECK(out[0] == 3 && out[7] == 3 && out[70] == 3 && out[77] == 3 && out[8] == 7);
	bink::idct(block, out, 10, true);
	CHECK(out[0] == 6 && out[77] == 6);
	// a horizontal cosine: the row keeps its sign pattern
	std::memset(block, 0, sizeof(block));
	block[0] = 128 * 256;
	block[1] = 64 * 256;
	bink::idct(block, out, 10, false);
	CHECK(out[0] > out[3] && out[3] > out[4] && out[4] > out[7] && out[0] == out[70]);

	auto l = bink::bundleBits(16, 2);
	CHECK(l[bink::B_TYPES] == 10 && l[bink::B_COLORS] == 10 && l[bink::B_PATTERN] == 10 && l[bink::B_RUN] == 10);
	l = bink::bundleBits(640, 80);
	CHECK(l[bink::B_TYPES] == 10 && l[bink::B_SUB] == 10 && l[bink::B_COLORS] == 13 && l[bink::B_PATTERN] == 11 && l[bink::B_RUN] == 13);

	uint8_t r, g, b;
	bink::yuvToRgb(16, 128, 128, r, g, b);
	CHECK(r == 0 && g == 0 && b == 0);
	bink::yuvToRgb(235, 128, 128, r, g, b);
	CHECK(r == 255 && g == 255 && b == 255);
	bink::yuvToRgb(81, 90, 240, r, g, b);  // BT.601 red
	CHECK(r > 240 && g < 10 && b < 10);
}

EI_TEST_CASE(binkEndedBundleStaysInBuffer, "PAR-121e2b6: a bundle ended for the plane is not read past its buffer") {
	// 296x64 Y: 37x8 raw blocks (type 9 takes 64 colours each), the colour count 0 in row 0. Row 7 starts at colour
	// 37*7*64 = 16576 > BUNDLE_CAP (16512); that row still ends inside the 16512+64*39 buffer, so the unfixed decoder
	// reads nothing out of bounds here, but one more row would.
	const int bw = 37;
	const auto len = bink::bundleBits(296, bw);
	BitWriter w;
	w.put(0, 32);  // 'i': chroma offset
	for (int b = 0; b < bink::NB_SRC; ++b) {
		if (b == bink::B_COLORS) for (int i = 0; i < 16; ++i) w.put(0, 4);
		if (b != bink::B_INTRA_DC && b != bink::B_INTER_DC) w.put(0, 4);
	}
	w.put(uint32_t(bw * 8), len[bink::B_TYPES]);  // every type in row 0, filled
	w.put(1, 1);
	w.put(9, 4);
	for (int b = bink::B_SUB; b < bink::NB_SRC; ++b) w.put(0, len[b]);  // colours and the rest: ended
	w.align32();
	Bytes pkt;
	put32(pkt, 0);  // no audio
	pkt.insert(pkt.end(), w.b.begin(), w.b.end());
	bink::Movie m;
	CHECK(m.open(movie({pkt}, 296, 64)));
	CHECK(!m.decode(0));  // before: true, no error
	CHECK(m.error == "bundle read past its end");
}
