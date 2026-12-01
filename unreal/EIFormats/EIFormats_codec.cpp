#include "EIFormats_codec.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <memory>

namespace ei::codec {
namespace {
inline uint32_t codecRotl(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }
inline uint32_t codecRotr(uint32_t v, int n) { return (v >> n) | (v << (32 - n)); }
inline uint32_t codecBe32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline uint32_t codecLe32(const uint8_t* p) { return uint32_t(p[3]) << 24 | uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | p[0]; }

const uint32_t* crcTable() {
	static const auto table = [] {
		std::array<uint32_t, 256> t{};
		for (uint32_t i = 0; i < 256; ++i) {
			uint32_t c = i;
			for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			t[i] = c;
		}
		return t;
	}();
	return table.data();
}

// The buffered block feed the three hashes share.
template <class Block>
void hashFeed(const uint8_t* data, size_t size, uint8_t* pending, size_t& used, uint64_t& total, Block block) {
	total += size;
	if (used) {
		const size_t take = std::min(size, 64 - used);
		std::memcpy(pending + used, data, take);
		used += take;
		data += take;
		size -= take;
		if (used < 64) return;
		block(pending);
		used = 0;
	}
	while (size >= 64) {
		block(data);
		data += 64;
		size -= 64;
	}
	if (size) {
		std::memcpy(pending, data, size);
		used = size;
	}
}
}  // namespace

uint32_t crc32(const uint8_t* data, size_t size, uint32_t running) {
	const uint32_t* table = crcTable();
	uint32_t c = ~running;
	for (size_t i = 0; i < size; ++i) c = table[(c ^ data[i]) & 0xff] ^ (c >> 8);
	return ~c;
}

// ------------------------------------------------------------------- MD5 ----
Md5::Md5() { h_[0] = 0x67452301; h_[1] = 0xefcdab89; h_[2] = 0x98badcfe; h_[3] = 0x10325476; }

void Md5::block(const uint8_t* p) {
	static const uint32_t K[64] = {
		0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
		0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
		0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
		0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
	static const int S[16] = {7,12,17,22,5,9,14,20,4,11,16,23,6,10,15,21};
	uint32_t m[16];
	for (int i = 0; i < 16; ++i) m[i] = codecLe32(p + i * 4);
	uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
	for (int i = 0; i < 64; ++i) {
		uint32_t f;
		int g;
		switch (i / 16) {
		case 0: f = (b & c) | (~b & d); g = i; break;
		case 1: f = (d & b) | (~d & c); g = (5 * i + 1) % 16; break;
		case 2: f = b ^ c ^ d; g = (3 * i + 5) % 16; break;
		default: f = c ^ (b | ~d); g = (7 * i) % 16; break;
		}
		const uint32_t next = d;
		d = c;
		c = b;
		b = b + codecRotl(a + f + K[i] + m[g], S[(i / 16) * 4 + i % 4]);
		a = next;
	}
	h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
}

void Md5::update(const uint8_t* data, size_t size) {
	hashFeed(data, size, pending_, used_, total_, [this](const uint8_t* p) { block(p); });
}

std::array<uint8_t, 16> Md5::finish() {
	const uint64_t bits = total_ * 8;
	const uint8_t one = 0x80, zero = 0;
	update(&one, 1);
	while (used_ != 56) update(&zero, 1);
	uint8_t len[8];
	for (int i = 0; i < 8; ++i) len[i] = uint8_t(bits >> (i * 8));
	update(len, 8);
	std::array<uint8_t, 16> out{};
	for (int i = 0; i < 4; ++i) for (int k = 0; k < 4; ++k) out[i * 4 + k] = uint8_t(h_[i] >> (k * 8));
	return out;
}

// ------------------------------------------------------------------ SHA-1 ---
Sha1::Sha1() { h_[0] = 0x67452301; h_[1] = 0xEFCDAB89; h_[2] = 0x98BADCFE; h_[3] = 0x10325476; h_[4] = 0xC3D2E1F0; }

void Sha1::block(const uint8_t* p) {
	uint32_t w[80];
	for (int i = 0; i < 16; ++i) w[i] = codecBe32(p + i * 4);
	for (int i = 16; i < 80; ++i) w[i] = codecRotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
	uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4];
	for (int i = 0; i < 80; ++i) {
		uint32_t f, k;
		if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
		else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
		else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
		else { f = b ^ c ^ d; k = 0xCA62C1D6; }
		const uint32_t t = codecRotl(a, 5) + f + e + k + w[i];
		e = d; d = c; c = codecRotl(b, 30); b = a; a = t;
	}
	h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e;
}

void Sha1::update(const uint8_t* data, size_t size) {
	hashFeed(data, size, pending_, used_, total_, [this](const uint8_t* p) { block(p); });
}

std::array<uint8_t, 20> Sha1::finish() {
	const uint64_t bits = total_ * 8;
	const uint8_t one = 0x80, zero = 0;
	update(&one, 1);
	while (used_ != 56) update(&zero, 1);
	uint8_t len[8];
	for (int i = 0; i < 8; ++i) len[i] = uint8_t(bits >> ((7 - i) * 8));
	update(len, 8);
	std::array<uint8_t, 20> out{};
	for (int i = 0; i < 5; ++i) for (int k = 0; k < 4; ++k) out[i * 4 + k] = uint8_t(h_[i] >> ((3 - k) * 8));
	return out;
}

// ---------------------------------------------------------------- SHA-256 ---
Sha256::Sha256() {
	static const uint32_t I[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
	std::memcpy(h_, I, sizeof(I));
}

void Sha256::block(const uint8_t* p) {
	static const uint32_t K[64] = {
		0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
		0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
		0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
		0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
	uint32_t w[64];
	for (int i = 0; i < 16; ++i) w[i] = codecBe32(p + i * 4);
	for (int i = 16; i < 64; ++i) {
		const uint32_t s0 = codecRotr(w[i - 15], 7) ^ codecRotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
		const uint32_t s1 = codecRotr(w[i - 2], 17) ^ codecRotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
	for (int i = 0; i < 64; ++i) {
		const uint32_t s1 = codecRotr(e, 6) ^ codecRotr(e, 11) ^ codecRotr(e, 25);
		const uint32_t t1 = h + s1 + ((e & f) ^ (~e & g)) + K[i] + w[i];
		const uint32_t s0 = codecRotr(a, 2) ^ codecRotr(a, 13) ^ codecRotr(a, 22);
		const uint32_t t2 = s0 + ((a & b) ^ (a & c) ^ (b & c));
		h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
	}
	h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
}

void Sha256::update(const uint8_t* data, size_t size) {
	hashFeed(data, size, pending_, used_, total_, [this](const uint8_t* p) { block(p); });
}

std::array<uint8_t, 32> Sha256::finish() {
	const uint64_t bits = total_ * 8;
	const uint8_t one = 0x80, zero = 0;
	update(&one, 1);
	while (used_ != 56) update(&zero, 1);
	uint8_t len[8];
	for (int i = 0; i < 8; ++i) len[i] = uint8_t(bits >> ((7 - i) * 8));
	update(len, 8);
	std::array<uint8_t, 32> out{};
	for (int i = 0; i < 8; ++i) for (int k = 0; k < 4; ++k) out[i * 4 + k] = uint8_t(h_[i] >> ((3 - k) * 8));
	return out;
}

std::string hex(const uint8_t* data, size_t size) {
	static const char* digits = "0123456789abcdef";
	std::string out;
	out.reserve(size * 2);
	for (size_t i = 0; i < size; ++i) {
		out.push_back(digits[data[i] >> 4]);
		out.push_back(digits[data[i] & 15]);
	}
	return out;
}

std::string sha256Hex(const uint8_t* data, size_t size) {
	Sha256 h;
	h.update(data, size);
	return hex(h.finish());
}

std::string sha256File(const std::filesystem::path& path, const std::atomic<bool>* cancel, std::atomic<uint64_t>* done) {
	std::ifstream f(path, std::ios::binary);
	if (!f) return {};
	Sha256 h;
	std::vector<char> buffer(1 << 20);
	while (f) {
		if (cancel && cancel->load(std::memory_order_relaxed)) return {};
		f.read(buffer.data(), std::streamsize(buffer.size()));
		const size_t n = size_t(f.gcount());
		if (n) h.update(reinterpret_cast<const uint8_t*>(buffer.data()), n);
		if (done) done->fetch_add(n, std::memory_order_relaxed);
	}
	if (f.bad()) return {};
	return hex(h.finish());
}

// ---------------------------------------------------------------- DEFLATE ---
namespace {
struct InflateBits {
	const uint8_t* p;
	const uint8_t* end;
	uint32_t hold = 0;
	int count = 0;
	bool overrun = false;
	void need(int n) {
		while (count < n) {
			if (p < end) hold |= uint32_t(*p++) << count;
			else overrun = true;
			count += 8;
		}
	}
	uint32_t take(int n) {
		if (!n) return 0;
		need(n);
		const uint32_t v = hold & ((1u << n) - 1);
		hold >>= n;
		count -= n;
		return v;
	}
	// Whole bytes the bit buffer read ahead go back; what remains is the rest of a byte.
	bool exhausted() const { return p >= end && count < 8 && (hold & ((1u << count) - 1)) == 0; }
};

struct InflateTable {
	uint16_t counts[16] = {};
	uint16_t symbols[288] = {};
	bool build(const uint8_t* lengths, int n) {
		std::memset(counts, 0, sizeof(counts));
		for (int i = 0; i < n; ++i) ++counts[lengths[i]];
		counts[0] = 0;
		int left = 1;
		for (int len = 1; len <= 15; ++len) {
			left = left * 2 - counts[len];
			if (left < 0) return false;  // over-subscribed
		}
		uint16_t offsets[16] = {};
		for (int len = 1; len < 15; ++len) offsets[len + 1] = uint16_t(offsets[len] + counts[len]);
		for (int i = 0; i < n; ++i) if (lengths[i]) symbols[offsets[lengths[i]]++] = uint16_t(i);
		return true;
	}
	int decode(InflateBits& bits) const {
		int code = 0, first = 0, index = 0;
		for (int len = 1; len <= 15; ++len) {
			code |= int(bits.take(1));
			const int count = counts[len];
			if (code - count < first) return symbols[index + (code - first)];
			index += count;
			first = (first + count) * 2;
			code *= 2;
			if (bits.overrun) return -1;
		}
		return -1;
	}
};

bool inflateCodes(InflateBits& bits, Bytes& out, size_t limit, const InflateTable& literal, const InflateTable& distance) {
	static const uint16_t LengthBase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
	static const uint8_t LengthExtra[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
	static const uint16_t DistBase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
	static const uint8_t DistExtra[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
	while (true) {
		const int symbol = literal.decode(bits);
		if (symbol < 0 || bits.overrun) return false;
		if (symbol < 256) {
			if (out.size() >= limit) return false;
			out.push_back(uint8_t(symbol));
		} else if (symbol == 256) {
			return true;
		} else {
			const int code = symbol - 257;
			if (code >= 29) return false;
			const size_t length = size_t(LengthBase[code]) + bits.take(LengthExtra[code]);
			const int d = distance.decode(bits);
			if (d < 0 || d >= 30) return false;
			const size_t back = size_t(DistBase[d]) + bits.take(DistExtra[d]);
			if (bits.overrun || back > out.size() || out.size() + length > limit) return false;
			size_t from = out.size() - back;
			for (size_t i = 0; i < length; ++i) out.push_back(out[from++]);
		}
	}
}
}  // namespace

bool inflateRaw(const uint8_t* in, size_t size, Bytes& out, size_t limit, bool requireFinal) {
	InflateBits bits{in, in + size};
	InflateTable fixedLiteral, fixedDistance;
	{
		uint8_t lengths[320];
		int i = 0;
		for (; i < 144; ++i) lengths[i] = 8;
		for (; i < 256; ++i) lengths[i] = 9;
		for (; i < 280; ++i) lengths[i] = 7;
		for (; i < 288; ++i) lengths[i] = 8;
		fixedLiteral.build(lengths, 288);
		for (i = 0; i < 30; ++i) lengths[i] = 5;
		fixedDistance.build(lengths, 30);
	}
	while (true) {
		if (!requireFinal && bits.exhausted()) return true;
		const uint32_t final = bits.take(1);
		const uint32_t type = bits.take(2);
		if (bits.overrun) return !requireFinal && bits.p >= bits.end && out.size() > 0;
		if (type == 0) {
			bits.hold = 0;
			// Back to the byte boundary: at most a partial byte was buffered beyond.
			while (bits.count >= 8) { --bits.p; bits.count -= 8; }
			bits.count = 0;
			if (bits.end - bits.p < 4) return !requireFinal && bits.p >= bits.end;
			const uint32_t length = bits.p[0] | uint32_t(bits.p[1]) << 8;
			const uint32_t check = bits.p[2] | uint32_t(bits.p[3]) << 8;
			if ((length ^ 0xffff) != check) return false;
			bits.p += 4;
			if (size_t(bits.end - bits.p) < length || out.size() + length > limit) return false;
			out.insert(out.end(), bits.p, bits.p + length);
			bits.p += length;
		} else if (type == 1) {
			if (!inflateCodes(bits, out, limit, fixedLiteral, fixedDistance)) return false;
		} else if (type == 2) {
			const int nlen = int(bits.take(5)) + 257, ndist = int(bits.take(5)) + 1, ncode = int(bits.take(4)) + 4;
			if (nlen > 286 || ndist > 30 || bits.overrun) return false;
			static const uint8_t Order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
			uint8_t lengths[320] = {};
			for (int i = 0; i < ncode; ++i) lengths[Order[i]] = uint8_t(bits.take(3));
			InflateTable codes;
			if (bits.overrun || !codes.build(lengths, 19)) return false;
			int at = 0;
			uint8_t all[320] = {};
			while (at < nlen + ndist) {
				const int symbol = codes.decode(bits);
				if (symbol < 0 || bits.overrun) return false;
				if (symbol < 16) {
					all[at++] = uint8_t(symbol);
				} else {
					int repeat, value = 0;
					if (symbol == 16) {
						if (!at) return false;
						value = all[at - 1];
						repeat = 3 + int(bits.take(2));
					} else if (symbol == 17) repeat = 3 + int(bits.take(3));
					else repeat = 11 + int(bits.take(7));
					if (at + repeat > nlen + ndist) return false;
					while (repeat--) all[at++] = uint8_t(value);
				}
			}
			if (!all[256]) return false;
			InflateTable literal, distance;
			if (!literal.build(all, nlen) || !distance.build(all + nlen, ndist)) return false;
			if (!inflateCodes(bits, out, limit, literal, distance)) return false;
		} else {
			return false;
		}
		if (final) return true;
	}
}

// ------------------------------------------------------------------- LZMA ---
namespace {
constexpr int LzmaModelBits = 11;
constexpr uint32_t LzmaBitOne = 1u << LzmaModelBits;
constexpr int LzmaMoveBits = 5;
constexpr uint32_t LzmaTop = 1u << 24;

struct RangeDecoder {
	const uint8_t* p = nullptr;
	const uint8_t* end = nullptr;
	uint32_t range = 0, code = 0;
	bool overrun = false;
	bool init(const uint8_t* from, const uint8_t* to) {
		p = from;
		end = to;
		overrun = false;
		if (to - from < 5 || from[0] != 0) return false;
		code = uint32_t(from[1]) << 24 | uint32_t(from[2]) << 16 | uint32_t(from[3]) << 8 | from[4];
		range = 0xFFFFFFFFu;
		p += 5;
		return true;
	}
	inline void normalize() {
		if (range < LzmaTop) {
			range <<= 8;
			if (p < end) code = (code << 8) | *p++;
			else { code <<= 8; overrun = true; }
		}
	}
	inline uint32_t bit(uint16_t& prob) {
		normalize();
		const uint32_t bound = (range >> LzmaModelBits) * prob;
		if (code < bound) {
			range = bound;
			prob = uint16_t(prob + ((LzmaBitOne - prob) >> LzmaMoveBits));
			return 0;
		}
		range -= bound;
		code -= bound;
		prob = uint16_t(prob - (prob >> LzmaMoveBits));
		return 1;
	}
	inline uint32_t direct(int count) {
		uint32_t result = 0;
		while (count--) {
			normalize();
			range >>= 1;
			const uint32_t t = (code - range) >> 31;
			code -= range & (t - 1);
			result = (result << 1) | (1 - t);
		}
		return result;
	}
};

struct LengthModel {
	uint16_t choice, choice2;
	uint16_t low[16][8], mid[16][8], high[256];
	void reset() {
		choice = choice2 = uint16_t(LzmaBitOne / 2);
		for (auto& row : low) for (auto& v : row) v = uint16_t(LzmaBitOne / 2);
		for (auto& row : mid) for (auto& v : row) v = uint16_t(LzmaBitOne / 2);
		for (auto& v : high) v = uint16_t(LzmaBitOne / 2);
	}
	uint32_t decode(RangeDecoder& rc, uint32_t posState) {
		uint32_t m = 1;
		if (!rc.bit(choice)) {
			for (int i = 0; i < 3; ++i) m = (m << 1) | rc.bit(low[posState][m]);
			return m - 8;
		}
		if (!rc.bit(choice2)) {
			for (int i = 0; i < 3; ++i) m = (m << 1) | rc.bit(mid[posState][m]);
			return m - 8 + 8;
		}
		for (int i = 0; i < 8; ++i) m = (m << 1) | rc.bit(high[m]);
		return m - 256 + 16;
	}
};

// The output buffer serves as the dictionary (as the remake's EILzma).
class LzmaDecoder {
public:
	uint32_t lc = 3, lp = 0, pb = 2;
	Bytes* out = nullptr;
	size_t dictStart = 0;

	bool setProps(uint32_t d) {
		if (d >= 9 * 5 * 5) return false;
		lc = d % 9;
		d /= 9;
		lp = d % 5;
		pb = d / 5;
		return true;
	}
	void resetState() {
		literal_.assign(size_t(0x300) << (lc + lp), uint16_t(LzmaBitOne / 2));
		const uint16_t half = uint16_t(LzmaBitOne / 2);
		for (auto& row : isMatch_) for (auto& v : row) v = half;
		for (auto& row : isRep0Long_) for (auto& v : row) v = half;
		for (auto& v : isRep_) v = half;
		for (auto& v : isRepG0_) v = half;
		for (auto& v : isRepG1_) v = half;
		for (auto& v : isRepG2_) v = half;
		for (auto& row : slot_) for (auto& v : row) v = half;
		for (auto& v : posDecoders_) v = half;
		for (auto& v : align_) v = half;
		length_.reset();
		repLength_.reset();
		state_ = 0;
		rep0_ = rep1_ = rep2_ = rep3_ = 0;
	}
	// Decodes until out->size() == target (or the end marker / input end when unknown).
	bool run(RangeDecoder& rc, size_t target, bool unknown, size_t limit, Watch watch) {
		Bytes& o = *out;
		const uint32_t lpMask = (1u << lp) - 1, pbMask = (1u << pb) - 1;
		size_t sinceCheck = 0;
		while (unknown || o.size() < target) {
			if (unknown && (rc.p >= rc.end) && rc.range >= LzmaTop) return true;  // the input ran out
			if (rc.overrun) return unknown;
			if (++sinceCheck >= (1u << 16)) {
				sinceCheck = 0;
				if (watch.stopped()) return false;
				if (watch.done) watch.done->store(o.size(), std::memory_order_relaxed);
			}
			const size_t position = o.size() - dictStart;
			const uint32_t posState = uint32_t(position) & pbMask;
			if (!rc.bit(isMatch_[state_][posState])) {
				if (o.size() >= limit) return false;
				const uint32_t previous = position ? o.back() : 0;
				const uint32_t litState = ((uint32_t(position) & lpMask) << lc) + (previous >> (8 - lc));
				uint16_t* probs = &literal_[size_t(0x300) * litState];
				uint32_t symbol = 1;
				if (state_ >= 7) {
					if (rep0_ >= position) return false;
					uint32_t matchByte = o[o.size() - rep0_ - 1];
					do {
						const uint32_t matchBit = (matchByte >> 7) & 1;
						matchByte <<= 1;
						const uint32_t b = rc.bit(probs[((1 + matchBit) << 8) + symbol]);
						symbol = (symbol << 1) | b;
						if (matchBit != b) break;
					} while (symbol < 0x100);
				}
				while (symbol < 0x100) symbol = (symbol << 1) | rc.bit(probs[symbol]);
				o.push_back(uint8_t(symbol));
				state_ = state_ < 4 ? 0 : (state_ < 10 ? state_ - 3 : state_ - 6);
				continue;
			}
			uint32_t length;
			if (rc.bit(isRep_[state_])) {
				if (!position) return false;
				if (!rc.bit(isRepG0_[state_])) {
					if (!rc.bit(isRep0Long_[state_][posState])) {
						if (o.size() >= limit || rep0_ >= position) return false;
						state_ = state_ < 7 ? 9 : 11;
						o.push_back(o[o.size() - rep0_ - 1]);
						continue;
					}
				} else {
					uint32_t distance;
					if (!rc.bit(isRepG1_[state_])) distance = rep1_;
					else {
						if (!rc.bit(isRepG2_[state_])) distance = rep2_;
						else { distance = rep3_; rep3_ = rep2_; }
						rep2_ = rep1_;
					}
					rep1_ = rep0_;
					rep0_ = distance;
				}
				length = repLength_.decode(rc, posState);
				state_ = state_ < 7 ? 8 : 11;
			} else {
				rep3_ = rep2_;
				rep2_ = rep1_;
				rep1_ = rep0_;
				length = length_.decode(rc, posState);
				state_ = state_ < 7 ? 7 : 10;
				const uint32_t lenState = length > 3 ? 3 : length;
				uint32_t m = 1;
				for (int i = 0; i < 6; ++i) m = (m << 1) | rc.bit(slot_[lenState][m]);
				const uint32_t posSlot = m - 64;
				if (posSlot < 4) {
					rep0_ = posSlot;
				} else {
					const int direct = int(posSlot >> 1) - 1;
					uint32_t distance = (2 | (posSlot & 1)) << direct;
					if (posSlot < 14) {
						uint32_t reverseM = 1, sym = 0;
						for (int i = 0; i < direct; ++i) {
							const uint32_t b = rc.bit(posDecoders_[distance - posSlot + reverseM]);
							reverseM = (reverseM << 1) | b;
							sym |= b << i;
						}
						distance += sym;
					} else {
						distance += rc.direct(direct - 4) << 4;
						uint32_t reverseM = 1, sym = 0;
						for (int i = 0; i < 4; ++i) {
							const uint32_t b = rc.bit(align_[reverseM]);
							reverseM = (reverseM << 1) | b;
							sym |= b << i;
						}
						distance += sym;
					}
					rep0_ = distance;
				}
				if (rep0_ == 0xFFFFFFFFu) return unknown || o.size() == target;  // the end marker
			}
			if (rep0_ >= position) return false;
			length += 2;
			if (o.size() + length > limit) return false;
			if (!unknown && o.size() + length > target) return false;
			size_t from = o.size() - rep0_ - 1;
			const size_t at = o.size();
			o.resize(at + length);
			uint8_t* dst = o.data() + at;
			const uint8_t* src = o.data() + from;
			for (uint32_t i = 0; i < length; ++i) dst[i] = src[i];
		}
		return !rc.overrun;
	}

private:
	std::vector<uint16_t> literal_;
	uint16_t isMatch_[12][16], isRep0Long_[12][16];
	uint16_t isRep_[12], isRepG0_[12], isRepG1_[12], isRepG2_[12];
	uint16_t slot_[4][64];
	uint16_t posDecoders_[1 + 128 - 14];
	uint16_t align_[16];
	LengthModel length_, repLength_;
	uint32_t state_ = 0, rep0_ = 0, rep1_ = 0, rep2_ = 0, rep3_ = 0;
};
}  // namespace

bool lzma1(const uint8_t* in, size_t size, Bytes& out, int64_t outSize, size_t limit, Watch watch) {
	out.clear();
	if (size < 5 || (outSize >= 0 && uint64_t(outSize) > limit)) return false;
	auto decoder = std::make_unique<LzmaDecoder>();
	if (!decoder->setProps(in[0])) return false;
	decoder->out = &out;
	decoder->resetState();
	if (outSize >= 0) out.reserve(size_t(outSize));
	RangeDecoder rc;
	if (!rc.init(in + 5, in + size)) return false;
	return decoder->run(rc, outSize >= 0 ? size_t(outSize) : limit, outSize < 0, limit, watch);
}

bool lzmaRaw(const uint8_t* props, size_t propsSize, const uint8_t* in, size_t size, Bytes& out, size_t outSize, Watch watch) {
	out.clear();
	if (propsSize < 5) return false;
	auto decoder = std::make_unique<LzmaDecoder>();
	if (!decoder->setProps(props[0])) return false;
	decoder->out = &out;
	decoder->resetState();
	out.reserve(outSize);
	RangeDecoder rc;
	if (!rc.init(in, in + size)) return false;
	return decoder->run(rc, outSize, false, outSize, watch) && out.size() == outSize;
}

bool lzma2(const uint8_t* in, size_t size, Bytes& out, size_t outSize, Watch watch) {
	out.clear();
	out.reserve(outSize);
	auto decoder = std::make_unique<LzmaDecoder>();
	decoder->out = &out;
	const uint8_t* p = in;
	const uint8_t* end = in + size;
	bool needDictReset = true, needProps = true, needState = true;
	while (p < end) {
		if (watch.stopped()) return false;
		const uint8_t control = *p++;
		if (control == 0) break;
		if (control < 0x80) {
			if (control > 2 || end - p < 2) return false;
			if (control == 1) {
				decoder->dictStart = out.size();
				needDictReset = false;
				needProps = true;
			} else if (needDictReset) return false;
			const size_t n = (size_t(p[0]) << 8 | p[1]) + 1;
			p += 2;
			if (size_t(end - p) < n || out.size() + n > outSize) return false;
			out.insert(out.end(), p, p + n);
			p += n;
			if (watch.done) watch.done->store(out.size(), std::memory_order_relaxed);
			continue;
		}
		if (end - p < 4) return false;
		const size_t unpacked = (size_t(control & 0x1f) << 16 | size_t(p[0]) << 8 | p[1]) + 1;
		const size_t packed = (size_t(p[2]) << 8 | p[3]) + 1;
		p += 4;
		const uint32_t reset = (control >> 5) & 3;
		if (reset == 3) {
			decoder->dictStart = out.size();
			needDictReset = false;
		} else if (needDictReset) return false;
		if (reset >= 2) {
			if (p >= end || !decoder->setProps(*p++) || decoder->lc + decoder->lp > 4) return false;
			needProps = false;
		} else if (needProps) return false;
		if (reset >= 1) {
			decoder->resetState();
			needState = false;
		} else if (needState) return false;
		if (size_t(end - p) < packed || out.size() + unpacked > outSize) return false;
		RangeDecoder rc;
		if (!rc.init(p, p + packed)) return false;
		if (!decoder->run(rc, out.size() + unpacked, false, outSize, watch)) return false;
		p += packed;
	}
	return out.size() == outSize;
}

void x86Decode(uint8_t* data, size_t size) {
	// The x86 branch filter as published with the LZMA SDK (public domain).
	static const bool Allowed[8] = {true, true, true, false, true, false, false, false};
	static const int BitNumber[8] = {0, 1, 2, 2, 3, 3, 3, 3};
	const auto msb = [](uint8_t b) { return b == 0 || b == 0xFF; };
	if (size < 5) return;
	size_t pos = 0;
	size_t previous = size_t(0) - 1;
	uint32_t mask = 0;
	const size_t limit = size - 4;
	while (true) {
		while (pos < limit && (data[pos] & 0xFE) != 0xE8) ++pos;
		if (pos >= limit) return;
		const size_t gap = pos - previous;
		if (gap > 3) mask = 0;
		else {
			mask = (mask << (gap - 1)) & 7;
			if (mask && (!Allowed[mask] || msb(data[pos + 4 - BitNumber[mask]]))) {
				previous = pos;
				mask = ((mask << 1) & 7) | 1;
				++pos;
				continue;
			}
		}
		previous = pos;
		if (msb(data[pos + 4])) {
			uint32_t source = uint32_t(data[pos + 4]) << 24 | uint32_t(data[pos + 3]) << 16 | uint32_t(data[pos + 2]) << 8 | data[pos + 1];
			uint32_t dest;
			while (true) {
				dest = source - uint32_t(pos + 5);
				if (!mask) break;
				const int index = BitNumber[mask] * 8;
				if (!msb(uint8_t(dest >> (24 - index)))) break;
				source = dest ^ ((1u << (32 - index)) - 1);
			}
			data[pos + 4] = uint8_t(~(((dest >> 24) & 1) - 1));
			data[pos + 3] = uint8_t(dest >> 16);
			data[pos + 2] = uint8_t(dest >> 8);
			data[pos + 1] = uint8_t(dest);
			pos += 5;
		} else {
			mask = ((mask << 1) & 7) | 1;
			++pos;
		}
	}
}
}  // namespace ei::codec
