// Decodes one Bink 1 movie with EIFormats_bink and reports its header, the
// decode time and errors; optionally writes the frames as raw yuv420p and the
// first audio track as s16le, for comparison with FFmpeg's decode
// (ffmpeg -i movie.bik -f rawvideo -pix_fmt yuv420p / -f s16le). Usage:
//   bink_probe <movie.bik> [--yuv out.yuv] [--pcm out.pcm] [--frames N]
#include "../EIFormats_bink.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

using namespace ei;
using Clock = std::chrono::steady_clock;

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: bink_probe <movie.bik> [--yuv out.yuv] [--pcm out.pcm] [--frames N]\n");
		return 2;
	}
	std::string yuvPath, pcmPath;
	int limit = -1;
	for (int i = 2; i + 1 < argc; i += 2) {
		if (!std::strcmp(argv[i], "--yuv")) yuvPath = argv[i + 1];
		else if (!std::strcmp(argv[i], "--pcm")) pcmPath = argv[i + 1];
		else if (!std::strcmp(argv[i], "--frames")) limit = std::atoi(argv[i + 1]);
	}
	std::ifstream in(argv[1], std::ios::binary);
	Bytes data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	bink::Movie m;
	if (!m.open(std::move(data))) {
		std::printf("error %s\n", m.error.c_str());
		return 1;
	}
	std::printf("movie %dx%d frames %d fps %d/%d revision %c tracks %d", m.width, m.height, m.frameCount, m.fpsNum, m.fpsDen,
		char(m.revision), int(m.tracks.size()));
	for (const bink::AudioTrack& t : m.tracks) std::printf(" [rate %d channels %d dct %d]", t.rate, t.channels, int(t.dct));
	std::printf("\n");
	std::ofstream yuv, pcmOut;
	if (!yuvPath.empty()) yuv.open(yuvPath, std::ios::binary);
	if (!pcmPath.empty()) pcmOut.open(pcmPath, std::ios::binary);
	const int n = limit < 0 ? m.frameCount : std::min(limit, m.frameCount);
	const int cw = (m.width + 1) >> 1, ch = (m.height + 1) >> 1;
	int errors = 0;
	double videoMs = 0.0, audioMs = 0.0;
	std::string firstError;
	bink::Audio audio(m.tracks.empty() ? bink::AudioTrack{} : m.tracks[0], m.revision);
	std::vector<int16_t> pcm;
	for (int i = 0; i < n; ++i) {
		const auto a = Clock::now();
		if (!m.decode(i)) {
			if (!errors++) firstError = std::to_string(i) + " " + m.error;
		}
		const auto b = Clock::now();
		if (!m.tracks.empty()) audio.decode(m.audioPacket(i), pcm);
		const auto c = Clock::now();
		videoMs += std::chrono::duration<double, std::milli>(b - a).count();
		audioMs += std::chrono::duration<double, std::milli>(c - b).count();
		if (yuv) {
			for (int y = 0; y < m.height; ++y) yuv.write(reinterpret_cast<const char*>(m.plane(0) + y * m.stride(0)), m.width);
			for (int p = 1; p <= 2; ++p) {
				for (int y = 0; y < ch; ++y) yuv.write(reinterpret_cast<const char*>(m.plane(p) + y * m.stride(p)), cw);
			}
		}
	}
	if (pcmOut) pcmOut.write(reinterpret_cast<const char*>(pcm.data()), std::streamsize(pcm.size() * 2));
	std::printf("decoded %d frames: video %.1f ms (%.2f ms/frame), audio %.1f ms, %zu samples, errors %d%s%s\n", n, videoMs,
		n ? videoMs / n : 0.0, audioMs, pcm.size(), errors, errors ? " first " : "", firstError.c_str());
	return 0;
}
