#pragma once
// Checksums and decompressors for untrusted archives (mod packages, 7z
// downloads, installers, disc images): CRC-32, MD5, SHA-1, SHA-256, raw DEFLATE,
// LZMA1, LZMA2 and the x86 branch filter. Written from the published formats;
// no third-party code. Every decoder is bounded by the caller's output limit,
// never reads outside its input and reports damage instead of throwing.
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ei::codec {
using Bytes = std::vector<uint8_t>;

uint32_t crc32(const uint8_t* data, size_t size, uint32_t running = 0);
inline uint32_t crc32(const Bytes& data) { return crc32(data.data(), data.size()); }

class Md5 {
public:
	Md5();
	void update(const uint8_t* data, size_t size);
	std::array<uint8_t, 16> finish();
private:
	void block(const uint8_t* p);
	uint32_t h_[4];
	uint64_t total_ = 0;
	uint8_t pending_[64];
	size_t used_ = 0;
};

class Sha1 {
public:
	Sha1();
	void update(const uint8_t* data, size_t size);
	std::array<uint8_t, 20> finish();
private:
	void block(const uint8_t* p);
	uint32_t h_[5];
	uint64_t total_ = 0;
	uint8_t pending_[64];
	size_t used_ = 0;
};

class Sha256 {
public:
	Sha256();
	void update(const uint8_t* data, size_t size);
	std::array<uint8_t, 32> finish();
private:
	void block(const uint8_t* p);
	uint32_t h_[8];
	uint64_t total_ = 0;
	uint8_t pending_[64];
	size_t used_ = 0;
};

std::string hex(const uint8_t* data, size_t size);
template <size_t N> std::string hex(const std::array<uint8_t, N>& a) { return hex(a.data(), N); }
std::string sha256Hex(const uint8_t* data, size_t size);
inline std::string sha256Hex(const std::string& s) { return sha256Hex(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
// A file's lower-case hex SHA-256, "" when it cannot be read or `cancel` is set.
std::string sha256File(const std::filesystem::path& path, const std::atomic<bool>* cancel = nullptr,
	std::atomic<uint64_t>* done = nullptr);

// Stops an in-progress decode from another thread and reports bytes written.
struct Watch {
	std::atomic<bool>* abort = nullptr;
	std::atomic<uint64_t>* done = nullptr;
	bool stopped() const { return abort && abort->load(std::memory_order_relaxed); }
};

// Raw DEFLATE. With `requireFinal` false the stream may end at a block boundary
// without a final block (InstallShield's sync-flushed chunks).
bool inflateRaw(const uint8_t* in, size_t size, Bytes& out, size_t limit, bool requireFinal = true);

// LZMA1 with its 5 property bytes first. `outSize` < 0: unknown, ending at the
// end marker or when the input runs out (Inno Setup's header blocks), at most `limit`.
bool lzma1(const uint8_t* in, size_t size, Bytes& out, int64_t outSize, size_t limit, Watch watch = {});
// LZMA with its properties apart (the 7z coder's).
bool lzmaRaw(const uint8_t* props, size_t propsSize, const uint8_t* in, size_t size, Bytes& out, size_t outSize, Watch watch = {});
// LZMA2 chunks, `outSize` exact.
bool lzma2(const uint8_t* in, size_t size, Bytes& out, size_t outSize, Watch watch = {});
// The x86 branch filter of 7z's BCJ coder, decoding in place.
void x86Decode(uint8_t* data, size_t size);
}  // namespace ei::codec
