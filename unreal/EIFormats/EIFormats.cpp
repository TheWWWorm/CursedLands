// See EIFormats.h. Each section names the GDScript decoder it mirrors; keep
// behavioural changes in sync with those files.
#include "EIFormats.h"
#include "EIFormats_noticedpoint.h"
#include "EIFormats_growth.h"
#include "EIFormats_mobimport.h"
#include "EIFormats_spells.h"
#include "EIFormats_astralpatch.h"
#include "EIFormats_campaignprofile.h"
#include "EIFormats_codec.h"
#include "EIFormats_gameimport.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <mutex>

namespace ei {

uint16_t u16(const Bytes& d, size_t p) { return p + 2 <= d.size() ? uint16_t(d[p] | (d[p + 1] << 8)) : 0; }

uint32_t u32(const Bytes& d, size_t p) {
	return p + 4 <= d.size() ? uint32_t(d[p]) | (uint32_t(d[p + 1]) << 8) | (uint32_t(d[p + 2]) << 16) | (uint32_t(d[p + 3]) << 24) : 0;
}

float f32(const Bytes& d, size_t p) {
	uint32_t v = u32(d, p);
	float f;
	std::memcpy(&f, &v, 4);
	return f;
}

std::string lower(std::string s) {
	for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

static std::string ascii(const Bytes& d, size_t p, size_t n) {
	std::string s;
	for (size_t i = p; i < p + n && i < d.size() && d[i] != 0; ++i) s.push_back(char(d[i]));
	return s;
}

static std::string fileName(const std::string& path) {
	size_t slash = path.find_last_of('/');
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

// UTF-8 <-> filesystem paths without the C++20-deprecated u8path/u8string.
static std::filesystem::path toPath(const std::string& utf8) {
#ifdef _WIN32
	std::wstring w;
	for (size_t i = 0; i < utf8.size();) {
		uint32_t c = uint8_t(utf8[i]);
		int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
		c &= extra == 3 ? 0x07 : extra == 2 ? 0x0F : extra == 1 ? 0x1F : 0x7F;
		for (int k = 1; k <= extra && i + k < utf8.size(); ++k) c = (c << 6) | (uint8_t(utf8[i + k]) & 0x3F);
		i += size_t(extra) + 1;
		if (c >= 0x10000) {
			c -= 0x10000;
			w.push_back(wchar_t(0xD800 + (c >> 10)));
			w.push_back(wchar_t(0xDC00 + (c & 0x3FF)));
		} else {
			w.push_back(wchar_t(c));
		}
	}
	return std::filesystem::path(w);
#else
	return std::filesystem::path(utf8);
#endif
}

// The whole file in one read. Load audit LDP: an istreambuf_iterator copy reads byte by byte and regrows the
// vector, which made film, fingerprint and side-quest reads of megabytes slow.
static Bytes readWholeFile(const std::filesystem::path& path, bool* opened = nullptr) {
	std::ifstream f(path, std::ios::binary | std::ios::ate);
	if (opened) *opened = bool(f);
	if (!f) return {};
	const std::streamoff size = f.tellg();
	if (size <= 0) return {};
	Bytes bytes(static_cast<size_t>(size));
	f.seekg(0);
	if (!f.read(reinterpret_cast<char*>(bytes.data()), size)) return {};
	return bytes;
}

static std::string fromPath(const std::filesystem::path& p) {
#ifdef _WIN32
	std::string out;
	const std::wstring w = p.wstring();
	for (size_t i = 0; i < w.size(); ++i) {
		uint32_t c = uint16_t(w[i]);
		if (c >= 0xD800 && c < 0xDC00 && i + 1 < w.size()) c = 0x10000 + ((c - 0xD800) << 10) + (uint16_t(w[++i]) - 0xDC00);
		if (c < 0x80) out.push_back(char(c));
		else if (c < 0x800) { out.push_back(char(0xC0 | (c >> 6))); out.push_back(char(0x80 | (c & 0x3F))); }
		else if (c < 0x10000) { out.push_back(char(0xE0 | (c >> 12))); out.push_back(char(0x80 | ((c >> 6) & 0x3F))); out.push_back(char(0x80 | (c & 0x3F))); }
		else { out.push_back(char(0xF0 | (c >> 18))); out.push_back(char(0x80 | ((c >> 12) & 0x3F))); out.push_back(char(0x80 | ((c >> 6) & 0x3F))); out.push_back(char(0x80 | (c & 0x3F))); }
	}
	return out;
#else
	return p.string();
#endif
}

// ------------------------------------------------- RES (res_archive.gd) ----

std::unique_ptr<ResArchive> ResArchive::open(const std::string& path) {
	auto a = std::make_unique<ResArchive>();
	a->file_.open(toPath(path), std::ios::binary);
	if (!a->file_) return nullptr;
	a->file_.seekg(0, std::ios::end);
	a->total_ = uint64_t(a->file_.tellg());
	a->fileBacked_ = true;
	return a->parse() ? std::move(a) : nullptr;
}

std::unique_ptr<ResArchive> ResArchive::fromBytes(Bytes bytes) {
	auto a = std::make_unique<ResArchive>();
	a->bytes_ = std::move(bytes);
	a->total_ = a->bytes_.size();
	return a->parse() ? std::move(a) : nullptr;
}

Bytes ResArchive::range(uint64_t offset, uint64_t size) const {
	if (offset + size > total_) return {};
	if (!fileBacked_) return Bytes(bytes_.begin() + offset, bytes_.begin() + offset + size);
	Bytes out(size);
	std::lock_guard<std::mutex> lock(mutex_);
	file_.clear();
	file_.seekg(std::streamoff(offset));
	file_.read(reinterpret_cast<char*>(out.data()), std::streamsize(size));
	if (!file_) return {};
	return out;
}

bool ResArchive::parse() {
	Bytes h = range(0, 16);
	if (!isArchive(h)) return false;
	uint32_t count = u32(h, 4), tableOffset = u32(h, 8), namesLen = u32(h, 12);
	if (count > 1000000 || namesLen > 16777216) return false;
	uint64_t namesBase = uint64_t(count) * ENTRY_SIZE;
	if (tableOffset + namesBase + namesLen > total_) return false;
	Bytes table = range(tableOffset, namesBase + namesLen);
	if (table.size() != namesBase + namesLen) return false;
	for (uint32_t i = 0; i < count; ++i) {
		size_t p = size_t(i) * ENTRY_SIZE;
		uint32_t size = u32(table, p + 4), offset = u32(table, p + 8);
		uint16_t nameLen = u16(table, p + 16);
		uint64_t nameOff = namesBase + u32(table, p + 18);
		if (uint64_t(offset) + size > total_ || nameOff + nameLen > table.size()) return false;
		std::string name(table.begin() + nameOff, table.begin() + nameOff + nameLen);
		name = name.c_str();  // get_string_from_ascii stops at NUL
		std::replace(name.begin(), name.end(), '\\', '/');
		if (entries_.emplace(lower(name), std::pair<uint32_t, uint32_t>{offset, size}).second) order_.push_back(lower(name));
		else entries_[lower(name)] = {offset, size};
	}
	return true;
}

Bytes ResArchive::readOriginal(const std::string& name) const {
	const auto it = entries_.find(lower(name));
	return it == entries_.end() ? Bytes{} : range(it->second.first, it->second.second);
}

Bytes ResArchive::read(const std::string& name) const {
	if (!entryFilter) return readMounted(name);
	const std::string key = lower(name);
	// Official expansion corrections apply only to original database bytes. The network
	// session's merged map replaces even a modded campaign map for the duration of play.
	if (!entries_.count(key) || (key != "map.txt" && overrides && overrides->count(key))) return readMounted(key);
	return entryFilter(key, readMounted(key));
}

Bytes ResArchive::readMounted(const std::string& name) const {
	const auto key=lower(name);
	if (overrides) {
		if (const auto replaced = overrides->find(key); replaced != overrides->end()) {
			Bytes file = readWholeFile(toPath(replaced->second));
			if (!file.empty() && flipped && flipped->count(key)) file.insert(file.begin(), mmp::FlipMarker, mmp::FlipMarker + 8);
			return file;
		}
	}
	auto it = entries_.find(key);
	if (it == entries_.end()) {
		for (const auto& l : layers)
			if (l && l->has(key)) return l->read(key);
		return fallback ? fallback->read(key) : Bytes{};
	}
	return range(it->second.first,it->second.second);
}

std::vector<std::string> ResArchive::namesWithSuffix(const std::string& suffix) const {
	std::vector<std::string> out;
	for (auto& [n, _] : entries_)
		if (n.size() >= suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0) out.push_back(n);
	if (overrides) {
		for (auto& [n, _] : *overrides)
			if (!entries_.count(n) && n.size() >= suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0) out.push_back(n);
		std::sort(out.begin(), out.end());
	}
	return out;  // std::map keeps them sorted
}

// ------------------------------------------------- MMP (mmp_texture.gd) ----

bool Image::hasTransparency() const {
	if (mips.empty()) return false;
	const auto& p = mips.front();
	for (size_t i = 3; i < p.size(); i += 4)
		if (p[i] < 250) return true;
	return false;
}

namespace mmp {

static void rgb565(uint16_t c, uint8_t* o) {
	uint8_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
	o[0] = uint8_t((r << 3) | (r >> 2));
	o[1] = uint8_t((g << 2) | (g >> 4));
	o[2] = uint8_t((b << 3) | (b >> 2));
	o[3] = 255;
}

void decodeBC1Block(const uint8_t* block, uint8_t out[64], bool bc2Colour) {
	uint16_t c0 = uint16_t(block[0] | (block[1] << 8)), c1 = uint16_t(block[2] | (block[3] << 8));
	uint8_t pal[4][4];
	rgb565(c0, pal[0]);
	rgb565(c1, pal[1]);
	if (c0 > c1 || bc2Colour) {
		for (int k = 0; k < 3; ++k) {
			pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k] + 1) / 3);
			pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k] + 1) / 3);
		}
		pal[2][3] = pal[3][3] = 255;
	} else {
		for (int k = 0; k < 3; ++k) pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2);
		pal[2][3] = 255;
		pal[3][0] = pal[3][1] = pal[3][2] = pal[3][3] = 0;
	}
	uint32_t idx = uint32_t(block[4]) | (uint32_t(block[5]) << 8) | (uint32_t(block[6]) << 16) | (uint32_t(block[7]) << 24);
	for (int i = 0; i < 16; ++i) std::memcpy(out + i * 4, pal[(idx >> (i * 2)) & 3], 4);
}

void decodeBC2Block(const uint8_t* block, uint8_t out[64]) {
	decodeBC1Block(block + 8, out, true);
	for (int i = 0; i < 16; ++i) {
		uint8_t a = (block[i / 2] >> ((i & 1) * 4)) & 15;
		out[i * 4 + 3] = uint8_t(a * 17);
	}
}

static std::vector<uint8_t> decodeBlocks(const Bytes& d, size_t off, int w, int h, bool bc2) {
	size_t blockBytes = bc2 ? 16 : 8;
	int bw = (w + 3) / 4, bh = (h + 3) / 4;
	if (off + size_t(bw) * bh * blockBytes > d.size()) return {};  // before the allocation (AUD-e92c5c6)
	std::vector<uint8_t> out(size_t(w) * h * 4, 0);
	uint8_t px[64];
	for (int by = 0; by < bh; ++by)
		for (int bx = 0; bx < bw; ++bx) {
			const uint8_t* b = d.data() + off + (size_t(by) * bw + bx) * blockBytes;
			if (bc2) decodeBC2Block(b, px); else decodeBC1Block(b, px, false);
			for (int y = 0; y < 4; ++y)
				for (int x = 0; x < 4; ++x) {
					int X = bx * 4 + x, Y = by * 4 + y;
					if (X < w && Y < h) std::memcpy(&out[(size_t(Y) * w + X) * 4], px + (y * 4 + x) * 4, 4);
				}
		}
	return out;
}

static std::vector<uint8_t> decodePnt3(const Bytes& d, uint32_t size, int w, int h) {
	std::vector<uint8_t> out(size_t(w) * h * 4, 0);
	size_t dst = 0, src = DATA_OFFSET, end = std::min<size_t>(DATA_OFFSET + size, d.size());
	while (src + 4 <= end && dst < out.size()) {
		if (d[src + 3] != 0) {
			if (dst + 4 > out.size()) break;
			out[dst] = d[src + 2];
			out[dst + 1] = d[src + 1];
			out[dst + 2] = d[src];
			out[dst + 3] = d[src + 3];
			dst += 4;
		} else {
			uint32_t v = u32(d, src);
			dst += v != 0 ? v : 4;
		}
		src += 4;
	}
	return out;
}

static std::vector<uint8_t> decodeRaw(const Bytes& d, int w, int h) {
	uint32_t bits = u32(d, 20);
	if (bits != 16 && bits != 32) return {};
	size_t bpp = bits / 8;
	if (size_t(w) * h * bpp > d.size() - DATA_OFFSET) return {};
	uint64_t mask[4], shift[4], count[4];
	for (int c = 0; c < 4; ++c) {
		size_t p = 24 + c * 12;
		mask[c] = u32(d, p);
		shift[c] = u32(d, p + 4);
		count[c] = u32(d, p + 8);
		if (shift[c] >= 64) return {};
	}
	std::vector<uint8_t> out(size_t(w) * h * 4);
	size_t src = DATA_OFFSET;
	for (size_t i = 0; i < size_t(w) * h; ++i) {
		uint64_t px = bpp == 2 ? u16(d, src) : u32(d, src);
		src += bpp;
		for (int c = 0; c < 4; ++c) {
			int v = 255;
			if (c != 0 || count[c] != 0) {
				uint64_t full = mask[c] >> shift[c];
				v = full ? int(0.5 + 255.0 * double((px & mask[c]) >> shift[c]) / double(full)) : 0;
			}
			out[i * 4 + (c + 3) % 4] = uint8_t(std::clamp(v, 0, 255));  // a,r,g,b -> r,g,b,a
		}
	}
	return out;
}

// PNG replacement textures (mmp_texture.gd _decode_png, CL-206): a mod override may hold a PNG under an MMP
// entry name, recognised by its signature. Every colour type, bit depths 1 to 16 (16 keeps the high byte),
// palette transparency and Adam7, decoded to RGBA8 with row 0 at the top, as the original MMPs store theirs.
// The chunk CRCs are checked; a damaged or truncated file gives an invalid image.
static const uint8_t PngSignature[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};

bool isPng(const Bytes& data) {
	return data.size() >= 8 && std::memcmp(data.data(), PngSignature, 8) == 0;
}

static uint32_t be32(const Bytes& d, size_t at) {
	return (uint32_t(d[at]) << 24) | (uint32_t(d[at + 1]) << 16) | (uint32_t(d[at + 2]) << 8) | uint32_t(d[at + 3]);
}

static uint8_t paeth(int a, int b, int c) {
	const int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
	return uint8_t(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

static std::vector<uint8_t> decodePng(const Bytes& data, int& w, int& h) {
	std::vector<uint8_t> none;
	if (!isPng(data)) return none;
	size_t at = 8;
	int depth = 0, colour = -1, interlace = 0;
	Bytes idat, palette, trns;
	bool ended = false;
	while (at + 12 <= data.size()) {
		const uint32_t length = be32(data, at);
		if (length > data.size() - at - 12) return none;
		const uint8_t* type = data.data() + at + 4;
		const uint8_t* body = type + 4;
		if (codec::crc32(type, size_t(length) + 4) != be32(data, at + 8 + length)) return none;
		if (std::memcmp(type, "IHDR", 4) == 0 && length >= 13) {
			w = int(be32(data, at + 8));
			h = int(be32(data, at + 12));
			depth = body[8];
			colour = body[9];
			interlace = body[12];
			if (body[10] != 0 || body[11] != 0 || interlace > 1) return none;
		} else if (std::memcmp(type, "PLTE", 4) == 0) {
			palette.assign(body, body + length);
		} else if (std::memcmp(type, "tRNS", 4) == 0) {
			trns.assign(body, body + length);
		} else if (std::memcmp(type, "IDAT", 4) == 0) {
			idat.insert(idat.end(), body, body + length);
		} else if (std::memcmp(type, "IEND", 4) == 0) {
			ended = true;
			break;
		}
		at += size_t(length) + 12;
	}
	if (!ended || w <= 0 || h <= 0 || w > 16384 || h > 16384 || int64_t(w) * h > 64 * 1024 * 1024) return none;
	const int channels = colour == 0 ? 1 : colour == 2 ? 3 : colour == 3 ? 1 : colour == 4 ? 2 : colour == 6 ? 4 : 0;
	const bool depthOk = colour == 0 ? (depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16)
		: colour == 3 ? (depth == 1 || depth == 2 || depth == 4 || depth == 8) : (depth == 8 || depth == 16);
	if (!channels || !depthOk || (colour == 3 && palette.size() < 3) || idat.size() < 6 || (idat[0] & 0x0f) != 8) return none;
	const int bitsPerPixel = channels * depth;
	const size_t bytesPerPixel = size_t(std::max(1, bitsPerPixel / 8));
	// The filtered size of every pass bounds the inflate.
	static const int StartX[7] = {0, 4, 0, 2, 0, 1, 0}, StartY[7] = {0, 0, 4, 0, 2, 0, 1};
	static const int StepX[7] = {8, 8, 4, 4, 2, 2, 1}, StepY[7] = {8, 8, 8, 4, 4, 2, 2};
	struct Pass { int x0, y0, dx, dy, w, h; };
	std::vector<Pass> passes;
	if (interlace) {
		for (int p = 0; p < 7; ++p) {
			const int pw = (w - StartX[p] + StepX[p] - 1) / StepX[p], ph = (h - StartY[p] + StepY[p] - 1) / StepY[p];
			if (pw > 0 && ph > 0) passes.push_back({StartX[p], StartY[p], StepX[p], StepY[p], pw, ph});
		}
	} else {
		passes.push_back({0, 0, 1, 1, w, h});
	}
	size_t expected = 0;
	for (const Pass& p : passes) expected += size_t(p.h) * (1 + (size_t(p.w) * bitsPerPixel + 7) / 8);
	Bytes raw;
	if (!codec::inflateRaw(idat.data() + 2, idat.size() - 2, raw, expected) || raw.size() < expected) return none;
	std::vector<uint8_t> out(size_t(w) * h * 4);
	const int maxSample = (1 << std::min(depth, 8)) - 1;
	auto sample = [&](const uint8_t* row, int x, int c) -> int {
		if (depth == 16) return row[(size_t(x) * channels + c) * 2];
		if (depth == 8) return row[size_t(x) * channels + c];
		const int bit = x * depth;  // 1, 2, 4 bits have one channel
		return (row[bit >> 3] >> (8 - depth - (bit & 7))) & maxSample;
	};
	auto sample16 = [&](const uint8_t* row, int x, int c) -> int {
		return depth == 16 ? (row[(size_t(x) * channels + c) * 2] << 8) | row[(size_t(x) * channels + c) * 2 + 1] : sample(row, x, c);
	};
	size_t offset = 0;
	for (const Pass& p : passes) {
		const size_t stride = (size_t(p.w) * bitsPerPixel + 7) / 8;
		std::vector<uint8_t> previous(stride, 0), current(stride);
		for (int y = 0; y < p.h; ++y) {
			const uint8_t filter = raw[offset];
			const uint8_t* src = raw.data() + offset + 1;
			offset += stride + 1;
			for (size_t i = 0; i < stride; ++i) {
				const int a = i >= bytesPerPixel ? current[i - bytesPerPixel] : 0, b = previous[i];
				const int c = i >= bytesPerPixel ? previous[i - bytesPerPixel] : 0;
				switch (filter) {
				case 0: current[i] = src[i]; break;
				case 1: current[i] = uint8_t(src[i] + a); break;
				case 2: current[i] = uint8_t(src[i] + b); break;
				case 3: current[i] = uint8_t(src[i] + ((a + b) >> 1)); break;
				case 4: current[i] = uint8_t(src[i] + paeth(a, b, c)); break;
				default: return none;
				}
			}
			for (int x = 0; x < p.w; ++x) {
				uint8_t* o = out.data() + (size_t(p.y0 + y * p.dy) * w + size_t(p.x0 + x * p.dx)) * 4;
				const uint8_t* row = current.data();
				if (colour == 3) {
					const int index = sample(row, x, 0);
					if (size_t(index) * 3 + 2 >= palette.size()) return none;
					o[0] = palette[size_t(index) * 3];
					o[1] = palette[size_t(index) * 3 + 1];
					o[2] = palette[size_t(index) * 3 + 2];
					o[3] = size_t(index) < trns.size() ? trns[size_t(index)] : 255;
					continue;
				}
				auto scale = [&](int v) { return uint8_t(depth >= 8 ? v : v * 255 / maxSample); };
				if (colour == 0 || colour == 4) {
					o[0] = o[1] = o[2] = scale(sample(row, x, 0));
					o[3] = colour == 4 ? scale(sample(row, x, 1)) : 255;
					if (colour == 0 && trns.size() >= 2 && sample16(row, x, 0) == int((trns[0] << 8) | trns[1])) o[3] = 0;
				} else {
					for (int c = 0; c < 3; ++c) o[c] = scale(sample(row, x, c));
					o[3] = colour == 6 ? scale(sample(row, x, 3)) : 255;
					if (colour == 2 && trns.size() >= 6 && sample16(row, x, 0) == int((trns[0] << 8) | trns[1])
						&& sample16(row, x, 1) == int((trns[2] << 8) | trns[3]) && sample16(row, x, 2) == int((trns[4] << 8) | trns[5]))
						o[3] = 0;
				}
			}
			previous.swap(current);
		}
	}
	return out;
}

Image decode(const Bytes& data) {
	Image img;
	if (data.size() > 8 && std::memcmp(data.data(), FlipMarker, 8) == 0) {
		img = decode(Bytes(data.begin() + 8, data.end()));
		if (img.valid()) {
			auto& px = img.mips.front();
			const size_t row = size_t(img.width) * 4;
			for (int y = 0; y < img.height / 2; ++y)
				std::swap_ranges(px.begin() + y * row, px.begin() + (y + 1) * row, px.begin() + (img.height - 1 - y) * row);
		}
		return img;
	}
	if (isPng(data)) {
		int w = 0, h = 0;
		std::vector<uint8_t> px = decodePng(data, w, h);
		if (px.empty()) return img;
		img.width = w;
		img.height = h;
		img.mips.push_back(std::move(px));
		return img;
	}
	if (data.size() < DATA_OFFSET || u32(data, 0) != MAGIC) return img;
	int w = int(u32(data, 4)), h = int(u32(data, 8));
	if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || int64_t(w) * h > 64 * 1024 * 1024) return img;
	uint32_t sizeField = u32(data, 12);
	const uint8_t* tag = data.data() + 16;
	std::vector<uint8_t> px;
	if (std::memcmp(tag, "DXT1", 4) == 0) px = decodeBlocks(data, DATA_OFFSET, w, h, false);
	else if (std::memcmp(tag, "DXT3", 4) == 0) px = decodeBlocks(data, DATA_OFFSET, w, h, true);
	else if (std::memcmp(tag, "PNT3", 4) == 0) px = decodePnt3(data, sizeField, w, h);
	else {
		px = decodeRaw(data, w, h);
		// 8888 textures are stored bottom-up, unlike every other format.
		static const uint8_t k8888[4] = {0x88, 0x88, 0, 0};
		if (!px.empty() && std::memcmp(tag, k8888, 4) == 0) {
			size_t row = size_t(w) * 4;
			for (int y = 0; y < h / 2; ++y)
				std::swap_ranges(px.begin() + y * row, px.begin() + (y + 1) * row, px.begin() + (h - 1 - y) * row);
		}
	}
	if (px.empty()) return img;
	img.width = w;
	img.height = h;
	img.mips.push_back(std::move(px));
	return img;
}

void generateMips(Image& image) {
	if (!image.valid()) return;
	image.mips.resize(1);
	int w = image.width, h = image.height;
	while (w > 1 || h > 1) {
		int nw = std::max(1, w >> 1), nh = std::max(1, h >> 1);
		const auto& src = image.mips.back();
		std::vector<uint8_t> dst(size_t(nw) * nh * 4);
		for (int y = 0; y < nh; ++y)
			for (int x = 0; x < nw; ++x)
				for (int c = 0; c < 4; ++c) {
					int x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1);
					int y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
					int s = src[(size_t(y0) * w + x0) * 4 + c] + src[(size_t(y0) * w + x1) * 4 + c] +
						src[(size_t(y1) * w + x0) * 4 + c] + src[(size_t(y1) * w + x1) * 4 + c];
					dst[(size_t(y) * nw + x) * 4 + c] = uint8_t((s + 2) / 4);
				}
		image.mips.push_back(std::move(dst));
		w = nw;
		h = nh;
	}
}

}  // namespace mmp

// ------------------------------------------------ TERRAIN (terrain.gd) -----

static const int ROT_PERM[4][9] = {
	{0, 1, 2, 3, 4, 5, 6, 7, 8},
	{2, 5, 8, 1, 4, 7, 0, 3, 6},
	{8, 7, 6, 5, 4, 3, 2, 1, 0},
	{6, 3, 0, 7, 4, 1, 8, 5, 2},
};

std::string Terrain::resolvePrefix(const ResArchive& mpr, const std::string& requested) {
	std::string r = lower(requested);
	if (mpr.has(r + ".mp")) return r;
	auto headers = mpr.namesWithSuffix(".mp");
	return headers.size() == 1 ? headers[0].substr(0, headers[0].size() - 3) : std::string();
}

bool Terrain::parseHeader(const Bytes& d) {
	if (d.size() < 38 || u32(d, 0) != MP_MAGIC) return false;
	maxAltitude = f32(d, 4);
	sectorsX = int(u32(d, 8));
	sectorsY = int(u32(d, 12));
	texturesCount = int(u32(d, 16));
	textureSize = int(u32(d, 20));
	tileSize = int(u32(d, 28));
	if (sectorsX <= 0 || sectorsY <= 0 || sectorsX > 256 || sectorsY > 256 || tileSize <= 0 || textureSize < tileSize) return false;
	uint16_t matCount = u16(d, 32);
	for (int i = 0; i < matCount; ++i) {
		size_t p = 38 + size_t(i) * 44;
		TerrainMaterial m;
		m.type = u32(d, p);
		m.color = {f32(d, p + 4), f32(d, p + 8), f32(d, p + 12), f32(d, p + 16)};
		m.selfIllum = f32(d, p + 20);
		m.wave = f32(d, p + 24);
		m.warp = f32(d, p + 28);
		materials.push_back(m);
	}
	gridW_ = sectorsX * SECTOR + 1;
	heights.assign(size_t(gridW_) * (sectorsY * SECTOR + 1), 0.0f);
	heightSamples.assign(heights.size(), 0);
	const uint32_t tilesCount = u32(d, 24);
	const size_t idsAt = 38 + size_t(matCount) * 44;
	if (idsAt + size_t(tilesCount) * 4 <= d.size())
		for (uint32_t i = 0; i < tilesCount; ++i) tileTypes.push_back(int32_t(u32(d, idsAt + size_t(i) * 4)));
	// The original checks size == (animated + materials * 11 + tiles) * 4 + 38 (0x6c6870).
	const uint32_t animated = u32(d, 34);
	const size_t animAt = idsAt + size_t(tilesCount) * 4;
	for (uint32_t i = 0; i < animated && animAt + size_t(i) * 4 + 4 <= d.size(); ++i)
		animatedTiles.emplace_back(int(u16(d, animAt + size_t(i) * 4)), int(u16(d, animAt + size_t(i) * 4 + 2)));
	ground.assign(size_t(sectorsX) * SECTOR * sectorsY * SECTOR, 0);
	liquidGround.assign(ground.size(), 255);
	return true;
}

void Terrain::recordGround(const uint16_t* tex, const uint16_t* liquidMats, int sx, int sy, bool liquid) {
	if (tileTypes.empty()) return;
	const int perTex = (textureSize / tileSize) * (textureSize / tileSize);
	const int cellsW = sectorsX * SECTOR;
	std::vector<uint8_t>& out = liquid ? liquidGround : ground;
	for (int ty = 0; ty < TILES; ++ty)
		for (int tx = 0; tx < TILES; ++tx) {
			if (liquid && liquidMats[ty * TILES + tx] == NO_LIQUID) continue;
			const int f = tex[ty * TILES + tx];
			const size_t idx = size_t(((f >> 6) & 255) * perTex + (f & 63));
			const uint8_t type = uint8_t(idx < tileTypes.size() ? tileTypes[idx] : 0);
			for (int dy = 0; dy < 2; ++dy)
				for (int dx = 0; dx < 2; ++dx)
					out[size_t((sy * SECTOR + ty * 2 + dy) * cellsW + sx * SECTOR + tx * 2 + dx)] = type;
		}
}

int Terrain::markGround(float x, float y) const {
	const int cx = int(std::round(x)), cy = int(std::round(y));
	if (cx < 0 || cy < 0 || cx >= sectorsX * SECTOR || cy >= sectorsY * SECTOR || ground.empty()) return 8;
	const size_t i = size_t(cy) * sectorsX * SECTOR + cx;
	if (liquidGround[i] != 255 && !water.empty() && water[i] > heightAt(x, y)) return liquidGround[i];
	return ground[i];
}

int Terrain::groundType(float x, float y) const {
	const int cx = int(x), cy = int(y);
	if (x < 0 || y < 0 || cx >= sectorsX * SECTOR || cy >= sectorsY * SECTOR || ground.empty()) return 0;
	return ground[size_t(cy) * sectorsX * SECTOR + cx];
}

float Terrain::heightAt(float x, float y) const {
	int gh = sectorsY * SECTOR + 1;
	x = std::clamp(x, 0.0f, float(gridW_) - 1.001f);
	y = std::clamp(y, 0.0f, float(gh) - 1.001f);
	int ix = int(x), iy = int(y);
	float fx = x - ix, fy = y - iy;
	size_t i = size_t(iy) * gridW_ + ix;
	float a = heights[i] + (heights[i + 1] - heights[i]) * fx;
	float b = heights[i + gridW_] + (heights[i + gridW_ + 1] - heights[i + gridW_]) * fx;
	return a + (b - a) * fy;
}

void Terrain::readVertices(const Bytes& d, size_t off, int sx, int sy, bool land,
		std::vector<Vec3>& pos, std::vector<Vec3>& nrm) {
	pos.resize(VERTS * VERTS);
	nrm.resize(VERTS * VERTS);
	float scale = maxAltitude / 65535.0f;
	for (int i = 0; i < VERTS * VERTS; ++i) {
		size_t p = off + size_t(i) * 8;
		// Land: signed x / y jitter, char * 0.5 / 126 m. Liquids ignore them.
		float ox = land ? float(int8_t(d[p])) : 0.0f;
		float oy = land ? float(int8_t(d[p + 1])) : 0.0f;
		float z = u16(d, p + 2) * scale;
		int gx = sx * SECTOR + i % VERTS, gy = sy * SECTOR + i / VERTS;
		pos[i] = {gx + ox / 252.0f, gy + oy / 252.0f, z};
		uint32_t n = u32(d, p + 4);
		Vec3 v{((((n >> 11) & 0x7FF)) - 1000.0f) / 1000.0f, ((n & 0x7FF) - 1000.0f) / 1000.0f, (n >> 22) / 1000.0f};
		float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
		nrm[i] = len > 0 ? Vec3{v.x / len, v.y / len, v.z / len} : Vec3{0, 0, 1};
		if (land) {
			heights[size_t(gy) * gridW_ + gx] = z;
			heightSamples[size_t(gy) * gridW_ + gx] = u16(d, p + 2);
		}
	}
}

void Terrain::tileUV(uint16_t f, int dx, int dy, Vec2& uv, uint16_t& atlas) const {
	int tile = f & 63;
	atlas = (f >> 6) & 255;
	int k = ROT_PERM[(f >> 14) & 3][dy * 3 + dx];
	int perRow = textureSize / tileSize;
	float half = tileSize * 0.5f;
	float u = float((tile % perRow) * tileSize) + std::clamp((k % 3) * half, TILE_BORDER, tileSize - TILE_BORDER);
	float v = float((tile / perRow) * tileSize) + std::clamp((k / 3) * half, TILE_BORDER, tileSize - TILE_BORDER);
	// Atlas tile rows are counted from the bottom of the stored image.
	uv = {u / textureSize, 1.0f - v / textureSize};
}

std::vector<uint16_t> Terrain::vertexMaterials(const uint16_t* mats) const {
	std::vector<uint16_t> out(VERTS * VERTS, NO_LIQUID);
	for (int vi = 0; vi < VERTS * VERTS; ++vi) {
		int vx = vi % VERTS, vy = vi / VERTS;
		uint16_t m = NO_LIQUID;
		for (int tx = vx / 2 - 1 + (vx & 1); tx < vx / 2 + 1; ++tx) {
			if (tx < 0 || tx >= TILES || m != NO_LIQUID) continue;
			for (int ty = vy / 2 - 1 + (vy & 1); ty < vy / 2 + 1; ++ty) {
				if (ty < 0 || ty >= TILES) continue;
				uint16_t mm = mats[ty * TILES + tx];
				if (mm != NO_LIQUID && mm < materials.size()) { m = mm; break; }
			}
		}
		out[vi] = m;
	}
	return out;
}

void Terrain::liquidXY(std::vector<Vec3>& pos, const std::vector<Vec3>& landPos, const uint16_t* mats, int sx, int sy) const {
	for (int vi = 0; vi < VERTS * VERTS; ++vi) {
		int vx = vi % VERTS, vy = vi / VERTS;
		uint16_t m = NO_LIQUID;
		for (int tx = vx / 2 - 1 + (vx & 1); tx < vx / 2 + 1; ++tx) {
			if (tx < 0 || tx >= TILES) continue;
			for (int ty = vy / 2 - 1 + (vy & 1); ty < vy / 2 + 1; ++ty) {
				if (ty < 0 || ty >= TILES) continue;
				uint16_t mm = mats[ty * TILES + tx];
				if (mm == NO_LIQUID || mm >= materials.size()) continue;
				if (m == NO_LIQUID || materials[mm].wave < materials[m].wave) m = mm;
			}
		}
		Vec3 g{float(sx * SECTOR + vx), float(sy * SECTOR + vy), 0};
		if (m != NO_LIQUID && materials[m].type == 4) g = landPos[vi];
		pos[vi].x = g.x;
		pos[vi].y = g.y;
	}
}

void Terrain::meshArrays(const std::vector<Vec3>& pos, const std::vector<Vec3>& nrm, const uint16_t* tex,
		const uint16_t* tileMats, const std::vector<uint16_t>* vertMats, MeshArrays& out) const {
	bool water = tileMats != nullptr;
	for (int ty = 0; ty < TILES; ++ty)
		for (int tx = 0; tx < TILES; ++tx) {
			int t = ty * TILES + tx;
			Color color{0, 0, 0, 0};
			uint16_t vm = 0;  // follows the colour's material
			if (water) {
				uint16_t m = tileMats[t];
				if (m == NO_LIQUID || m >= materials.size()) continue;
				color = materials[m].color;
				vm = m;
			}
			uint32_t base = uint32_t(out.positions.size());
			for (int dy = 0; dy < 3; ++dy)
				for (int dx = 0; dx < 3; ++dx) {
					int vi = (ty * 2 + dy) * VERTS + tx * 2 + dx;
					out.positions.push_back(pos[vi]);
					out.normals.push_back(nrm[vi]);
					Vec2 uv;
					uint16_t atlas;
					tileUV(tex[t], dx, dy, uv, atlas);
					out.uv.push_back(uv);
					out.atlas.push_back(atlas);
					if (water && vertMats && (*vertMats)[vi] != NO_LIQUID) {
						vm = (*vertMats)[vi];
						color = materials[vm].color;
					}
					if (water) out.material.push_back(vm);
					out.colors.push_back(color);
				}
			for (int qy = 0; qy < 2; ++qy)
				for (int qx = 0; qx < 2; ++qx) {
					uint32_t a = base + qy * 3 + qx, b = a + 1, c = a + 3, e = a + 4;
					uint32_t tri[6] = {c, b, a, b, c, e};
					out.indices.insert(out.indices.end(), tri, tri + 6);
				}
		}
}

// terrain.gd _record_water: each 1 m cell of a liquid tile gets the higher of
// its two diagonal liquid vertices as its level.
void Terrain::recordWater(const std::vector<Vec3>& pos, const uint16_t* mats, int sx, int sy) {
	const int cellsW = sectorsX * SECTOR;
	if (water.empty()) {
		water.assign(size_t(cellsW) * sectorsY * SECTOR, -std::numeric_limits<float>::infinity());
		waterMat.assign(water.size(), 255);
	}
	for (int ty = 0; ty < TILES; ++ty)
		for (int tx = 0; tx < TILES; ++tx) {
			const uint16_t m = mats[ty * TILES + tx];
			if (m == NO_LIQUID) continue;
			for (int dy = 0; dy < 2; ++dy)
				for (int dx = 0; dx < 2; ++dx) {
					const int vi = (ty * 2 + dy) * VERTS + tx * 2 + dx;
					const size_t cell = size_t(sy * SECTOR + ty * 2 + dy) * cellsW + sx * SECTOR + tx * 2 + dx;
					water[cell] = std::max(pos[vi].z, pos[vi + VERTS + 1].z);
					waterMat[cell] = uint8_t(std::min<int>(m, 254));
				}
		}
}

float Terrain::waterAt(float x, float y) const {
	const int cx = int(std::floor(x)), cy = int(std::floor(y));
	if (water.empty() || cx < 0 || cy < 0 || cx >= sectorsX * SECTOR || cy >= sectorsY * SECTOR)
		return -std::numeric_limits<float>::infinity();
	return water[size_t(cy) * sectorsX * SECTOR + cx];
}

bool Terrain::readable(const ResArchive& mpr, const std::string& name, int* missing) {
	Terrain t;
	t.prefix = resolvePrefix(mpr, name);
	if (t.prefix.empty() || !t.parseHeader(mpr.read(t.prefix + ".mp"))) return false;
	if (!missing) return true;
	*missing = 0;
	char buf[32];
	for (int sy = 0; sy < t.sectorsY; ++sy)
		for (int sx = 0; sx < t.sectorsX; ++sx) {
			std::snprintf(buf, sizeof buf, "%03d%03d.sec", sx, sy);
			const Bytes d = mpr.read(t.prefix + buf);
			const bool liquids = d.size() >= 5 && d[4] != 0;
			const size_t texOff = 5 + size_t(VERTS) * VERTS * 8 * (liquids ? 2 : 1);
			if (d.size() < 5 || u32(d, 0) != SEC_MAGIC || d.size() < texOff + (liquids ? 1536 : 512)) ++*missing;
		}
	return true;
}

std::unique_ptr<Terrain> Terrain::load(const ResArchive& mpr, const std::string& name, bool withMeshes) {
	auto t = std::make_unique<Terrain>();
	t->prefix = resolvePrefix(mpr, name);
	if (t->prefix.empty() || !t->parseHeader(mpr.read(t->prefix + ".mp"))) return nullptr;
	char buf[32];
	for (int sy = 0; sy < t->sectorsY; ++sy)
		for (int sx = 0; sx < t->sectorsX; ++sx) {
			std::snprintf(buf, sizeof buf, "%03d%03d.sec", sx, sy);
			Bytes d = mpr.read(t->prefix + buf);
			bool liquids = d.size() >= 5 && d[4] != 0;
			size_t texOff = 5 + size_t(VERTS) * VERTS * 8 * (liquids ? 2 : 1);
			if (d.size() < 5 || u32(d, 0) != SEC_MAGIC || d.size() < texOff + (liquids ? 1536 : 512)) {
				++t->missingSectors;
				continue;
			}
			std::vector<Vec3> lpos, lnrm;
			t->readVertices(d, 5, sx, sy, true, lpos, lnrm);
			uint16_t landTex[256], waterTex[256], waterMats[256];
			std::vector<Vec3> wpos, wnrm;
			if (liquids) {
				for (int i = 0; i < 256; ++i) {
					waterTex[i] = u16(d, texOff + 512 + i * 2);
					waterMats[i] = u16(d, texOff + 1024 + i * 2);
				}
				t->readVertices(d, 5 + size_t(VERTS) * VERTS * 8, sx, sy, false, wpos, wnrm);
				t->recordWater(wpos, waterMats, sx, sy);
			}
			for (int i = 0; i < 256; ++i) landTex[i] = u16(d, texOff + i * 2);
			t->recordGround(landTex, nullptr, sx, sy, false);
			if (liquids) {
				t->recordGround(waterTex, waterMats, sx, sy, true);
				const int tileW = t->sectorsX * TILES;
				t->waterTile.resize(size_t(tileW) * t->sectorsY * TILES, -1);
				for (int ty = 0; ty < TILES; ++ty)
					for (int tx = 0; tx < TILES; ++tx)
						if (waterMats[ty * TILES + tx] != NO_LIQUID)
							t->waterTile[size_t((sy * TILES + ty) * tileW + sx * TILES + tx)] = waterTex[ty * TILES + tx];
			}
			if (!withMeshes) continue;
			TerrainSector s;
			s.sx = sx;
			s.sy = sy;
			if (liquids) {
				auto vertMats = t->vertexMaterials(waterMats);
				t->liquidXY(wpos, lpos, waterMats, sx, sy);
				t->meshArrays(wpos, wnrm, waterTex, waterMats, &vertMats, s.water);
			}
			t->meshArrays(lpos, lnrm, landTex, nullptr, nullptr, s.land);
			t->sectors.push_back(std::move(s));
		}
	return t;
}

// ---------------------------------------------------- MOB (mob_reader.gd) --

namespace mobid {
constexpr uint32_t UNIT = 0xBBBB0000, MAGIC_TRAP = 0xBBAB0000, LEVER = 0xBBAC0000, UNIT_LOGIC = 0xBBBC0000;
constexpr uint32_t GUARD_PT = 0xBBBD0000, ACTION_PT = 0xBBBE0000, TORCH = 0xBBBF0000, OBJECT = 0xB001;
constexpr uint32_t LIGHT = 0xAA01, SOUND = 0xCC01, PARTICL = 0xDD01;
constexpr uint32_t OBJTYPE = 0xB003, NID = 0xB002, OBJNAME = 0xB004, OBJTEMPLATE = 0xB006, OBJPRIMTXTR = 0xB007;
constexpr uint32_t OBJPOSITION = 0xB009, OBJROTATION = 0xB00A, OBJCOMPLECTION = 0xB00C, OBJBODYPARTS = 0xB00D;
constexpr uint32_t PARENTTEMPLATE = 0xB00E, UNIT_PROTOTYPE = 0xBBBB0002, AGRESSION = 0xBBBC000E;
constexpr uint32_t OBJ_PLAYER = 0xB011, LOGIC_MODEL = 0xBBBC0003, LOGIC_GUARD_R = 0xBBBC0004, LOGIC_GUARD_PT = 0xBBBC0005;
constexpr uint32_t LOGIC_HELP = 0xBBBC000C;
constexpr uint32_t DIPLOMACY = 0xDDDDDDD2;
constexpr uint32_t UNIT_WEAPONS = 0xBBBB0008, UNIT_ARMORS = 0xBBBB0009;
constexpr uint32_t UNIT_QUEST_ITEMS = 0xBBBB0005, UNIT_QUICK_ITEMS = 0xBBBB0006;
constexpr uint32_t MT_AREAS = 0xBBAB0003, MT_TARGETS = 0xBBAB0004, SS_TEXT = 0xACCEECCB, SS_TEXT_PLAIN = 0xACCEECCA;
}  // namespace mobid

static bool isContainer(uint32_t id) {
	switch (id) {
	case 0xA000: case 0xB000: case 0xB001: case 0xABD0: case 0xFF00: case 0xFF01: case 0xFF02: case 0x1E00:
	case 0xAA01: case 0xCC01: case 0xDD01: case 0xBBBB0000: case 0xBBAB0000: case 0xBBAC0000: case 0xBBBC0000:
	case 0xBBBD0000: case 0xBBBE0000: case 0xBBBF0000: case 0xDDDDDDD1:
		return true;
	default:
		return false;
	}
}

static const char* objectKind(uint32_t id) {
	switch (id) {
	case mobid::OBJECT: return "OBJECT";
	case mobid::UNIT: return "UNIT";
	case mobid::LEVER: return "LEVER";
	case mobid::TORCH: return "TORCH";
	case mobid::MAGIC_TRAP: return "MAGIC_TRAP";
	default: return nullptr;
	}
}

// mob_reader.gd _vec_array: a u32 count of k-float vectors, clamped to the record.
static std::vector<Vec3> vecArray(const Bytes& d, size_t p, size_t n, size_t k) {
	std::vector<Vec3> out;
	if (n < 4) return out;
	size_t count = std::min<size_t>(u32(d, p), (n - 4) / (4 * k));
	for (size_t i = 0; i < count; ++i) {
		size_t q = p + 4 + i * 4 * k;
		out.push_back({f32(d, q), f32(d, q + 4), k == 3 ? f32(d, q + 8) : 0.0f});
	}
	return out;
}

static std::vector<std::string> strArray(const Bytes& d, size_t p) {
	std::vector<std::string> out;
	uint32_t count = u32(d, p);
	p += 4;
	for (uint32_t i = 0; i < count && p + 8 <= d.size(); ++i) {
		uint32_t n = u32(d, p + 4);
		if (n < 8) break;
		out.push_back(lower(ascii(d, p + 8, n - 8)));
		p += n;
	}
	return out;
}

std::string mobDecrypt(const Bytes& d, size_t p, size_t n) {
	if (n < 4) return {};
	uint32_t key = u32(d, p);
	std::string out(n - 4, '\0');
	for (size_t i = 0; i < n - 4; ++i) {
		uint32_t k1 = (key * 13u) << 4;
		uint32_t k2 = (k1 + key) << 8;
		key = key + (k2 - key) * 4u + 2531011u;
		uint8_t c = d[p + 4 + i] ^ uint8_t((key >> 16) & 0xFF);
		out[i] = c > 127 ? '?' : char(c);
	}
	size_t z = out.find('\0');
	return z == std::string::npos ? out : out.substr(0, z);
}

uint32_t Mob::recordSize(const Bytes& d, size_t p, size_t end, uint32_t id, uint32_t parentId) {
	if (parentId == mobid::UNIT_LOGIC && id == mobid::AGRESSION) return 9;
	if (parentId == mobid::MAGIC_TRAP && (id == mobid::MT_AREAS || id == mobid::MT_TARGETS)) {
		if (p + 12 > end) return 0;
		uint32_t stride = id == mobid::MT_AREAS ? 12 : 8;
		return 12 + u32(d, p + 8) * stride;
	}
	return u32(d, p + 4);
}

void Mob::walk(const Bytes& d, size_t start, size_t end, uint32_t parentId, Ctx ctx, MobObject* obj, MobLight* light) {
	size_t p = start;
	while (p + 8 <= end) {
		uint32_t id = u32(d, p);
		uint64_t n = recordSize(d, p, end, id, parentId);
		if (n < 8 || p + n > end) return;
		size_t body = p + 8, blen = size_t(n - 8);
		// PAR-426428a: a byte field reads 0 past its record (a zero-length record at the end of a modded .mob read one
		// byte past the buffer).
		const auto byteAt = [&](size_t k) -> uint8_t { return k < blen ? d[body + k] : uint8_t(0); };
		if (isContainer(id)) {
			if (const char* kind = objectKind(id)) {
				MobObject o;
				o.kind = kind;
				walk(d, body, body + blen, id, Ctx::Object, &o, nullptr);
				objects.push_back(std::move(o));
			} else if (id == mobid::LIGHT) {
				MobLight l;
				walk(d, body, body + blen, id, Ctx::Light, nullptr, &l);
				lights.push_back(std::move(l));
			} else if (id == mobid::UNIT_LOGIC && obj) {
				// One descriptor per alarm; the first one's fields stay on the unit.
				obj->logics.emplace_back();
				walk(d, body, body + blen, id, Ctx::Logic, obj, nullptr);
				if (!obj->hasLogic) static_cast<MobLogic&>(*obj) = obj->logics.back();
				obj->hasLogic = true;
			} else if (id == mobid::GUARD_PT && ctx == Ctx::Logic && obj && !obj->logics.empty()) {
				obj->logics.back().guardPoints.emplace_back();
				walk(d, body, body + blen, id, Ctx::GuardPoint, obj, nullptr);
			} else if (id == mobid::ACTION_PT && ctx == Ctx::GuardPoint && obj && !obj->logics.empty() && !obj->logics.back().guardPoints.empty()) {
				obj->logics.back().guardPoints.back().actions.emplace_back();
				walk(d, body, body + blen, id, Ctx::Action, obj, nullptr);
			} else if (id == mobid::SOUND) {
				sounds.emplace_back();
				walk(d, body, body + blen, id, Ctx::Sound, nullptr, nullptr);
			} else if (id == mobid::PARTICL) {
				particles.emplace_back();
				walk(d, body, body + blen, id, Ctx::Particle, nullptr, nullptr);
			} else if (id == mobid::UNIT_LOGIC || id == mobid::GUARD_PT || id == mobid::ACTION_PT) {
				walk(d, body, body + blen, id, Ctx::Skip, nullptr, nullptr);  // not needed by the prototype
			} else {
				walk(d, body, body + blen, id, ctx, obj, light);
			}
		} else if (id == mobid::SS_TEXT) {
			scriptText = mobDecrypt(d, body, blen);
		} else if (id == mobid::SS_TEXT_PLAIN) {
			scriptText = ascii(d, body, blen);
		} else if (id == mobid::DIPLOMACY) {
			diplomacy.resize(blen / 4);
			for (size_t i = 0; i < diplomacy.size(); ++i) diplomacy[i] = int32_t(u32(d, body + i * 4));
		} else if (ctx == Ctx::GuardPoint && obj && !obj->logics.empty() && !obj->logics.back().guardPoints.empty()) {
			if (id == 0xBBBD0001) obj->logics.back().guardPoints.back().position = {f32(d, body), f32(d, body + 4), f32(d, body + 8)};
		} else if (ctx == Ctx::Action && obj && !obj->logics.empty() && !obj->logics.back().guardPoints.empty()
				&& !obj->logics.back().guardPoints.back().actions.empty()) {
			MobAction& a = obj->logics.back().guardPoints.back().actions.back();
			switch (id) {
			case 0xBBBE0001: a.look = {f32(d, body), f32(d, body + 4), f32(d, body + 8)}; a.hasLook = true; break;
			case 0xBBBE0002: a.wait = int16_t(uint16_t(byteAt(0) | (byteAt(1) << 8))); break;
			case 0xBBBE0003: a.turnSpeed = f32(d, body); break;
			case 0xBBBE0004: a.flag = byteAt(0); break;
			default: break;
			}
		} else if (ctx == Ctx::Logic && obj && !obj->logics.empty()) {
			MobLogic& L = obj->logics.back();
			switch (id) {
			case mobid::LOGIC_MODEL: L.logicModel = u32(d, body); break;
			case mobid::LOGIC_GUARD_R: L.guardRadius = f32(d, body); break;
			case mobid::LOGIC_HELP: L.helpRadius = f32(d, body); break;
			case mobid::LOGIC_GUARD_PT:
				L.guardPoint = {f32(d, body), f32(d, body + 4), f32(d, body + 8)};
				L.hasGuardPoint = true;
				break;
			case mobid::AGRESSION: L.aggression = byteAt(0); break;
			case 0xBBBC0002: L.cyclic = byteAt(0) != 0; break;  // UNIT_LOGIC_CYCLIC
			case 0xBBBC000D: L.alwaysActive = byteAt(0) != 0; break;  // UNIT_LOGIC_ALWAYS_ACTIVE
			case 0xBBBC000B: L.alarmCond = byteAt(0); break;
			case 0xBBBC0006: L.alarmRaise = byteAt(0); break;
			case 0xBBBC0007: L.alarmUse = byteAt(0); break;
			default: break;
			}
		} else if (ctx == Ctx::Object && obj) {
			switch (id) {
			case mobid::OBJ_PLAYER: obj->player = byteAt(0); break;
			case 0xB016: obj->questInfo = ascii(d, body, blen); break;  // OBJ_QUEST_INFO
			case mobid::OBJTYPE: obj->type = u32(d, body); break;
			case mobid::NID: obj->nid = u32(d, body); break;
			case mobid::OBJNAME: obj->name = ascii(d, body, blen); break;
			case mobid::OBJTEMPLATE: obj->templ = lower(ascii(d, body, blen)); break;
			case mobid::PARENTTEMPLATE: obj->parentTemplate = ascii(d, body, blen); break;
			case mobid::OBJPRIMTXTR: obj->texture = lower(ascii(d, body, blen)); break;
			case mobid::UNIT_PROTOTYPE: obj->prototype = ascii(d, body, blen); break;
			case mobid::OBJPOSITION: obj->position = {f32(d, body), f32(d, body + 4), f32(d, body + 8)}; break;
			case mobid::OBJCOMPLECTION: obj->complexion = {f32(d, body), f32(d, body + 4), f32(d, body + 8)}; break;
			case mobid::OBJROTATION: {
				Quat q{f32(d, body), f32(d, body + 4), f32(d, body + 8), f32(d, body + 12)};
				float l2 = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
				if (l2 > 0.000001f) {
					float l = std::sqrt(l2);
					obj->rotation = {q.w / l, q.x / l, q.y / l, q.z / l};
				}
				break;
			}
			case mobid::OBJBODYPARTS: obj->parts = strArray(d, body); break;
			case mobid::UNIT_WEAPONS: obj->weapons = strArray(d, body); obj->hasWeapons = true; break;
			case mobid::UNIT_ARMORS: obj->armors = strArray(d, body); obj->hasArmors = true; break;
			case mobid::UNIT_QUICK_ITEMS: obj->quickItems = strArray(d, body); break;
			case 0xBBBB0007: obj->spells = strArray(d, body); break;  // UNIT_SPELLS (mob_reader.gd)
			case mobid::UNIT_QUEST_ITEMS: obj->questItems = strArray(d, body); break;
			case 0xBBBB0004:  // UNIT_STATS: the record's own stats block
				obj->stats.clear();
				for (size_t i = 0; i + 4 <= size_t(blen); i += 4) obj->stats.push_back(int32_t(u32(d, body + i)));
				break;
			case 0xBBBB000A: obj->needImport = byteAt(0); break;  // UNIT_NEED_IMPORT
			case 0xBBAC0002: obj->leverState = byteAt(0); break;
			case 0xBBAC0003: obj->leverStates = byteAt(0); break;
			case 0xBBAC0004: obj->leverCycled = byteAt(0) != 0; break;
			case 0xBBAC0007: obj->leverDoor = byteAt(0) != 0; break;
			case 0xBBAC0005: obj->castOnce = byteAt(0) != 0; break;  // LEVER_CAST_ONCE
			case 0xBBAB0002: obj->trapSpell = ascii(d, body, blen); break;  // MT_SPELL
			case mobid::MT_AREAS: obj->trapAreas = vecArray(d, body, blen, 3); break;
			case mobid::MT_TARGETS:
				obj->trapTargets.clear();
				for (const Vec3& v : vecArray(d, body, blen, 2)) obj->trapTargets.push_back({v.x, v.y});
				break;
			case 0xBBAB0005: obj->trapInterval = int32_t(u32(d, body)); break;  // MT_CAST_INTERVAL
			case 0xBBAC0006:
				obj->leverScience.clear();
				for (size_t k = 0; blen >= 12 && k < 3; ++k) obj->leverScience.push_back(int32_t(u32(d, body + k * 4)));
				break;
			case 0xBBBF0001: obj->torchStrength = f32(d, body); break;
			case 0xBBBF0002: obj->torchOffset = {f32(d, body), f32(d, body + 4), f32(d, body + 8)}; break;
			case 0xBBBF0003: obj->torchSound = ascii(d, body, blen); break;
			default: break;
			}
		} else if (ctx == Ctx::Sound && !sounds.empty()) {
			MobSound& s = sounds.back();
			switch (id) {
			case 0xCC02: s.id = u32(d, body); break;
			case 0xCC03: s.position = {f32(d, body), f32(d, body + 4), f32(d, body + 8)}; break;
			case 0xCC04: s.inner = int32_t(u32(d, body)); break;
			case 0xCC05: s.name = ascii(d, body, blen); break;
			case 0xCC06: s.minMs = int32_t(u32(d, body)); break;
			case 0xCC07: s.maxMs = int32_t(u32(d, body)); break;
			case 0xCC0A: s.waves = strArray(d, body); break;
			case 0xCC0B: s.outer = int32_t(u32(d, body)); break;
			case 0xCC0D: s.random = byteAt(0); break;
			case 0xCC0E: s.flag = byteAt(0); break;
			default: break;
			}
		} else if (ctx == Ctx::Particle && !particles.empty()) {
			MobParticle& s = particles.back();
			switch (id) {
			case 0xDD02: s.id = u32(d, body); break;
			case 0xDD03: s.position = {f32(d, body), f32(d, body + 4), f32(d, body + 8)}; break;
			case 0xDD04: s.link = ascii(d, body, blen); break;
			case 0xDD05: s.name = ascii(d, body, blen); break;
			case 0xDD06: s.type = int32_t(u32(d, body)); break;
			case 0xDD07: s.size = f32(d, body); break;
			default: break;
			}
		} else if (ctx == Ctx::Light && light) {
			switch (id) {
			case 0xAA02: light->radius = f32(d, body); break;
			case 0xAA03: light->name = ascii(d, body, blen); break;
			case 0xAA04: light->position = {f32(d, body), f32(d, body + 4), f32(d, body + 8)}; break;
			case 0xAA05: light->id = u32(d, body); break;
			case 0xAA06: light->flag = byteAt(0); break;
			case 0xAA07: light->color = {f32(d, body), f32(d, body + 4), f32(d, body + 8), 1}; break;
			default: break;
			}
		}
		p += size_t(n);
	}
}

int Mob::relation(int a, int b) const {
	if (diplomacy.size() >= 1024 && a >= 0 && a < 32 && b >= 0 && b < 32) return diplomacy[size_t(a) * 32 + b];
	return a == b ? 0 : 1;
}

void Mob::setRelation(int a, int b, int value) {
	if (a < 0 || a >= 32 || b < 0 || b >= 32) return;
	if (diplomacy.size() < 1024) {
		diplomacy.assign(1024, 1);
		for (int i = 0; i < 32; ++i) diplomacy[size_t(i) * 33] = 0;  // own-side friends
	}
	diplomacy[size_t(a) * 32 + b] = value;
}

Mob Mob::load(const Bytes& d) {
	Mob m;
	m.walk(d, 0, d.size(), 0, Ctx::Other, nullptr, nullptr);
	return m;
}

// ---------------------------------------------------- FIG (figure.gd) ------

namespace fig {

constexpr int LEGACY_VARIANTS = 6;
static const int LEGACY_CORNERS[8] = {0, 1, 2, 2, 3, 4, 5, 5};

static void put32(Bytes& out, size_t p, uint32_t v) {
	for (int i = 0; i < 4; ++i) out[p + i] = uint8_t(v >> (i * 8));
}

static void append(Bytes& out, const Bytes& d, size_t p, size_t n) { out.insert(out.end(), d.begin() + p, d.begin() + p + n); }

Bytes legacyToFig8(const Bytes& d) {
	size_t head = 8 + LEGACY_VARIANTS * 40;
	if (d.size() < head + 4) return {};
	static const size_t strides[7] = {3 * LEGACY_VARIANTS * 16, 64, 8, 52, 6, 4, 2};
	uint32_t counts[7];
	size_t offsets[7];
	size_t p = head;
	for (int s = 0; s < 7; ++s) {
		if (p + 4 > d.size()) return {};
		uint32_t n = u32(d, p);
		p += 4;
		if (n > 65535 || p + n * strides[s] > d.size()) return {};
		counts[s] = n;
		offsets[s] = p;
		p += n * strides[s];
	}
	if (p != d.size()) return {};
	Bytes out(40, 0);
	put32(out, 0, 0x38474946);  // "FIG8"
	static const int order[6] = {0, 1, 2, 6, 4, 5};
	for (int i = 0; i < 6; ++i) put32(out, 4 + i * 4, counts[order[i]]);
	put32(out, 32, u32(d, 0));
	put32(out, 36, u32(d, 4));
	static const size_t groups[4][2] = {{8, 12}, {8 + 72, 12}, {8 + 144, 12}, {8 + 216, 4}};
	for (auto& g : groups)
		for (int k : LEGACY_CORNERS) append(out, d, g[0] + k * g[1], g[1]);
	for (uint32_t block = 0; block < counts[0]; ++block)
		for (int c = 0; c < 3; ++c) {
			size_t chunk = offsets[0] + (size_t(block) * 3 + c) * LEGACY_VARIANTS * 16;
			for (int k : LEGACY_CORNERS) append(out, d, chunk + k * 16, 16);
		}
	static const size_t sections[5][2] = {{1, 64}, {2, 8}, {6, 2}, {4, 6}, {5, 4}};
	for (auto& s : sections) append(out, d, offsets[s[0]], counts[s[0]] * s[1]);
	return out;
}

Fig parse(Bytes d) {
	Fig f;
	if (d.size() >= 4 && std::memcmp(d.data(), "FIG", 3) != 0) d = legacyToFig8(d);
	if (d.size() < 40 || std::memcmp(d.data(), "FIG", 3) != 0) return f;
	int n = int(d[3]) - 48;
	if (n < 1 || n > 8) return f;
	f.vblocks = u32(d, 4);
	f.nblocks = u32(d, 8);
	f.uvs = u32(d, 12);
	f.indices = u32(d, 16);
	f.comps = u32(d, 20);
	f.material = u32(d, 32);
	f.textureGroup = u32(d, 36);
	size_t p = 40 + size_t(n) * 40;
	f.vOff = p;
	p += size_t(f.vblocks) * 12 * n * 4;
	f.nOff = p;
	p += size_t(f.nblocks) * 16 * 4;
	f.uvOff = p;
	p += size_t(f.uvs) * 8;
	f.iOff = p;
	p += size_t(f.indices) * 2;
	f.cOff = p;
	if (f.cOff + size_t(f.comps) * 6 > d.size()) return f;
	f.n = n;
	f.data = std::move(d);
	return f;
}

float blend(const float* a, size_t base, size_t stride, const Vec3& c) {
	auto lerp = [](float x, float y, float t) { return x + (y - x) * t; };
	float v1 = lerp(lerp(a[base], a[base + stride], c.y), lerp(a[base + 2 * stride], a[base + 3 * stride], c.y), c.x);
	float v2 = lerp(lerp(a[base + 4 * stride], a[base + 5 * stride], c.y), lerp(a[base + 6 * stride], a[base + 7 * stride], c.y), c.x);
	return lerp(v1, v2, c.z);
}

Vec3 bonePos(const std::vector<float>& b, const Vec3& c) {
	if (b.size() < 24) return {};
	return {blend(b.data(), 0, 3, c), blend(b.data(), 1, 3, c), blend(b.data(), 2, 3, c)};
}

static std::vector<float> floats(const Bytes& d, size_t from, size_t to) {
	std::vector<float> out((to - from) / 4);
	if (!out.empty()) std::memcpy(out.data(), d.data() + from, out.size() * 4);
	return out;
}

FigMesh build(const Fig& f, const Vec3& c, const Vec3& zeroNormal) {
	FigMesh m;
	if (!f.valid()) return m;
	const Bytes& d = f.data;
	auto verts = floats(d, f.vOff, f.nOff);
	auto norms = floats(d, f.nOff, f.uvOff);
	auto uvs = floats(d, f.uvOff, f.iOff);
	m.positions.reserve(f.comps);
	for (uint32_t i = 0; i < f.comps; ++i) {
		size_t cp = f.cOff + size_t(i) * 6;
		uint16_t vc = u16(d, cp), nc = u16(d, cp + 2), tc = u16(d, cp + 4);
		size_t vb = vc >> 2, lane = vc & 3;
		float p[3] = {0, 0, 0};
		for (int axis = 0; axis < 3; ++axis) {
			size_t base = ((vb * 3 + axis) * f.n) * 4 + lane;
			if (f.n >= 8) {
				if (base + 28 < verts.size()) p[axis] = blend(verts.data(), base, 4, c);
			} else if (base < verts.size()) {
				p[axis] = verts[base];
			}
		}
		m.positions.push_back({p[0], p[1], p[2]});
		size_t nb = size_t(nc >> 2) * 16 + (nc & 3);
		Vec3 n = zeroNormal;
		if (nb + 8 < norms.size()) {
			n = {norms[nb], norms[nb + 4], norms[nb + 8]};
			float l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
			n = l > 0 ? Vec3{n.x / l, n.y / l, n.z / l} : zeroNormal;
		}
		m.normals.push_back(n);
		m.uv.push_back(size_t(tc) * 2 + 1 < uvs.size() ? Vec2{uvs[tc * 2], uvs[tc * 2 + 1]} : Vec2{});
	}
	// EI (D3D) triangles are the opposite winding of the remake's front faces.
	for (uint32_t i = 0; i + 2 < f.indices; i += 3) {
		size_t p = f.iOff + size_t(i) * 2;
		uint32_t a = u16(d, p), b = u16(d, p + 2), cc = u16(d, p + 4);
		if (a >= f.comps || b >= f.comps || cc >= f.comps) continue;
		m.indices.insert(m.indices.end(), {a, cc, b});
	}
	return m;
}

static std::vector<std::pair<std::string, std::string>> parseLnk(const Bytes& d) {
	std::vector<std::pair<std::string, std::string>> out;
	if (d.size() < 4) return out;
	size_t p = 4;
	uint32_t count = u32(d, 0);
	for (uint32_t i = 0; i < count && p + 4 <= d.size(); ++i) {
		uint32_t n = u32(d, p);
		std::string name = lower(ascii(d, p + 4, n));
		p += 4 + n;
		uint32_t pn = u32(d, p);
		std::string parent = pn ? lower(ascii(d, p + 4, pn)) : std::string();
		p += 4 + pn;
		out.emplace_back(name, parent);
	}
	return out;
}

static std::map<std::string, std::vector<float>> parseBones(const ResArchive& figures, const std::string& templ,
		const std::vector<std::string>& partNames) {
	std::map<std::string, std::vector<float>> out;
	Bytes d = figures.read(templ + ".bon");
	if (ResArchive::isArchive(d)) {
		auto arc = ResArchive::fromBytes(d);
		if (!arc) return out;
		for (auto& [part, _] : arc->entries()) {
			Bytes e = arc->read(part);
			auto b = floats(e, 0, e.size() & ~size_t(3));
			if (b.size() == LEGACY_VARIANTS * 3) {
				std::vector<float> full;
				for (int k : LEGACY_CORNERS) full.insert(full.end(), b.begin() + k * 3, b.begin() + k * 3 + 3);
				b = std::move(full);
			}
			out[part] = std::move(b);
		}
	} else if (d.size() >= 96 && partNames.size() == 1) {
		out[partNames[0]] = floats(d, 0, d.size() & ~size_t(3));
	}
	return out;
}

// Remake (figure.gd DETAILED_PARTS, AUD-4cf32f2): the Gipath ogre (unmoog1) takes the early ogre's hips (unmoog.mod,
// legacy format), which carry a skull on the belt; every other part and bone of the shipped model is the same. Its
// skins (Ogre00/01) have the skull painted; the Hadagan ogre's (unmoog2, Ogre02) does not, so it keeps its own. The
// part is taken only when its material and texture group match the shipped one.
static void detailedParts(const ResArchive& figures, const std::string& file, std::map<std::string, Fig>& figs) {
	struct Swap { const char* model; const char* part; const char* from; const char* fromPart; };
	static const Swap swaps[] = {{"unmoog1", "hp", "unmoog", "hp"}};
	for (const Swap& s : swaps) {
		const auto it = figs.find(s.part);
		if (file != s.model || it == figs.end() || !figures.has(std::string(s.from) + ".mod")) continue;
		const auto pkg = ResArchive::fromBytes(figures.read(std::string(s.from) + ".mod"));
		if (!pkg || !pkg->has(s.fromPart)) continue;
		Fig f = parse(pkg->read(s.fromPart));
		if (f.valid() && f.material == it->second.material && f.textureGroup == it->second.textureGroup) it->second = std::move(f);
	}
}

FigModel loadModel(const ResArchive& figures, const std::string& templateName) {
	FigModel model;
	std::string templ = lower(templateName);
	std::string file = fileName(templ);
	if (figures.has(templ + ".mod")) {
		auto pkg = ResArchive::fromBytes(figures.read(templ + ".mod"));
		if (!pkg) return model;
		std::map<std::string, Fig> figs;
		std::vector<std::string> names;
		for (auto& [entry, _] : pkg->entries()) {
			if (entry == file) continue;
			Fig f = parse(pkg->read(entry));
			if (f.valid()) {
				figs[entry] = std::move(f);
				names.push_back(entry);
			}
		}
		detailedParts(figures, file, figs);
		auto links = parseLnk(pkg->read(file));
		if (links.empty())
			for (auto& n : names) links.emplace_back(n, "");
		auto bones = parseBones(figures, templ, names);
		for (auto& [name, parent] : links) {
			FigModel::Part part;
			part.name = name;
			part.parent = parent;
			auto it = figs.find(name);
			if (it != figs.end()) {
				part.hasFig = true;
				part.fig = it->second;
			}
			auto bit = bones.find(name);
			if (bit != bones.end()) part.bone = bit->second;
			model.parts.push_back(std::move(part));
		}
	} else if (figures.has(templ + ".fig")) {
		Fig f = parse(figures.read(templ + ".fig"));
		if (f.valid()) {
			FigModel::Part part;
			part.name = templ;
			part.hasFig = true;
			part.fig = std::move(f);
			auto bones = parseBones(figures, templ, {templ});
			if (bones.count(templ)) part.bone = bones[templ];
			model.parts.push_back(std::move(part));
		}
	}
	return model;
}

}  // namespace fig

// ------------------------------------------------------------ GameData -----

// ---------------------------------------------------- TEXT (text.gd) ------

namespace text {

static const uint16_t CP1251[128] = {
	0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
	0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0098, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
	0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
	0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457,
};
static const uint16_t CP1250[128] = {
	0x20AC, 0x0081, 0x201A, 0x0083, 0x201E, 0x2026, 0x2020, 0x2021, 0x0088, 0x2030, 0x0160, 0x2039, 0x015A, 0x0164, 0x017D, 0x0179,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0098, 0x2122, 0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A,
	0x00A0, 0x02C7, 0x02D8, 0x0141, 0x00A4, 0x0104, 0x00A6, 0x00A7, 0x00A8, 0x00A9, 0x015E, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x017B,
	0x00B0, 0x00B1, 0x02DB, 0x0142, 0x00B4, 0x00B5, 0x00B6, 0x00B7, 0x00B8, 0x0105, 0x015F, 0x00BB, 0x013D, 0x02DD, 0x013E, 0x017C,
	0x0154, 0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7, 0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E,
	0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7, 0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF,
	0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7, 0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED, 0x00EE, 0x010F,
	0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7, 0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
};
static const uint16_t CP1252[32] = {
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

static void appendUtf8(std::string& out, uint32_t c) {
	if (c < 0x80) {
		out += char(c);
	} else if (c < 0x800) {
		out += char(0xC0 | (c >> 6));
		out += char(0x80 | (c & 0x3F));
	} else {
		out += char(0xE0 | (c >> 12));
		out += char(0x80 | ((c >> 6) & 0x3F));
		out += char(0x80 | (c & 0x3F));
	}
}

std::string toUtf8(const Bytes& bytes, int codePage) {
	std::string out;
	for (uint8_t b : bytes) {
		if (b == 0) break;
		uint32_t c = b;
		if (b >= 0x80) {
			if (codePage == 1252) c = b < 0xA0 ? CP1252[b - 0x80] : b;  // Latin-1 above 0x9F
			else if (codePage == 1250) c = CP1250[b - 0x80];  // the Polish edition
			else c = b < 0xC0 ? CP1251[b - 0x80] : 0x0410 + (b - 0xC0);  // А..я
		}
		appendUtf8(out, c);
	}
	return out;
}

// The Polish letters of Windows-1250 that sit on bytes a Western page keeps for punctuation or controls: ł (0xB3),
// ą (0xB9), ż (0xBF), Ł (0xA3), Ą (0xA5), Ż (0xAF), ś and Ś (0x9C, 0x8C), ź and Ź (0x9F, 0x8F). The Polish edition
// writes hundreds of them; the German umlauts (0xC4 ...) are the same byte in both pages and do not count.
static bool polishLetter(uint8_t b) {
	switch (b) {
		case 0x8C: case 0x8F: case 0x9C: case 0x9F: case 0xA3: case 0xA5: case 0xAF:
		case 0xB3: case 0xB9: case 0xBF: return true;
		default: return false;
	}
}

int detectCodePage(const ResArchive& texts) {
	size_t ascii = 0, high = 0, polish = 0;
	for (const auto& [n, entry] : texts.entries()) {
		if (n.rfind("string ", 0) != 0) continue;
		for (uint8_t b : texts.read(n)) {
			if (b >= 0xC0) ++high;
			else if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z')) ++ascii;
			if (polishLetter(b)) ++polish;
		}
	}
	if (high > ascii) return 1251;
	// A few of these bytes in a Western text are a price in pounds sterling, not an edition's letters.
	return polish >= 8 ? 1250 : 1252;
}

std::string detectLanguage(const ResArchive& texts, int codePage) {
	if (codePage == 1251) return "ru";
	int umlauts = 0;
	for (const auto& [n, entry] : texts.entries()) {
		if (n.rfind("string ", 0) != 0) continue;
		for (uint8_t b : texts.read(n))
			if (b == 0xC4 || b == 0xD6 || b == 0xDC || b == 0xE4 || b == 0xF6 || b == 0xFC || b == 0xDF) ++umlauts;
	}
	return umlauts >= 50 ? "de" : "en";
}

}  // namespace text

std::string GameData::text(const std::string& key) const {
	const std::string name = lower(key);
	const ResArchive* archive = textArchive();
	Bytes raw = archive ? archive->read(name) : Bytes();
	// game_data.gd archive_text: an entry missing or empty in texts.res comes from textslmp.res (AUD-3b90e99).
	if (raw.empty())
		if (const ResArchive* lmp = textLmpArchive(); lmp && lmp != archive) raw = lmp->read(name);
	std::string s = text::toUtf8(raw, codePage);
	s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
	if(officialAstral)s=astral::text(name,s,language,remakeText);
	return textFilter_ ? textFilter_(name, s) : s;
}

void GameData::share(const GameData& from) {
	root = from.root;
	textures = from.textures;
	figures = from.figures;
	redress = from.redress;
	menus = from.menus;
	database = from.database;
	texts = from.texts;
	textsLmp = from.textsLmp;
	borrowedTextsLmp_ = from.borrowedTextsLmp_;
	codePage = from.codePage;
	language = from.language;
	officialAstral = from.officialAstral;
	looseOverrides = from.looseOverrides;  // GH-308: a map load borrowing the game's data reads the mods' maps
	multiplayerDatabaseOverrides = from.multiplayerDatabaseOverrides;
	db = from.db;
	ai = from.ai;
	tiledesc = from.tiledesc;
	borrowedTexts_ = from.borrowedTexts_;
	textFilter_ = from.textFilter_;
	std::lock_guard<std::mutex> lock(modelMutex_);
	models_.clear();
}

std::unique_ptr<GameData> GameData::textView(TextFilter filter) const {
	auto view = std::make_unique<GameData>();
	view->root = root;
	view->codePage = codePage;
	view->language = language;
	view->officialAstral = officialAstral;
	view->remakeText = remakeText;
	view->db = db;
	view->ai = ai;
	view->tiledesc = tiledesc;
	view->borrowedTexts_ = textArchive();
	view->borrowedTextsLmp_ = textLmpArchive();
    if (textFilter_) {
        const auto previous = textFilter_;
        view->textFilter_ = [previous, filter = std::move(filter)](const std::string& key, const std::string& raw) {
            const std::string source = previous(key, raw);
            return filter ? filter(key, source) : source;
        };
    } else view->textFilter_ = std::move(filter);
	return view;
}

std::string GameData::unitTitle(const std::string& prototype) const {
	if (prototype.empty()) return {};
	std::string key = lower(prototype);
	std::replace(key.begin(), key.end(), ' ', '_');
	std::string t = text("unit " + key);
	if (t.empty()) t = text("pers " + prototype);
	t = t.substr(0, t.find('\n'));
	const size_t a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t");
	return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
}

namespace reg {
File parse(const Bytes& d) {
	File out;
	if (d.size() < 6 || u32(d, 0) != 0x45AB3EFBu) return out;
	const uint16_t n = u16(d, 4);
	for (uint16_t i = 0; i < n; ++i) {
		const size_t at = 6 + size_t(i) * 6 + 2;
		if (at + 4 > d.size()) break;
		const size_t off = u32(d, at);
		if (off + 4 > d.size()) break;
		const uint16_t kc = u16(d, off), nl = u16(d, off + 2);
		if (off + 4 + nl > d.size()) break;
		const std::string name(d.begin() + std::ptrdiff_t(off + 4), d.begin() + std::ptrdiff_t(off + 4 + nl));
		Section& keys = out[name];
		const size_t table = off + 4 + nl;
		for (uint16_t k = 0; k < kc; ++k) {
			if (table + size_t(k) * 6 + 6 > d.size()) break;
			size_t q = off + u32(d, table + size_t(k) * 6 + 2);
			if (q + 3 > d.size()) break;
			const uint8_t t = d[q];
			const uint16_t kl = u16(d, q + 1);
			if (q + 3 + kl > d.size()) break;
			const std::string key(d.begin() + std::ptrdiff_t(q + 3), d.begin() + std::ptrdiff_t(q + 3 + kl));
			q += 3 + kl;
			Value v;
			v.list = (t & 0x80) != 0;
			size_t count = 1;
			if (v.list) {
				count = u16(d, q);
				q += 2;
			}
			bool ok = true;
			for (size_t j = 0; j < count && ok; ++j) {
				switch (t & 0x7f) {
				case 0:
					ok = q + 4 <= d.size();
					if (ok) v.numbers.push_back(double(int32_t(u32(d, q))));
					q += 4;
					break;
				case 1:
					ok = q + 4 <= d.size();
					if (ok) v.numbers.push_back(double(f32(d, q)));
					q += 4;
					break;
				case 2: {
					const uint16_t l = u16(d, q);
					ok = q + 2 + l <= d.size();
					if (ok) v.strings.emplace_back(d.begin() + std::ptrdiff_t(q + 2), d.begin() + std::ptrdiff_t(q + 2 + l));
					q += 2 + size_t(l);
					break;
				}
				default:
					ok = false;
				}
			}
			keys[key] = std::move(v);
		}
	}
	return out;
}

double value(const File& f, const std::string& section, const std::string& key, double fallback, size_t index) {
	const auto s = f.find(section);
	if (s == f.end()) return fallback;
	const auto k = s->second.find(key);
	if (k == s->second.end()) return fallback;
	const std::vector<double>& n = k->second.numbers;
	if (!k->second.list) return n.empty() ? fallback : n[0];  // a single value ignores the index
	return index < n.size() ? n[index] : fallback;
}
}  // namespace reg

namespace play {
static Tuning& tuningStore() {
	static Tuning t;
	return t;
}
const Tuning& tuning() { return tuningStore(); }
void setTuning(const Tuning& t) { tuningStore() = t; }

Tuning tuningFrom(const reg::File& f) {
	Tuning t;
	auto get = [&f](const char* section, const std::string& key, float& v) { v = float(reg::value(f, section, key, v)); };
	get("RPG", "BackstabAdd", t.backstabAdd);
	get("RPG", "DamageLevel2", t.damageLevel2);
	get("RPG", "DamageLevel2Value", t.damageLevel2Value);
	get("RPG", "DamageLevel1", t.damageLevel1);
	get("RPG", "DamageLevel1Value", t.damageLevel1Value);
	get("RPG", "DamageLevelRunLimit", t.damageLevelRunLimit);
	get("RPG", "Item Durability Critical", t.itemDurabilityCritical);
	get("RPG", "RotateSpeedMult", t.rotateSpeedMult);
	get("RPG", "Skill Val 1", t.skillVal1);
	get("RPG", "Skill Val 2", t.skillVal2);
	get("RPG", "Perk Power Base", t.perkPowerBase);
	get("RPG", "Consider Modifier", t.considerModifier);
	get("RPG", "Consider Log Base", t.considerLogBase);
	for (int i = 0; i < 5; ++i) {
		get("RPG", "HP Val " + std::to_string(i + 1), t.hpVal[size_t(i)]);
		get("RPG", "MP Val " + std::to_string(i + 1), t.mpVal[size_t(i)]);
	}
	get("Logic", "CallForHelpRadius", t.callForHelpRadius);
	get("Logic", "CallForHelpRadiusDefault", t.callForHelpRadiusDefault);
	get("Logic", "RangedAttackDist", t.rangedAttackDist);
	get("Logic", "RangedRunDist", t.rangedRunDist);
	get("Logic", "FollowMinDist", t.followMinDist);
	get("Logic", "FollowMaxDist", t.followMaxDist);
	get("Logic", "PlayerCallForHelp", t.playerCallForHelp);
	get("Logic", "SwarmRadius", t.swarmRadius);
	auto list = [&f](const char* key, std::vector<float>& v) {
		const auto s = f.find("DifficultyLevels");
		if (s == f.end()) return;
		const auto k = s->second.find(key);
		if (k == s->second.end() || k->second.numbers.empty()) return;
		v.assign(k->second.numbers.begin(), k->second.numbers.end());
	};
	list("Attack", t.difficultyAttack);
	list("Defence", t.difficultyDefence);
	list("Absorption", t.difficultyAbsorption);
	return t;
}

FollowStep followStep(float distToTarget, float goalToTarget) {
	const Tuning& t = tuning();
	if (distToTarget < t.followMinDist) return FollowStep::Stop;
	return goalToTarget > t.followMaxDist ? FollowStep::Walk : FollowStep::Hold;
}

bool answersPartyCall(float groundDist) { return groundDist <= tuning().playerCallForHelp; }

bool swarmCandidate(float distToPoint, bool inAggression) { return inAggression || distToPoint < tuning().swarmRadius; }

bool followerFar(float dist, float k) { return dist > tuning().followMaxDist * k + 1.0f; }

float difficulty(int level, DifficultyKey key, bool named, bool partyUnit) {
	if (level < 0) return 1.0f;
	if (key == DifficultyKey::Absorption ? partyUnit : named) return 1.0f;
	const Tuning& t = tuning();
	const std::vector<float>& v = key == DifficultyKey::Attack ? t.difficultyAttack
		: key == DifficultyKey::Defence ? t.difficultyDefence : t.difficultyAbsorption;
	return size_t(level) < v.size() ? v[size_t(level)] : 1.0f;
}
}  // namespace play

namespace play {
float stepSound(const reg::File& tiledesc, int groundType) {
	return float(reg::value(tiledesc, std::to_string(groundType), "StepSound", 100.0)) / 100.0f;
}

int groundCostMul(const reg::File& tiledesc, int groundType) {
	return int(reg::value(tiledesc, std::to_string(groundType), "CostMul", 1.0));
}

float stepWeight(int cost, int speed) {
	// Cell value by cost bucket (rows) and speed bucket (columns); 0 closed.
	static const uint8_t value[5][16] = {
		{0, 0, 1, 1, 1, 1, 4, 7, 11, 12, 14, 14, 15, 15, 15, 15},
		{0, 0, 1, 1, 1, 1, 4, 7, 11, 12, 13, 13, 13, 13, 13, 13},
		{0, 0, 1, 1, 1, 1, 4, 7, 8, 9, 10, 10, 10, 10, 10, 10},
		{0, 0, 1, 1, 1, 1, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6},
		{0, 0, 1, 1, 1, 1, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3},
	};
	// The step cost by cell value, 1024 = one cell.
	static const int stepCost[16] = {-1, 0x6400, 0x77ec, 0x8bd8, 0x2ff8, 0x37f0, 0x3ffc, 0xdfc, 0xfff,
		0x11fd, 0x1400, 0x666, 0x732, 0x800, 0x400, 0x4cc};
	if (cost < 0 || cost > 70 || speed < 0) return 0.0f;
	const int row = cost < 3 ? (cost > 1 ? 1 : 0) : cost < 10 ? 2 : cost < 35 ? 3 : 4;
	const int v = value[row][std::min(15, (speed + 50) / 102)];
	return v == 0 ? 0.0f : float(stepCost[v]) / 1024.0f;
}
}  // namespace play

bool GameData::open(const std::string& rootPath, std::string* error) {
	borrowedTexts_ = nullptr;
	borrowedTextsLmp_ = nullptr;
	textFilter_ = {};
	officialAstral = false;
	root = rootPath;
	ai = reg::parse(readFile("config/ai.reg"));
	if (const auto aiinfo = ResArchive::open(findFile("res/aiinfo.res")); aiinfo && aiinfo->has("tiledesc.reg"))
		tiledesc = reg::parse(aiinfo->read("tiledesc.reg"));
	textures = ResArchive::open(findFile("res/textures.res"));
	figures = ResArchive::open(findFile("res/figures.res"));
	redress = ResArchive::open(findFile("res/redress.res"));
	menus = ResArchive::open(findFile("res/menus.res"));
	database = ResArchive::open(findFile("res/database.res"));
	texts = ResArchive::open(findFile("res/texts.res"));
	textsLmp = ResArchive::open(findFile("res/textslmp.res"));
	if (texts) {
		codePage = text::detectCodePage(*texts);
		language = text::detectLanguage(*texts, codePage);
		const auto campaign=daylight::parseCampaign(text::toUtf8(texts->read("map.txt"),codePage));
		officialAstral=campaignprofile::detect(campaign)==campaignprofile::Id::Astral;
	}
	loadDatabase();
	if (!textures || !figures) {
		if (error) *error = "Could not read res/textures.res or res/figures.res under " + rootPath;
		return false;
	}
	// The process's ai.reg tuning: only a folder that opened as a game installs its own (Port audit AUD-8046d1d).
	play::setTuning(play::tuningFrom(ai));
	return true;
}

void GameData::loadDatabase() {
	if (!database) return;
	if(officialAstral)database->entryFilter=[](const std::string& name,const Bytes& bytes){return astral::databaseEntry(name,bytes);};
	db=std::make_shared<Database>(Database::load(*database));
	// game_data.gd: the quest items of the original's multiplayer quests (script ids 71,
	// 80-86) ship only in databaseLMP.res; the campaign plays those quests too.
	if (const auto multiplayer = ResArchive::open(findFile("res/databaselmp.res"))) {
		multiplayer->overrides = multiplayerDatabaseOverrides;  // GH-308: a mod's multiplayer database files
		db->appendMissing("quest_items", Database::loadItems(*multiplayer).table("quest_items"));
	}
}

std::string GameData::findFile(const std::string& rel) const {
	namespace fs = std::filesystem;
	if (looseOverrides) {
		std::string key = lower(rel);
		std::replace(key.begin(), key.end(), '\\', '/');
		if (const auto it = looseOverrides->find(key); it != looseOverrides->end()) return it->second;
	}
	fs::path p = toPath(root) / toPath(rel);
	if (fs::exists(p)) return fromPath(p);
	fs::path q = toPath(root) / toPath(lower(rel));
	if (fs::exists(q)) return fromPath(q);
	// A case-sensitive volume with the original's mixed-case layout (Res/, Maps/, Config/): each part by its
	// spelling on disk, as the importer and GameFiles._resolve (Port audit AUD-56820a4).
	const fs::path found = gameimport::resolveCase(toPath(root), rel);
	return fromPath(found.empty() ? p : found);
}

std::vector<std::string> GameData::fileStems(const std::string& folder, const std::string& extension) const {
	namespace fs = std::filesystem;
	std::set<std::string> stems;
	const std::string suffix = lower(extension);
	const auto add = [&](const std::string& name) {
		if (name.size() > suffix.size() && name.find('/') == std::string::npos &&
			name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
			stems.insert(name.substr(0, name.size() - suffix.size()));
	};
	std::error_code ec;
	for (fs::directory_iterator it(toPath(findFile(folder)), ec), end; !ec && it != end; it.increment(ec)) {
		std::error_code typeError;
		if (it->is_regular_file(typeError)) add(lower(fromPath(it->path().filename())));
	}
	if (looseOverrides) {
		const std::string prefix = lower(folder) + "/";
		for (auto it = looseOverrides->lower_bound(prefix); it != looseOverrides->end() && it->first.rfind(prefix, 0) == 0; ++it)
			add(it->first.substr(prefix.size()));
	}
	return {stems.begin(), stems.end()};
}

void GameData::setLooseOverrides(std::shared_ptr<const std::map<std::string, std::string>> overrides, bool processTuning) {
	const auto hasAi = [](const std::shared_ptr<const std::map<std::string, std::string>>& o) {
		return o && o->count("config/ai.reg") != 0;
	};
	const bool reread = hasAi(looseOverrides) || hasAi(overrides);
	looseOverrides = std::move(overrides);
	if (reread && !root.empty()) ai = reg::parse(readFile("config/ai.reg"));
	if (reread && !root.empty() && processTuning) play::setTuning(play::tuningFrom(ai));
}

Bytes GameData::readFile(const std::string& rel) const {
	bool opened = false;
	Bytes bytes = readWholeFile(toPath(findFile(rel)), &opened);
	if (!opened) return {};
	// A mod's own file is read as it is: the official Lost in Astral fixes (astral::mapFile) are for the game's.
	std::string key = lower(rel);
	std::replace(key.begin(), key.end(), '\\', '/');
	if (looseOverrides && looseOverrides->count(key)) return bytes;
	if(officialAstral)return astral::mapFile(rel,bytes);
	return bytes;
}

Image GameData::loadImage(const std::string& name, bool* fromOverride) const {
	std::string n = lower(name) + ".mmp";
	const ResArchive& archive = !textures->has(n) && menus && menus->has(n) ? *menus : *textures;
	if (fromOverride) *fromOverride = archive.overrides && archive.overrides->contains(n);
	Image image = mmp::decode(archive.read(n));
	image.name = lower(name);
	return image;
}

FigModel GameData::model(const std::string& templ) const {
	return fig::loadModel(figureArchive(templ), templ);
}

struct GameData::FigureViews {
	std::map<std::string, std::shared_ptr<ResArchive>> views;  // per template, over the archives in its layers
};

const ResArchive& GameData::figureArchive(const std::string& templ) const {
	static const ResArchive empty;
	const std::string t = lower(templ);
	bool inFigures = false, menusOnly = false;
	for (const char* ext : {".mod", ".fig", ".bon", ".anm"}) {
		if (figures && figures->has(t + ext)) inFigures = true;
		else if (menus && menus->has(t + ext)) menusOnly = true;
	}
	if (!menusOnly) return figures ? *figures : empty;
	if (!inFigures) return *menus;
	// Split between the archives: a view whose every file comes from figures.res, else menus.res.
	static std::mutex guard;
	std::lock_guard<std::mutex> lock(guard);
	auto& self = const_cast<GameData&>(*this);
	if (!self.figureViews_) self.figureViews_ = std::make_shared<FigureViews>();
	auto& view = figureViews_->views[t];
	if (!view || view->layers.size() != 2 || view->layers[0] != figures || view->layers[1] != menus) {
		view = std::make_shared<ResArchive>();
		view->layers = {figures, menus};
	}
	return *view;
}

Vec3 rotate(const Quat& q, const Vec3& v) {
	// v' = v + 2w(u x v) + 2 u x (u x v), u = (x, y, z)
	Vec3 u{q.x, q.y, q.z};
	auto cross = [](const Vec3& a, const Vec3& b) { return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
	Vec3 t = cross(u, v);
	t = {t.x * 2, t.y * 2, t.z * 2};
	Vec3 ut = cross(u, t);
	return {v.x + q.w * t.x + ut.x, v.y + q.w * t.y + ut.y, v.z + q.w * t.z + ut.z};
}

// ------------------------------------------------------------- Animation ---

namespace anim {

AnimTrack parseTrack(const Bytes& d) {
	AnimTrack t;
	if (d.size() < 8) return t;
	size_t p = 0;
	uint32_t rc = u32(d, p);
	p += 4;
	if (p + size_t(rc) * 16 > d.size()) return t;
	t.rot.reserve(rc);
	for (uint32_t i = 0; i < rc; ++i, p += 16) {
		Quat q{f32(d, p), f32(d, p + 4), f32(d, p + 8), f32(d, p + 12)};
		float l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
		t.rot.push_back(l > 0 ? Quat{q.w / l, q.x / l, q.y / l, q.z / l} : Quat{});
	}
	if (p + 4 > d.size()) return t;
	uint32_t tc = u32(d, p);
	p += 4;
	if (p + size_t(tc) * 12 > d.size()) return t;
	t.pos.reserve(tc);
	for (uint32_t i = 0; i < tc; ++i, p += 12) t.pos.push_back({f32(d, p), f32(d, p + 4), f32(d, p + 8)});
	if (p + 8 <= d.size()) {
		uint32_t fc = u32(d, p), vc = u32(d, p + 4);
		if (fc > 0 && vc > 0 && p + 8 + size_t(fc) * vc * 12 <= d.size()) {
			t.morphFrames = fc;
			t.morphVerts = vc;
		}
	}
	return t;
}

AnimClip parseClip(const std::string& name, const Bytes& d) {
	AnimClip c;
	c.name = lower(name);
	c.loop = !c.name.empty() && c.name[0] == 'c';
	auto arc = ResArchive::fromBytes(d);
	if (!arc) return c;
	size_t keys = 1;
	for (auto& [part, _] : arc->entries()) {
		AnimTrack t = parseTrack(arc->read(part));
		if (t.rot.empty() && t.pos.empty()) continue;
		keys = std::max({keys, t.rot.size(), size_t(t.morphFrames)});
		c.tracks[part] = std::move(t);
	}
	c.length = std::max(1.0f, float(keys - 1)) / FPS;
	return c;
}

std::unique_ptr<ResArchive> anmArchive(const ResArchive& figures, const std::string& templ) {
	return ResArchive::fromBytes(figures.read(lower(templ) + ".anm"));
}

std::vector<std::string> clipNamesIn(const ResArchive* anm) {
	std::vector<std::string> out;
	if (anm)
		for (auto& [name, _] : anm->entries()) out.push_back(name);
	return out;
}

AnimClip loadClipIn(const ResArchive* anm, const std::string& clip) {
	if (!anm || !anm->has(clip)) return {};
	return parseClip(clip, anm->read(clip));
}

std::vector<std::string> clipNames(const ResArchive& figures, const std::string& templ) {
	return clipNamesIn(anmArchive(figures, templ).get());
}

AnimClip loadClip(const ResArchive& figures, const std::string& templ, const std::string& clip) {
	return loadClipIn(anmArchive(figures, templ).get(), clip);
}

std::vector<std::vector<Vec3>> trackMorphs(const Bytes& d) {
	std::vector<std::vector<Vec3>> out;
	if (d.size() < 8) return out;
	const size_t rot = 4 + size_t(u32(d, 0)) * 16;
	if (d.size() < rot + 4) return out;
	const size_t o = rot + 4 + size_t(u32(d, rot)) * 12;
	if (d.size() < o + 8) return out;
	const uint32_t fc = u32(d, o), vc = u32(d, o + 4);
	if (fc == 0 || vc == 0 || d.size() < o + 8 + size_t(fc) * vc * 12) return out;
	out.resize(fc);
	for (uint32_t k = 0; k < fc; ++k) {
		out[k].reserve(vc);
		for (uint32_t i = 0; i < vc; ++i) {
			const size_t p = o + 8 + (size_t(k) * vc + i) * 12;
			out[k].push_back({f32(d, p), f32(d, p + 4), f32(d, p + 8)});
		}
	}
	return out;
}

Morphs loadMorphs(const ResArchive& figures, const std::string& templ) {
	return loadMorphsIn(anmArchive(figures, templ).get());
}

Morphs loadMorphsIn(const ResArchive* arc) {
	Morphs res;
	if (!arc) return res;
	for (auto& [clip, _] : arc->entries()) {
		auto tracks = ResArchive::fromBytes(arc->read(clip));
		if (!tracks) continue;
		for (auto& [part, __] : tracks->entries()) {
			std::vector<std::vector<Vec3>> frames = trackMorphs(tracks->read(part));
			if (frames.empty()) continue;
			MorphPart& m = res[lower(part)];
			auto& range = m.clips[lower(clip)];
			if (range.second == 0) range.first = int(m.frames.size());
			range.second += int(frames.size());
			for (auto& f : frames) m.frames.push_back(std::move(f));
		}
	}
	return res;
}

bool morphWeights(const MorphPart& part, const std::string& clip, float keyFrame, int& a, int& b, float& t) {
	const auto it = part.clips.find(clip);
	if (it == part.clips.end() || it->second.second <= 0) return false;
	const int first = it->second.first, count = it->second.second;
	const float f = std::max(keyFrame, 0.0f);
	const int k = int(f);
	if (k + 1 < count) {
		a = first + k;
		b = first + k + 1;
		t = f - float(k);
	} else {
		a = b = first + count - 1;
		t = 0.0f;
	}
	return true;
}

std::vector<uint16_t> figVertexIndex(const Fig& f) {
	std::vector<uint16_t> out;
	if (!f.valid()) return out;
	out.reserve(f.comps);
	for (uint32_t i = 0; i < f.comps; ++i) out.push_back(u16(f.data, f.cOff + size_t(i) * 6));
	return out;
}

void morphPositions(const std::vector<Vec3>& rest, const std::vector<uint16_t>& vertex, const std::vector<Vec3>& a,
		const std::vector<Vec3>& b, float t, std::vector<Vec3>& out) {
	out = rest;
	for (size_t j = 0; j < out.size() && j < vertex.size(); ++j) {
		const size_t v = vertex[j];
		if (v < a.size()) out[j] = {out[j].x + a[v].x * (1 - t), out[j].y + a[v].y * (1 - t), out[j].z + a[v].z * (1 - t)};
		if (v < b.size() && t != 0.0f) out[j] = {out[j].x + b[v].x * t, out[j].y + b[v].y * t, out[j].z + b[v].z * t};
	}
}

std::string idleClip(const std::vector<std::string>& names) {
	for (const char* preferred : {"cidle", "cidle01"})
		if (std::find(names.begin(), names.end(), preferred) != names.end()) return preferred;
	for (const auto& n : names)
		if (n.rfind("cidle", 0) == 0) return n;
	return {};
}

Quat mul(const Quat& a, const Quat& b) {
	return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}

Quat slerp(Quat a, Quat b, float t) {
	float d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
	if (d < 0) {  // shortest arc, like Godot's Quaternion.slerp
		b = {-b.w, -b.x, -b.y, -b.z};
		d = -d;
	}
	float ka = 1 - t, kb = t;
	if (d < 0.9995f) {
		float th = std::acos(d), s = std::sin(th);
		ka = std::sin((1 - t) * th) / s;
		kb = std::sin(t * th) / s;
	}
	Quat q{a.w * ka + b.w * kb, a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb};
	float l = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
	return l > 0 ? Quat{q.w / l, q.x / l, q.y / l, q.z / l} : Quat{};
}

template <typename T, typename F>
static T sample(const std::vector<T>& keys, float frame, F lerp) {
	if (keys.size() == 1 || frame <= 0) return keys.front();
	size_t k = size_t(frame);
	if (k + 1 >= keys.size()) return keys.back();
	return lerp(keys[k], keys[k + 1], frame - float(k));
}

Quat sampleRot(const AnimTrack& t, float frame) {
	if (t.rot.empty()) return {};
	return sample(t.rot, frame, slerp);
}

Vec3 samplePos(const AnimTrack& t, float frame) {
	if (t.pos.empty()) return {};
	return sample(t.pos, frame, [](const Vec3& a, const Vec3& b, float f) {
		return Vec3{a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f, a.z + (b.z - a.z) * f};
	});
}

namespace {
float clipFrame(const AnimClip* clip, float time) {
	if (!clip || clip->length <= 0) return 0;
	float t = clip->loop ? std::fmod(std::max(time, 0.0f), clip->length) : std::clamp(time, 0.0f, clip->length);
	return t * FPS;
}

// Part i's key in the clip: its rotation, and for a root its translation (its bone offset without one).
void partKey(const FigModel& model, const std::vector<int>& parent, const std::vector<Vec3>& bone, const AnimClip* clip,
		float frame, float heightK, size_t i, Quat& key, Vec3& root) {
	const AnimTrack* track = nullptr;
	if (clip) {
		auto it = clip->tracks.find(model.parts[i].name);
		if (it != clip->tracks.end()) track = &it->second;
	}
	// A built part without a track gets an identity key (weapon mounts follow the hand).
	key = track ? sampleRot(*track, frame) : Quat{};
	if (parent[i] >= 0) return;
	if (track && !track->pos.empty()) {
		Vec3 t = samplePos(*track, frame);
		root = {t.x * heightK, t.y * heightK, t.z * heightK};
	} else {
		root = bone[i];
	}
}

void composePart(const std::vector<int>& parent, const std::vector<Vec3>& bone, size_t i, const Quat& key, const Vec3& root,
		std::vector<Vec3>& pos, std::vector<Quat>& rot) {
	int p = parent[i];
	if (p < 0) {
		rot[i] = key;
		pos[i] = root;
	} else {
		rot[i] = mul(key, rot[p]);
		Vec3 r = rotate(rot[p], bone[i]);
		pos[i] = {pos[p].x + r.x, pos[p].y + r.y, pos[p].z + r.z};
	}
}
}  // namespace

void pose(const FigModel& model, const std::vector<int>& parent, const std::vector<Vec3>& bone, const AnimClip* clip,
		float time, float heightK, std::vector<Vec3>& pos, std::vector<Quat>& rot) {
	poseBlend(model, parent, bone, clip, time, nullptr, 0.0f, 0.0f, heightK, pos, rot);
}

void poseBlend(const FigModel& model, const std::vector<int>& parent, const std::vector<Vec3>& bone, const AnimClip* clip,
		float time, const AnimClip* from, float fromTime, float w, float heightK, std::vector<Vec3>& pos, std::vector<Quat>& rot) {
	const size_t n = model.parts.size();
	pos.assign(n, {});
	rot.assign(n, {});
	const float frame = clipFrame(clip, time);
	const bool blend = from && w > 0;
	const float fromFrame = blend ? clipFrame(from, fromTime) : 0;
	for (size_t i = 0; i < n; ++i) {
		Quat key;
		Vec3 root;
		partKey(model, parent, bone, clip, frame, heightK, i, key, root);
		if (blend) {
			Quat old;
			Vec3 oldRoot;
			partKey(model, parent, bone, from, fromFrame, heightK, i, old, oldRoot);
			key = slerp(key, old, w);
			root = {root.x + (oldRoot.x - root.x) * w, root.y + (oldRoot.y - root.y) * w, root.z + (oldRoot.z - root.z) * w};
		}
		composePart(parent, bone, i, key, root, pos, rot);
	}
}

float heightScale(const Bytes& adb, float h) {
	if (adb.size() < 0x2C || adb[0] != 'A' || adb[1] != 'D' || adb[2] != 'B') return 1.0f;
	float c20 = f32(adb, 0x20), c24 = f32(adb, 0x24), c28 = f32(adb, 0x28);
	return c24 != 0 ? (h * (c28 - c20) + c20) / c24 : 1.0f;
}

std::vector<AdbClip> parseAdb(const Bytes& adb) {
	std::vector<AdbClip> out;
	if (adb.size() < 0x2C || adb[0] != 'A' || adb[1] != 'D' || adb[2] != 'B') return out;
	uint32_t count = u32(adb, 4);
	for (uint32_t i = 0; i < count; ++i) {
		size_t p = 0x2C + size_t(i) * 88;
		if (p + 88 > adb.size()) break;
		AdbClip c;
		c.name = lower(ascii(adb, p, 16));
		c.code = u32(adb, p + 0x14);
		c.weight = int32_t(u32(adb, p + 0x1C));
		c.speed = f32(adb, p + 0x24);
		c.frames = int32_t(u32(adb, p + 0x20));
		c.hitFrame = int32_t(u32(adb, p + 0x40));
		for (int k = 0; k < 4; ++k) c.steps[k] = int32_t(u32(adb, p + 0x30 + size_t(k) * 4));
		c.soundFrame = int32_t(u32(adb, p + 0x44));
		for (int k = 0; k < 4; ++k) c.sounds[k] = int32_t(u32(adb, p + 0x48 + size_t(k) * 4));
		out.push_back(std::move(c));
	}
	return out;
}

int hitTicks(int32_t hitFrame, float animSpeed) {
	if (hitFrame < 0) return -1;
	const float k = animSpeed != 0.0f ? animSpeed : 1.0f;
	return std::max(1, int(float(hitFrame) / k));
}

float moveRate(float mps, float heightK, float adbSpeed) {
	float d = heightK * adbSpeed * FPS;
	return d > 0 ? mps * 15.0f / d : 1.0f;
}

bool holdStoryPose(bool village, bool playerControlled, bool storyClipShown) {
	return village && !playerControlled && storyClipShown;
}

uint32_t adbCode(const std::string& action, uint32_t state, uint32_t weaponBit, uint32_t poseMod) {
	uint32_t act = 0;
	std::string a = action;
	if (a == "crawl") {
		a = "walk";
		state = 0x30000;  // code_for: crawling is a walk lying down
	}
	if (a == "run" && (state & 0x20000)) a = "walk";  // no running on knees or crawling
	if (a == "idle") act = AC_IDLE;
	else if (a == "walk") act = AC_WALK;
	else if (a == "run") act = AC_RUN;
	else if (a == "attack") act = AC_ATTACK;
	else if (a == "cast") act = 0xc0000;
	else if (a == "hit") act = AC_SUFFER;
	else if (a == "death") act = AC_DEATH;
	else if (a == "steal") return 0x40000u | 20u * 0x400000u;
	else if (a == "science") return 0x40000u | 21u * 0x400000u;  // USE_MOD: a lever
	else if (a == "loot") {
		// unit.gd _do_use, standing: AC_SPECIAL modifier 48 (bow / crossbow 52),
		// with the weapon bits and no combat state.
		return 0x40000u | ((weaponBit & 0x60u) ? 52u : 48u) * 0x400000u | weaponBit;
	}
	else if (a == "loot_kneel") {
		// kneeling / crawling: modifier 53 (bow / crossbow 22).
		return 0x40000u | ((weaponBit & 0x60u) ? 22u : 53u) * 0x400000u | weaponBit;
	}
	else return 0;
	uint32_t code = act | state | weaponBit;
	if (a == "idle") code |= STAGE_CYCLE | MOD_1;
	else if (a == "walk" || a == "run") code |= STAGE_CYCLE | poseMod;
	return code;
}

uint32_t crossCode(uint32_t fromState, uint32_t toState, uint32_t weaponBit) {
	uint32_t to = 0;
	switch (toState) {
	case ST_NEUTRAL: to = 1; break;
	case ST_ATTACK: to = 2; break;
	case ST_WARRY: to = 3; break;
	case ST_LIE: to = 4; break;
	case ST_REST: to = 5; break;
	default: return 0;
	}
	return weaponBit | fromState | AC_CROSS | to * MOD_1;
}

int postureOf(uint32_t state) { return state == ST_LIE ? 0 : state == ST_WARRY ? 1 : state == ST_REST ? 4 : 2; }

uint32_t standingState(bool alert, bool resting, bool neutral) {
	if (resting && !alert) return ST_REST;
	return !alert && neutral ? ST_NEUTRAL : ST_ATTACK;
}

bool crosses(uint32_t fromState, uint32_t toState, bool moving) {
	return fromState != toState && (!moving || postureOf(fromState) != postureOf(toState));
}

bool hasNeutral(const std::vector<AdbClip>& adb) {
	for (const AdbClip& c : adb)
		if ((c.code & 0x3f8000u) == (AC_IDLE | ST_NEUTRAL)) return true;
	return false;
}

static bool adbSame(uint32_t a, uint32_t b, bool anyMod) {
	return ((a ^ b) & (anyMod ? 0xc03f8000u : 0xffff8000u)) == 0;
}

static std::string adbMatch(const std::vector<AdbClip>& adb, uint32_t q, bool anyMod,
	const std::function<bool(const std::string&)>& has, const std::function<uint32_t()>& rng) {
	std::vector<const AdbClip*> c;
	for (const AdbClip& e : adb) {
		// The query's weapon bits must all be in the clip's mask; an unarmed
		// query only takes unarmed clips.
		const uint32_t miss = (q & 0x7fff) == 0 ? e.code : (~e.code & q);
		if ((miss & 0x7fff) == 0 && adbSame(e.code, q, anyMod) && has(e.name)) c.push_back(&e);
	}
	if (c.empty()) return {};
	if (c.size() == 1) return c[0]->name;
	const int roll = int(rng() % 100);
	const AdbClip* first = c[rng() % c.size()];
	std::vector<const AdbClip*> kept;
	for (const AdbClip* e : c)
		if (e->weight >= roll) kept.push_back(e);
	return (kept.empty() ? first : kept[rng() % kept.size()])->name;
}

std::string adbPick(const std::vector<AdbClip>& adb, uint32_t code, bool fallback, bool anyMod,
	const std::function<bool(const std::string&)>& has, const std::function<uint32_t()>& rng) {
	std::string r = adbMatch(adb, code, anyMod, has, rng);
	if (r.empty()) r = adbMatch(adb, code & 0xffff8000u, anyMod, has, rng);
	if (r.empty() && (code & 0x38000) == 0x8000) {  // ST_REST
		r = adbMatch(adb, code & 0xfffc0000u, anyMod, has, rng);
		if (r.empty()) r = adbMatch(adb, (code & 0xfffd0000u) | 0x10000, anyMod, has, rng);
	}
	if (r.empty() && fallback) {
		std::vector<const AdbClip*> c;
		for (const AdbClip& e : adb)
			if (adbSame(e.code, code, anyMod) && has(e.name)) c.push_back(&e);
		if (!c.empty()) r = c[rng() % c.size()]->name;
	}
	return r;
}

std::string adbSpecial(const std::vector<AdbClip>& adb, uint32_t modifier, const std::function<bool(const std::string&)>& has) {
	for (const AdbClip& e : adb)
		if ((e.code & 0x3c0000u) == 0x40000u && (e.code & 0x3fc00000u) == modifier * MOD_1 && has(e.name)) return e.name;
	return "";
}

bool usesVillageIdle(const std::string& zoneType, const std::string& templateName) {
	return zoneType == "brief" && lower(templateName).rfind("unmod", 0) == 0;
}

std::string adbPickAction(const std::vector<AdbClip>& adb, uint32_t code,
		const std::function<bool(const std::string&)>& has, const std::function<uint32_t()>& rng) {
	const bool cycle = (code & STAGE_CYCLE) != 0;
	// unit.gd _do_use: model.pick(code) keeps a special action's modifier (any_mod false), so a loot, steal
	// or lever use without its own clip plays none. Any AC_SPECIAL clip matched before, a hero's waking up.
	const bool special = (code & 0x3c0000u) == 0x40000u;
	std::string r = adbPick(adb, code, true, !cycle && !special, has, rng);
	if (r.empty() && !special && (code & 0x3fc00000u)) r = adbPick(adb, code & ~0x3fc00000u, true, !cycle, has, rng);
	return r;
}

uint32_t humanHitCode(uint32_t state, bool moving, bool running, uint32_t weaponBit) {
	if (state == ST_LIE) return 0;  // posture 0: the hit adds no row
	const uint32_t posture = state & ~ST_ATTACK;  // neutral and attack are one standing posture
	if (!moving) return weaponBit | posture | AC_SUFFER | 24u * MOD_1;
	if (running && posture == ST_NEUTRAL) return weaponBit | ST_ATTACK | AC_SUFFER | 8u * MOD_1;
	return weaponBit | posture | AC_SUFFER | 16u * MOD_1;
}

BlowSide blowSide(float front, float right) {
	if (std::abs(right) >= std::abs(front)) return right > 0.0f ? BlowSide::Right : BlowSide::Left;
	return front > 0.0f ? BlowSide::Front : BlowSide::Behind;
}

uint32_t deathCode(uint32_t state, bool human, BlowSide side, uint32_t weaponBit) {
	const bool standing = state == ST_NEUTRAL || state == ST_ATTACK;
	if (standing) state = human ? ST_NEUTRAL : ST_ATTACK;
	const bool sided = human ? standing : side == BlowSide::Front || side == BlowSide::Behind;
	return weaponBit | state | AC_DEATH | (24u + (sided ? uint32_t(side) : 0u)) * MOD_1;
}

uint32_t sidelessDeath(uint32_t code) { return code & ~(7u * MOD_1); }

}  // namespace anim

bool unitBodyPart(const std::string& name, bool hasFig) {
	if (!hasFig || name.find('.') != std::string::npos) return false;
	for (const char* prefix : {"bw", "crbow", "base"})
		if (name.rfind(prefix, 0) == 0) return false;
	return name != "arrows" && name != "quiver" && name != "l_shell" && name != "r_shell";
}

// Template weapon meshes from unit_model.gd gear_plan. Without the database
// the goblin's weapon type is unknown; zone1's goblins (weapon type 3) carry
// the pike, so the sling (type 5 only) is left out.
static std::vector<std::string> unitExtraParts(const std::string& templ) {
	if (templ == "unmogo") return {"rh3.pike00"};
	if (templ == "unmoli") return {"rh3.trident"};
	if (templ == "unmodr") return {"rh3.tube00", "bd.box00"};
	if (templ == "unmori") return {"rh3.staff00"};
	return {};
}

static bool unitShowsPart(const std::string& templ, const std::vector<std::string>& mobParts, const FigModel::Part& part,
		const std::vector<std::string>& extra) {
	if (std::find(extra.begin(), extra.end(), part.name) != extra.end()) return part.hasFig;
	if (templ == "unmogo" && part.name == "sling") return false;
	if (!mobParts.empty())
		return part.hasFig && part.name.find('.') == std::string::npos &&
			std::find(mobParts.begin(), mobParts.end(), part.name) != mobParts.end();
	return unitBodyPart(part.name, part.hasFig);
}

UnitRig buildUnitRig(const GameData& data, const FigModel& model, const std::string& templateName, const Vec3& complexion,
		const std::vector<std::string>& mobParts) {
	UnitRig rig;
	std::string templ = lower(templateName);
	auto extra = unitExtraParts(templ);
	std::unordered_map<std::string, int> index;
	for (size_t i = 0; i < model.parts.size(); ++i) {
		const auto& part = model.parts[i];
		auto parent = index.find(part.parent);
		rig.parent.push_back(parent != index.end() ? parent->second : -1);
		rig.bone.push_back(fig::bonePos(part.bone, complexion));
		index[part.name] = int(i);
		if (part.hasFig && unitShowsPart(templ, mobParts, part, extra)) {
			rig.drawn.push_back(int(i));
			rig.drawnFig.push_back(int(i));
			rig.drawnAtlas.push_back(0);
		}
	}
	if (data.database) rig.heightK = anim::heightScale(data.database->read(templ + ".adb"), complexion.z);
	return rig;
}

UnitRig buildUnitRig(const GameData& data, const FigModel& model, const std::string& templateName, const Vec3& complexion,
		const gear::Plan& plan) {
	UnitRig rig;
	const std::string templ = lower(templateName);
	std::unordered_map<std::string, int> index;
	for (size_t i = 0; i < model.parts.size(); ++i) {
		const auto& part = model.parts[i];
		auto parent = index.find(part.parent);
		rig.parent.push_back(parent != index.end() ? parent->second : -1);
		rig.bone.push_back(fig::bonePos(part.bone, complexion));
		index[part.name] = int(i);
	}
	auto draw = [&](int link, int figIndex, bool secondary, bool weapon) {
		if (link < 0 || figIndex < 0 || !model.parts[size_t(figIndex)].hasFig) return;
		rig.drawn.push_back(link);
		rig.drawnFig.push_back(figIndex);
		rig.drawnAtlas.push_back(secondary ? 1 : 0);
		rig.drawnWeapon.push_back(weapon ? 1 : 0);
	};
	// Link order keeps parents before children, as the remake builds its nodes.
	for (size_t i = 0; i < model.parts.size(); ++i) {
		auto it = plan.meshFor.find(model.parts[i].name);
		if (it == plan.meshFor.end()) continue;
		auto f = index.find(it->second);
		const bool weapon = plan.weaponParts.count(it->first) != 0;
		draw(int(i), f != index.end() ? f->second : -1, weapon || plan.helmParts.count(it->first) != 0, weapon);
	}
	// unit_model.gd _build: the hair is a node under "hd" at the hair part's bone.
	auto hair = index.find(plan.hairPart);
	auto head = index.find("hd");
	if (!plan.hairPart.empty() && hair != index.end() && head != index.end()) {
		rig.parent[size_t(hair->second)] = head->second;
		draw(hair->second, hair->second, !plan.helmLayer.empty(), false);
	}
	if (data.database) rig.heightK = anim::heightScale(data.database->read(templ + ".adb"), complexion.z);
	return rig;
}

namespace gear {
static const char* const ARMOR_ORDER[] = {"shirt", "pants", "boots", "gloves", "plate", "leggings", "helm"};
static const std::map<std::string, std::vector<std::string>> ARMOR_PARTS = {
	{"plate", {"bd", "lh1", "lh2", "lh3", "rh1", "rh2", "rh3", "l_shell", "r_shell"}},
	{"leggings", {"hp", "ll1", "ll2", "ll3", "rl1", "rl2", "rl3"}},
	{"helm", {"hd"}},
};
static const std::map<std::string, const char*> WEAPON_MESH = {
	{"sword", "rh3.sword%02d"}, {"axe", "rh3.axe%02d"}, {"dagger", "rh3.dagger%02d"},
	{"spear", "rh3.pike%02d"}, {"hammer", "rh3.club%02d"}, {"crossbow", "rh3.crbow%02dmain"},
};
static const std::set<std::string> WEAPON_TYPES = {"sword", "axe", "dagger", "spear", "hammer", "bow", "crossbow"};
static const char* const NATURAL_WEAPONS[] = {"sword", "axe", "dagger", "spear", "hammer", "bow", "crossbow"};
static const std::set<std::string> ARMOR_TYPES = {"helm", "plate", "leggings", "shirt", "pants", "boots", "gloves"};

static std::string format(const char* pattern, int value) {
	char buf[96];
	std::snprintf(buf, sizeof(buf), pattern, value);
	return buf;
}

static std::string trim(const std::string& s) {
	const size_t a = s.find_first_not_of(" \t\r\n");
	if (a == std::string::npos) return {};
	return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

static int armorOrder(const std::string& type) {
	for (int i = 0; i < 7; ++i)
		if (type == ARMOR_ORDER[i]) return i;
	return -1;
}

static std::vector<std::string> strings(const DbRow& row, const std::string& col) {
	auto it = row.find(col);
	if (it == row.end()) return {};
	if (it->second.kind == DbValue::Kind::Strings) return it->second.strings;
	if (it->second.kind == DbValue::Kind::String && !it->second.s.empty()) return {it->second.s};
	return {};
}

std::pair<std::string, std::string> itemId(const std::string& id) {
	std::string base = lower(id);
	base = base.substr(0, base.find('@'));  // Items.unworn
	base = base.substr(0, base.find('|'));  // "<item>|<spell>"
	base = base.substr(0, base.find('['));
	base = trim(base);
	const size_t dot = base.rfind('.');
	if (dot == std::string::npos || dot == 0) return {base, {}};
	return {trim(base.substr(0, dot)), trim(base.substr(dot + 1))};
}

std::string equipmentLayer(const Database& db, const ResArchive* redress, bool weapon, const DbRow& row,
		const DbRow* material, const std::string& mask) {
	static const char* const WEAPONS[] = {"sw", "ax", "dg", "sp", "hm", "bw", "cb"};
	static const char* const ARMORS[] = {"hl", "pl", "lg", "sh", "pt", "bt", "gl"};
	const int type = int(Database::number(row, "type_id", -1));
	if (type < 0 || type >= 7) return {};
	char head[32];
	std::snprintf(head, sizeof(head), "%s_%02d.", (weapon ? WEAPONS : ARMORS)[type], int(Database::number(row, "texture1", 0)));
	const std::string tail = "." + std::to_string(int(Database::number(row, "texture2", 0)));
	auto layerOf = [&](const DbRow* m) { return head + (m ? lower(Database::text(*m, "code")) : std::string()) + tail; };
	const std::string layer = layerOf(material);
	if (!redress || redress->has(mask + layer + ".mmp") || Database::number(row, "deconstructable", 0) != 0) return layer;
	const std::string materialType = lower(Database::text(row, "material_type"));
	for (const DbRow& candidate : db.table("materials")) {
		if (lower(Database::text(candidate, "type")) != materialType) continue;
		const std::string authored = layerOf(&candidate);
		if (redress->has(mask + authored + ".mmp")) return authored;
	}
	return layer;
}

Plan plan(const Database* db, const ResArchive* redress, const FigModel& model, const std::string& templateName,
		const std::string& prototype, const Unit& unit) {
	Plan p;
	const std::string templ = lower(templateName);
	const DbRow* proto = db ? db->find("monster_prototypes", prototype) : nullptr;
	const DbRow* race = !unit.race.empty() && db ? db->find("race_models", unit.race)
		: proto ? db->find("race_models", Database::text(*proto, "base_race")) : nullptr;
	p.mask = race ? lower(Database::text(*race, "mask")) : std::string();
	if (p.mask.empty()) p.mask = templ;
	std::set<std::string> has;  // the figure's parts with a mesh
	for (const auto& part : model.parts)
		if (part.hasFig) has.insert(part.name);
	auto listed = [&](const std::string& name) {
		return unit.parts.empty() || std::find(unit.parts.begin(), unit.parts.end(), name) != unit.parts.end();
	};

	// --- the body, and natural weapons authored into the figure
	for (const auto& part : model.parts) {
		if (part.name.find('.') != std::string::npos || !part.hasFig) continue;
		if (unit.parts.empty() ? unitBodyPart(part.name, part.hasFig) : listed(part.name)) p.meshFor[part.name] = part.name;
	}
	auto natural = [&](const std::string& name) {
		if (has.count(name) && listed(name)) p.meshFor[name] = name;
	};
	if (templ == "unmogo") {
		// The ranged prototype keeps its sling, the others the pike.
		const bool ranged = proto && int(Database::number(*proto, "weapon_type_id", -1)) == 5;
		p.meshFor.erase("rh3.axeth00");
		p.meshFor.erase("rh3.sword00");
		p.meshFor.erase(ranged ? "rh3.pike00" : "sling");
		natural(ranged ? "sling" : "rh3.pike00");
	} else if (templ == "unmoli") {
		natural("rh3.trident");
	} else if (templ == "unmodr") {
		natural("rh3.tube00");
		natural("bd.box00");
	} else if (templ == "unmori") {
		natural("rh3.staff00");
	}

	// --- the skin: characters (race type 0x32) use the redress "skin_%02d";
	// creatures their map record's texture, else the race's list.
	const int protoSkin = proto ? int(Database::number(*proto, "skin", 0)) : 0;
	const int skinIndex = gear::skinIndex(unit.skin, p.mask, protoSkin);
	std::string skin = format("skin_%02d", skinIndex);
	if (race && int(Database::number(*race, "type_id", 0)) != 0x32) {
		const std::vector<std::string> skins = strings(*race, "textures");
		skin = skinIndex >= 0 && size_t(skinIndex) < skins.size() ? skins[size_t(skinIndex)] : skins.empty() ? std::string() : skins[0];
		if (!unit.texture.empty()) skin = unit.texture;
	} else if (!race) {
		skin = unit.texture == "default0" ? std::string() : unit.texture;
	}
	p.layers.push_back(lower(skin));
	p.surfaces.push_back(SkinSurface);

	// --- hair "hr.%02d"; a helm selects its armoured variant or hides it
	p.hair = unit.hair >= 0 ? unit.hair : proto ? int(Database::number(*proto, "hair", 0)) : 0;
	// GitHub #311: the detailed head wears the body's skin, a plain one too (before: always the prototype's).
	p.faceSkin = gear::skinIndex(unit.skin, p.mask, protoSkin);
	p.commander = proto && Database::number(*proto, "_arena_commander", 0) != 0;
	p.hairPart = format("hr.%02d", p.hair);
	if (!has.count(p.hairPart)) p.hairPart.clear();
	if (!db) return p;
	p.character = race && int(Database::number(*race, "type_id", 0)) == 0x32;
	p.armors = unit.hasArmors ? unit.armors : proto ? strings(*proto, "wears") : std::vector<std::string>{};

	// --- armour, in ARMOR_ORDER; plate and leggings by the record's layer order
	struct Worn {
		const DbRow* row;
		const DbRow* material;
		std::string type;
	};
	std::vector<Worn> worn;
	for (const std::string& w : unit.hasArmors ? unit.armors : proto ? strings(*proto, "wears") : std::vector<std::string>{}) {
		const auto [base, material] = itemId(w);
		if (db->find("weapons", base)) continue;  // Items.info: the first table holding the name
		const DbRow* a = db->find("armors", base);
		if (!a) continue;
		Worn item{a, material.empty() ? nullptr : db->find("materials", material), lower(Database::text(*a, "type"))};
		if (unit.peaceful && item.type == "helm") continue;
		worn.push_back(item);
	}
	std::stable_sort(worn.begin(), worn.end(), [](const Worn& x, const Worn& y) {
		const int xi = armorOrder(x.type), yi = armorOrder(y.type);
		if ((xi == 4 || xi == 5) && (yi == 4 || yi == 5)) {
			const uint32_t xp = uint32_t(Database::number(*x.row, "layer_order", 0));
			const uint32_t yp = uint32_t(Database::number(*y.row, "layer_order", 0));
			if (xp != yp) return xp < yp;
		}
		return xi < yi;
	});
	for (const Worn& a : worn) {
		const int t1 = int(Database::number(*a.row, "texture1", -1));
		if (t1 < 0 || !ARMOR_TYPES.count(a.type)) continue;
		const std::string layer = equipmentLayer(*db, redress, false, *a.row, a.material, p.mask);
		if (a.type == "helm") {
			// The helm has its own 128 px atlas; it is added under the head.
			p.helmLayer = layer;
			p.helmSurface = equipmentSurface(a.material);
			const std::string helm = format("hd.armor%02d", t1);
			if (has.count(helm)) {
				p.meshFor[helm] = helm;
				p.helmParts.insert(helm);
			}
			if (!p.hairPart.empty()) {
				const std::string armoured = p.hairPart + format(".armor%02d", t1);
				p.hairPart = has.count(armoured) ? armoured : std::string();
			}
			continue;
		}
		p.layers.push_back(layer);
		p.surfaces.push_back(equipmentSurface(a.material));
		auto parts = ARMOR_PARTS.find(a.type);
		if (parts == ARMOR_PARTS.end()) continue;
		for (const std::string& part : parts->second) {
			const std::string variant = part + format(".armor%02d", t1);
			if (has.count(variant)) p.meshFor[part] = variant;
		}
	}

	// --- the first weapon: drawn in addition to the hand, below its mount node.
	// A natural weapon's type (weapon_type_id) still selects the ADB weapon mask.
	const int naturalType = proto ? int(Database::number(*proto, "weapon_type_id", -1)) : -1;
	if (naturalType >= 0 && naturalType < 7) p.weaponType = NATURAL_WEAPONS[naturalType];
	const std::map<std::string, std::string> before = p.meshFor;
	std::vector<std::string> weapons = unit.hasWeapons ? unit.weapons : std::vector<std::string>{};
	if (!unit.hasWeapons && proto && !Database::text(*proto, "weapon").empty()) weapons = {Database::text(*proto, "weapon")};
	if (unit.peaceful) weapons.clear();
	std::map<std::string, std::string> held;
	if (!weapons.empty()) {
		const auto [base, material] = itemId(weapons.front());
		if (const DbRow* w = db->find("weapons", base)) {
			if (!Database::text(*w, "type").empty()) p.weaponType = lower(Database::text(*w, "type"));
			const int t1 = int(Database::number(*w, "texture1", 1));
			const DbRow* mat = material.empty() ? nullptr : db->find("materials", material);
			p.weaponSurface = equipmentSurface(mat);
			if (WEAPON_TYPES.count(p.weaponType)) p.weaponLayer = equipmentLayer(*db, redress, true, *w, mat, p.mask);
			auto mesh = WEAPON_MESH.find(p.weaponType);
			if (mesh != WEAPON_MESH.end()) {
				for (int idx : {t1, t1 - 1}) {
					const std::string v = format(mesh->second, idx);
					if (has.count(v)) {
						held["rh3"] = v;
						break;
					}
				}
			} else if (p.weaponType == "bow") {
				for (int idx : {t1, t1 - 1}) {
					const std::string grip = format("lh3.bwpartb%02d", idx);
					if (!has.count(grip)) continue;
					held["lh3"] = grip;
					for (const char* extra : {"bwparta%02d", "bwtetivaa%02d", "bwtetivab%02d"}) {
						const std::string v = format(extra, idx);
						if (has.count(v)) p.meshFor[v] = v;
					}
					break;
				}
			}
			if (p.weaponType == "crossbow") {
				for (const char* extra : {"crbow%02dpart01", "crbow%02dpart02", "crbow%02dtetiva01", "crbow%02dtetiva02"}) {
					const std::string v = format(extra, t1);
					if (has.count(v)) p.meshFor[v] = v;
				}
			}
		}
	}
	for (const auto& [part, mesh] : p.meshFor) {
		auto b = before.find(part);
		if (b == before.end() || b->second != mesh) p.weaponParts.insert(part);
	}
	for (const auto& [hand, mesh] : held) {
		p.meshFor[mesh] = mesh;
		p.weaponParts.insert(mesh);
	}
	return p;
}

static std::vector<uint8_t> resizeBilinear(const Image& img, int w, int h) {
	std::vector<uint8_t> out(size_t(w) * h * 4);
	const auto& src = img.rgba();
	for (int y = 0; y < h; ++y) {
		const float sy = std::clamp((y + 0.5f) * img.height / h - 0.5f, 0.0f, float(img.height - 1));
		const int y0 = int(sy), y1 = std::min(y0 + 1, img.height - 1);
		const float fy = sy - y0;
		for (int x = 0; x < w; ++x) {
			const float sx = std::clamp((x + 0.5f) * img.width / w - 0.5f, 0.0f, float(img.width - 1));
			const int x0 = int(sx), x1 = std::min(x0 + 1, img.width - 1);
			const float fx = sx - x0;
			for (int c = 0; c < 4; ++c) {
				auto at = [&](int xx, int yy) { return float(src[(size_t(yy) * img.width + xx) * 4 + c]); };
				const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * fx;
				const float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * fx;
				out[(size_t(y) * w + x) * 4 + c] = uint8_t(std::lround(top + (bottom - top) * fy));
			}
		}
	}
	return out;
}

Image composeImages(std::vector<Image> images, bool mipmaps) {
	images.erase(std::remove_if(images.begin(), images.end(), [](const Image& i) { return !i.valid(); }), images.end());
	if (images.empty()) return {};
	int w = 0, h = 0;
	for (const Image& i : images) {
		w = std::max(w, i.width);
		h = std::max(h, i.height);
	}
	std::vector<uint8_t> base;
	for (const Image& img : images) {
		std::vector<uint8_t> px = img.width == w && img.height == h ? img.rgba() : resizeBilinear(img, w, h);
		if (base.empty()) {
			base = std::move(px);
			continue;
		}
		// Godot Image.blend_rect (Color.blend): straight-alpha "over".
		for (size_t i = 0; i < base.size(); i += 4) {
			const float sa = px[i + 3] / 255.0f;
			if (sa <= 0) continue;
			const float da = base[i + 3] / 255.0f;
			const float oa = sa + da * (1 - sa);
			for (int c = 0; c < 3; ++c)
				base[i + c] = uint8_t(std::lround((px[i + c] * sa + base[i + c] * da * (1 - sa)) / oa));
			base[i + 3] = uint8_t(std::lround(oa * 255));
		}
	}
	Image out;
	out.width = w;
	out.height = h;
	out.mips.push_back(std::move(base));
	if (mipmaps) mmp::generateMips(out);
	return out;
}

uint32_t weaponBit(const std::string& weaponType) {
	for (uint32_t i = 0; i < 7; ++i)
		if (weaponType == NATURAL_WEAPONS[i]) return 1u << i;
	return 0;
}

std::vector<Image> loadLayers(const GameData& data, const std::string& mask, const std::vector<std::string>& layers) {
	std::vector<Image> images;
	for (const std::string& layer : layers) {
		if (layer.empty()) continue;
		Bytes d;
		if (data.redress) d = data.redress->read(mask + layer + ".mmp");
		if (d.empty() && data.textures) d = data.textures->read(layer + ".mmp");
		if (!d.empty()) images.push_back(mmp::decode(d));
	}
	return images;
}

Image compose(const GameData& data, const std::string& mask, const std::vector<std::string>& layers) {
	return composeImages(loadLayers(data, mask, layers));
}

std::array<float, 3> equipmentSurface(const DbRow* material) {
	const std::string type = material ? lower(Database::text(*material, "type")) : std::string();
	if (type == "metal") return {0.95f, 0.40f, 0.85f};
	if (type == "leather") return {0.24f, 0.76f, 0.0f};
	if (type == "hide") return {0.22f, 0.73f, 0.0f};
	if (type == "bone") return {0.27f, 0.72f, 0.0f};
	if (type == "stone") return {0.19f, 0.84f, 0.0f};
	if (type == "crystal") return {0.58f, 0.32f, 0.0f};
	if (type == "cloth") return {0.05f, 0.96f, 0.0f};
	if (type == "fur") return {0.03f, 0.98f, 0.0f};
	return {0.04f, 0.96f, 0.0f};
}

Image composeSurfaceImages(const std::vector<Image>& images, const std::vector<std::array<float, 3>>& profiles) {
	int w = 0, h = 0;
	for (const Image& i : images)
		if (i.valid()) {
			w = std::max(w, i.width);
			h = std::max(h, i.height);
		}
	if (w == 0 || h == 0) return {};
	auto byte = [](float v) { return uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
	std::vector<uint8_t> base(size_t(w) * h * 4, 255);
	for (size_t i = 0; i < base.size(); i += 4) {
		base[i] = byte(SkinSurface[0]);
		base[i + 1] = byte(SkinSurface[1]);
		base[i + 2] = byte(SkinSurface[2]);
	}
	for (size_t k = 0; k < images.size(); ++k) {
		const Image& img = images[k];
		if (!img.valid()) continue;
		const std::array<float, 3> pr = k < profiles.size() ? profiles[k] : std::array<float, 3>{0.04f, 0.96f, 0.0f};
		const uint8_t r = byte(pr[0]), g = byte(pr[1]), b = byte(pr[2]);
		const std::vector<uint8_t> px = img.width == w && img.height == h ? img.rgba() : resizeBilinear(img, w, h);
		// Image.blend_rect of the recoloured layer over the opaque base.
		for (size_t i = 0; i < base.size(); i += 4) {
			const float sa = px[i + 3] / 255.0f;
			if (sa <= 0) continue;
			const float da = base[i + 3] / 255.0f;
			const float oa = sa + da * (1 - sa);
			const uint8_t src[3] = {r, g, b};
			for (int c = 0; c < 3; ++c) base[i + c] = uint8_t(std::lround((src[c] * sa + base[i + c] * da * (1 - sa)) / oa));
			base[i + 3] = uint8_t(std::lround(oa * 255));
		}
	}
	Image out;
	out.width = w;
	out.height = h;
	out.mips.push_back(std::move(base));
	mmp::generateMips(out);
	return out;
}

Image composeSurface(const GameData& data, const std::string& mask, const std::vector<std::string>& layers,
		const std::vector<std::array<float, 3>>& profiles) {
	std::vector<Image> images;
	std::vector<std::array<float, 3>> present;
	for (size_t i = 0; i < layers.size(); ++i) {
		if (layers[i].empty()) continue;
		Bytes d;
		if (data.redress) d = data.redress->read(mask + layers[i] + ".mmp");
		if (d.empty() && data.textures) d = data.textures->read(layers[i] + ".mmp");
		if (d.empty()) continue;
		Image img = mmp::decode(d);
		if (!img.valid()) continue;
		images.push_back(std::move(img));
		present.push_back(i < profiles.size() ? profiles[i] : std::array<float, 3>{0.04f, 0.96f, 0.0f});
	}
	return composeSurfaceImages(images, present);
}
}  // namespace gear

static Quat yawOnly(const Quat& q) {
	Vec3 f = rotate(q, {1, 0, 0});
	float a = std::atan2(f.y, f.x) * 0.5f;
	return {std::cos(a), 0, 0, std::sin(a)};
}

std::vector<PlacedPart> placeObjects(const GameData& data, const Terrain& terrain, const Mob& mob,
		std::vector<std::shared_ptr<FigModel>>& keepAlive, int* missingModels, std::vector<PlacedUnit>* units,
		bool placeUnits) {
	std::vector<PlacedPart> out;
	std::unordered_map<std::string, std::shared_ptr<FigModel>> cache;
	std::unordered_map<std::string, AnimClip> idles;
	std::unordered_map<std::string, Bytes> adbs;
	int missing = 0;
	for (const MobObject& o : mob.objects) {
		if (o.templ.empty() || o.templ == "stst151") continue;  // FakeBox: invisible blocker
		if (!placeUnits && o.kind == "UNIT") continue;
		auto& model = cache[o.templ];
		if (!model) {
			model = std::make_shared<FigModel>(data.model(o.templ));
			keepAlive.push_back(model);
		}
		if (model->empty()) {
			// A magic trap's efcu0 is an editor marker with no figure in any edition: the
			// trap itself stays a script object (world.gd _trap_marker, UEITrapSubsystem).
			if (o.kind != "MAGIC_TRAP") ++missing;
			continue;
		}
		const bool isUnit = o.kind == "UNIT";
		const Quat rotation = isUnit ? yawOnly(o.rotation) : o.rotation;
		const std::vector<std::string> extra = isUnit ? unitExtraParts(o.templ) : std::vector<std::string>{};
		Vec3 origin{o.position.x, o.position.y, terrain.heightAt(o.position.x, o.position.y) + o.position.z};
		int unitIndex = -1;
		PlacedUnit* unit = nullptr;
		if (isUnit && units) {
			unitIndex = int(units->size());
			unit = &units->emplace_back();
			unit->templ = o.templ;
			unit->model = model.get();
			unit->origin = origin;
			unit->rotation = rotation;
			unit->complexion = o.complexion;
			if (!adbs.count(o.templ) && data.database) adbs[o.templ] = data.database->read(o.templ + ".adb");
			unit->heightK = anim::heightScale(adbs[o.templ], o.complexion.z);
			if (!idles.count(o.templ))
				idles[o.templ] = anim::loadClip(data.figureArchive(o.templ), o.templ, anim::idleClip(anim::clipNames(data.figureArchive(o.templ), o.templ)));
			unit->idle = idles[o.templ];
		}
		std::unordered_map<std::string, std::pair<Vec3, int>> offsets;
		for (size_t li = 0; li < model->parts.size(); ++li) {
			const auto& part = model->parts[li];
			Vec3 bone = fig::bonePos(part.bone, o.complexion);
			Vec3 local = bone;
			int parentIndex = -1;
			auto parent = offsets.find(part.parent);
			if (parent != offsets.end()) {
				local = {local.x + parent->second.first.x, local.y + parent->second.first.y, local.z + parent->second.first.z};
				parentIndex = parent->second.second;
			}
			offsets[part.name] = {local, int(li)};
			if (unit) {
				unit->parent.push_back(parentIndex);
				unit->bone.push_back(bone);
			}
			if (!part.hasFig) continue;
			if (isUnit ? !unitShowsPart(o.templ, o.parts, part, extra)
					: (!o.parts.empty() && std::find(o.parts.begin(), o.parts.end(), part.name) == o.parts.end()))
				continue;
			PlacedPart pp;
			pp.templ = o.templ;
			pp.part = part.name;
			// Characters' "default0" is ignored by the remake (their skin and armour
			// layers come from the database, which this port does not read).
			pp.texture = isUnit && o.texture == "default0" ? std::string() : o.texture;
			pp.isUnit = isUnit;
			pp.unit = unitIndex;
			pp.link = int(li);
			pp.material = part.fig.material;
			pp.fig = &part.fig;
			pp.complexion = o.complexion;
			pp.rotation = rotation;
			pp.partOffset = local;
			pp.objectPosition = origin;
			pp.object = int(&o - mob.objects.data());
			Vec3 r = rotate(rotation, local);
			pp.position = {origin.x + r.x, origin.y + r.y, origin.z + r.z};
			out.push_back(std::move(pp));
		}
	}
	if (missingModels) *missingModels = missing;
	return out;
}

std::vector<LeverPart> leverFigure(const FigModel& model, const std::vector<std::string>& shownParts, const Vec3& complexion) {
	std::vector<LeverPart> out;
	for (int end = 0; end < 2; ++end) {
		const Vec3 c{float(end), complexion.y, complexion.z};
		std::unordered_map<std::string, Vec3> offsets;
		size_t k = 0;
		for (const auto& part : model.parts) {
			Vec3 local = fig::bonePos(part.bone, c);
			auto parent = offsets.find(part.parent);
			if (parent != offsets.end()) local = {local.x + parent->second.x, local.y + parent->second.y, local.z + parent->second.z};
			offsets[part.name] = local;
			if (!part.hasFig || (!shownParts.empty() && std::find(shownParts.begin(), shownParts.end(), part.name) == shownParts.end()))
				continue;
			if (end == 0) {
				out.emplace_back();
				out.back().part = part.name;
				out.back().material = part.fig.material;
			}
			FigMesh m = fig::build(part.fig, c);
			for (Vec3& v : m.positions) v = {v.x + local.x, v.y + local.y, v.z + local.z};
			(end == 0 ? out[k].at0 : out[k].at1) = std::move(m);
			++k;
		}
	}
	return out;
}

FigMesh leverMeshAt(const LeverPart& p, float t) {
	FigMesh m = p.at0;
	const size_t n = std::min(p.at0.positions.size(), p.at1.positions.size());
	for (size_t i = 0; i < n; ++i) {
		const Vec3& a = p.at0.positions[i];
		const Vec3& b = p.at1.positions[i];
		m.positions[i] = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
		const Vec3& na = p.at0.normals[i];
		const Vec3& nb = p.at1.normals[i];
		const Vec3 nn{na.x + (nb.x - na.x) * t, na.y + (nb.y - na.y) * t, na.z + (nb.z - na.z) * t};
		const float l = std::sqrt(nn.x * nn.x + nn.y * nn.y + nn.z * nn.z);
		m.normals[i] = l > 0 ? Vec3{nn.x / l, nn.y / l, nn.z / l} : na;
	}
	return m;
}

// ---------------------------------------------------- DB (database.gd) ----

namespace {
struct DbReader {
	const Bytes& d;
	size_t p = 0;
	bool ok(size_t need) const { return p + need <= d.size(); }
	// (id, length): a byte id, then an even byte (length * 2), or an odd byte
	// starting a u32 (length * 2 + 1).
	bool idLen(uint32_t& id, size_t& n) {
		if (!ok(2)) return false;
		id = d[p];
		uint32_t v = d[p + 1];
		if (v & 1) {
			if (!ok(5)) return false;
			v = u32(d, p + 1) - 1;
			p += 5;
		} else {
			p += 2;
		}
		n = v / 2;
		return true;
	}
	std::string str(size_t n) {
		n = std::min(n, d.size() - std::min(p, d.size()));
		std::string out(reinterpret_cast<const char*>(d.data() + p), n);
		p += n;
		size_t z = out.find('\0');
		return z == std::string::npos ? out : out.substr(0, z);
	}
};

std::vector<std::string> splitColumns(const char* columns) {
	std::vector<std::string> out;
	std::string cur;
	for (const char* c = columns; *c; ++c) {
		if (*c == ',') {
			out.push_back(cur);
			cur.clear();
		} else {
			cur += *c;
		}
	}
	out.push_back(cur);
	return out;
}

std::map<uint32_t, DbValue> readRecord(DbReader& r, const std::string& spec) {
	std::map<uint32_t, DbValue> out;
	uint32_t id;
	size_t len;
	if (!r.idLen(id, len)) return out;
	const size_t end = std::min(r.p + len, r.d.size());
	while (r.p < end) {
		uint32_t fid;
		size_t n;
		if (!r.idLen(fid, n)) break;
		const size_t start = r.p;
		n = std::min(n, r.d.size() - start);
		const char t = fid < spec.size() ? spec[fid] : 'H';
		DbValue v;
		switch (t) {
		case 'S': v.kind = DbValue::Kind::String; v.s = r.str(n); break;
		case 'I': v.kind = DbValue::Kind::Number; v.n = n >= 4 ? double(int32_t(u32(r.d, start))) : 0; break;
		case 'U': case 'T': case 'X': v.kind = DbValue::Kind::Number; v.n = n >= 4 ? double(u32(r.d, start)) : 0; break;
		case 'F': v.kind = DbValue::Kind::Number; v.n = n >= 4 ? double(f32(r.d, start)) : 0; break;
		case 'B': v.kind = DbValue::Kind::Number; v.n = n >= 1 && r.d[start] != 0 ? 1 : 0; break;
		case 'f':
			v.kind = DbValue::Kind::Floats;
			for (size_t i = 0; i + 4 <= n; i += 4) v.floats.push_back(f32(r.d, start + i));
			break;
		case 'i':
			v.kind = DbValue::Kind::Ints;
			for (size_t i = 0; i + 4 <= n; i += 4) v.ints.push_back(int32_t(u32(r.d, start + i)));
			break;
		case 's':
			v.kind = DbValue::Kind::Strings;
			while (r.p < start + n) {
				uint32_t sid;
				size_t sn;
				if (!r.idLen(sid, sn)) break;
				v.strings.push_back(r.str(sn));
			}
			break;
		case '1': case '2': case '3': {
			const char* sub = t == '1' ? "FII" : t == '2' ? "SUFF" : "FFFF";
			v.kind = DbValue::Kind::Record;
			for (const char* c = sub; *c && r.p < start + n; ++c) {
				uint32_t sid;
				size_t sn;
				if (!r.idLen(sid, sn)) break;
				DbValue e;
				if (*c == 'S') {
					e.kind = DbValue::Kind::String;
					e.s = r.str(sn);
				} else {
					e.kind = DbValue::Kind::Number;
					e.n = *c == 'F' ? double(f32(r.d, r.p)) : *c == 'I' ? double(int32_t(u32(r.d, r.p))) : double(u32(r.d, r.p));
					r.p += sn;
				}
				v.record.push_back(std::move(e));
			}
			break;
		}
		default:
			v.kind = DbValue::Kind::Bytes;
			v.bytes.assign(r.d.begin() + start, r.d.begin() + start + n);
			break;
		}
		out[fid] = std::move(v);
		r.p = start + n;
	}
	r.p = end;
	return out;
}
}  // namespace

bool Database::patchNumber(const std::string& table, const std::string& record, const std::string& field, double value) {
	const auto rows = tables_.find(table);
	const auto names = index_.find(table);
	if (rows == tables_.end() || names == index_.end()) return false;
	const auto at = names->second.find(lower(record));
	if (at == names->second.end()) return false;
	const auto column = rows->second[at->second].find(field);
	if (column == rows->second[at->second].end() || column->second.kind != DbValue::Kind::Number) return false;
	column->second.n = value;
	return true;
}

void Database::parseFile(const Bytes& d, const std::vector<DbTableSpec>& sections) {
	DbReader r{d};
	uint32_t id;
	size_t len;
	if (!r.idLen(id, len)) return;
	const size_t rootEnd = std::min(r.p + len, d.size());
	for (const DbTableSpec& sec : sections) {
		if (r.p + 2 > rootEnd) break;  // e.g. the German GOG spells.sdb ends early
		size_t n;
		if (!r.idLen(id, n)) break;
		const size_t end = std::min(r.p + n, d.size());
		const std::string spec = sec.spec;
		const std::vector<std::string> cols = splitColumns(sec.columns);
		std::vector<DbRow>& rows = tables_[sec.table];
		auto& index = index_[sec.table];
		while (r.p < end) {
			const size_t before = r.p;
			std::map<uint32_t, DbValue> vals = readRecord(r, spec);
			DbRow row;
			size_t col = 0;
			for (uint32_t fid = 0; fid < spec.size(); ++fid) {
				if (spec[fid] == ' ') continue;
				auto it = vals.find(fid);
				if (it != vals.end() && col < cols.size()) row[cols[col]] = std::move(it->second);
				++col;
			}
			const std::string name = lower(text(row, "name"));
			if (!name.empty() && !index.count(name)) index[name] = rows.size();
			rows.push_back(std::move(row));
			if (r.p <= before) break;
		}
		r.p = end;
	}
}

namespace {
const std::vector<DbTableSpec>& itemTableSpecs() {
	static const std::vector<DbTableSpec> items = {
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"},
		{"weapons", "SSISIIIFFFFIFIXB     IHFFFfHHFF", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,actions,unknown2,range,min_damage,max_damage,damage,unknown3,unknown4,attack,defence"},
		{"armors", "SSISIIIFFFFIFIXB     ffBUHH", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,absorption,absorption2,apply_wounds,layer_order,unknown2,unknown3"},
		{"quick_items", "SSISIIIFFFFIFIXB     IIFFSbH", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,item_id,graphics_level,damage,unknown3,spell,modifiers,unknown4"},
		{"quest_items", "SSISIIIFFFFIFIXB     Is", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,script_id,zones"},
		{"loot_items", "SSISIIIFFFFIFIXB     IHI", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,type_id,unknown3,unknown4"},
	};
	return items;
}
}  // namespace

Database Database::load(const ResArchive& archive) {
	static const std::vector<DbTableSpec> units = {
		{"hit_locations", "SffUU", "name,resist,resist2,unknown,unknown2"},
		{"race_models", "SUFFUUFfFUUf222222            SssFSsfUUfUUIUSBFUUUU",
		 "name,type_id,health_regen,mana_regen,language,locomotion,vision_arc,speeds,attack_distance,ai_stay,ai_lie,attack,head,torso,left_arm,right_arm,left_leg,right_leg,mask,textures,textures2,model_shift,sfx_path,steps_path,anim_speeds,idle_sound_p,attack_sound_p,defence,blood_type,cast_type,footprint_type,leg_segment,skin_type,first_step_right,head_height,mouth_x,mouth_y,mouth_width,mouth_height"},
		{"monster_prototypes", "SSIUIFFFSFFFFFFFFFUFFFFFFff33sfssSFFFFFUFUSF",
		 "name,base_race,unknown,skin,hair,complexion_x,complexion_y,complexion_z,unknown2,hp,mana,absorption,tuning_actions,tuning_move,attack_range,to_hit,parry,weapon_weight,weapon_type_id,damage_min,damage_max,general_skills,steal_skills,tame_skills,peripheral_skills,senses,detection,loot,rare_loot,items,skills,spells,wears,weapon,info_scale,altitude,random_hit,dialog_cam_distance,dialog_cam_height,real_weapon_type_id,detonation,base_level,second_weapon,experience"},
		{"npcs", "SUFFFFbbssssFUB", "name,unknown,experience,str,dex,int,skills,skills2,perks,weapons,quest_items,spells,exp_to_distribute,money,voice"},
	};
	static const std::vector<DbTableSpec> perks = {
		{"skills", "SSI       s", "name,code,texture_type,base_attributes"},
		{"perks", "SSI       SSIIIFFFIIIIBI", "name,code,texture_type,required_perk,skill_type,skill_type_id,unknown,sl,str,dex,int,cost,modifier,multiplier,add,active,exclusive"},
	};
	// Native objectives read field 5 as a float (LiA 57aed0).
	static const std::vector<DbTableSpec> quests = {
		{"quests", "SFIISFIs", "name,experience,unknown,zone,comment,money,record,unknown2"},
		{"briefings", "SFFsSsssssI", "name,unknown,money,give_items,comment,take_items,give_quests,give_quests2,open_zones,unknown2,bonus"},
	};
	// spells.sdb: the German GOG file ends after spell_modifiers.
	static const std::vector<DbTableSpec> spells = {
		{"spell_prototypes", "SSSFIFIFFFFIIIIUSSIIbIXFFFFFSIIISSSSI",
		 "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout,script,offensive,per_target,max_ticks,ai,damage_type,look,cast_look,ends_with_target"},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"},
		{"spell_templates", " SssSX", "prototype,required,optional,power,shops"},
		{"armor_spell_templates", " SssSX", "prototype,required,optional,power,shops"},
		{"weapon_spell_templates", " SssSX", "prototype,required,optional,power,shops"},
	};
	static const std::vector<DbTableSpec> levers = {
		{"levers", "SfIFTSSS", "name,place,unknown,scale,switch_time,material,switch_sound,text"},
	};
	// Ground marks, one row per ground type (normal = alpha, life, fade).
	static const std::vector<DbTableSpec> prints = {
		{"blood_prints", " S11", "name,normal,alt"},
		{"foot_prints", " S11      1", "name,normal,alt,track"},
		{"fire_prints", " S11", "name,normal,alt"},
	};
	Database db;
	db.parseFile(archive.read("levers.ldb"), levers);
	db.parseFile(archive.read("units.udb"), units);
	db.parseFile(archive.read("items.idb"), itemTableSpecs());
	db.parseFile(archive.read("perks.pdb"), perks);
	db.parseFile(archive.read("spells.sdb"), spells);
	db.parseFile(archive.read("quests.qdb"), quests);
	db.parseFile(archive.read("prints.db"), prints);
	return db;
}

Database Database::loadItems(const ResArchive& archive) {
	Database db;
	db.parseFile(archive.read("items.idb"), itemTableSpecs());
	return db;
}

const std::vector<DbRow>& Database::table(const std::string& name) const {
	static const std::vector<DbRow> empty;
	auto it = tables_.find(name);
	return it == tables_.end() ? empty : it->second;
}

std::vector<std::string> Database::tableNames() const {
	std::vector<std::string> out;
	for (const auto& t : tables_) out.push_back(t.first);
	return out;
}

DbRow* Database::rowAt(const std::string& tableName, size_t i) {
	auto t = tables_.find(tableName);
	return t == tables_.end() || i >= t->second.size() ? nullptr : &t->second[i];
}

DbRow* Database::findMutable(const std::string& tableName, const std::string& name) {
	return const_cast<DbRow*>(find(tableName, name));
}

bool Database::removeNamed(const std::string& tableName, const std::string& name) {
	auto t = tables_.find(tableName);
	auto ix = index_.find(tableName);
	if (t == tables_.end() || ix == index_.end()) return false;
	auto at = ix->second.find(lower(name));
	if (at == ix->second.end()) return false;
	t->second.erase(t->second.begin() + std::ptrdiff_t(at->second));
	ix->second.clear();
	for (size_t i = 0; i < t->second.size(); ++i) {
		const std::string n = lower(text(t->second[i], "name"));
		if (!n.empty() && !ix->second.count(n)) ix->second[n] = i;
	}
	return true;
}

const DbRow* Database::find(const std::string& tableName, const std::string& name) const {
	auto t = index_.find(tableName);
	if (t == index_.end()) return nullptr;
	auto it = t->second.find(lower(name));
	return it == t->second.end() ? nullptr : &tables_.at(tableName)[it->second];
}

float Database::number(const DbRow& row, const std::string& col, float fallback) {
	auto it = row.find(col);
	return it != row.end() && it->second.kind == DbValue::Kind::Number ? float(it->second.n) : fallback;
}

std::string Database::text(const DbRow& row, const std::string& col) {
	auto it = row.find(col);
	return it != row.end() && it->second.kind == DbValue::Kind::String ? it->second.s : std::string();
}

std::vector<float> Database::floats(const DbRow& row, const std::string& col) {
	auto it = row.find(col);
	return it != row.end() && it->second.kind == DbValue::Kind::Floats ? it->second.floats : std::vector<float>();
}

// ---------------------------------------------------- play rules ----------

namespace play {

// x87 FISTP in its default mode: to the nearest integer, ties to even.
static long long fistp(double x) {
	const double f = std::floor(x), d = x - f;
	long long r = (long long)f;
	if (d > 0.5 || (d == 0.5 && (r % 2) != 0)) ++r;
	return r;
}

int movementByte(float value, float scale) {
	volatile float scaled = value * scale;  // float32, as the native packers store it
	return int(std::min<long long>(fistp(double(scaled)) & 0xffffffffLL, 255));
}

// unit.gd _move_base: AI cells a tick.
static float moveBase(float raceSpeed, float tuningMove) {
	const int sb = movementByte(raceSpeed, 127.5f), fb = movementByte(tuningMove, 25.5f);
	return float(sb * 2.0 / 255.0 * fb / 25.5);
}

bool groupMoveRetry(double now, double& until, double& at, bool memberNear) {
	if (!memberNear || (until >= 0.0 && now >= until)) {
		until = -1.0;
		return false;
	}
	if (until < 0.0) until = now + 2.0;
	at = now + 0.2;
	return true;
}

bool cannotReachHigh(int targetMoveClass, float targetAltitude, int heldWeaponType) {
	return targetMoveClass == 0 && heldWeaponType != 5 && heldWeaponType != 6 && targetAltitude >= 1.5f;
}

float moveSpeed(float raceSpeed, float tuningMove) {
	constexpr float SPEED_SCALE = 0.5f / 0.055f;  // unit.gd: half a metre a 55 ms tick
	return moveBase(raceSpeed, tuningMove) * SPEED_SCALE;
}

float turnRate(float raceSpeed, float tuningMove) { return moveBase(raceSpeed, tuningMove) * tuning().rotateSpeedMult / 0.055f; }

bool upperArmorType(const std::string& type) {
	const std::string t = lower(type);
	return t == "helm" || t == "plate" || t == "leggings" || t == "leggins";
}

float figureYawStep(float currentDeg, float targetDeg, float dtSeconds) {
	if (!(dtSeconds > 0.0f)) return currentDeg;
	float d = std::fmod(currentDeg - targetDeg, 360.0f);
	if (d > 180.0f) d -= 360.0f;
	if (d < -180.0f) d += 360.0f;
	const float w = std::exp(-0.3f * dtSeconds / 0.055f);
	return targetDeg + d * w;
}

Vec2 groupOffset(int index) {
	if (index <= 0) return {};
	int ring = 1, first = 1;
	while (index >= first + 6 * ring) {
		first += 6 * ring;
		++ring;
	}
	const float a = float(index - first) * 6.28318530718f / float(6 * ring);
	return {std::cos(a) * 1.6f * float(ring), std::sin(a) * 1.6f * float(ring)};
}

Vec2 formationOffset(Vec2 unit, Vec2 centre, int movers) {
	if (movers < 2) return {};
	const float dx = unit.x - centre.x, dy = unit.y - centre.y;
	const float len = std::sqrt(dx * dx + dy * dy);
	if (len < 1e-4f) return {};
	return {dx / len, dy / len};
}

Vec2 deploySlot(Vec2 centre, int slot) {
	return {centre.x + float(slot % 3 - 1) * 1.5f, centre.y + float(slot / 3) * 1.5f};
}

float cameraZoomT(float distance, float maxDistance) {
	if (distance <= 0 || maxDistance <= 3.0f) return 0.0f;
	float t = std::log(distance / 3.0f) / std::log(maxDistance / 3.0f);
	return std::clamp(t, 0.0f, 1.0f);
}

float cameraPitch(float distance, float maxDistance) {
	return 9.0f + (72.0f - 9.0f) * cameraZoomT(distance, maxDistance);
}

float cameraLift(float distance, float maxDistance) {
	return 1.5f + (0.3f - 1.5f) * cameraZoomT(distance, maxDistance);
}

static float f32round(double v) {
	volatile float f = float(v);
	return f;
}

bool blockRefuses(const std::string& order, bool village) {
	static const char* const orders[] = {"move", "attack", "cast", "loot", "interact", "use_lever", "steal", "use", "follow",
		"revive", "direct_attack", "direct_move"};
	bool known = false;
	for (const char* o : orders) known = known || order == o;
	return known && order != "follow" && !(village && order == "interact");
}

UnitStats unitStats(const Database& db, const std::string& prototype, const std::vector<int32_t>* imported) {
	UnitStats s;
	s.prototype = prototype;
	const DbRow* proto = db.find("monster_prototypes", prototype);
	if (!proto) return s;
	s.found = true;
	s.race = Database::text(*proto, "base_race");
	const DbRow* race = db.find("race_models", s.race);
	// Combat.mob_import: the record's values over copies of both rows.
	DbRow importedProto, importedRace;
	if (imported) {
		importedProto = *proto;
		if (race) importedRace = *race;
		play::mobImport(*imported, importedProto, importedRace);
		proto = &importedProto;
		if (race) race = &importedRace;
	}
	auto num = [&](const char* col, float fallback) { return Database::number(*proto, col, fallback); };
	if (race) {
		const std::vector<float> speeds = Database::floats(*race, "anim_speeds");
		if (!speeds.empty() && speeds[0] != 0.0f) s.animSpeed = speeds[0];
		const float cast = speeds.size() > 1 ? speeds[1] : speeds.empty() ? 1.0f : speeds[0];
		s.castAnimSpeed = cast != 0.0f ? cast : 1.0f;
	}
	s.skin = int(num("skin", 0));
	s.hair = int(num("hair", 0));
	s.complexion = {num("complexion_y", 0.5f), num("complexion_x", 0.5f), num("complexion_z", 0.5f)};
	s.hp = std::max(1.0f, num("hp", 10));
	s.mana = num("mana", 0);
	s.toHit = num("to_hit", 5);
	s.parry = num("parry", 5);
	s.damageMin = num("damage_min", 1);
	s.damageMax = s.damageMin + num("damage_max", 1);
	s.hitRandom = num("random_hit", 40);
	s.tuningActions = num("tuning_actions", 50);
	s.protoWeaponWeight = num("weapon_weight", 1);  // AttackParams.speed (ACC-edd7267)
	s.range = num("attack_range", 0);
	s.killExperience = num("experience", 1);
	s.baseLevel = int(num("base_level", 1));
	s.altitude = num("altitude", 0);
	s.infoScale = num("info_scale", 1);
	s.stealSkills = std::nearbyint(num("steal_skills", 0));
	s.tameSkills = num("tame_skills", 0);
	if (const DbRow* npc = db.find("npcs", prototype)) {
		s.npcRow = true;
		s.npcDex = Database::number(*npc, "dex", 25);
		s.npcStr = Database::number(*npc, "str", 25);
		s.npcIntel = Database::number(*npc, "int", 20);
		// BuildNpcStats 0x513da0 / 0x523960, as heroStats: the row's experience x 1.04^(Int - 25) (CL-650).
		s.totalExperience = float(double(Database::number(*npc, "experience", 0)) * std::pow(1.04, double(s.npcIntel) - 25.0));
		auto it = npc->find("skills");  // Skills.from_npc: skills[0] is Use/Steal ("science")
		if (it != npc->end() && !it->second.bytes.empty()) s.science = it->second.bytes[0];
	}
	if (auto items = proto->find("items"); items != proto->end()) {
		if (items->second.kind == DbValue::Kind::Strings) s.items = items->second.strings;
		else if (items->second.kind == DbValue::Kind::String && !items->second.s.empty()) s.items = {items->second.s};
	}
	for (const auto& [col, out] : {std::pair<const char*, std::array<float, 4>*>{"loot", &s.loot}, {"rare_loot", &s.rareLoot}}) {
		auto l = proto->find(col);
		if (l == proto->end() || l->second.kind != DbValue::Kind::Record) continue;
		for (size_t i = 0; i < 4 && i < l->second.record.size(); ++i) (*out)[i] = float(l->second.record[i].n);
	}
	const std::vector<float> senses = Database::floats(*proto, "senses");
	if (!senses.empty()) s.sight = senses[0];
	s.nightSight = senses.size() > 1 ? senses[1] : 100.0f;
	s.lifeSense = senses.size() > 2 ? senses[2] : 0.0f;
	s.hearing = senses.size() > 3 ? senses[3] : 0.0f;
	if (auto sp = proto->find("spells"); sp != proto->end()) {
		s.hasSpells = !sp->second.strings.empty() || !sp->second.record.empty()
			|| (sp->second.kind == DbValue::Kind::String && !sp->second.s.empty());
		s.spells = sp->second.strings;
		if (sp->second.kind == DbValue::Kind::String && !sp->second.s.empty()) s.spells = {sp->second.s};
		for (const DbValue& v : sp->second.record)
			if (v.kind == DbValue::Kind::String && !v.s.empty()) s.spells.push_back(v.s);
	}
	const std::vector<float> detection = Database::floats(*proto, "detection");
	s.hearingDetect = detection.size() > 3 ? std::max(0.0f, detection[3]) : 1.0f;
	s.lifeDetect = detection.size() > 2 ? std::max(0.0f, detection[2]) : 1.0f;
	s.sightDetect = !detection.empty() ? std::max(0.0f, detection[0]) : 1.0f;
	s.peripheral = num("peripheral_skills", 0);
	auto it = proto->find("wears");
	if (it != proto->end()) s.wears = it->second.strings;
	s.weapon = Database::text(*proto, "weapon");
	s.secondWeapon = Database::text(*proto, "second_weapon");
	// GH-313: a unique item's '[spell {runes}]' in the remake's enchanted form, as the map kit (mapUnitKit).
	for (std::string& a : s.wears) a = canonicalEquipment(db, a);
	s.weapon = canonicalEquipment(db, s.weapon);
	s.secondWeapon = canonicalEquipment(db, s.secondWeapon);
	const float absorption = num("absorption", 0);
	s.detonation = num("detonation", 0);
	s.realWeaponType = int(uint32_t(num("real_weapon_type_id", 7)) & 0xffu);
	const float tuningMove = num("tuning_move", 1);
	std::vector<float> speeds = {0.4f, 0.16f};
	float attackDistance = 0.4f;
	std::vector<float> defence, attack;
	if (race) {
		s.figure = lower(Database::text(*race, "mask"));
		s.raceType = int(Database::number(*race, "type_id", 0));
		s.bloodType = int(Database::number(*race, "blood_type", 1));
		s.footprintType = int(Database::number(*race, "footprint_type", -1));
		s.legSegment = int(Database::number(*race, "leg_segment", 0));
		s.firstStepRight = Database::number(*race, "first_step_right", 0) != 0.0f;
		s.voiceDir = Database::text(*proto, "unknown2");
		if (s.voiceDir.empty()) s.voiceDir = Database::text(*race, "sfx_path");
		if (const auto it = race->find("steps_path"); it != race->end()) s.stepsPath = it->second.strings;
		s.idleSoundP = int(Database::number(*race, "idle_sound_p", 0));
		if (!Database::text(*race, "skin_type").empty()) s.skinType = Database::text(*race, "skin_type");
		s.attackSoundP = int(Database::number(*race, "attack_sound_p", 0));
		s.character = s.raceType == 0x32;
		s.locomotion = int(Database::number(*race, "locomotion", 1));
		s.headHeight = Database::number(*race, "head_height", 1);
		s.visionArc = Database::number(*race, "vision_arc", 180);
		s.healthRegen = Database::number(*race, "health_regen", 0);
		s.manaRegen = Database::number(*race, "mana_regen", 0);
		std::vector<float> rs = Database::floats(*race, "speeds");
		if (rs.size() >= 2) speeds = rs;
		attackDistance = Database::number(*race, "attack_distance", 0.4f);
		defence = Database::floats(*race, "defence");
		attack = Database::floats(*race, "attack");
	}
	s.walk = moveSpeed(speeds[1], tuningMove);
	s.run = moveSpeed(speeds[0], tuningMove);
	s.raceRun = speeds[0];
	s.raceWalk = speeds[1];
	if (speeds.size() >= 4) {
		s.stanceSpeeds = true;
		s.raceSneak = speeds[2];
		s.raceCrawl = speeds[3];
	}
	s.tuningMove = tuningMove;
	if (race) {
		static const char* PART_KEYS[6] = {"head", "torso", "left_arm", "right_arm", "left_leg", "right_leg"};
		for (int i = 0; i < 6; ++i) {
			auto r = race->find(PART_KEYS[i]);
			if (r == race->end() || r->second.kind != DbValue::Kind::Record || r->second.record.size() < 4) continue;
			const auto& v = r->second.record;
			const std::string type = lower(v[0].s);
			PartSpec& p = s.parts[size_t(i)];
			p.type = type == "skull" ? 0 : type == "torso" ? 1 : type == "arm" ? 2 : type == "leg" ? 3 : -1;
			p.sever = uint32_t(v[1].n);
			p.size = float(v[2].n);
			p.lethal = float(v[3].n);
		}
	}
	// race_factors: natural armour = absorption x race "def <type>" (1 when
	// missing); attack types = race "atk <type>" (0 when missing).
	for (int t = 0; t < 7; ++t) {
		s.armour[t] = absorption * (t < int(defence.size()) ? defence[t] : 1.0f);
		s.damageTypes[t] = t < int(attack.size()) ? attack[t] : 0.0f;
	}
	if (attack.empty()) s.damageTypes[2] = 1.0f;  // the Combat.strike_record default
	s.reach = std::max(attackDistance + 0.9f, s.range);
	s.ranged = s.range > 3.0f;
	s.weaponTypeId = int(num("weapon_type_id", -1));
	if (s.weaponTypeId == 8) {
		// Item weapons: no natural range; heldWeapon reads the weapon itself.
		s.range = 0;
		s.ranged = false;
		s.reach = std::max(1.3f, attackDistance + 0.9f);
		heldWeapon(db, s);
	}
	return s;
}

void heldWeapon(const Database& db, UnitStats& s, const std::vector<std::string>* mapWeapons) {
	if (s.weaponTypeId != 8) return;
	std::vector<std::string> weapons;
	if (mapWeapons) weapons = *mapWeapons;
	else {
		for (const std::string& w : {s.weapon, s.secondWeapon}) {
			const std::string t = lower(w);
			if (!t.empty() && t != "none") weapons.push_back(w);
		}
	}
	if (weapons.empty()) return;
	const std::string id = lower(weapons[0]).substr(0, lower(weapons[0]).find('@'));
	std::string base = id.substr(0, id.find('|'));
	const size_t dot = base.rfind('.');
	if (dot != std::string::npos && dot > 0) base = base.substr(0, dot);
	const DbRow* w = db.find("weapons", base);
	if (!w) return;
	// PAR-131fbc5: the attack interval is the held item's `actions` for every unit, as for a hero (decompile 0x54d960:
	// the active weapon item's prototype +0x6c when there is one, else the stats; rebuild combat_tick.cpp:72-84
	// AttackInterval). Before, a map unit kept its prototype's tuning_actions with a sword or a bow in hand. The item's
	// weight goes with it (hitSpeed: a named unit holding an item uses that item's weight).
	s.armed = true;
	s.weaponActions = Database::number(*w, "actions", 30);
	s.heldWeaponWeight = itemWeight(db, id);
	s.range = Database::number(*w, "range", 0);
	s.heldWeaponType = int(Database::number(*w, "type_id", -1));
	const std::string type = lower(Database::text(*w, "type"));
	s.ranged = type == "bow" || type == "crossbow";
	s.reach = s.ranged ? std::max(1.0f, s.range) : std::max(1.3f, s.range + 1.3f);
}

MapUnitKit mapUnitKit(const Database& db, const std::string& prototype, const std::vector<std::string>& armors,
	const std::vector<std::string>& weapons, bool imports, const std::vector<std::string>& spells) {
	MapUnitKit kit;
	const DbRow* proto = db.find("monster_prototypes", prototype);
	if (!proto) return kit;
	kit.found = true;
	// GH-313: a unique item's spell comes as '[spell {runes}]': the remake's '|spell{runes}' form, so its name,
	// material, glow and spell read as an enchanted item's (Items.unworn -> canonical_equipment).
	for (const char* key : {"weapon", "second_weapon"}) {
		const std::string w = lower(gear::trim(Database::text(*proto, key)));
		if (!w.empty() && w != "none") kit.weapons.push_back(canonicalEquipment(db, w));
	}
	const auto wears = proto->find("wears");
	if (wears != proto->end()) {
		for (const std::string& a : wears->second.strings) {
			const std::string t = lower(gear::trim(a));
			if (!t.empty() && t != "<null>") kit.armors.push_back(canonicalEquipment(db, t));
		}
	}
	const auto slotOf = [&db](const std::string& id) {
		const DbRow* row = db.find("armors", gear::itemId(id).first);
		return row ? lower(Database::text(*row, "type")) : std::string();
	};
	if (imports) {
		// PAR-9b0c6af: 477b00's import branch first releases the whole kit (5315b0: the 4 weapons, 7 armour slots,
		// quick items, spells and carried items) and then equips the record's lists alone. Before, the prototype's
		// armour and weapons stayed beside the record's: an imported guard fought with the prototype's axe.
		kit.armors.clear();
		kit.weapons.clear();
		kit.ownSpells = true;
		for (const std::string& sp : spells) {
			const std::string t = lower(gear::trim(sp));
			if (!t.empty()) kit.spells.push_back(t);
		}
		for (const std::string& raw : armors) {
			const std::string a = canonicalEquipment(db, lower(raw)), slot = slotOf(a);
			bool placed = false;
			for (int i = int(kit.armors.size()) - 1; i >= 0 && !slot.empty() && !placed; --i) {
				if (slotOf(kit.armors[size_t(i)]) == slot) {
					kit.armors[size_t(i)] = a;
					placed = true;
				}
			}
			if (!placed) kit.armors.push_back(a);
		}
		for (const std::string& w : weapons) {
			if (kit.weapons.size() < 4) kit.weapons.push_back(canonicalEquipment(db, lower(w)));
		}
	}
	if (kit.weapons.size() > 4) kit.weapons.resize(4);
	return kit;
}

MissileStep missileStep(const Vec3& from, const Vec3& goal, float dt) {
	const float dx = goal.x - from.x, dy = goal.y - from.y, dz = goal.z - from.z;
	const float d = std::sqrt(dx * dx + dy * dy);
	const float step = ArrowStep * dt / LogicTick;
	if (d < step) return {goal, true};
	const float k = step / d;
	return {{from.x + dx * k, from.y + dy * k, from.z + dz * k}, false};
}

float basePool(float totalExp, float attribute, bool mana) {
	return basePoolWithTuning(totalExp, attribute, tuning(), mana);
}

static std::string trimmed(const std::string& s) {
	// Godot's strip_edges: CR (Windows line ends) and the other whitespace too.
	const size_t a = s.find_first_not_of(" \t\n\r\v\f"), b = s.find_last_not_of(" \t\n\r\v\f");
	return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

static std::string firstLine(const std::string& s) { return trimmed(s.substr(0, s.find('\n'))); }

static std::string nativeSpellItem(const std::string& id) {
	if (id.rfind("prototype.", 0) == 0) return "keystone:" + id.substr(10);
	if (id.rfind("modifier.", 0) == 0) return "rune:" + id.substr(9);
	return id;
}

Stack parseStack(const std::string& spec) {
	const std::string s = trimmed(lower(spec));
	const size_t b = s.find('[');
	if (b == std::string::npos) return {nativeSpellItem(s), 1};
	std::string inner = s.substr(b + 1);
	if (!inner.empty() && inner.back() == ']') inner.pop_back();
	inner = trimmed(inner);
	const std::string base = trimmed(s.substr(0, b));
	auto noSpaces = [](std::string t) { t.erase(std::remove(t.begin(), t.end(), ' '), t.end()); return t; };
	if (base == "spell container") return {"spell:" + noSpaces(inner), 1};
	const bool number = !inner.empty() && std::all_of(inner.begin() + (inner[0] == '-' || inner[0] == '+'), inner.end(), ::isdigit)
		&& inner.size() > size_t(inner[0] == '-' || inner[0] == '+');
	if (number) return {nativeSpellItem(base), std::max(1, std::atoi(inner.c_str()))};
	return {base + "|" + noSpaces(inner), 1};
}

std::string canonicalEquipment(const Database& db, const std::string& id) {
	const std::string raw = trimmed(lower(id.substr(0, id.find('@'))));
	if (raw.find('[') == std::string::npos || raw.empty() || raw.back() != ']' || raw.find('|') != std::string::npos) return id;
	const std::string fixed = parseStack(raw).id;
	if (fixed.find('|') == std::string::npos) return id;
	const std::string base = fixed.substr(0, fixed.find('|'));
	const size_t dot = base.rfind('.');
	if (dot == std::string::npos || !db.find("materials", base.substr(dot + 1))) return id;
	if (!db.find("armors", base.substr(0, dot)) && !db.find("weapons", base.substr(0, dot))) return id;
	if (!spells::parse(db, fixed.substr(fixed.find('|') + 1)).proto) return id;
	return fixed + (id.find('@') != std::string::npos ? "@" + id.substr(id.find('@') + 1) : std::string());
}

int lootGold(const std::array<float, 4>& roll, const std::function<float()>& random01) {
	// 0x461cb0: ROUND (the FPU's nearest-even) of the minimum, or __ftol of the generator's float in [min, max).
	const float low = roll[2], high = roll[3];
	int amount = int(std::nearbyint(low));
	if (low < high) amount = int(double(low) + std::min(double(random01()), 0.9999999) * (double(high) - double(low)));
	// (rand() * 100 / 0x7fff) % 100 + 1, 1..100, kept when within the chance.
	const int percent = std::min(int(random01() * 100.0f), 99) + 1;
	return float(percent) <= roll[0] ? amount : 0;
}

std::vector<std::string> rollLoot(const UnitStats& stats, const std::vector<std::string>& quickItems,
	const std::vector<std::string>& questItems, const std::function<float()>& random01) {
	std::vector<std::string> out;
	for (const std::string& spec : stats.items) {
		if (trimmed(spec).empty()) continue;
		const Stack st = parseStack(spec);
		for (int k = 0; k < st.count; ++k) out.push_back(st.id);
	}
	for (const std::string& s : quickItems) out.push_back(lower(s));
	for (const std::string& s : questItems) out.push_back(lower(s));
	int gold = lootGold(stats.loot, random01);  // loot first, then rare_loot, as 0x461cb0
	gold = std::max(0, gold + lootGold(stats.rareLoot, random01));
	if (gold > 0) out.push_back("money [" + std::to_string(gold) + "]");
	return out;
}

namespace {
struct ItemInfo {
	std::string base, material, table;
	const DbRow* row = nullptr;
};

ItemInfo itemInfo(const Database& db, const std::string& id) {
	ItemInfo i;
	std::string base = lower(id);
	base = base.substr(0, base.find('@'));
	base = base.substr(0, base.find('|'));
	const size_t dot = base.rfind('.');
	if (dot != std::string::npos && dot > 0) {
		i.material = trimmed(base.substr(dot + 1));
		base = trimmed(base.substr(0, dot));
	}
	i.base = base;
	for (const char* t : {"weapons", "armors", "quick_items", "quest_items", "loot_items"}) {
		if (const DbRow* r = db.find(t, base)) {
			i.table = t;
			i.row = r;
			break;
		}
	}
	return i;
}

std::string underscores(std::string s) {
	std::replace(s.begin(), s.end(), ' ', '_');
	return s;
}
}  // namespace

const DbRow* spellPrototype(const Database& db, const std::string& spell) {
	std::string code = lower(spell.substr(0, spell.find('{')));
	while (!code.empty() && std::isspace(uint8_t(code.back()))) code.pop_back();
	while (!code.empty() && std::isspace(uint8_t(code.front()))) code.erase(code.begin());
	for (const DbRow& row : db.table("spell_prototypes"))
		if (lower(Database::text(row, "code")) == code) return &row;
	return nullptr;
}

int spellPieceTexture(const Database& db, const std::string& id) {
	const std::string l = lower(id);
	if (l.rfind("rune:", 0) == 0) {
		const std::vector<DbRow>& mods = db.table("spell_modifiers");
		for (size_t k = 0; k < mods.size(); ++k)
			if (lower(Database::text(mods[k], "code")) == l.substr(5)) return int(k);
		return -1;
	}
	const size_t at = l.rfind("spell:", 0) == 0 ? 6 : l.rfind("keystone:", 0) == 0 ? 9 : std::string::npos;
	if (at == std::string::npos) return -1;
	const DbRow* proto = spellPrototype(db, l.substr(at));
	return proto ? int(Database::number(*proto, "texture_type", -1)) : -1;
}

std::vector<std::string> heroSpells(const Database& db, const std::string& prototype) {
	std::vector<std::string> out;
	if (const DbRow* proto = db.find("monster_prototypes", prototype))
		for (const std::string& s : gear::strings(*proto, "spells")) {
			std::string t = lower(s);
			while (!t.empty() && std::isspace(uint8_t(t.back()))) t.pop_back();
			if (!t.empty()) out.push_back(t);
		}
	return out;
}

std::string itemKind(const Database& db, const std::string& id) {
	const std::string l = lower(id);
	if (l.rfind("spell:", 0) == 0) return "spell";
	if (l.rfind("keystone:", 0) == 0) return "keystone";
	if (l.rfind("rune:", 0) == 0) return "rune";
	const ItemInfo i = itemInfo(db, l);
	if (i.table == "weapons") return "weapon";
	if (i.table == "armors") return "armor";
	if (i.table == "quick_items") return "quick";
	if (i.table == "quest_items") return "quest";
	if (i.table == "loot_items") return i.base == "material" ? "material" : "loot";
	return {};
}

std::string questItemKey(const Database& db, const std::string& id) {
	const ItemInfo i = itemInfo(db, lower(trimmed(id)));
	return i.row ? lower(trimmed(Database::text(*i.row, "name"))) : lower(trimmed(id));
}

std::string questItemByScriptId(const Database& db, int scriptId) {
	for (const DbRow& r : db.table("quest_items"))
		if (int(Database::number(r, "script_id", -1.0f)) == scriptId) return lower(Database::text(r, "name"));
	return std::to_string(scriptId);
}

std::string sideQuestMap(const std::string& mapTxt) {
	auto trim = [](std::string s) {
		const size_t a = s.find_first_not_of(" \t\r");
		const size_t b = s.find_last_not_of(" \t\r");
		return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
	};
	std::vector<std::string> lines;
	size_t i = 0;
	while (i <= mapTxt.size()) {
		const size_t e = mapTxt.find('\n', i);
		lines.push_back(mapTxt.substr(i, e == std::string::npos ? std::string::npos : e - i));
		if (e == std::string::npos) break;
		i = e + 1;
	}
	for (size_t k = 0; k + 1 < lines.size(); ++k) {
		if (lower(trim(lines[k])) != "#res") continue;
		const std::string next = trim(lines[k + 1]);
		return lower(next.substr(0, next.find(' ')));
	}
	return std::string();
}

float questExperience(const Database& db, const std::string& quest) {
	const DbRow* r = db.find("quests", quest);
	return r ? Database::number(*r, "experience", 0.0f) : 0.0f;
}

bool questKnown(const Database& db, const std::string& quest) {
	return db.find("quests", quest) != nullptr;
}

namespace {
// Items.blueprint_kind: "string item_weapon_shape", item_armor_shape_upper
// (helm, plate, leggins) / _lower, else item_wand_shape; "Blueprint" without.
std::string blueprintKind(const GameData& data, const std::string& bp) {
	const ItemInfo i = itemInfo(*data.db, lower(bp).substr(3));
	std::string key = "item_wand_shape";
	if (i.table == "weapons") key = "item_weapon_shape";
	else if (i.table == "armors") {
		const std::string slot = i.row ? lower(Database::text(*i.row, "type")) : std::string();
		key = play::upperArmorType(slot) ? "item_armor_shape_upper" : "item_armor_shape_lower";
	}
	const std::string t = trimmed(data.text("string " + key));
	return t.empty() ? "Blueprint" : t;
}

// Items.blueprint_name: "instr <prototype>"'s first line, else a special
// wand's material title ("qitem <prototype> <material>"), else the title.
std::string blueprintName(const GameData& data, const std::string& bp) {
	const std::string base = itemInfo(*data.db, lower(bp).substr(3)).base;
	if (const std::string t = data.text("instr " + underscores(base)); !t.empty()) return firstLine(t);
	const ItemInfo i = itemInfo(*data.db, base);
	const std::string mt = i.row ? lower(Database::text(*i.row, "material_type")) : std::string();
	for (const DbRow& m : data.db->table("materials")) {
		if (mt.empty() || lower(Database::text(m, "type")) != mt) continue;
		if (const std::string t = data.text("qitem " + underscores(base) + " " + underscores(lower(Database::text(m, "name")))); !t.empty())
			return firstLine(t);
	}
	return itemTitle(data, base);
}
}  // namespace

static std::string itemTitleWithKind(const GameData& data, const std::string& id, bool includeKind) {
	if (!data.db) return id;
	// An enchanted item: "<title> [<its spell's title without the runes>]"; a
	// wand "<title>: <spell title>" (PAR-13d9e84: GetItemTexts, ei-rebuild item_texts.cpp:91-95, 126-132, appends a
	// quick item of the Wand category's spell so, "Unknown" without its text); a spell container or keystone
	// "Spell: <title>", a rune "Rune: <title>" (RemakeText prefixes).
	std::string l = lower(id);
	l = l.substr(0, l.find('@'));
	if (const size_t bar = l.find('|'); bar != std::string::npos) {
		const std::string base = l.substr(0, bar);
		const std::string s = spells::title(data, l.substr(bar + 1));
		const std::string spell = s.substr(0, s.find(" ("));
		if (itemKind(*data.db, base) == "quick" && itemInfo(*data.db, base).base.find("wand") != std::string::npos)
			return itemTitle(data, base) + ": " + (spell.empty() ? std::string("Unknown") : spell);
		return itemTitle(data, base) + " [" + spell + "]";
	}
	if (l.rfind("spell:", 0) == 0 || l.rfind("keystone:", 0) == 0) return (includeKind ? data.remake("Spell: ") : std::string{}) + spells::title(data, l.substr(l.find(':') + 1));
	if (l.rfind("rune:", 0) == 0) return (includeKind ? data.remake("Rune: ") : std::string{}) + spells::modTitle(data, l.substr(5));
	// A blueprint: "<its kind>: <its name>".
	if (l.rfind("bp:", 0) == 0) return (includeKind ? blueprintKind(data, l) + ": " : std::string{}) + blueprintName(data, l);
	const ItemInfo i = itemInfo(*data.db, id);
	const std::string kb = underscores(i.base), km = underscores(i.material);
	const std::string prefix = i.table == "weapons" ? "weapon" : i.table == "armors" ? "armor" : i.table == "quick_items" ? "qitem"
		: i.table == "quest_items" ? "questitem" : i.table == "loot_items" ? "litem" : "";
	if (i.base == "material" && !i.material.empty()) {
		const std::string t = data.text("material " + km);
		if (!t.empty()) return firstLine(t);
	}
	for (const std::string& key : {prefix + " " + kb + " " + km, prefix + " " + kb}) {
		const std::string t = data.text(key);
		if (!t.empty()) return firstLine(t);
	}
	// A fixed (not deconstructable) weapon or armour: its text by material type.
	std::string special;
	if ((i.table == "weapons" || i.table == "armors") && i.row && Database::number(*i.row, "deconstructable", 0) == 0) {
		const std::string type = lower(Database::text(*i.row, "material_type"));
		for (const DbRow& m : data.db->table("materials")) {
			if (lower(Database::text(m, "type")) != type) continue;
			special = data.text(prefix + " " + kb + " " + underscores(lower(Database::text(m, "name"))));
			if (!special.empty()) break;
		}
	}
	std::string name = firstLine(special);
	if (name.empty()) {
		name = i.base;
		bool start = true;
		for (char& c : name) {
			if (start && c >= 'a' && c <= 'z') c = char(c - 32);
			start = c == ' ';
		}
		if (special.empty() && (i.table == "weapons" || i.table == "armors") && i.row && Database::number(*i.row, "deconstructable", 0) == 0) {
			const std::string type = itemTypeText(data, id);
			if (!type.empty()) name = type;
		}
	}
	if (!i.material.empty()) {
		std::string m = firstLine(data.text("matshort " + km));
		if (m.empty()) {
			m = i.material;
			m[0] = char(std::toupper(static_cast<unsigned char>(m[0])));
		}
		name += " (" + m + ")";
	}
	return name;
}

std::string itemTitle(const GameData& data, const std::string& id) {
	return itemTitleWithKind(data, id, true);
}

std::string itemTypeText(const GameData& data, const std::string& id) {
	if (!data.db) return {};
	if (lower(id).rfind("bp:", 0) == 0) return blueprintKind(data, id);
	const std::string kind = itemKind(*data.db, id);
	std::string key;
	if (kind == "weapon") key = "item_weapon";
	else if (kind == "armor") {
		const ItemInfo i = itemInfo(*data.db, id);
		const std::string slot = i.row ? lower(Database::text(*i.row, "type")) : "";
		key = play::upperArmorType(slot) ? "item_armor_upper" : "item_armor_lower";
	} else if (kind == "quick") {
		const ItemInfo i = itemInfo(*data.db, id);
		const std::string mt = i.row ? trimmed(lower(Database::text(*i.row, "material_type"))) : "none";
		if (mt.empty() || mt == "none") key = "item_potion";
		else if (i.row && int(Database::number(*i.row, "item_id", 0)) == 5) key = "item_wand";
		else return {};
	} else if (kind == "material") key = "item_material";
	else if (kind == "loot") key = "item_loot";
	else if (kind == "quest") key = "item_quest";
	else if (kind == "rune") key = "item_modifier";
	else if (kind == "keystone") key = "item_prototype";
	else if (kind == "spell") key = "item_spell";
	if (key.empty()) return {};
	return firstLine(data.text("string " + key));
}

std::string itemLogText(const GameData& data, const std::string& id, int count) {
	const std::string fmt = trimmed(data.text(count > 1 ? "string format_item2" : "string format_item1"));
	size_t n = 0;
	for (size_t p = fmt.find("%s"); p != std::string::npos; p = fmt.find("%s", p + 2)) ++n;
	if (n != 2) return itemTitle(data, id);
	// Godot's % fills the two %s with the type and the name (and %d with the count).
	std::string out;
	// CL-796: only omit generated prefixes when the format supplies a kind.
	const std::string kind = itemTypeText(data, id);
	const std::string args[2] = {kind, itemTitleWithKind(data, id, kind.empty())};
	int used = 0;
	for (size_t p = 0; p < fmt.size(); ++p) {
		if (fmt[p] == '%' && p + 1 < fmt.size() && fmt[p + 1] == 's' && used < 2) {
			out += args[used++];
			++p;
		} else if (fmt[p] == '%' && p + 1 < fmt.size() && fmt[p + 1] == 'd') {
			out += std::to_string(count);
			++p;
		} else {
			out += fmt[p];
		}
	}
	return out;
}

float stealValue(const UnitStats& s, bool hero, bool keyed) {
	if (hero || (keyed && s.npcRow)) return (hero ? s.dex : s.npcDex) - 25.0f + float(s.science);
	return s.stealSkills;
}

float stealReach(float thiefRadius, float targetRadius) {
	return float(double(thiefRadius) + double(targetRadius) + 0.6000000238418579);
}

Theft stealFrom(std::vector<std::string>& pockets, const std::vector<std::string>& questItems,
	const std::vector<std::string>& quickItems, bool looted, const std::function<int(int)>& pick) {
	Theft t;
	const auto take = [&](const std::string& id) {
		const auto it = std::find(pockets.begin(), pockets.end(), lower(id));
		if (it == pockets.end()) return false;
		t.taken.push_back(*it);
		pockets.erase(it);
		return true;
	};
	// 0x531400: the first carried item, the rest moved down.
	for (const std::string& q : questItems)
		if (take(q)) return t;
	// Else one random filled quick slot (the shared generator, mod the filled count), the slot cleared.
	std::vector<std::string> filled;
	for (const std::string& q : quickItems)
		if (std::count(pockets.begin(), pockets.end(), lower(q)) > std::count(filled.begin(), filled.end(), lower(q)))
			filled.push_back(lower(q));
	if (!filled.empty()) {
		const int n = int(filled.size());
		take(filled[size_t(std::clamp(pick ? pick(n) : 0, 0, n - 1))]);
		return t;
	}
	// Else WorldServer::Loot: the whole roll, once.
	if (!looted) {
		t.taken = pockets;
		pockets.clear();
		t.emptied = true;
	}
	return t;
}

float lootReach(float unitRadius, float corpseRadius) {
	const float target = float((corpseRadius + 0.05f) * 0.30000001192092896f);
	return float(unitRadius + 0.05f + target);
}

Body makeBody(const std::array<PartSpec, 6>& specs, float maxHp) {
	Body b;
	b.maxHp = float(maxHp);
	const PartSpec& torso = specs[1];
	if (torso.size <= 0) return b;
	b.empty = false;
	for (int i = 0; i < 6; ++i) {
		const PartSpec& s = specs[size_t(i)];
		BodyPart& p = b.parts[size_t(i)];
		p.type = s.type;
		p.sever = s.sever;
		p.size = s.size;
		p.lethal = s.lethal;
		p.max = p.cur = float(double(maxHp) * s.size / torso.size);
		p.state = s.size > 0 && s.type >= 0 ? 3 : 0;
	}
	return b;
}

float bodyHp(const Body& b) {
	double lost = 0;
	for (const BodyPart& p : b.parts) {
		if (p.state <= 0) continue;
		const double frac = p.cur < 0 ? 1.0 : (double(p.max) - p.cur) / p.max;
		lost += frac * p.lethal * b.maxHp;
	}
	return float(b.maxHp - lost);
}

bool hurtPart(Body& b, int i, float dmg, const std::array<float, 7>* types) {
	if (i < 0 || i > 5) return false;
	BodyPart& p = b.parts[size_t(i)];
	if (p.state < 2) return false;
	p.cur -= dmg;
	bool sever = p.cur < -5.0f * p.max;
	if (types)
		for (int t = 0; t < 7; ++t)
			if ((*types)[size_t(t)] >= p.max && (p.sever & (1u << t))) sever = true;
	if (sever) {
		p.state = 1;
		p.cur = -5.0f * p.max;
		return true;
	}
	if (p.cur <= 0) p.state = 2;
	return false;
}

void bodyDamage(Body& b, float amount, int damageType) {
	bodyDamageParts(b, {amount, amount, amount, amount, amount, amount}, damageType);
}

void bodyDamageParts(Body& b, const std::array<float, 6>& amounts, int damageType) {
	double w = 0;
	for (const BodyPart& p : b.parts)
		if (p.state > 1) w += p.lethal;
	if (w <= 0) return;
	std::array<float, 7> types{};
	const bool typed = damageType >= 0 && size_t(damageType) < types.size();
	for (int i = 0; i < 6; ++i) {
		const BodyPart& part = b.parts[size_t(i)];
		if (part.state <= 1 || !(amounts[size_t(i)] > 0)) continue;
		const float damage = float(amounts[size_t(i)] / (w * b.maxHp) * part.max);
		if (typed) types[size_t(damageType)] = damage;
		hurtPart(b, i, damage, typed ? &types : nullptr);
	}
}

Regen regenStep(float maxHp, float maxMana, float healthRegen, float manaRegen, bool idle, bool continuous, float regenMul,
		float regenHpPercent, float regenManaPercent) {
	Regen r;
	r.health = maxHp * healthRegen * (1.0f + regenHpPercent / 100.0f) * regenMul;
	const float stamina = maxMana * manaRegen * (1.0f + regenManaPercent / 100.0f);
	if (continuous || idle) r.stamina = continuous && !idle ? std::max(0.0f, r.health) : stamina;
	return r;
}

RunStaminaStep runStaminaStep(float mana, float maxMana, float dt) {
	RunStaminaStep out;
	if (mana == 0.0f) { out.walk = true; return out; }
	const double next = double(mana) - double(maxMana) * 0.006666667 * double(dt) / double(LogicTick);
	out.mana = float(next);
	if (next < 0.0) { out.mana = 0.0f; out.exhausted = out.walk = true; }
	return out;
}

float runStaminaDrain(float maxMana, float dt) {
	return maxMana * 0.006666667f * dt / LogicTick;  // 547890: max x 0.006666667 a tick
}

void healBody(Body& b, float amount) {
	amount = float(amount);
	if (std::fabs(amount) <= 0.001) return;
	double w = 0;
	for (const BodyPart& p : b.parts)
		if (p.state > 1 && p.cur < p.max) w += p.lethal;
	if (w == 0) return;
	const float factor = float(amount / (w * b.maxHp));
	for (BodyPart& p : b.parts) {
		if (p.state > 1 && p.cur < p.max) {
			// 0x525800 rounds once, after the sum.
			p.cur = std::min(p.max, float(double(factor) * p.max + p.cur));
			if (p.cur >= 0.0010000000474974513f) p.state = 3;
		}
	}
}

void riseBody(Body& b, float total) {
	total = std::min(total, b.maxHp);
	float lethal = 0;
	for (const BodyPart& p : b.parts) {
		if (p.state > 0) lethal += p.lethal;
	}
	const float f = lethal > 0 && b.maxHp > 0 ? std::clamp((b.maxHp - total) / (b.maxHp * lethal), 0.0f, 0.999f) : 0.0f;
	for (BodyPart& p : b.parts) {
		if (p.state > 0) {
			p.state = 3;
			p.cur = p.max * (1.0f - f);
		}
	}
}

int reviveStep(float elapsed, float hold) {
	return hold > 0 ? std::clamp(int(elapsed / hold * float(ReviveSteps)), 0, ReviveSteps) : ReviveSteps;
}

void setBodyMaxHp(Body& b, float v) {
	v = float(v);
	b.maxHp = v;
	if (b.empty) return;
	const float factor = float(v / b.parts[1].size);
	for (BodyPart& p : b.parts) {
		if (p.state <= 0) continue;
		// 0x525a70: the ratio uses the unrounded new maximum (x87 extended; double holds this product exactly).
		const double m = double(factor) * p.size;
		const float oldMax = p.max;
		const float ratio = oldMax > 0 ? float(m / oldMax) : 0.0f;
		p.max = float(m);
		p.cur = oldMax > 0 ? std::min(float(ratio * p.cur), p.max) : p.max;
	}
}

int bodyHitPart(const Body& b, uint32_t random, uint32_t random2) {
	return bodyHitPart(b, [&](int which) { return which == 0 ? random : random2; });
}

int bodyHitPart(const Body& b, const PartDraw& draw) {
	if (b.empty) return 1;
	const int want = hitPart(draw(0));
	if (b.parts[size_t(want)].state == 3) return want;
	static const std::vector<int> NEAR[6] = {{1, 2, 3}, {0, 2, 3, 4, 5}, {3, 1}, {2, 1}, {5, 1}, {4, 1}};
	for (int j : NEAR[want])
		if (b.parts[size_t(j)].state == 3) return j;
	std::vector<int> alive;
	for (int j = 0; j < 6; ++j)
		if (b.parts[size_t(j)].state == 3) alive.push_back(j);
	return alive.empty() ? 1 : alive[draw(1) % alive.size()];
}

int severedMask(const Body& b) {
	int m = 0;
	for (int i = 0; i < 6; ++i)
		if (b.parts[size_t(i)].state == 1) m |= 1 << i;
	return m;
}

std::array<SavedPart, 6> bodyState(const Body& b) {
	std::array<SavedPart, 6> out{};
	for (size_t i = 0; i < 6; ++i) {
		const BodyPart& p = b.parts[i];
		out[i].fraction = p.max > 0 ? p.cur / p.max : 1.0f;
		out[i].state = p.state;
	}
	return out;
}

bool applyBodyState(Body& b, const std::array<SavedPart, 6>& saved) {
	if (b.empty) return false;
	for (size_t i = 0; i < 6; ++i) {
		BodyPart& p = b.parts[i];
		if (p.state == 0) continue;
		p.state = saved[i].state;
		p.cur = saved[i].fraction * p.max;
	}
	return true;
}

std::vector<bool> severedParts(const FigModel& model, const std::vector<int>& parent, int mask) {
	static const char* SEVER_NODES[6] = {"hd", "", "lh1", "rh1", "ll1", "rl1"};
	std::vector<bool> hidden(model.parts.size(), false);
	for (size_t i = 0; i < model.parts.size(); ++i) {
		for (int at = int(i), guard = 0; at >= 0 && guard < 64; at = at < int(parent.size()) ? parent[size_t(at)] : -1, ++guard) {
			const std::string name = lower(model.parts[size_t(at)].name);
			bool cut = false;
			for (int k = 0; k < 6; ++k)
				if ((mask & (1 << k)) && SEVER_NODES[k][0] && name == SEVER_NODES[k]) cut = true;
			if (cut) {
				hidden[i] = true;
				break;
			}
		}
	}
	return hidden;
}

LimbThrow limbThrow(const Vec2& out, float r1, float r2, float r3) {
	const float push = 2.0f + (3.4f - 2.0f) * r1, lift = 1.2f + (2.1f - 1.2f) * r2;
	return {{out.x * push, out.y * push, lift}, 5.0f + (9.0f - 5.0f) * r3};
}

float woundFactor(const Body& b, int type) {
	float r = 1;
	for (const BodyPart& p : b.parts)
		if (p.type == type && p.state != 0 && p.cur != p.max) r = std::min(r, p.cur / p.max);
	const Tuning& t = tuning();
	return r <= t.damageLevel2 ? t.damageLevel2Value : r <= t.damageLevel1 ? t.damageLevel1Value : 1.0f;
}

bool restRoll(uint32_t random) { return random % 11 == 0; }

bool restsOnGlance(bool restFlag, bool alert, const std::string& figureTemplate) {
	if (!restFlag || alert) return false;
	std::string t = figureTemplate.substr(0, 4);
	for (char& c : t) c = char(std::tolower(static_cast<unsigned char>(c)));
	return t != "unhu";
}

int limpModifier(float legFactor, bool neutral) {
	if (!neutral || legFactor >= 1.0f) return 0;
	return std::fabs(legFactor - tuning().damageLevel2Value) < 1e-4f ? 2 : 1;
}

bool legsBlockRunning(const Body& b) {
	float r = 1;
	for (const BodyPart& p : b.parts)
		if (p.type == 3 && p.state != 0) r = std::min(r, p.cur / p.max);
	return r < tuning().damageLevelRunLimit;
}

float partyShare(float amount, int members) {
	return members > 0 ? float(amount / float(members)) : 0.0f;
}

float partyShareFor(float amount, int members, int option, bool mainHero) {
	if (members <= 0) return 0.0f;
	return option == 1 || (option == 2 && mainHero) ? amount : partyShare(amount, members);
}

int unitLevel(float totalExperience) {
	const double ratio = double(totalExperience) / double(tuning().considerModifier);
	if (!(ratio > 0.0)) return std::numeric_limits<int>::min();
	const float level = float(std::log2(ratio) / std::log2(double(tuning().considerLogBase)));
	if (!std::isfinite(level) || std::fabs(level) >= 2147483520.0f) return std::numeric_limits<int>::min();
	return int(std::nearbyint(level));
}

float gainExperience(Experience& e, float share, float intel, float* gained) {
	// x87 doubles until the original's float stores (XpRules.gain).
	const double g = double(share) * std::pow(1.04, double(intel) - 25.0);
	if (gained) *gained = float(g);
	const double d = g - double(e.debt);
	if (d <= 0.0) {
		e.debt = float(-d);
		return 0.0f;
	}
	e.debt = 0.0f;
	const float old = e.total;
	e.exp = float(double(e.exp) + d);
	e.total = float(double(old) + d);
	return e.total - old;
}

float experiencePool(float total, float attribute, float perkPercent, bool mana) {
	if (total <= 0.0f) return 0.0f;
	const std::array<float, 5>& v = mana ? tuning().mpVal : tuning().hpVal;
	const float base = float(double(attribute) / double(v[0]) * double(v[1])
		* std::pow(double(v[3]), std::log(double(total) / double(v[2])) / std::log(double(v[4]))));
	return float(double(base) * (1.0 + double(perkPercent) * double(0.01f)));
}

// GitHub #135: the original's magic hint rows (0x5f1590 mode 6 lists subtypes 0, 1, 2, 3 and 5 through 0x527eb0): each
// row's skill group (elemental, sense, astral) and the perk family that subtype reads.
static const int KnowledgeSkill[5] = {0, 0, 0, 1, 2};
static const char* const KnowledgePerk[5] = {"fire", "lightning", "acid", "illusion", "enchantments"};

float perkBest(const Database& db, const std::vector<std::string>& perks, const std::string& family) {
	float v = 0;
	for (const std::string& code : perks) {
		const size_t end = code.find_last_not_of("0123456789");
		if (end == std::string::npos || code.substr(0, end + 1) != family) continue;
		for (const DbRow& r : db.table("perks"))
			if (lower(Database::text(r, "code")) == code) v = std::max(v, Database::number(r, "modifier", 0));
	}
	return v;
}

bool backstabs(bool heroMelee, bool targetAlert, Vec2 facing, Vec3 targetPos, Vec3 attackerPos) {
	if (!heroMelee || targetAlert) return false;
	const float dx = targetPos.x - attackerPos.x, dy = targetPos.y - attackerPos.y, dz = targetPos.z - attackerPos.z;
	const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
	if (len <= 0) return false;  // Vector2.normalized of zero is zero: dot 0
	return facing.x * dx / len + facing.y * dy / len > 0.5f;
}

bool namedWeaponRatings(const Database& db, const std::string& prototype, const std::string& weapon, int& attack, int& defence) {
	float a, d;
	int held;
	if (!namedWeaponRatings(db, prototype, weapon, a, d, held)) return false;
	attack = int(a);
	defence = int(d);
	return true;
}

bool namedWeaponRatings(const Database& db, const std::string& prototype, const std::string& weapon, float& attack, float& defence, int& held) {
	std::string base = lower(weapon);
	const size_t dot = base.rfind('.');
	if (dot != std::string::npos && dot > 0) base = base.substr(0, dot);
	const DbRow* w = base.empty() ? nullptr : db.find("weapons", base);
	if (!w) return false;
	const std::string type = lower(Database::text(*w, "type"));
	const int tid = int(Database::number(*w, "type_id", -1));
	float melee = 0, archery = 0, dex = 0;
	std::vector<std::string> perks;
	if (const DbRow* npc = db.find("npcs", prototype)) {
		const auto it = npc->find("skills2");  // Skills.from_npc: slot 0 melee, 1 archery
		if (it != npc->end() && !it->second.bytes.empty()) melee = it->second.bytes[0];
		if (it != npc->end() && it->second.bytes.size() > 1) archery = it->second.bytes[1];
		dex = Database::number(*npc, "dex", 25);
		if (const auto p = npc->find("perks"); p != npc->end()) {
			if (p->second.kind == DbValue::Kind::Strings)
				for (const std::string& x : p->second.strings) perks.push_back(lower(x));
			else if (p->second.kind == DbValue::Kind::String && !p->second.s.empty())
				perks.push_back(lower(p->second.s));
		}
	} else {
		const DbRow* proto = db.find("monster_prototypes", prototype);
		const float gs = proto ? std::round(Database::number(*proto, "general_skills", 0)) : 0.0f;
		melee = archery = gs;
		dex = proto ? Database::number(*proto, "mana", 0) / 3.0f : 0.0f;
	}
	const float skill = tid >= 0 && tid <= 4 ? melee : tid == 5 || tid == 6 ? archery : 0.0f;
	const std::string family = weaponPerk(type);
	const float perk = family.empty() ? 0.0f : perkBest(db, perks, family);
	const float t = skill + dex + perkBest(db, perks, "dex") - 25.0f + perk;
	attack = Database::number(*w, "attack", 0) + t;
	defence = Database::number(*w, "defence", 0) + t;
	held = tid;
	return true;
}

bool heldItemDamage(const Database& db, const std::string& weapon, float& lo, float& hi, float (&types)[7]) {
	// GH-312: Items.info's "<base>.<material>" without the spell ("|spell{...}", "[spell {...}]") or the wear
	// ("@lost~spent"): a spell is an extra effect and keeps the material's damage.
	const auto [base, material] = gear::itemId(weapon);
	const DbRow* w = base.empty() ? nullptr : db.find("weapons", base);
	if (!w) return false;
	const DbRow* mat = material.empty() ? nullptr : db.find("materials", material);
	const float m = mat ? Database::number(*mat, "damage", 1) : 1.0f;
	lo = Database::number(*w, "min_damage", 1) * m;
	hi = lo + Database::number(*w, "max_damage", 1) * m;
	const std::vector<float> d = Database::floats(*w, "damage");
	for (int t = 0; t < 7; ++t) types[t] = t < int(d.size()) ? d[t] : 0.0f;
	return true;
}

std::string weaponPerk(const std::string& weaponType) {
	static const std::map<std::string, std::string> M = {{"sword", "sword"}, {"axe", "axe"}, {"dagger", "dagger"},
		{"spear", "spear"}, {"hammer", "bludgeon"}, {"bow", "bow"}, {"crossbow", "xbow"}};
	auto it = M.find(lower(weaponType));
	return it == M.end() ? std::string() : it->second;
}

FlyingNumber flyingNumber(float age, bool experience) {
	FlyingNumber f;
	const float t = (age - (experience ? 0.5f : 0.0f)) / 3.0f;
	if (t < 0.0f || t > 1.0f) return f;
	f.visible = true;
	f.t = t;
	f.dx = std::trunc(120.0f * t);
	f.dy = std::trunc(-100.0f * t);
	f.alpha = std::trunc((1.0f - t) * 255.0f) / 255.0f;
	return f;
}

int hitNumber(float hpBefore, float hpAfter, float maxHp) {
	if (maxHp <= 0.0f) return 0;
	return int(std::trunc((hpBefore / maxHp - hpAfter / maxHp) * maxHp));
}

int shownHp(float hp) {
	return std::max(0, int(std::nearbyint(hp)));
}

int shownHitNumber(float hpBefore, float hpAfter, float maxHp) {
	return hitNumber(float(shownHp(hpBefore)), float(shownHp(hpAfter)), float(shownHp(maxHp)));
}

Training heroTraining(const Database& db, const std::string& prototype) {
	Training t;
	const DbRow* npc = db.find("npcs", prototype);
	if (!npc) return t;
	if (auto p = npc->find("perks"); p != npc->end()) {
		if (p->second.kind == DbValue::Kind::Strings)
			for (const std::string& x : p->second.strings) t.perks.push_back(lower(x));
		else if (p->second.kind == DbValue::Kind::String && !p->second.s.empty())
			t.perks.push_back(lower(p->second.s));
	}
	static const int Slots[SkillCount] = {0, 1, -1, 3, 4, 5};
	if (auto it = npc->find("skills2"); it != npc->end())
		for (int k = 0; k < SkillCount; ++k)
			if (Slots[k] >= 0 && size_t(Slots[k]) < it->second.bytes.size()) t.skills[size_t(k)] = it->second.bytes[size_t(Slots[k])];
	if (auto it = npc->find("skills"); it != npc->end() && !it->second.bytes.empty()) t.skills[2] = it->second.bytes[0];
	return t;
}

UnitStats heroStats(const Database& db, const std::string& prototype, const std::vector<std::string>* armors,
		const std::vector<std::string>* weapons, const Training* training) {
	UnitStats s = unitStats(db, prototype);
	if (!s.found) return s;
	if (armors) s.wears = *armors;
	if (weapons) s.weapon = weapons->empty() ? std::string() : (*weapons)[0];
	const DbRow* npc = db.find("npcs", prototype);
	auto npcNum = [&](const char* col, float fallback) { return npc ? Database::number(*npc, col, fallback) : fallback; };
	if (training) {
		s.perks = training->perks;
	} else if (npc) {
		if (auto p = npc->find("perks"); p != npc->end()) {
			if (p->second.kind == DbValue::Kind::Strings)
				for (const std::string& x : p->second.strings) s.perks.push_back(lower(x));
			else if (p->second.kind == DbValue::Kind::String && !p->second.s.empty())
				s.perks.push_back(lower(p->second.s));
		}
	}
	// Attribute perks add their modifier (Perks.attr_bonus).
	const float grantStr = training ? float(training->str) : 0.0f, grantDex = training ? float(training->dex) : 0.0f,
		grantInt = training ? float(training->intel) : 0.0f;
	s.str = npcNum("str", 25) + grantStr + perkBest(db, s.perks, "str");
	s.dex = npcNum("dex", 25) + grantDex + perkBest(db, s.perks, "dex");
	s.intel = npcNum("int", 20) + grantInt + perkBest(db, s.perks, "int");
	s.healthPerk = perkBest(db, s.perks, "health");
	s.manaPerk = perkBest(db, s.perks, "mana");
	s.backstabPerk = perkBest(db, s.perks, "bs");
	s.regenHpPercent = perkBest(db, s.perks, "vitality");
	s.regenManaPercent = perkBest(db, s.perks, "spirit");
	s.maxLoad = s.str * 12.0f * (1.0f + perkBest(db, s.perks, "lift") / 100.0f);
	// GameUnit.sense(1): the night-vision perk adds its % of the night sight.
	s.nightSight *= 1.0f + perkBest(db, s.perks, "night") / 100.0f;
	if (npc) {
		auto it = npc->find("skills2");  // Skills.from_npc: slot 0 is melee, 1 archery
		if (it != npc->end() && !it->second.bytes.empty()) s.melee = it->second.bytes[0];
		if (it != npc->end() && it->second.bytes.size() > 1) s.archery = it->second.bytes[1];
		for (size_t k = 0; k < 5; ++k) {
			const size_t slot = 3 + size_t(KnowledgeSkill[k]);
			const int level = it != npc->end() && it->second.bytes.size() > slot ? it->second.bytes[slot] : 0;
			s.knowledge[k] = float(level) + perkBest(db, s.perks, KnowledgePerk[k]) + s.intel - 25.0f;
		}
	}
	if (training) {
		s.melee = training->skills[0];
		s.archery = training->skills[1];
		s.science = training->skills[2];
		for (size_t k = 0; k < 5; ++k)
			s.knowledge[k] = float(training->skills[3 + size_t(KnowledgeSkill[k])]) + perkBest(db, s.perks, KnowledgePerk[k]) + s.intel - 25.0f;
	}
	// BuildNpcStats 0x513da0 books the row's experience through UnitStats::AddScaledExperience (0x523960) after taking
	// the row's attributes: experience x 1.04^(Int - 25) with the row's own Int (before perks and training), then marks
	// it all spent (PAR-8026d70). The total sizes the HP and stamina curves.
	const float total = float(double(npcNum("experience", 0)) * std::pow(1.04, double(npcNum("int", 20)) - 25.0));
	s.totalExperience = total;
	s.hp = basePool(total, s.str);
	s.mana = basePool(total, s.dex, true);
	s.actions = rateBase(true, s.dex);
	s.reach = 1.3f;
	if (const DbRow* proto = db.find("monster_prototypes", prototype)) {
		s.range = Database::number(*proto, "attack_range", 0);
		s.protoWeaponWeight = Database::number(*proto, "weapon_weight", 1);  // AttackParams.speed (ACC-edd7267)
	}
	float wAtt = 0, wDef = 0;
	bool ranged = false, held = false;
	std::string weapon = s.weapon;
	if (lower(weapon) == "none") weapon.clear();
	if (!weapon.empty()) {
		// Items.info: "<base>.<material>", without the spell or the wear (GH-312: an enchanted mithril kris dealt
		// the bare kris's 1-7, its material read as "mithrill|acid_fog{...}").
		const auto [base, material] = gear::itemId(weapon);
		if (const DbRow* w = db.find("weapons", base)) {
			const DbRow* mat = material.empty() ? nullptr : db.find("materials", material);
			const float m = mat ? Database::number(*mat, "damage", 1) : 1.0f;
			s.damageMin = Database::number(*w, "min_damage", 1) * m;
			s.damageMax = s.damageMin + Database::number(*w, "max_damage", 1) * m;
			const std::vector<float> d = Database::floats(*w, "damage");
			for (int t = 0; t < 7; ++t) s.damageTypes[t] = t < int(d.size()) ? d[t] : 0.0f;
			wAtt = Database::number(*w, "attack", 0);
			wDef = Database::number(*w, "defence", 0);
			s.armed = true;
			held = true;
			s.weaponActions = Database::number(*w, "actions", 30);
			s.heldWeaponWeight = itemWeight(db, lower(weapon));  // the item's weight, prototype x material
			s.heldWeaponType = int(Database::number(*w, "type_id", -1));
			s.range = Database::number(*w, "range", 0);
			s.reach = std::max(1.3f, s.range + 1.3f);
			const std::string type = lower(Database::text(*w, "type"));
			ranged = type == "bow" || type == "crossbow";
			if (ranged) s.reach = std::max(1.0f, s.range);
		}
	}
	// Combat.hero_stats: archery for a bow or crossbow, else melee.
	s.ranged = ranged;
	// ACC-24b89a2: game.exe's GetAttackParams 0x555a00 stores _ftol(0x526c70 skill sum + the weapon's attack/defence)
	// with no lower bound (a total under 1 is 0 or negative; the hit roll itself stays >= 0), and 0x526c70 already
	// holds the skill level's term, so the sum is truncated after the perk below. Before: floored at 1.
	// An unarmed hero (0x555ada) keeps the stored attack and defence the prototype gave it at creation (0x5136d0:
	// to_hit, parry), with no skill or attribute term. Before: skill + dex - 25 for it too.
	if (held) {
		s.toHit = float(ranged ? s.archery : s.melee) + (s.dex - 25.0f) + wAtt;
		s.parry = ranged ? 0.0f : float(s.melee) + (s.dex - 25.0f) + wDef;
	}
	// Perks.apply: +modifier Attack and Defence for the held weapon's family
	// (no Defence for bows and crossbows), health / mana % on the pools,
	// quickness % on the actions.
	std::string heldType;
	if (!weapon.empty()) {
		std::string base = lower(weapon);
		const size_t dot = base.rfind('.');
		if (dot != std::string::npos && dot > 0) base = base.substr(0, dot);
		if (const DbRow* w = db.find("weapons", base)) heldType = lower(Database::text(*w, "type"));
	}
	const std::string family = weaponPerk(heldType);
	const float wp = family.empty() ? 0.0f : perkBest(db, s.perks, family);
	const float hit = s.toHit + wp;
	const float parry = ranged ? s.parry : s.parry + wp;
	s.toHit = std::trunc(hit);
	if (!ranged) s.parry = std::trunc(parry);
	s.hitFraction = hit - s.toHit;
	s.parryFraction = parry - s.parry;
	s.hp *= 1.0f + s.healthPerk / 100.0f;
	s.mana *= 1.0f + s.manaPerk / 100.0f;
	s.actions *= 1.0f + perkBest(db, s.perks, "quickness") / 100.0f;
	{
		std::vector<std::string> gear = s.wears;
		if (!s.weapon.empty() && lower(s.weapon) != "none") gear.push_back(s.weapon);
		s.load = equipmentWeight(db, gear);
	}
	// CampaignState.ensure_hero: the hero wears the prototype's "wears".
	for (int g = 0; g < 4; ++g) s.worn[size_t(g)] = wornLayers(db, s.wears, g);
	return s;
}

Motivations motivations(int logicModel, int aggression, bool hero) {
	if (hero) return {true, true, true, -1, aggression == 1};
	if (logicModel == 0) return {};
	if (logicModel == 4) {
		Motivations player;
		player.player = true;
		return player;
	}
	if (aggression == 0 || aggression == 1) return {true, true, true, 0, aggression == 1};
	return {false, false, true, aggression == 2 ? 0 : 1};
}

bool saveSuspicion(const Suspicion& s, int tick, SavedSuspicion& out) {
	if (!s.has) return false;
	out = SavedSuspicion{s.active, s.busy, s.pos, s.dest, s.l0, s.delta, s.m, tick - s.t0, tick - s.last, s.look};
	out.corpse = s.corpse;
	return true;
}

bool restoreSuspicion(Suspicion& s, const SavedSuspicion& r, int tick) {
	s = Suspicion{};
	for (float v : {r.l0, r.delta, r.m, r.pos.x, r.pos.y, r.dest.x, r.dest.y})
		if (!std::isfinite(v)) return false;
	s.has = true;
	s.active = r.active;
	s.busy = r.busy;
	s.pos = r.pos;
	s.dest = r.dest;
	s.l0 = r.l0;
	s.delta = r.delta;
	s.m = r.m;
	s.t0 = tick - r.age0;
	s.last = tick - r.ageLast;
	s.look = r.look;
	s.corpse = r.corpse;
	return true;
}

bool dropsLostTarget(bool npc, int side, int targetSide, bool enemy, bool notices) {
	return npc && targetSide != side && !enemy && !notices;
}

bool corpseQueueOpen(const Suspicion& s, int tick) {
	if (s.has && suspicionLevel(s, tick) > CorpseSuspicion) return false;
	return !(s.has && s.corpse && s.active);
}

bool takeCorpse(Suspicion& s, Vec2 at, int tick) {
	suspect(s, at, CorpseSuspicion, -3.0f, tick);
	if (!s.has || s.pos.x != at.x || s.pos.y != at.y) return false;
	s.corpse = true;
	s.active = false;
	return true;
}

bool suspect(Suspicion& s, Vec2 at, float level, float delta, int tick) {
	if (s.has && level <= suspicionLevel(s, tick)) return false;
	const bool active = s.has && s.active;
	// 5d1e90: at the same point the fading minimum keeps the lower of the two (AUD-810ea6b).
	const bool same = s.has && s.pos.x == at.x && s.pos.y == at.y;
	const float m = same ? std::min(s.m, level) : level;
	s = Suspicion{};
	s.has = true;
	s.active = active;
	s.pos = at;
	s.l0 = level;
	s.delta = delta;
	s.t0 = s.last = tick;
	s.m = m;
	return true;
}

void suspicionGo(Suspicion& s, Vec2 dest, int tick, const std::function<uint32_t()>& random) {
	s.m = suspicionLevel(s, tick);
	s.busy = true;
	s.dest = dest;
	s.look.clear();
	const int n = int(random() & 3u) + 1;
	for (int i = 0; i < n; ++i) {
		SuspicionGlance g;
		g.yaw = float(double(random() % 0x10000u) / 65536.0 * 6.283185307179586);
		g.ticks = 10 + int(random() % 31u);
		s.look.push_back(g);
	}
}

SuspicionStep suspicionStep(Suspicion& s, int tick, float distToPoint, bool failedIdle) {
	if (!s.has) return SuspicionStep::None;
	const float p = suspicionLevel(s, tick);
	const int k = std::max(0, tick - s.last);
	s.last = tick;
	if (!s.active) {
		s.m = std::min(s.m, p);
		if (s.m > SuspicionEnter) {
			s.active = true;
			return SuspicionStep::Enter;
		}
		if (p < SuspicionEnd) {
			s = Suspicion{};
			return SuspicionStep::End;
		}
		return SuspicionStep::None;
	}
	const float dx = s.dest.x - s.pos.x, dy = s.dest.y - s.pos.y;
	if (s.busy && dx * dx + dy * dy <= 0.2f && distToPoint < 5.0f) s.m -= 5.0f * float(k);
	s.m = std::min(s.m, p);
	if (s.m < SuspicionEnd) {
		s = Suspicion{};
		return SuspicionStep::End;
	}
	if (failedIdle && !s.busy) s.m -= 50.0f;
	return SuspicionStep::Active;
}

static Vec2 awayFrom(Vec2 pos, Vec2 from, float len) {
	const float dx = pos.x - from.x, dy = pos.y - from.y, l = std::sqrt(dx * dx + dy * dy);
	return l > 0.0f ? Vec2{dx / l * len, dy / l * len} : Vec2{};
}

int dangerFistp(float x) {
	const float f = std::floor(x);
	const float d = x - f;
	return d > 0.5f || (d == 0.5f && int(f) % 2 != 0) ? int(f) + 1 : int(f);
}

bool dangerCell(const Danger& d, int cx, int cy) {
	const float spanLen3 = std::sqrt(d.span.x * d.span.x + d.span.y * d.span.y + d.span.z * d.span.z);
	const float radius = (d.wall ? spanLen3 : d.radius) * 2.0f + 1.0f;
	const float radius2 = radius * radius;
	const float dx = d.at.x * 2.0f - float(cx), dy = d.at.y * 2.0f - float(cy);
	if (dx * dx + dy * dy >= radius2) return false;
	const float length = std::sqrt(d.span.x * d.span.x + d.span.y * d.span.y);
	if (d.wall && length > 0.0f) {
		const float divisor = 2.0f * length;
		const float nx = -d.span.y / divisor, ny = d.span.x / divisor;
		if (dx * nx + dy * ny >= 1.0f) return false;
	}
	return true;
}

bool dangerAt(const std::vector<Danger>& dangers, Vec2 p, double now, int cellsX, int cellsY) {
	const int cx = dangerFistp(p.x * 2.0f - 0.5f), cy = dangerFistp(p.y * 2.0f - 0.5f);
	if (cx < 0 || cy < 0 || cx >= cellsX || cy >= cellsY) return false;
	for (const Danger& d : dangers) {
		if (d.until > now && dangerCell(d, cx, cy)) return true;
	}
	return false;
}

std::vector<std::array<int, 2>> dangerCells(const Danger& d, int cellsX, int cellsY) {
	std::vector<std::array<int, 2>> out;
	const float spanLen3 = std::sqrt(d.span.x * d.span.x + d.span.y * d.span.y + d.span.z * d.span.z);
	const float reach = (d.wall ? spanLen3 : d.radius) * 2.0f + 1.0f;
	const int x0 = std::max(0, int(std::floor(d.at.x * 2.0f - reach))), x1 = std::min(cellsX - 1, int(std::ceil(d.at.x * 2.0f + reach)));
	const int y0 = std::max(0, int(std::floor(d.at.y * 2.0f - reach))), y1 = std::min(cellsY - 1, int(std::ceil(d.at.y * 2.0f + reach)));
	for (int y = y0; y <= y1; ++y)
		for (int x = x0; x <= x1; ++x)
			if (dangerCell(d, x, y)) out.push_back({x, y});
	return out;
}

bool fearDanger(FearState& s, const FearInput& in) {
	if (!in.danger) return false;
	if (!in.flier && in.danger(in.pos)) {
		s.danger = in.pos;
		s.hasDanger = true;
		return true;
	}
	return s.hasDanger && in.danger(s.danger);
}

int fearPriority(FearState& s, const FearInput& in, const std::function<float(float, float)>& randRange,
		const std::function<bool(Vec2, Vec2&)>& reach) {
	s.hasSpot = false;
	if (in.attackerDist >= 0.0f) s.r = std::max(s.r, in.attackerDist * 1.5f);
	s.j = (2.0f * s.j + 3.0f) / 3.0f;
	if (in.threat && in.kiter) {
		const float lim = in.fighting ? tuning().rangedRunDist : tuning().rangedAttackDist;
		const float dx = in.pos.x - in.threatPos.x, dy = in.pos.y - in.threatPos.y;
		if (std::sqrt(dx * dx + dy * dy) < lim) {
			if (in.walking || in.fleeing) return FearKite;
			const Vec2 a = awayFrom(in.pos, in.threatPos, 5.0f);
			const float rx = randRange(-3.0f, 3.0f), ry = randRange(-3.0f, 3.0f);
			Vec2 end;
			if (reach({in.pos.x + a.x + rx, in.pos.y + a.y + ry}, end)) {
				s.spot = end;
				s.hasSpot = true;
				return FearKite;
			}
		}
	}
	if (in.threat) return FearNoticed;
	if (fearDanger(s, in)) return FearDanger;
	s.hasDanger = false;
	if (in.suspicion) {
		const float dx = in.pos.x - in.suspicionPos.x, dy = in.pos.y - in.suspicionPos.y;
		if (in.suspicionLevel > 50.0f && (in.fearOn || dx * dx + dy * dy + in.z * in.z < s.r * s.r)) return int(in.suspicionLevel / 6.0f);
	}
	s.r = (s.r * 30.0f + 10.0f) / 31.0f;
	return -1000;
}

FearMove fearStep(FearState& s, const FearInput& in, int flag, const std::function<float(float, float)>& randRange) {
	FearMove m;
	bool noticed = false;  // the point is the noticed one (z = 0), not where the unit or its foe stands
	if (in.threat) {
		m.hasPoint = true;
		m.point = in.threatPos;
	} else if (in.danger && in.danger(in.pos)) {
		m.hasPoint = true;
		m.point = in.pos;
	} else if (in.danger && s.hasDanger && in.danger(s.danger)) {
		m.hasPoint = true;
		m.point = s.danger;
	} else if (in.suspicion) {
		m.hasPoint = true;
		m.point = in.suspicionPos;
		m.clearSuspicion = flag == 0 || in.suspicionLevel < 501.0f;
		noticed = true;
	}
	if (!m.hasPoint || in.fleeing) return m;
	const float dx = in.pos.x - m.point.x, dy = in.pos.y - m.point.y;
	// From the noticed point the unit's height counts (ACC-2c6eb93).
	if ((noticed ? noticedPointDistance(dx, dy, in.z) : std::sqrt(dx * dx + dy * dy)) >= s.r) return m;
	if (s.hasSpot) {
		m.dest = s.spot;
		s.hasSpot = false;
	} else {
		const float j = std::min(s.j, s.r * 2.5f);
		s.j = j;
		const Vec2 a = awayFrom(in.pos, m.point, 5.0f);
		const float rx = randRange(-j, j), ry = randRange(-j, j);
		m.dest = {in.pos.x + a.x + rx, in.pos.y + a.y + ry};
	}
	s.j *= 2.0f;
	m.walk = true;
	return m;
}

void AlarmWorld::alert(std::vector<AlarmUnit>& u, int unit) {
	if (unit < 0 || unit >= int(u.size()) || u[size_t(unit)].alerted) return;
	AlarmUnit& a = u[size_t(unit)];
	a.alerted = true;
	if (a.currentRaise() != 0 && a.left > 0 && std::find(waiting.begin(), waiting.end(), unit) == waiting.end()) waiting.push_back(unit);
}

std::vector<int> AlarmWorld::invoke(std::vector<AlarmUnit>& u, int i, Vec2 at, bool force, int tick) {
	std::vector<int> switched;
	if (i < 0 || i >= AlarmSlots || (alarms[size_t(i)].on && !force)) return switched;
	if (i == 0 && force) alarms = {};
	alarms[size_t(i)] = {true, tick, at};
	for (int k = 0; k < int(u.size()); ++k) {
		AlarmUnit& a = u[size_t(k)];
		if (a.dead || a.party || i >= int(a.use.size()) || (a.use[size_t(i)] == 0 && i != 0)) continue;
		a.logicIdx = i;
		a.alerted = false;
		a.left = AlarmCountdown;
		switched.push_back(k);
	}
	return switched;
}

std::vector<int> AlarmWorld::tick(std::vector<AlarmUnit>& u, const std::vector<Vec2>& pos, int tickNow) {
	std::vector<int> switched;
	const std::vector<int> now = waiting;
	for (int k : now) {
		if (k < 0 || k >= int(u.size())) continue;
		AlarmUnit& a = u[size_t(k)];
		auto drop = [&] { waiting.erase(std::remove(waiting.begin(), waiting.end(), k), waiting.end()); };
		if (a.dead || !a.alerted) {
			drop();
			continue;
		}
		if (--a.left <= 0) {
			drop();
			const int r = a.currentRaise();
			if (r != 0) {
				const std::vector<int> s = invoke(u, r, k < int(pos.size()) ? pos[size_t(k)] : Vec2{}, false, tickNow);
				switched.insert(switched.end(), s.begin(), s.end());
			}
		}
	}
	return switched;
}

static void queueSound(std::vector<DelayedSound>& q, int unit, Vec2 at, int ticks, int threat) {
	q.erase(std::remove_if(q.begin(), q.end(), [&](const DelayedSound& e) { return e.unit == unit && e.ticks >= ticks; }), q.end());
	q.push_back({unit, at, ticks, threat});
}

void callForHelp(std::vector<DelayedSound>& q, const std::vector<Listener>& u, int caller, Vec2 at, int threat, float radius,
		const std::function<int(int, int)>& relation) {
	if (caller < 0 || caller >= int(u.size()) || u[size_t(caller)].dead) return;
	const Listener& c = u[size_t(caller)];
	for (int o = 0; o < int(u.size()); ++o) {
		const Listener& l = u[size_t(o)];
		if (o == caller || l.dead || l.party || relation(c.side, l.side) != 0) continue;
		const float dx = l.pos.x - c.pos.x, dy = l.pos.y - c.pos.y;
		// The grid query 5c0bd0 is strict: a friend exactly at the radius is not called.
		if (dx * dx + dy * dy >= radius * radius) continue;
		queueSound(q, o, at, SoundTicks, threat);
	}
}

int noiseEvent(std::vector<DelayedSound>& q, const std::vector<Listener>& u, int source, float loud,
		const std::function<bool(int, int)>& isEnemy, int ticks) {
	if (source < 0 || source >= int(u.size())) return 0;
	return noiseEventAt(q, u, source, u[size_t(source)].pos, loud, isEnemy, ticks);
}

int noiseEventAt(std::vector<DelayedSound>& q, const std::vector<Listener>& u, int source, Vec3 at, float loud,
		const std::function<bool(int, int)>& isEnemy, int ticks) {
	if (source < 0 || source >= int(u.size()) || loud <= 0.0f) return 0;
	const struct { Vec3 pos; } s{at};  // the noise point, read as the source listener was
	int heard = 0;
	for (int o = 0; o < int(u.size()); ++o) {
		const Listener& l = u[size_t(o)];
		if (o == source || l.dead || l.party || l.suspicion >= HelpSuspicion) continue;
		const float dx = l.pos.x - s.pos.x, dy = l.pos.y - s.pos.y, dz = l.pos.z - s.pos.z;
		// The original's unit grid (0x5c0bd0) admits d^2 < r^2 only: a listener at exactly 50 m is out (AUD-5ce4f43).
		if (dx * dx + dy * dy >= NoiseRange * NoiseRange) continue;
		if (!(l.hearing * loud > std::sqrt(dx * dx + dy * dy + dz * dz))) continue;
		if (!isEnemy(o, source)) continue;
		queueSound(q, o, {s.pos.x, s.pos.y}, ticks, -1);
		++heard;
	}
	return heard;
}

std::vector<DelayedSound> soundTick(std::vector<DelayedSound>& q) {
	std::vector<DelayedSound> due, keep;
	for (DelayedSound& e : q) {
		if (--e.ticks >= 0) keep.push_back(e);
		else due.push_back(e);
	}
	q = keep;
	return due;
}

static void addSides(std::vector<int>& to, const std::vector<int>& sides) {
	for (int f : sides)
		if (std::find(to.begin(), to.end(), f) == to.end()) to.push_back(f);
}

static void markUnit(std::vector<int>& marked, int i) {
	if (std::find(marked.begin(), marked.end(), i) == marked.end()) marked.push_back(i);
}

bool Hostility::hate(std::vector<HostilityUnit>& units, int unit, int side, bool attacked) {
	if (unit < 0 || unit >= int(units.size())) return false;
	if (attacked) markUnit(marked, unit);
	if (hates(units[size_t(unit)], side)) return false;
	bool changed = false;
	const int64_t owner = units[size_t(unit)].partyOwner;
	for (int x = 0; x < int(units.size()); ++x) {
		const bool same = x == unit || (owner >= 0 && units[size_t(x)].partyOwner == owner);
		if (!same || hates(units[size_t(x)], side)) continue;
		units[size_t(x)].mask.push_back(side);
		markUnit(marked, x);
		changed = true;
	}
	return changed;
}

void Hostility::tick(std::vector<HostilityUnit>& units, const std::function<int(int, int)>& relation) {
	std::vector<Claim> keep;
	for (Claim& c : pending) {
		if (c.unit < 0 || c.unit >= int(units.size()) || units[size_t(c.unit)].dead) continue;
		if (--c.ticks >= 0) {
			keep.push_back(c);
			continue;
		}
		for (int f : c.sides) hate(units, c.unit, f);
	}
	pending = keep;
	const std::vector<int> now = marked;
	marked.clear();
	for (int i : now)
		if (!units[size_t(i)].dead) trade(units, i, relation);
}

bool Hostility::propagate(std::vector<HostilityUnit>& units, int unit, const std::function<int(int, int)>& relation) {
	const auto it = std::find(marked.begin(), marked.end(), unit);
	if (it == marked.end()) return false;
	marked.erase(it);
	if (!units[size_t(unit)].dead) trade(units, unit, relation);
	return true;
}

std::vector<int> Hostility::seenMurder(std::vector<HostilityUnit>& units, int dead, int killer,
		const std::function<int(int, int)>& relation, const std::function<bool(int, int)>& sees) {
	std::vector<int> witnesses;
	const int n = int(units.size());
	if (dead < 0 || dead >= n || killer < 0 || killer >= n || killer == dead) return witnesses;
	for (int watched : {dead, killer})
		for (int o = 0; o < n; ++o) {
			if (o == dead || o == killer || units[size_t(o)].dead || relation(units[size_t(o)].side, units[size_t(dead)].side) != 0
				|| !sees(o, watched))
				continue;
			if (std::find(witnesses.begin(), witnesses.end(), o) == witnesses.end()) witnesses.push_back(o);
			if (relation(units[size_t(o)].side, units[size_t(killer)].side) != 0) hate(units, o, units[size_t(killer)].side);
		}
	return witnesses;
}

void Hostility::trade(std::vector<HostilityUnit>& units, int i, const std::function<int(int, int)>& relation) {
	{
		HostilityUnit& u = units[size_t(i)];
		const std::vector<int> mine = u.mask;
		addSides(u.claims, mine);
		const int r2 = int(u.helpRadius * u.helpRadius);
		for (int j = 0; j < int(units.size()); ++j) {
			HostilityUnit& o = units[size_t(j)];
			if (j == i || o.dead || relation(u.side, o.side) != 0) continue;
			const float dx = o.pos.x - u.pos.x, dy = o.pos.y - u.pos.y;
			if (int(dx * dx + dy * dy) >= r2) continue;
			// Nothing is traded while the other's claims equal this unit's mask.
			if (mine.size() == o.claims.size() && std::all_of(mine.begin(), mine.end(),
					[&](int f) { return std::find(o.claims.begin(), o.claims.end(), f) != o.claims.end(); }))
				continue;
			std::vector<int> give, take;
			for (int f : mine)
				if (std::find(o.claims.begin(), o.claims.end(), f) == o.claims.end()) give.push_back(f);
			for (int f : o.mask)
				if (std::find(u.claims.begin(), u.claims.end(), f) == u.claims.end()) take.push_back(f);
			if (!give.empty()) {
				addSides(o.claims, give);
				pending.push_back({j, HostilityClaimTicks, give});
			}
			if (!take.empty()) {
				addSides(u.claims, take);
				pending.push_back({i, HostilityClaimTicks, take});
			}
		}
	}
}

float aimPenalty(int aim) {
	switch (aim) {
	case 0: return 25.0f;
	case 2: case 3: case 4: case 5: return 10.0f;
	default: return 0.0f;
	}
}

int aimedPart(const Body& b, int aim, const PartDraw& draw) {
	if (aim < 0 || aim >= 6 || b.empty) return bodyHitPart(b, draw);
	return b.parts[size_t(aim)].state < 2 ? -1 : aim;
}
int aimedPart(const Body& b, int aim, uint32_t random, uint32_t random2) {
	return aimedPart(b, aim, [&](int which) { return which == 0 ? random : random2; });
}

int strikePart(const Body& b, int aim, const PartDraw& draw) {
	return aim >= 0 && aim < 6 && !b.empty ? aim : bodyHitPart(b, draw);
}
int strikePart(const Body& b, int aim, uint32_t random, uint32_t random2) {
	return strikePart(b, aim, [&](int which) { return which == 0 ? random : random2; });
}

int hitSpreadSteps(float spread) {
	// x87 FISTP: nearest, ties to even.
	const int low = int(std::floor(spread));
	if (spread - float(low) == 0.5f) return low + (low & 1);
	return int(std::lround(spread));
}

float hitRoll(int rating, float spread, int residue, Vec2 adjustment, float penalty) {
	const float step = spread > 0.0f ? float(residue) * 2.0f - (spread + 1.0f) : 0.0f;
	const float roll = std::max(0.0f, f32round(double(step + float(rating)) - adjustment.x + adjustment.y));
	return std::max(0.0f, f32round(double(roll) - penalty));
}

float hitChance(int attack, int defence, float spread, Vec2 adjustment) {
	return float(hitProbability(attack, defence, spread, adjustment));
}

double hitProbability(int attack, int defence, float spread, Vec2 adjustment) {
	if (defence <= 0) return 1.0;  // the roll stays >= 0, so Defence 0 is always reached
	spread = std::max(0.0f, spread);
	const int b = hitSpreadSteps(spread);
	int low = 0, high = b + 1;
	while (low < high) {
		const int mid = (low + high) / 2;
		if (hitRoll(attack, spread, mid, adjustment) >= float(defence)) high = mid;
		else low = mid + 1;
	}
	return double(b + 1 - low) / double(b + 1);
}

int strikeDelayTicks(float base, float actions, bool armed) {
	float factor = f32round(actions);
	if (factor != 0.0f) factor = f32round(15.0 / factor);
	const float value = armed ? float(int(base)) : float(int(f32round(base)));
	return int(fistp(double(f32round(double(value) * factor))));
}

StrikePlan planStrike(const StrikeQuery& q) {
	StrikePlan plan;
	const float r2 = q.reach * q.reach;
	const int hit = std::max(1, q.hitTicks);
	const Vec2 d0{q.target.x - q.at.x, q.target.y - q.at.y};
	const float dist2 = d0.x * d0.x + d0.y * d0.y;
	const Vec2 face{std::cos(q.heading), std::sin(q.heading)};
	const int loops = q.turnPerTick > 0.0f ? int(std::lround(3.1415927f / q.turnPerTick)) + 3 : 3;
	bool predict = false;
	float limit2 = r2;
	if (q.targetUnit) {
		if (r2 < dist2 || face.x * d0.x + face.y * d0.y <= std::sqrt(dist2) * 0.5f) {
			limit2 = (q.reach + 0.5f) * (q.reach + 0.5f);
			predict = q.targetMoving && bool(q.future);
		} else {
			// 54ca40: reach + 0.5 + 0.5 x (loops / 2 + hit) x the target's 52f920 speed, which is twice its step a
			// tick (a zone1 villager running 0.41 m a tick has 0.817 there, game.exe 2026-12-06): the whole way the
			// target's gait covers by the impact (GH-294; before, half of it).
			const float l = q.reach + 0.5f + float(loops / 2 + hit) * q.targetSpeedPerTick;
			limit2 = l * l;
		}
	}
	plan.limit2 = limit2;
	float prev = 1e30f;
	for (int d = 0; d < loops; ++d) {
		const Vec2 p = predict ? q.future(d + hit) : q.target;
		const Vec2 delta{p.x - q.at.x, p.y - q.at.y};
		const float c2 = delta.x * delta.x + delta.y * delta.y;
		bool admit = c2 <= r2;
		if (!admit) {
			if (prev < c2) {
				if (c2 >= limit2) break;
				admit = true;
			}
		}
		if (admit) {
			if (delta.x != 0.0f || delta.y != 0.0f) {
				float angle = std::fabs(std::atan2(delta.y, delta.x) - q.heading);
				angle = std::fmod(angle, 6.2831855f);
				if (angle > 3.1415927f) angle = 6.2831855f - angle;
				// The unit turns first: a delay shorter than the turn is not a strike (ftol: truncation).
				if (angle > 0.01f && q.turnPerTick > 0.0f && d < int(angle / q.turnPerTick) + 1) {
					prev = c2;
					continue;
				}
			}
			if (q.clear && !q.clear(p, d + hit)) break;
			plan.ok = true;
			plan.delay = d;
			plan.point = p;
			return plan;
		}
		prev = c2;
	}
	return plan;
}

int waterCell(float depth, float classHeight, float alt) {
	if (depth <= 0.0f || std::lround(depth * alt) < 1) return Dry;  // under water from one height step
	const long dq = std::min(63L, std::lround(depth * alt));
	const long hq = std::lround(classHeight * alt);
	if (dq == 63 || hq - 1 <= dq) return Closed;
	return hq / 2 < dq ? Wading : Shallow;
}

std::vector<CellRect> mergeCells(int w, int h, const std::function<bool(int, int)>& on) {
	std::vector<CellRect> out, open;  // open: rects that end on the previous row
	for (int y = 0; y < h; ++y) {
		std::vector<CellRect> runs;
		for (int x = 0; x < w;) {
			if (!on(x, y)) { ++x; continue; }
			int x1 = x;
			while (x1 < w && on(x1, y)) ++x1;
			runs.push_back({x, y, x1, y + 1});
			x = x1;
		}
		std::vector<CellRect> next;
		for (CellRect r : runs) {
			auto it = std::find_if(open.begin(), open.end(), [&](const CellRect& o) { return o.x0 == r.x0 && o.x1 == r.x1; });
			if (it != open.end()) {
				r.y0 = it->y0;
				open.erase(it);
			}
			next.push_back(r);
		}
		out.insert(out.end(), open.begin(), open.end());
		open = std::move(next);
	}
	out.insert(out.end(), open.begin(), open.end());
	return out;
}

float absorb(float damage, const std::array<float, 7>& types, const std::array<float, 7>& armour) {
	float total = 0;
	for (int t = 0; t < 7; ++t) total += std::max(0.0f, damage * types[t] - armour[t]);
	return total;
}

float absorb(float damage, const std::array<float, 7>& types, const std::array<float, 7>& armour,
		const std::vector<std::array<float, 7>>& worn, float minimumFraction, std::array<float, 7>* perType) {
	float total = 0;
	for (int t = 0; t < 7; ++t) {
		const float raw = damage * types[t];
		const float minimum = std::max(raw, 0.0f) * minimumFraction;
		float d = std::max(minimum, raw - armour[t]);
		if (d > minimum) {
			for (const auto& layer : worn) {
				d = std::max(minimum, d - layer[t]);
				if (d <= minimum) break;
			}
		}
		if (perType) (*perType)[size_t(t)] = std::max(d, 0.0f);  // Combat.last_types (severing)
		total += std::max(d, 0.0f);
	}
	return total;
}

std::array<float, 7> scriptProtection(float base, const ScriptArmorSlots& slots) {
	std::array<float, 7> out{};
	for (size_t c = 0; c < out.size(); ++c) {
		const float head = slots[0][0][c];
		const float torso = slots[1][0][c] + slots[3][0][c];
		const float arms = slots[1][1][c] + slots[3][1][c] + slots[6][0][c];
		const float legs = slots[2][0][c] + slots[4][0][c] + slots[5][0][c];
		out[c] = base + (0.05f * head + 0.3f * torso + 0.3f * arms + 0.3f * legs);
	}
	return out;
}

std::array<float, 7> armorLayer(const Database& db, const std::string& id, int set) {
	std::array<float, 7> out{};
	const auto [base, material] = gear::itemId(id);
	if (db.find("weapons", base)) return out;
	const DbRow* row = db.find("armors", base);
	if (!row) return out;
	const std::vector<float> a = Database::floats(*row, set == 0 ? "absorption" : "absorption2");
	if (a.size() < 8) return out;
	const DbRow* mat = material.empty() ? nullptr : db.find("materials", material);
	const std::vector<float> resist = mat ? Database::floats(*mat, "resist") : std::vector<float>{};
	for (int t = 0; t < 7; ++t) out[size_t(t)] = a[0] * a[size_t(1 + t)] * (size_t(t) < resist.size() ? resist[size_t(t)] : 1.0f);
	return out;
}

std::vector<std::array<float, 7>> wornLayers(const Database& db, const std::vector<std::string>& armors, int group) {
	struct Slot {
		const char* type;
		int set;
	};
	// Outer (layer 2) first; two items of one layer are subtracted together. The set is the original's
	// kArmourCoverage row (0073E048, rebuild units/unit_stats.cpp:93, :441): a piece's first covered slot reads
	// absorption, the others absorption2. Leggings, pants, boots and gloves have no first slot, so every slot
	// they cover reads absorption2.
	static const std::vector<std::vector<Slot>> PART_LAYERS[4] = {
		{{{"helm", 0}}},
		{{{"plate", 0}}, {{"shirt", 0}}},
		{{{"plate", 1}}, {{"shirt", 1}, {"gloves", 1}}},
		{{{"leggings", 1}, {"leggins", 1}}, {{"pants", 1}, {"boots", 1}}},
	};
	std::vector<std::array<float, 7>> out;
	if (group < 0 || group > 3) return out;
	for (const auto& layer : PART_LAYERS[group]) {
		std::array<float, 7> sum{};
		bool any = false;
		for (const Slot& slot : layer) {
			for (const std::string& id : armors) {
				const auto [base, material] = gear::itemId(id);
				if (db.find("weapons", base)) continue;
				const DbRow* row = db.find("armors", base);
				if (!row || lower(Database::text(*row, "type")) != slot.type) continue;
				any = true;
				const std::array<float, 7> l = armorLayer(db, id, slot.set);
				for (int t = 0; t < 7; ++t) sum[size_t(t)] += l[size_t(t)];
			}
		}
		if (any) out.push_back(sum);
	}
	return out;
}

std::vector<WornLayer> wornLayerItems(const Database& db, const std::vector<std::string>& armors, int group,
		const std::vector<float>* wear) {
	struct Slot {
		const char* type;
		int set;
	};
	static const std::vector<std::vector<Slot>> PART_LAYERS[4] = {
		{{{"helm", 0}}},
		{{{"plate", 0}}, {{"shirt", 0}}},
		{{{"plate", 1}}, {{"shirt", 1}, {"gloves", 1}}},
		{{{"leggings", 1}, {"leggins", 1}}, {{"pants", 1}, {"boots", 1}}},
	};
	std::vector<WornLayer> out;
	if (group < 0 || group > 3) return out;
	for (const auto& layer : PART_LAYERS[group]) {
		WornLayer w;
		for (const Slot& slot : layer) {
			for (size_t i = 0; i < armors.size(); ++i) {
				const auto [base, material] = gear::itemId(armors[i]);
				if (db.find("weapons", base)) continue;
				const DbRow* row = db.find("armors", base);
				if (!row || lower(Database::text(*row, "type")) != slot.type) continue;
				if (wear && i < wear->size() && itemBroken(db, armors[i], (*wear)[i])) continue;
				w.items.push_back(int(i));
				const std::array<float, 7> l = armorLayer(db, armors[i], slot.set);
				for (int t = 0; t < 7; ++t) w.sum[size_t(t)] += l[size_t(t)];
			}
		}
		if (!w.items.empty()) out.push_back(w);
	}
	return out;
}

float itemWeight(const Database& db, const std::string& id) {
	const auto [base, material] = gear::itemId(id);
	const DbRow* row = nullptr;
	for (const char* t : {"weapons", "armors", "quick_items", "quest_items", "loot_items"})
		if ((row = db.find(t, base))) break;
	const DbRow* mat = material.empty() ? nullptr : db.find("materials", material);
	return float(double(row ? Database::number(*row, "weight", 1) : 1.0f) * (mat ? Database::number(*mat, "weight", 1) : 1.0f));
}

float equipmentWeight(const Database& db, const std::vector<std::string>& items, int spells) {
	float w = 0;
	for (const std::string& it : items) w += itemWeight(db, parseStack(it).id);
	if (spells > 0) w += float(std::min(spells, 8)) * itemWeight(db, "spell container");
	return w;
}

float itemMaxDurability(const Database& db, const std::string& id) {
	const auto [base, material] = gear::itemId(id);
	const DbRow* row = nullptr;
	for (const char* t : {"weapons", "armors", "quick_items", "quest_items", "loot_items"})
		if ((row = db.find(t, base))) break;
	if (!row) return 0;
	const DbRow* mat = material.empty() ? nullptr : db.find("materials", material);
	return float(double(Database::number(*row, "durability", 0)) * (mat ? double(Database::number(*mat, "durability", 1)) : 1.0));
}

static std::string bodyLines(const std::string& text) {
	// _text_body: the lines after the first, stripped, the empty ones dropped.
	std::string out;
	size_t p = text.find('\n');
	while (p != std::string::npos) {
		const size_t q = text.find('\n', p + 1);
		const std::string line = trimmed(text.substr(p + 1, q == std::string::npos ? std::string::npos : q - p - 1));
		if (!line.empty()) out += (out.empty() ? "" : " ") + line;
		p = q;
	}
	return out;
}

std::string itemFlavor(const GameData& data, const std::string& id) {
	if (!data.db) return {};
	std::string plain = lower(id);
	plain = plain.substr(0, plain.find('@'));
	plain = plain.substr(0, plain.find('|'));
	if (plain.rfind("bp:", 0) == 0) {
		// A blueprint's "instr <prototype>" without its name line, one paragraph.
		const std::string t = data.text("instr " + underscores(itemInfo(*data.db, plain.substr(3)).base));
		std::string out, line;
		bool first = true;
		for (size_t p = 0; p <= t.size(); ++p) {
			if (p < t.size() && t[p] != '\n') {
				line += t[p];
				continue;
			}
			line = trimmed(line);
			if (!first && !line.empty()) out += (out.empty() ? "" : " ") + line;
			first = false;
			line.clear();
		}
		return out;
	}
	const std::string kind = itemKind(*data.db, plain);
	if (kind == "spell" || kind == "keystone" || kind == "rune") return {};
	const ItemInfo i = itemInfo(*data.db, plain);
	const std::string kb = underscores(i.base), km = underscores(i.material);
	const std::string prefix = i.table == "weapons" ? "weapon" : i.table == "armors" ? "armor" : i.table == "quick_items" ? "qitem"
		: i.table == "quest_items" ? "questitem" : i.table == "loot_items" ? "litem" : "";
	std::vector<std::string> keys = {prefix + " " + kb + " " + km, prefix + " " + kb};
	if (i.base == "material" && !i.material.empty()) keys.insert(keys.begin(), "material " + km);
	for (const std::string& key : keys) {
		const std::string t = data.text(key);
		if (!t.empty()) return bodyLines(t);
	}
	if ((i.table == "weapons" || i.table == "armors") && i.row && Database::number(*i.row, "deconstructable", 0) == 0) {
		const std::string type = lower(Database::text(*i.row, "material_type"));
		for (const DbRow& m : data.db->table("materials")) {
			if (lower(Database::text(m, "type")) != type) continue;
			const std::string t = data.text(prefix + " " + kb + " " + underscores(lower(Database::text(m, "name"))));
			if (!t.empty()) return bodyLines(t);
		}
	}
	return {};
}

ItemText itemText(const GameData& data, const std::string& id, float lost) {
	ItemText out;
	out.name = itemTitle(data, id);
	if (!data.db) return out;
	const Database& db = *data.db;
	auto str = [&data](const std::string& key) { return firstLine(data.text("string " + key)); };
	auto lbl = [&str](int n) { return str("infoitem_" + std::to_string(n)); };
	auto fmt1 = [](double v) {
		char b[32];
		std::snprintf(b, sizeof b, "%.1f", v);
		return std::string(b);
	};
	auto num = [](double v) { return std::to_string(int(v)); };
	// _effect_row: "Constant" when the prototype takes no effect runes;
	// _duration_row: "Immediately" below 2 ticks, else seconds (15 ticks).
	auto effectRow = [&](const spells::Spell& p) { return lbl(8) + " " + (spells::constantEffect(p) ? lbl(28) : num(p.effect)); };
	auto durationRow = [&](double d) { return lbl(12) + " " + (d < 2.0 ? lbl(21) : fmt1(d / 15.0) + lbl(27)); };
	// _armor_rows: the general armour (type 6), then the types 0..5 below it.
	auto armorRows = [&](const std::array<float, 7>& l) {
		out.rows.push_back(lbl(25) + " " + fmt1(l[6]));
		std::string below;
		for (int t = 0; t < 6; ++t)
			if (l[size_t(t)] < l[6]) below += (below.empty() ? "" : ", ") + str("dmg_" + std::to_string(t));
		if (!below.empty()) out.rows.push_back(lbl(24) + " " + below);
	};
	out.rows.push_back(lbl(37) + " " + itemTypeText(data, id));
	const std::string kind = itemKind(db, id);
	std::string plain = lower(id);
	plain = plain.substr(0, plain.find('@'));
	const std::string spell = plain.find('|') != std::string::npos ? plain.substr(plain.find('|') + 1) : std::string();
	if (kind == "spell" || kind == "keystone") {
		// Stamina, complexity, school, effect, speed, range, area (pi r^2, or
		// "Target" for a spell on a unit), duration, targets; the runes last.
		const std::string sp = plain.substr(plain.find(':') + 1);
		const spells::Spell p = spells::parse(db, sp);
		out.name = spells::title(data, p.code);
		out.rows.push_back(lbl(7) + " " + num(p.mana));
		out.rows.push_back(lbl(14) + " " + num(p.complex));
		out.rows.push_back(lbl(18) + " " + str("school_" + std::to_string(p.proto ? int(Database::number(*p.proto, "type_id", 0)) : 0)));
		out.rows.push_back(effectRow(p));
		const double speed = p.proto ? double(Database::number(*p.proto, "speed", 0)) : 0.0;
		out.rows.push_back(lbl(9) + " " + (speed >= 1.0 ? num(speed) : lbl(21)));
		out.rows.push_back(lbl(10) + " " + num(p.range) + lbl(26));
		if (p.flags & 0x10000000u) out.rows.push_back(lbl(11) + " " + lbl(22));
		else out.rows.push_back(lbl(11) + " " + fmt1(3.14159265358979323846 * p.radius * p.radius) + lbl(26));
		out.rows.push_back(durationRow(p.duration));
		out.rows.push_back(lbl(13) + " " + std::to_string(p.targets));
		out.desc = bodyLines(data.text("spell " + p.code));
		std::string runes;
		for (const std::string& m : spells::modsOf(sp)) runes += " " + spells::modShortTitle(data, m) + ",";
		if (!runes.empty()) {
			runes.pop_back();
			out.wrap = lbl(19) + runes + ".";
		}
		return out;
	}
	if (kind == "rune") {
		const std::string code = plain.substr(5);
		const DbRow* row = spells::modRow(db, code);
		out.name = spells::modTitle(data, code);
		out.rows.push_back(lbl(7) + " " + num(row ? Database::number(*row, "mana", 0) : 0));
		out.rows.push_back(lbl(14) + " " + num(row ? Database::number(*row, "complex", 0) : 0));
		out.desc = bodyLines(data.text("modifier " + code));
		out.lines = 8;
		return out;
	}
	if (plain.rfind("bp:", 0) == 0) {
		// A blueprint (_item_info): its name, the material type x components,
		// the prototype's weight, energy and complexity, a weapon's or
		// armour's durability, a weapon's damage rows or an armour's
		// absorption x type factor x 10.
		const ItemInfo b = itemInfo(db, plain.substr(3));
		out.name = blueprintName(data, plain);
		if (!b.row) return out;
		const DbRow& r = *b.row;
		out.rows.push_back(lbl(1) + " " + str("mattype_" + lower(Database::text(r, "material_type"))) + " x " + num(Database::number(r, "components", 0)));
		out.rows.push_back(lbl(0) + " " + num(Database::number(r, "weight", 0)));
		out.rows.push_back(lbl(2) + " " + num(Database::number(r, "mana", 0)));
		out.rows.push_back(lbl(14) + " " + num(Database::number(r, "slots", 0)));
		if (b.table == "weapons" || b.table == "armors") out.rows.push_back(lbl(3) + " " + num(Database::number(r, "durability", 0)));
		if (b.table == "weapons") {
			const float lo = Database::number(r, "min_damage", 0);
			const float hi = lo + Database::number(r, "max_damage", 0);
			const std::vector<float> f = Database::floats(r, "damage");
			std::string type;
			for (size_t t = 0; t < 7 && t < f.size(); ++t) {
				if (f[t] != 0) {
					type = str("damage_" + std::to_string(t));
					break;
				}
			}
			out.rows.push_back(lbl(15) + " " + num(lo) + "-" + num(hi) + " " + type);
			out.rows.push_back(lbl(20) + " " + num(Database::number(r, "actions", 0)));
			out.rows.push_back(lbl(38) + " " + num(Database::number(r, "attack", 0)));
			const std::string wt = lower(Database::text(r, "type"));
			if (wt == "bow" || wt == "crossbow") out.rows.push_back(lbl(10) + " " + num(Database::number(r, "range", 0)));
			else out.rows.push_back(lbl(39) + " " + num(Database::number(r, "defence", 0)));
		} else if (b.table == "armors") {
			const std::vector<float> a = Database::floats(r, "absorption");
			std::array<float, 7> l{};
			if (a.size() >= 8)
				for (size_t t = 0; t < 7; ++t) l[t] = a[1 + t] * a[0] * 10.0f;
			armorRows(l);
		}
		out.desc = itemFlavor(data, plain);
		return out;
	}
	if (kind.empty()) return out;
	const ItemInfo i = itemInfo(db, plain);
	const DbRow* mat = i.material.empty() ? nullptr : db.find("materials", i.material);
	if (kind == "material") {
		const DbRow empty;
		const DbRow& m = mat ? *mat : empty;
		out.rows.push_back(lbl(17) + " " + str("mattype_" + lower(Database::text(m, "type"))));
		out.rows.push_back(lbl(0) + " " + num(Database::number(m, "weight", 0)));
		out.rows.push_back(lbl(2) + " " + num(Database::number(m, "mana", 0)));
		out.rows.push_back(lbl(14) + " " + num(Database::number(m, "slots", 0)));
		out.rows.push_back(lbl(3) + " " + num(Database::number(m, "durability", 0)));
		out.rows.push_back(lbl(15) + " " + fmt1(Database::number(m, "damage", 0)));
		const std::vector<float> res = Database::floats(m, "resist");
		std::array<float, 7> l{};
		for (size_t t = 0; t < 7 && t < res.size(); ++t) l[t] = res[t];
		armorRows(l);
		out.desc = itemFlavor(data, id);
		return out;
	}
	const bool wand = kind == "quick" && i.base.find("wand") != std::string::npos;
	if (kind == "quick" && !wand) {
		// A potion (Items.potion_spell): its spell's effect and duration.
		out.gap = 0;
		std::string ps = i.row ? lower(Database::text(*i.row, "spell")) : std::string();
		ps.erase(std::remove(ps.begin(), ps.end(), ' '), ps.end());
		if (!ps.empty()) {
			const spells::Spell p = spells::parse(db, ps);
			out.rows.push_back(effectRow(p));
			out.rows.push_back(durationRow(p.duration));
			out.gap = 15;
		}
		out.desc = itemFlavor(data, id);
		out.lines = 8;
		return out;
	}
	const std::string mt = i.row ? lower(Database::text(*i.row, "material_type")) : std::string();
	if (kind != "loot" && !(kind == "quick" && (mt.empty() || mt == "none"))) {
		std::string mname = i.material.empty() ? std::string() : firstLine(data.text("matshort " + underscores(i.material)));
		if (mname.empty()) {
			// String.capitalize: each word's first letter upper case.
			mname = i.material;
			bool start = true;
			for (char& c : mname) {
				if (c == '_') c = ' ';
				if (start && c >= 'a' && c <= 'z') c = char(c - 32);
				start = c == ' ';
			}
		}
		out.rows.push_back(lbl(1) + " " + mname + " x " + num(i.row ? Database::number(*i.row, "components", 0) : 0));
	}
	if (kind != "quest") out.rows.push_back(lbl(0) + " " + num(itemWeight(db, plain)));
	if (kind == "weapon" || kind == "armor" || wand) {
		// Items.energy: the prototype's mana + its material's (float32).
		const float energy = float(double(i.row ? Database::number(*i.row, "mana", 0) : 0) + (mat ? double(Database::number(*mat, "mana", 0)) : 0.0));
		out.rows.push_back(lbl(2) + " " + num(energy));
		const int slots = int(i.row ? Database::number(*i.row, "slots", 0) : 0) + int(mat ? Database::number(*mat, "slots", 0) : 0);
		// The enchantment's complexity of the item's slots.
		const int cx = spell.empty() ? 0 : int(spells::parse(db, spell).complex);
		out.rows.push_back(lbl(14) + " " + std::to_string(cx) + "/" + std::to_string(slots));
	}
	if (kind == "weapon" || kind == "armor") {
		const float mx = itemMaxDurability(db, plain);
		out.rows.push_back(lbl(3) + " " + std::to_string(std::max(0, int(std::max(0.0f, mx - lost)))) + "/" + num(mx));
	}
	if (kind == "weapon" && i.row) {
		// Items.damage: min x the material's damage, then + max x it.
		const float m = mat ? Database::number(*mat, "damage", 1) : 1.0f;
		const float lo = Database::number(*i.row, "min_damage", 1) * m;
		const float hi = lo + Database::number(*i.row, "max_damage", 1) * m;
		const std::vector<float> f = Database::floats(*i.row, "damage");
		std::string type;
		for (size_t t = 0; t < 7 && t < f.size(); ++t) {
			if (f[t] != 0) {
				type = str("damage_" + std::to_string(t));
				break;
			}
		}
		out.rows.push_back(lbl(15) + " " + num(lo) + "-" + num(hi) + " " + type);
		out.rows.push_back(lbl(20) + " " + num(Database::number(*i.row, "actions", 0)));
		out.rows.push_back(lbl(38) + " " + num(Database::number(*i.row, "attack", 0)));
		const std::string wt = lower(Database::text(*i.row, "type"));
		if (wt == "bow" || wt == "crossbow") out.rows.push_back(lbl(10) + " " + num(Database::number(*i.row, "range", 0)));
		else out.rows.push_back(lbl(39) + " " + num(Database::number(*i.row, "defence", 0)));
	} else if (kind == "armor") {
		armorRows(armorLayer(db, plain, 0));
	}
	out.desc = itemFlavor(data, id);
	out.lines = kind == "loot" ? 7 : 4;
	// PAR-75c4e7f: game.exe 0x5ee760 appends "string loot_item" ("(This item is for sale only.
	// You can't use it!)", each edition's own text) to a class 0x3007 item's description, drawn in the same 7 lines.
	if (kind == "loot") {
		const std::string note = firstLine(data.text("string loot_item"));
		if (!note.empty()) out.desc += (out.desc.empty() ? "" : " ") + note;
	}
	// An enchanted weapon, armour or wand: "Spell: <title>" and "(CTRL - view)".
	if (!spell.empty() && (kind == "weapon" || kind == "armor" || wand)) {
		out.tail.push_back(lbl(5) + " " + spells::title(data, spells::parse(db, spell).code));
		out.tail.push_back(lbl(6));
	}
	return out;
}

bool itemBroken(const Database& db, const std::string& id, float lost) {
	const float mx = itemMaxDurability(db, id);
	return mx > 0 && std::nearbyint(double(std::max(0.0f, mx - lost))) < 1.0;  // fistp, half to even (AUD-d572e38)
}

float absorbWear(float damage, const std::array<float, 7>& types, const std::array<float, 7>& armour,
		const std::vector<WornLayer>& worn, float minimumFraction, std::array<float, 7>* perType, Wear* wear) {
	float total = 0;
	for (int t = 0; t < 7; ++t) {
		const float raw = damage * types[size_t(t)];
		const float minimum = std::max(raw, 0.0f) * minimumFraction;
		float d = std::max(minimum, raw - armour[size_t(t)]);
		if (d > minimum) {
			for (const WornLayer& w : worn) {
				d = std::max(minimum, d - w.sum[size_t(t)]);
				if (wear)
					for (int i : w.items) wear->armors[i] += d;
				if (d <= minimum) break;
			}
		}
		if (wear) wear->weapon += raw - std::max(d, 0.0f);
		if (perType) (*perType)[size_t(t)] = std::max(d, 0.0f);
		total += std::max(d, 0.0f);
	}
	return total;
}

HitAbsorb absorbHit(float damage, const std::array<float, 7>& types, const std::array<float, 7>& armour,
		const std::vector<WornLayer>& worn, float minimumFraction, float multiplier) {
	HitAbsorb out;
	const float armoured = out.armoured = absorbWear(damage, types, armour, worn, minimumFraction, &out.perType, &out.wear);
	// Without a floor the plain figure is the armoured one; only a floor needs the second pass (AUD-bcfdec7).
	out.plain = minimumFraction <= 0.0f ? armoured : absorbWear(damage, types, armour, worn, 0.0f, nullptr, nullptr);
	if (!worn.empty())
		out.wornStopped = std::max(0.0f, absorbWear(damage, types, armour, {}, minimumFraction, nullptr, nullptr) - armoured);
	out.damage = armoured * multiplier;
	for (float& d : out.perType) d *= multiplier;
	return out;
}

int hitPart(uint32_t random) {
	static const int HIT_TABLE[20] = {0, 0, 1, 1, 1, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 5};
	return HIT_TABLE[random % 20];
}

std::vector<PatrolPoint> patrolRoute(const MobLogic& unit) {
	std::vector<PatrolPoint> out;
	for (const MobGuardPoint& gp : unit.guardPoints) {
		const Vec3& p = gp.position;
		PatrolPoint pt;
		pt.at = {(std::round(p.x * 2.0f) + 0.5f) * 0.5f, (std::round(p.y * 2.0f) + 0.5f) * 0.5f};
		for (const MobAction& a : gp.actions) {
			const Vec3 l = a.hasLook ? a.look : p;
			Glance g;
			if (l.x - p.x != 0.0f || l.y - p.y != 0.0f) g.angle = std::atan2(l.y - p.y, l.x - p.x);
			g.ticks = a.wait;
			g.rest = (a.flag & 1) != 0;
			g.turnSpeed = a.turnSpeed;
			pt.glances.push_back(g);
		}
		out.push_back(std::move(pt));
	}
	if (!unit.cyclic)
		for (size_t i = out.size(); i-- > 0;) out.push_back(out[i]);
	return out;
}

float classHeight(int cls) {
	static const float CLASS_HEIGHT[8] = {2.0f, 0.4f, 1.0f, 1.6f, 2.2f, 1.7f, 3.0f, 6.0f};
	return CLASS_HEIGHT[std::clamp(cls, 0, 7)];
}

float classWaterHeight(int cls) {
	return cls == 1 ? 0.0f : classHeight(cls);
}

int waterBand(float depth, float alt) {
	int band = 0;
	for (int cls : {1, 2, 3, 5, 4, 6, 7}) band += waterCell(depth, classWaterHeight(cls), alt) == Closed;
	return band;
}

int passableBands(int cls) {
	switch (cls) {
	case 0: return 7;
	case 1: return 0;
	case 2: return 1;
	case 5: return 3;
	case 4: return 4;
	case 6: return 5;
	case 7: return 6;
	default: return 2;
	}
}

int moveClass(float width, float height) {
	if (width > 1.5f) return 7;
	if (width > 0.8500000238418579f) return height <= 1.7000000476837158f ? 5 : 6;
	if (height < 0.6000000238418579f) return 1;
	if (height < 1.2000000476837158f) return 2;
	return height < 1.8999999761581421f ? 3 : 4;
}

FigBox figBox(const Fig& fig, const Vec3& c) {
	FigBox b;
	if (fig.n < 1 || fig.data.size() < size_t(40 + fig.n * 40)) return b;
	std::vector<float> a(size_t(fig.n) * 10);
	std::memcpy(a.data(), fig.data.data() + 40, a.size() * 4);
	auto v = [&](size_t p) { return Vec3{a[p], a[p + 1], a[p + 2]}; };
	if (fig.n != 8) {
		b.centre = v(0);
		b.min = v(3);
		b.max = v(6);
	} else {
		auto blend3 = [&](size_t base) {
			return Vec3{fig::blend(a.data(), base, 3, c), fig::blend(a.data(), base + 1, 3, c), fig::blend(a.data(), base + 2, 3, c)};
		};
		b.centre = blend3(0);
		b.min = blend3(24);
		b.max = blend3(48);
	}
	b.valid = true;
	return b;
}

int standingClass(const FigModel& model, const UnitRig& rig, const Vec3& complexion, const UnitStats& stats,
		const std::string& templ) {
	const std::array<int, 3> classes = postureClasses(model, rig, complexion, stats, templ);
	return classes[2];
}

std::array<int, 3> postureClasses(const FigModel& model, const UnitRig& rig, const Vec3& complexion, const UnitStats& stats,
		const std::string& templ) {
	if (stats.locomotion == 2) return {0, 0, 0};
	// The drawn parts' boxes at their rest origins, unrotated (combine).
	std::vector<Vec3> origin(rig.bone.size());
	for (size_t i = 0; i < rig.bone.size(); ++i) {
		const int parent = rig.parent[i];
		const Vec3 base = parent >= 0 && size_t(parent) < i ? origin[size_t(parent)] : Vec3{};
		origin[i] = {base.x + rig.bone[i].x, base.y + rig.bone[i].y, base.z + rig.bone[i].z};
	}
	float lo = 3.4e38f, hi = -3.4e38f, width = 0;
	bool any = false;
	for (size_t k = 0; k < rig.drawn.size(); ++k) {
		const size_t link = size_t(rig.drawn[k]);
		const FigBox b = figBox(model.parts[size_t(rig.drawnFig[k])].fig, complexion);
		if (!b.valid || link >= origin.size()) continue;
		any = true;
		lo = std::min(lo, b.min.z + origin[link].z + b.centre.z);
		hi = std::max(hi, b.max.z + origin[link].z + b.centre.z);
		const std::string& name = model.parts[link].name;
		if (name == "bd" || (name == "chest" && width == 0))
			width = std::sqrt(b.max.x * b.max.x + b.max.y * b.max.y);
	}
	if (!any) return {1, 2, 3};  // no geometry: the remake's default classes
	if (stats.raceType == 0x33 && templ == "unmosp") width *= 2.0f;
	float height = (hi - lo) * 0.5f * 2.0f * stats.headHeight;
	if (stats.character) height = std::min(height, 1.8899999856948853f);
	return {moveClass(width, float(double(height) * 0.20000000298023224)), moveClass(width, float(double(height) * 0.6000000238418579)),
		moveClass(width, height)};
}

float figureRadius(const FigModel& model, const UnitRig& rig, const Vec3& complexion, bool character, float* outHalfZ,
		const AnimClip* idle) {
	if (outHalfZ) *outHalfZ = 0.9f;
	std::vector<Vec3> origin(rig.bone.size());
	if (idle && rig.parent.size() == model.parts.size() && rig.bone.size() == model.parts.size()) {
		std::vector<Quat> rot;
		ei::anim::pose(model, rig.parent, rig.bone, idle, 0.0f, rig.heightK, origin, rot);
	} else {
		for (size_t i = 0; i < rig.bone.size(); ++i) {
			const int parent = rig.parent[i];
			const Vec3 base = parent >= 0 && size_t(parent) < i ? origin[size_t(parent)] : Vec3{};
			origin[i] = {base.x + rig.bone[i].x, base.y + rig.bone[i].y, base.z + rig.bone[i].z};
		}
	}
	Vec3 lo{3.4e38f, 3.4e38f, 3.4e38f}, hi{-3.4e38f, -3.4e38f, -3.4e38f};
	bool any = false;
	for (size_t k = 0; k < rig.drawn.size(); ++k) {
		const size_t link = size_t(rig.drawn[k]);
		const FigBox b = figBox(model.parts[size_t(rig.drawnFig[k])].fig, complexion);
		if (!b.valid || link >= origin.size()) continue;
		any = true;
		const Vec3& o = origin[link];
		lo = {std::min(lo.x, b.min.x + o.x + b.centre.x), std::min(lo.y, b.min.y + o.y + b.centre.y), std::min(lo.z, b.min.z + o.z + b.centre.z)};
		hi = {std::max(hi.x, b.max.x + o.x + b.centre.x), std::max(hi.y, b.max.y + o.y + b.centre.y), std::max(hi.z, b.max.z + o.z + b.centre.z)};
	}
	if (!any) return character ? 0.45f : 0.5f;
	// combine: the box about its own centre; its max is the half-extent.
	const float hx = hi.x - (lo.x + hi.x) * 0.5f, hy = hi.y - (lo.y + hi.y) * 0.5f;
	if (outHalfZ) *outHalfZ = hi.z - (lo.z + hi.z) * 0.5f;
	return float(double(character ? 0.5f : std::max(hx, hy)) * 0.8999999761581421);
}

Vec2 hitAdjustment(float distance, float useRadius, float attackActions, float defenceActions) {
	const float diameter = float(double(distance) * 2.0);
	const double radius = std::max(double(useRadius), 0.000001);
	return {float(double(diameter) / (radius * 20.0)), float(double(attackActions) / (double(defenceActions) * 20.0))};
}

int gaitOf(int stance, bool run) {
	return stance == StanceCrawl ? 0 : stance == StanceKneel ? 1 : (run ? 3 : 2);
}

int stanceOfGait(int gait) {
	return gait <= 0 ? StanceCrawl : gait == 1 ? StanceKneel : StanceStand;
}

float stanceRaceSpeed(const UnitStats& s, int stance, bool running) {
	if (stance != StanceStand && s.stanceSpeeds) return stance == StanceKneel ? s.raceSneak : s.raceCrawl;
	return running ? s.raceRun : s.raceWalk;
}

float visFactor(int stance, bool casting) {
	const float f = stance == StanceCrawl ? 0.5f : stance == StanceKneel ? 0.75f : 1.0f;
	return f * (casting ? 1.5f : 1.0f);
}

bool peripheralSees(float distance, float peripheral, float angleRad) {
	return std::abs(angleRad) <= 3.14159265f * 0.5f && distance < peripheral;
}

float moveNoise(const std::string& action, int stance, float stepSound) {
	if (action != "walk" && action != "run" && action != "crawl") return 0;
	float n = action == "run" ? 2.0f : 1.0f;
	if (stance == StanceCrawl) n = 0.4f;
	else if (stance == StanceKneel) n = 0.2f;
	return n * stepSound;
}

float eyeOffset(float halfZ, int stance, bool dead) {
	float offset = float(double(halfZ) * 1.7999999523162842);
	if (dead || stance == StanceCrawl) offset = float(double(offset) * 0.20000000298023224);
	else if (stance == StanceKneel) offset = float(double(offset) * 0.699999988079071);
	return offset;
}

float hearFactor(bool running, int stance) {
	return running && stance == StanceStand ? 0.5f : 1.0f;
}

uint32_t stanceState(int stance, uint32_t standing) {
	return stance == StanceCrawl ? 0x30000u : stance == StanceKneel ? 0x20000u : standing;
}

int partGroup(int part) {
	static const int GROUPS[6] = {0, 1, 2, 2, 3, 3};
	return GROUPS[std::clamp(part, 0, 5)];
}

int leverSetState(Lever& l, int requested) {
	const int n = std::max(1, l.states);
	if (requested < 0)
		l.state = l.cycled ? (l.state + 1) % n : std::min(l.state + 1, n - 1);
	else
		l.state = std::clamp(requested, 0, n - 1);
	return l.state;
}

float leverTarget(const Lever& l) {
	const int n = std::max(1, l.states);
	return n >= 2 ? float(l.state) / float(n - 1) : 0.0f;
}

LeverRow leverRow(const Database* db, const std::string& templ) {
	LeverRow r;
	if (const DbRow* row = db ? db->find("levers", templ) : nullptr) {
		r.switchTicks = Database::number(*row, "switch_time", 10.0f);
		r.switchSound = Database::text(*row, "switch_sound");
		if (auto it = row->find("place"); it != row->end()) r.spots = it->second.floats;
		r.spotCount = int(Database::number(*row, "unknown", 0.0f));
		r.farScale = Database::number(*row, "scale", 0.0f);
	}
	return r;
}

std::vector<Vec3> leverUseSpots(const LeverRow& row, const Vec3& at, const Quat& rotation, float phase, float userRadius) {
	std::vector<Vec3> out;
	// The record holds two spots; a larger count uses those.
	const int count = std::min({row.spotCount, 2, int(row.spots.size() / 2)});
	const Vec3 axisX = rotate(rotation, Vec3{1, 0, 0}), axisY = rotate(rotation, Vec3{0, 1, 0});
	for (int i = 0; i < count; ++i) {
		float along = row.spots[size_t(2 * i)], across = row.spots[size_t(2 * i + 1)];
		const float length = std::sqrt(across * across + along * along);
		if (length > 0.0f) {
			along /= length;
			across /= length;
		}
		const float distance = ((1.0f - phase) + phase * row.farScale) * length + userRadius;
		Vec3 p = at;
		p = {p.x + axisX.x * along * distance, p.y + axisX.y * along * distance, p.z + axisX.z * along * distance};
		p = {p.x + axisY.x * across * distance, p.y + axisY.y * across * distance, p.z + axisY.z * across * distance};
		out.push_back(p);
	}
	return out;
}

float leverSwitchTicks(float requested, float tableTicks) {
	return requested < 0 ? tableTicks : requested;
}

float leverMorphT(float from, float target, float ticks, float elapsedTicks) {
	if (ticks <= 0 || elapsedTicks >= ticks + 1) return target;
	return target - (target - from) * (ticks + 1 - elapsedTicks) / ticks;
}

bool leverUsable(const Lever& l) {
	return l.enabled && (l.science.empty() || l.science[0] != 0);
}

bool leverLegacyEnabled(const Lever& l, bool enabled, bool recallSwitch) {
	if (recallSwitch) return enabled;
	const int states = std::max(1, l.states);
	if (states <= 1 || (!l.cycled && l.state >= states - 1)) return false;
	return enabled;
}

bool leverKeyFits(const std::vector<int32_t>& science, const std::vector<int>& questScriptIds) {
	return science.size() >= 3 && (science[0] & 8) && science[1] > 0 &&
		std::find(questScriptIds.begin(), questScriptIds.end(), science[1]) != questScriptIds.end();
}

bool leverScienceOk(const std::vector<int32_t>& science, float useValue, const std::vector<int>& questScriptIds) {
	if (science.size() < 3 || leverKeyFits(science, questScriptIds)) return true;
	if (!(science[0] & 1)) return false;
	// The value is stored as float32 and rounded to nearest-even (FISTP).
	const double value = double(float(useValue));
	const double lower = std::floor(value);
	const double fraction = value - lower;
	const int64_t lo = int64_t(lower);
	const int64_t v = fraction < 0.5 || (fraction == 0.5 && lo % 2 == 0) ? lo : lo + 1;
	return science[2] == 0 || science[2] <= v;
}

std::vector<int32_t> scriptScience(double id, double value, const double flags[4]) {
	int32_t f = 0;
	for (int k = 0; k < 4; ++k)
		if (flags[k] != 0.0) f |= 1 << k;
	return {f, int32_t(id), int32_t(value)};
}

QuestDoc parseQuestDoc(const std::string& doc) {
	QuestDoc out;
	std::vector<std::string> lines;
	size_t start = 0;
	while (true) {
		const size_t nl = doc.find('\n', start);
		lines.push_back(doc.substr(start, nl == std::string::npos ? std::string::npos : nl - start));
		if (nl == std::string::npos) break;
		start = nl + 1;
	}
	out.title = trimmed(lines[0]);
	int cur = -1;
	auto join = [](std::string& to, const std::string& l) { to += to.empty() ? l : " " + l; };
	for (size_t i = 1; i < lines.size(); ++i) {
		const std::string l = trimmed(lines[i]);
		if (l.rfind("#subobj", 0) == 0) {
			cur = std::atoi(trimmed(l.substr(7)).c_str());
			out.objectives[cur] = {};
		} else if (!l.empty()) {
			if (cur < 0) join(out.text, l);
			else if (out.objectives[cur].title.empty()) out.objectives[cur].title = l;
			else join(out.objectives[cur].text, l);
		}
	}
	return out;
}

QuestVar questVar(const std::string& key) {
	QuestVar v;
	if (key.rfind("q.", 0) != 0) return v;
	std::vector<std::string> parts;
	size_t start = 0;
	while (true) {
		const size_t dot = key.find('.', start);
		parts.push_back(key.substr(start, dot == std::string::npos ? std::string::npos : dot - start));
		if (dot == std::string::npos) break;
		start = dot + 1;
	}
	if (parts.size() < 3 || parts.size() > 4) return v;
	v.zone = parts[1];
	v.quest = parts[2];
	if (parts.size() == 4) {
		const std::string& n = parts[3];
		if (n.empty() || !std::all_of(n.begin(), n.end(), ::isdigit)) return v;
		v.objective = std::atoi(n.c_str());
	}
	v.valid = true;
	return v;
}

JournalEntries journalEntries(const std::map<std::string, float>& vars) {
	JournalEntries e;
	std::map<std::string, float> progress;
	for (const auto& [key, value] : vars) {
		const QuestVar q = questVar(key);
		if (!q.valid) continue;
		if (q.objective < 0 && value > 0.0f) progress[q.quest] = std::max(progress[q.quest], value);
		else if (q.objective >= 0) e.objectives[q.quest][q.objective] = value;
	}
	for (const auto& [quest, value] : progress) (value >= 3.0f ? e.failed : value >= 2.0f ? e.done : e.active).push_back(quest);
	return e;
}

ObjectiveMark objectiveMark(float state) {
	if (state == 0.0f) return ObjectiveMark::Hidden;  // also unset: the caller passes 0 for a missing variable
	if (state == 2.0f) return ObjectiveMark::Completed;
	if (state == 3.0f) return ObjectiveMark::Failed;
	return ObjectiveMark::Open;
}

std::string questLightInfo(const std::string& key) {
	const size_t a = key.find('.');
	const size_t b = a == std::string::npos ? std::string::npos : key.find('.', a + 1);
	return b == std::string::npos ? std::string() : key.substr(b + 1);
}

QuestLight questLightFor(float value) {
	return value == 0.0f ? QuestLight::Keep : value == 1.0f ? QuestLight::Show : QuestLight::Remove;
}

int journalScroll(int first, int total, int visible) {
	return std::clamp(first, 0, std::max(0, total - std::max(0, visible)));
}

ScrollThumb scrollThumb(int first, int total, int visible, float trackH, float minThumb) {
	if (visible <= 0 || total <= visible || trackH <= 0) return {};
	const float h = std::min(trackH, std::max(minThumb, trackH * float(visible) / float(total)));
	const int range = total - visible;
	return {(trackH - h) * float(journalScroll(first, total, visible)) / float(range), h};
}

int scrollTrackPress(float y, int first, int total, int visible, float trackH, float minThumb) {
	const ScrollThumb t = scrollThumb(first, total, visible, trackH, minThumb);
	if (t.height <= 0) return journalScroll(first, total, visible);
	const int page = std::max(1, visible - 1);
	if (y < t.top) return journalScroll(first - page, total, visible);
	if (y > t.top + t.height) return journalScroll(first + page, total, visible);
	return journalScroll(first, total, visible);
}

int scrollFirstAt(float thumbTop, int total, int visible, float trackH, float minThumb) {
	const ScrollThumb t = scrollThumb(0, total, visible, trackH, minThumb);
	const float travel = trackH - t.height;
	if (t.height <= 0 || travel <= 0) return 0;
	const float share = std::clamp(thumbTop / travel, 0.0f, 1.0f);
	return journalScroll(int(std::lround(share * float(total - visible))), total, visible);
}

std::string questNoteLabel(const QuestVar& v, float value, float questValue, bool multiplayer) {
	if (!v.valid || (v.objective >= 0 && !multiplayer && questValue == 0.0f)) return {};
	const char* kind = value == 2.0f ? "complete" : value == 3.0f ? "failed" : "get";
	return std::string("string combat_") + kind + (v.objective >= 0 ? "_subobj" : "_quest");
}

uint32_t questNoteColor(const QuestVar& v) { return v.objective >= 0 ? 0xffb331u : 0xeee331u; }

int questSoundPriority(const QuestVar& v, float value) {
	return v.objective < 0 && value == 2.0f ? 3 : value == 3.0f ? 1 : int(value);
}

std::string questSound(int priority) {
	static const char* const wav[4] = {"", "buttons\\quest.wav", "buttons\\subcomplete.wav", "buttons\\complete.wav"};
	return wav[priority < 0 ? 0 : priority > 3 ? 3 : priority];
}

}  // namespace play

namespace daylight {
Rgb Lights::sample(const std::string& section, float hour) const {
	const auto it = sections.find(section);
	if (it == sections.end()) return {};
	hour = std::fmod(hour, 24.0f);
	if (hour < 0) hour += 24.0f;
	const int i = std::min(23, int(hour));
	const float t = hour - float(i);
	const Rgb& a = it->second[size_t(i)];
	const Rgb& b = it->second[size_t((i + 1) % 24)];
	return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

Lights parseLights(const std::string& ini) {
	Lights out;
	std::array<Rgb, 24>* cur = nullptr;
	size_t start = 0;
	while (start <= ini.size()) {
		size_t nl = ini.find('\n', start);
		if (nl == std::string::npos) nl = ini.size();
		const std::string line = play::trimmed(ini.substr(start, nl - start));
		start = nl + 1;
		if (!line.empty() && line[0] == '[') {
			std::string name = line.substr(1);
			if (!name.empty() && name.back() == ']') name.pop_back();
			cur = &out.sections[lower(play::trimmed(name))];
			cur->fill(Rgb{});
			continue;
		}
		const size_t eq = line.find('=');
		if (!cur || eq == std::string::npos || lower(line).rfind("time", 0) != 0) continue;
		const int h = std::atoi(play::trimmed(line.substr(4, eq - 4)).c_str());
		int c[3] = {0, 0, 0};
		if (h < 0 || h >= 24 || std::sscanf(line.c_str() + eq + 1, " %d , %d , %d", &c[0], &c[1], &c[2]) != 3) continue;
		(*cur)[size_t(h)] = {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f};
	}
	return out;
}

namespace {
bool portalCellarRect(const float* r, float x, float y, float w, float h) {
	const auto same = [](float a, float b) { return std::abs(a - b) <= 1e-5f * std::max({1.0f, std::abs(a), std::abs(b)}); };
	return same(r[0], x) && same(r[1], y) && same(r[2], x + w) && same(r[3], y + h);
}
bool portalCellarLink(const Zone& zone, int number, const char* to, int entrance, float x, float y, float w, float h) {
	if (number < 1 || number > int(zone.exits.size())) return false;
	const ZoneExit& e = zone.exits[size_t(number - 1)];
	const float area[4] = {e.x0, e.y0, e.x1, e.y1};
	return e.to == to && e.toExit == entrance && e.hasRemove && e.hasDeployRect && e.hasArea && portalCellarRect(e.removeRect, x, y, w, h)
		&& portalCellarRect(e.deployRect, x, y, w, h) && portalCellarRect(area, x, y, w, h);
}
}  // namespace

bool portalCellarLinks(const Zone& cellar, const Zone& portal) {
	return cellar.id == "gz1d1" && cellar.mob == "zone1dun1" && cellar.type == "game" && portal.mob == "zone1" && cellar.exits.size() == 2
		&& portalCellarLink(cellar, 1, "gz1h", 6, 16.5f, 18.5f, 5.0f, 3.5f) && portalCellarLink(portal, 6, "gz1d1", 1, 87.0f, 77.5f, 2.5f, 4.5f)
		&& portalCellarLink(cellar, 2, "gz1h", 7, 23.0f, 82.0f, 3.7f, 4.0f) && portalCellarLink(portal, 7, "gz1d1", 2, 108.0f, 108.0f, 5.0f, 5.0f);
}

std::string lightsFile(const std::string& allod, bool cave) {
	return "config/lights" + std::string(cave ? "cave" : "") + lower(allod) + ".ini";
}

std::string allodOf(const std::string& zoneId) {
	const std::string z = zoneId.substr(0, zoneId.find('_'));
	const char last = z.empty() ? 0 : char(std::tolower(static_cast<unsigned char>(z.back())));
	return last == 'k' ? "Ingos" : last == 'h' ? "Suslanger" : "Gipat";
}

Vec2 deployCentre(const Zone& z, int entrance, float mapWidth, float mapHeight) {
	if (entrance >= 1 && entrance <= int(z.exits.size()) && z.exits[size_t(entrance - 1)].hasDeploy) {
		const ZoneExit& e = z.exits[size_t(entrance - 1)];
		return {e.deploy[0], e.deploy[1]};
	}
	return {mapWidth * 0.5f, mapHeight * 0.5f};
}

bool hasDeploy(const Zone& z, int entrance) {
	return entrance >= 1 && entrance <= int(z.exits.size()) && z.exits[size_t(entrance - 1)].hasDeploy;
}

float deployFacingDegrees(const Zone& z, int entrance, Vec2 start, float mapWidth, float mapHeight) {
	// ACC-53f4846: game.exe 0x590700 turns the party by one angle, the exit's #deployangle or else
	// atan2(start - map centre) - pi/2 (0x5908d5..0x5908ff); #view only places the camera. The body faces that
	// angle less a quarter turn, as with #deployangle: without it the party faces the map centre.
	return deployLineRadians(z, entrance, start, mapWidth, mapHeight) * 180.0f / 3.1415927f - 90.0f;
}

float deployLineRadians(const Zone& z, int entrance, Vec2 start, float mapWidth, float mapHeight) {
	if (entrance >= 1 && entrance <= int(z.exits.size()) && z.exits[size_t(entrance - 1)].hasDeployAngle)
		return z.exits[size_t(entrance - 1)].deployAngle * 3.1415927f / 180.0f;
	return std::atan2(start.y - mapHeight * 0.5f, start.x - mapWidth * 0.5f) - 1.5707964f;
}

const Zone* Campaign::zone(const std::string& id) const {
	const std::string l = lower(id);
	for (const Zone& z : zones)
		if (z.id == l) return &z;
	return nullptr;
}

namespace {
Campaign parseCampaignText(const std::string& mapTxt);
}  // namespace

// Load audit #19: a zone load, the menu and the travel screens parse the same map.txt about ten times. The result
// depends only on the text, so the last few texts are kept and compared whole (a mod remount or another campaign
// is a different text). Guarded: the wiki and the importers may parse on worker threads.
Campaign parseCampaign(const std::string& mapTxt) {
	static std::mutex mutex;
	static std::vector<std::pair<std::string, Campaign>> kept;
	{
		std::lock_guard<std::mutex> lock(mutex);
		for (const auto& [text, campaign] : kept)
			if (text == mapTxt) return campaign;
	}
	Campaign parsed = parseCampaignText(mapTxt);
	std::lock_guard<std::mutex> lock(mutex);
	if (kept.size() >= 4) kept.erase(kept.begin());
	kept.emplace_back(mapTxt, parsed);
	return parsed;
}

namespace {
Campaign parseCampaignText(const std::string& mapTxt) {
	Campaign c;
	std::vector<Zone>& zones = c.zones;
	std::string directive;
	// "#quest" / "#allod" open records of their own (campaign_map.gd cur).
	std::string quest, allod;
	int questLine = 0;
	size_t start = 0;
	while (start <= mapTxt.size()) {
		size_t nl = mapTxt.find('\n', start);
		if (nl == std::string::npos) nl = mapTxt.size();
		std::string line = mapTxt.substr(start, nl - start);
		start = nl + 1;
		const size_t comment = line.find("//");
		if (comment != std::string::npos) line = line.substr(0, comment);
		line = play::trimmed(line);
		if (line.empty() || line.rfind("##", 0) == 0) continue;
		std::vector<std::string> w;
		for (size_t p = 0; p < line.size();) {
			while (p < line.size() && std::isspace(static_cast<unsigned char>(line[p]))) ++p;
			size_t e = p;
			while (e < line.size() && !std::isspace(static_cast<unsigned char>(line[e]))) ++e;
			if (e > p) w.push_back(line.substr(p, e - p));
			p = e;
		}
		if (line[0] == '#') {
			directive = lower(w[0].substr(1));
			if (directive == "quest" && w.size() > 1) {
				quest = lower(w[1]);
				allod.clear();
				questLine = 0;
				c.quests.emplace_back(quest, Vec3{});
				continue;
			}
			if (directive == "allod" && w.size() > 1) {
				allod = lower(w[1]);
				quest.clear();
				c.allods[allod].clear();
				continue;
			}
			if (directive == "zone" && w.size() > 1) {
				quest.clear();
				allod.clear();
				Zone z;
				z.id = lower(w[1]);
				z.allod = w.size() > 2 ? w[2] : std::string();
				z.type = w.size() > 3 ? w[3] : std::string("game");
				zones.push_back(z);
			} else if (directive == "exit" && !zones.empty()) {
				zones.back().exits.emplace_back();
			} else if (directive == "cage" && !zones.empty()) {
				zones.back().cage = true;
			}
			continue;
		}
		if (directive == "allod" && !allod.empty()) {
			c.allods[allod].push_back(lower(w[0]));
			continue;
		}
		if ((directive == "quest" || directive == "position") && !quest.empty()) {
			// The first line (or a #position): the marker's place; the second, its objectives area.
			const int lineNo = directive == "position" ? 1 : ++questLine;
			if (lineNo == 1 && w.size() >= 3)
				c.quests.back().second = {float(std::atof(w[0].c_str())), float(std::atof(w[1].c_str())), float(std::atof(w[2].c_str()))};
			else if (lineNo == 2)
				for (size_t i = 0; i + 1 < w.size(); i += 2)
					c.questAreas[quest].push_back({float(std::atof(w[i].c_str())), float(std::atof(w[i + 1].c_str()))});
			continue;
		}
		if (zones.empty()) continue;
		Zone& z = zones.back();
		if (directive == "figure") z.figure = lower(w[0]);
		if (directive == "camera" && !w.empty()) z.camera = w[0];
		if (directive == "position" && w.size() >= 3) {
			z.position = {float(std::atof(w[0].c_str())), float(std::atof(w[1].c_str())), float(std::atof(w[2].c_str()))};
			z.hasPosition = true;
		}
		if (directive == "passtime" && !z.exits.empty()) z.exits.back().passtime = float(std::atof(w[0].c_str()));
		if (directive == "view" && !z.exits.empty()) z.exits.back().viewDegrees = float(std::atof(w[0].c_str()));
		if (directive == "deployangle" && !z.exits.empty()) {
			z.exits.back().hasDeployAngle = true;
			z.exits.back().deployAngle = float(std::atof(w[0].c_str()));
		}
		if (directive == "exit" && w.size() > 1 && !z.exits.empty()) {
			z.exits.back().to = lower(w[0]);
			z.exits.back().toExit = std::atoi(w[1].c_str());
		}
		if (directive == "res" && z.mpr.empty()) {
			z.mpr = lower(w[0]);
			z.mob = w.size() > 1 ? lower(w[1]) : z.mpr;
		}
		else if (directive == "restrict" && w.size() > 2) {
			z.hasRestrict = true;
			for (int i = 0; i < 3; ++i) z.restrict[i] = float(std::atof(w[size_t(i)].c_str()));
		}
		else if (directive == "sky") z.sky = lower(w[0]);
		else if (directive == "weather") z.weather = w[0];
		else if (directive == "maps" && z.sectorsX == 0 && w.size() > 1) {
			z.sectorsX = std::atoi(w[0].c_str());
			z.sectorsY = std::atoi(w[1].c_str());
		} else if (directive == "maps") {
			z.minimap = w[0];
			z.objtex = w.size() > 1 ? w[1] : std::string();
		} else if ((directive == "deploy" || directive == "remove") && w.size() > 3 && !z.exits.empty()) {
			ZoneExit& e = z.exits.back();
			const float a[4] = {float(std::atof(w[0].c_str())), float(std::atof(w[1].c_str())), float(std::atof(w[2].c_str())), float(std::atof(w[3].c_str()))};
			e.hasArea = true;
			e.x0 = std::min(a[0], a[2]);
			e.x1 = std::max(a[0], a[2]);
			e.y0 = std::min(a[1], a[3]);
			e.y1 = std::max(a[1], a[3]);
			float* rect = directive == "deploy" ? e.deployRect : e.removeRect;
			rect[0] = e.x0;
			rect[1] = e.y0;
			rect[2] = e.x1;
			rect[3] = e.y1;
			(directive == "deploy" ? e.hasDeployRect : e.hasRemove) = true;
			(directive == "deploy" ? e.deployRectAngle : e.removeAngle) = w.size() > 4 ? float(std::atof(w[4].c_str())) * 0.017453292519943295f : 0.0f;
			if (directive == "deploy") {
				e.hasDeploy = true;
				e.deploy[0] = (a[0] + a[2]) * 0.5f;
				e.deploy[1] = (a[1] + a[3]) * 0.5f;
			}
		}
	}
	for (Zone& z : zones) {
		if (z.mob.empty()) z.mob = z.mpr;
		if (z.allod.empty()) z.allod = allodOf(z.id);
		z.found = true;
		// campaign_map.gd: some authored exits supply only #deploy (gz16h and gz17h's, Lost in Astral's gz1h to
		// gz2h). The shared area is the exit's trigger and mark too unless a #remove overrides it; a one-way
		// entrance ("none") stays without one. Left out, such an exit could be walked into but had no stars, no
		// minimap mark and no guide (issue 180).
		for (ZoneExit& e : z.exits) {
			if (e.hasRemove || !e.hasDeployRect || e.to.empty() || e.to == "none") continue;
			std::copy(e.deployRect, e.deployRect + 4, e.removeRect);
			e.removeAngle = e.deployRectAngle;
			e.hasRemove = true;
		}
	}
	return c;
}
}  // namespace

static std::vector<Zone> parseZones(const std::string& mapTxt) {
	std::vector<Zone> zones = parseCampaign(mapTxt).zones;
	for (Zone& z : zones) z.found = false;
	return zones;
}

namespace {
bool near1(float a, float b) { return std::fabs(a - b) < 1e-4f; }
void routeWalk(const Campaign& c, const Zone& z, const std::string& dest, const std::function<float(const std::string&)>& varOf,
	std::vector<std::string>& stack, float time, bool& through, std::vector<std::pair<int, float>>& out) {
	for (const ZoneExit& ex : z.exits) {
		const Zone* t = c.zone(ex.to);
		if (!t) continue;
		bool passed = false;
		if (t->id == dest) {
			const float v = stack.empty() ? -1.0f : time;
			auto it = std::find_if(out.begin(), out.end(), [&](const std::pair<int, float>& p) { return p.first == ex.toExit; });
			if (it == out.end()) out.emplace_back(ex.toExit, v);
			else if (time < it->second) it->second = v;
			if (through) continue;
			through = true;
			passed = true;
		}
		if (std::find(stack.begin(), stack.end(), t->id) == stack.end()) {
			const float st = varOf("z." + t->id);
			const bool go = t->type == "game" ? near1(st, 2.0f) : t->type == "edge" ? !near1(st, 1.0f) : t->type == "brief" ? !near1(st, 0.0f) : false;
			if (go) {
				stack.push_back(z.id);
				routeWalk(c, *t, dest, varOf, stack, time + ex.passtime, through, out);
				stack.pop_back();
			}
		}
		if (passed) through = false;
	}
}
}  // namespace

std::vector<std::pair<int, float>> routes(const Campaign& c, const std::string& start, const std::string& dest,
	const std::function<float(const std::string&)>& varOf) {
	std::vector<std::pair<int, float>> out;
	if (const Zone* z = c.zone(start)) {
		std::vector<std::string> stack;
		bool through = false;
		routeWalk(c, *z, lower(dest), varOf, stack, 0.0f, through, out);
	}
	return out;
}

std::vector<TravelOption> routeOptions(const Campaign& c, const std::string& start, const std::function<float(const std::string&)>& varOf,
	const std::function<bool(const std::string&)>& exists) {
	std::vector<TravelOption> out;
	for (const Zone& z : c.zones) {
		if (z.type == "edge" || !exists(z.id)) continue;
		const auto r = routes(c, start, z.id, varOf);
		if (z.type == "brief") {
			// A village is entered at its first exit with that entrance's route time.
			if (!r.empty() && !z.exits.empty()) {
				float h = 0.0f;
				for (const auto& p : r)
					if (p.first == 1) h = p.second;
				out.push_back({z.id, 1, std::max(h, 0.0f)});
			}
			continue;
		}
		// AUD-926b2b6: an entrance the destination has no deployment record for is no offer (its arrows and the
		// arrival know no such exit; the party would land at the map's centre).
		for (const auto& p : r)
			if (hasDeploy(z, p.first)) out.push_back({z.id, p.first, std::max(p.second, 0.0f)});
	}
	return out;
}

std::vector<TravelOption> edgeOptions(const Campaign& c, const std::string& edge, std::set<std::string>& seen,
	const std::function<bool(const std::string&)>& open) {
	std::vector<TravelOption> out;
	const Zone* z = c.zone(edge);
	if (!z) return out;
	for (const ZoneExit& ex : z->exits) {
		if (ex.to.empty() || ex.to == "none" || seen.count(ex.to)) continue;
		const Zone* t = c.zone(ex.to);
		if (!t) continue;
		seen.insert(ex.to);
		if (t->type == "edge") {
			if (open(ex.to)) {
				const auto more = edgeOptions(c, ex.to, seen, open);
				out.insert(out.end(), more.begin(), more.end());
			}
		} else if (open(ex.to) && (t->type != "game" || hasDeploy(*t, ex.toExit))) {  // AUD-926b2b6
			out.push_back({ex.to, ex.toExit, ex.passtime});
		}
	}
	return out;
}

std::vector<std::string> adjacentGameZones(const Campaign& c, const std::string& edge) {
	std::vector<std::string> out;
	const Zone* z = c.zone(edge);
	if (!z || z->type != "edge") return out;
	for (const ZoneExit& ex : z->exits) {
		const Zone* t = c.zone(ex.to);
		if (t && t->type == "game" && std::find(out.begin(), out.end(), t->id) == out.end()) out.push_back(t->id);
	}
	return out;
}

Zone zoneOfMap(const std::string& mapTxt, const std::string& map) {
	for (Zone& z : parseZones(mapTxt)) {
		if (z.mpr == lower(map)) {
			z.found = true;
			return z;
		}
	}
	Zone none;
	none.allod = "Gipat";
	return none;
}

std::string mobOfMap(const std::string& mapTxt, const std::string& map, const std::function<bool(const std::string&)>& hasMob) {
	if (hasMob(map)) return map;
	const Zone z = zoneOfMap(mapTxt, map);
	return z.found && !z.mob.empty() ? z.mob : map;
}

Zone zoneById(const std::string& mapTxt, const std::string& id) {
	for (Zone& z : parseZones(mapTxt)) {
		if (z.id == lower(id)) {
			z.found = true;
			return z;
		}
	}
	return Zone();
}

Travel travelKind(const Zone& target, const std::string& id) {
	if (lower(id) == "endofgame") return Travel::Ending;
	if (!target.found) return Travel::Unknown;
	if (target.type == "edge") return Travel::WorldMap;
	return target.mpr.empty() ? Travel::Unknown : Travel::Direct;
}

std::string zoneMap(const Zone& z, float gz6gFrozen) {
	return z.id == "gz6g" && std::fabs(gz6gFrozen - 1.0f) < 1e-5f ? std::string("zone6_2") : z.mpr;
}

Vec3 sunDirection(float hour, bool cave) {
	if (cave) return {0.5f, 0.5f, -0.70710677f};
	hour = std::fmod(hour, 24.0f);
	if (hour < 0) hour += 24.0f;
	float el;
	if (hour >= 4.0f && hour <= 20.0f) el = (2.0f - std::fabs(hour - 12.0f) / 8.0f) * 30.0f;
	else if (hour < 4.0f) el = (4.0f - hour) / 4.0f * 45.0f + 30.0f;
	else el = (hour - 20.0f) / 4.0f * 45.0f + 30.0f;
	const float e = el * 3.14159265f / 180.0f, az = hour / 12.0f * 3.14159265f;
	return {std::cos(az) * std::cos(e), std::sin(az) * std::cos(e), -std::sin(e)};
}

float fogStart(float hour, bool cave) {
	const float day = 90.0f, night = 50.0f;
	if (cave) return day;
	hour = std::fmod(hour, 24.0f);
	if (hour < 0) hour += 24.0f;
	if (hour >= 6.0f && hour <= 18.0f) return day;
	if (hour >= 22.0f || hour <= 2.0f) return night;
	if (hour > 18.0f) return day - (day - night) * (hour - 18.0f) / 4.0f;
	return (day - night) * (hour - 2.0f) / 4.0f + night;
}

float sunDay(const Rgb& c) {
	const float x = std::clamp(((c.r + c.g + c.b) / 3.0f - 0.5f) / (0.78f - 0.5f), 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

namespace sky {
const float RingRadius[Rings] = {39.891f, 39.109f, 37.605f, 34.610f, 30.084f, 24.531f, 17.961f};
const float RingHeight[Rings] = {0.0f, 6.958f, 13.914f, 20.871f, 27.827f, 33.746f, 38.617f};
const float RingV[Rings] = {0.0047f, 0.1684f, 0.3336f, 0.4972f, 0.6614f, 0.8288f, 0.9941f};
const float RingFog[Rings] = {0.0f, 0.3673f, 0.5521f, 0.6871f, 0.7856f, 0.8641f, 0.8962f};
const float RingNormalZ[Rings] = {-0.1386f, -0.1349f, -0.3048f, -0.4721f, -0.6172f, -0.7468f, -0.8032f};

Dome dome(int segments) {
	Dome d;
	segments = std::max(1, segments);
	const int columns = 6 * (segments + 1);  // each sector's columns, edges duplicated
	const float pi = 3.14159265f;
	auto column = [&](int c, float& az, float& u) {
		const int sector = c / (segments + 1), k = c % (segments + 1);
		const float f = float(k) / float(segments);
		az = (float(sector) + f) * pi / 3.0f;
		u = 0.996f - 0.992f * f;
	};
	// Rings 0..6, then the skirt's bottom ring.
	for (int i = 0; i <= Rings; ++i) {
		for (int c = 0; c < columns; ++c) {
			float az, u;
			column(c, az, u);
			const int r = std::min(i, Rings - 1);
			DomeVertex v;
			const float radius = RingRadius[i < Rings ? i : 0];
			const float z = i < Rings ? RingHeight[i] - EyeHeight : -3.0f * EyeHeight;
			v.pos = {std::cos(az) * radius, std::sin(az) * radius, z};
			v.uv = {u, i < Rings ? RingV[r] : RingV[0]};
			const float nz = RingNormalZ[i < Rings ? i : 0], nr = std::sqrt(1.0f - nz * nz);
			v.normal = {-std::cos(az) * nr, -std::sin(az) * nr, nz};
			v.fog = i < Rings ? RingFog[i] : 0.0f;
			d.vertices.push_back(v);
		}
	}
	auto quadRow = [&](int lower, int upper) {
		for (int c = 0; c < columns; ++c) {
			if (c % (segments + 1) == segments) continue;  // a sector's last column starts no quad
			const uint32_t a = uint32_t(lower * columns + c), b = a + 1, e = uint32_t(upper * columns + c), f = e + 1;
			d.indices.insert(d.indices.end(), {a, e, b, b, e, f});
		}
	};
	for (int i = 0; i + 1 < Rings; ++i) quadRow(i, i + 1);
	quadRow(Rings, 0);  // the skirt
	// The zenith: one vertex per column (its u), in the clear colour.
	const uint32_t zenith = uint32_t(d.vertices.size());
	for (int c = 0; c < columns; ++c) {
		float az, u;
		column(c, az, u);
		DomeVertex v;
		v.pos = {0.0f, 0.0f, RingHeight[Rings - 1] - EyeHeight + 0.45f * RingRadius[Rings - 1]};
		v.uv = {u, RingV[Rings - 1]};
		v.normal = {0.0f, 0.0f, -1.0f};
		v.fog = 0.0f;
		d.vertices.push_back(v);
	}
	for (int c = 0; c < columns; ++c) {
		if (c % (segments + 1) == segments) continue;
		const uint32_t a = uint32_t((Rings - 1) * columns + c);
		d.indices.insert(d.indices.end(), {a, zenith + uint32_t(c), a + 1});
	}
	return d;
}

float specular(const Vec3& n, const Vec3& l) {
	const float k = std::max(0.0f, n.x * l.x + n.y * l.y + n.z * l.z);
	return k * k * (150.0f / 255.0f);
}
}  // namespace sky
}  // namespace daylight

namespace fx {
uint32_t Emitter::rnd() {
	uint32_t x = rng ? rng : 0x9e3779b9u;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	rng = x;
	return x;
}

namespace {
void blastDebris(Emitter& e);  // FxTypes.create 0x2002: the debris points
}

bool create(Emitter& e, int type, uint32_t seed) {
	e = Emitter();
	e.rng = seed ? seed : 0x2545f491u;
	e.type = type;
	switch (type) {
	case 0x2001:
	case 0x2003:
	case 0x2004:
	case 0x2010:
		e.vmin = {-0.2f, -0.2f, 0.0f};
		e.vmax = {0.2f, 0.2f, 0.0f};
		e.cc = 88;
		e.d0 = 6;
		e.ec = 32;
		e.dc = 15;
		e.e4 = 1;
		e.s = 0.8f;
		e.a110 = 0.3f;
		e.m114 = 0.85f;
		e.texture = "tendrismoke";
		if (type == 0x2010) {
			// FireWall: the fire along v130 (both ways), up to d8 / 16 attempts.
			e.d0 = 20;
			e.d8 = 1500;
			e.cp.assign(1, Control());
		}
		return true;
	case 0x200f:
	case 0x2031:
	case 0x2032:
	case 0x2033:
		e.bone = 7;
		e.flags |= 0x13u;
		e.vmin = {-0.2f, -0.2f, -0.2f};
		e.vmax = {0.2f, 0.2f, 0.2f};
		e.d0 = 10;
		e.d8 = 300;
		e.ec = 6;
		e.e4 = 0xf;
		e.cp.assign(1, Control());
		e.cp[0].c = -100;  // the controls are made by the first spawn
		e.cp[0].d = type == 0x200f ? 12 : type == 0x2031 ? 13 : type == 0x2032 ? 14 : 15;
		e.texture = "rainsnow";
		return true;
	case 0x2006:
		e.additive = true;
		e.flags |= 3u;
		e.d0 = 0x7fffffff;  // the streams are made by the first spawn
		e.ec = 8;
		e.e4 = 1;
		e.s = 0.5f;
		e.texture = "healing";
		return true;
	case 0x2009:
		e.vmin = {-0.1f, -0.1f, -0.02f};
		e.vmax = {0.1f, 0.1f, 0.02f};
		e.cc = 88;
		e.d0 = 20;
		e.e4 = 100;
		e.a110 = 0.3f;
		e.cp.assign(3, Control());
		e.texture = "fireworks";
		e.additive = true;
		return true;
	case 0x200b:
		e.flags |= 3u;
		e.d0 = 0x7fffffff;
		e.ec = -1;
		e.e4 = 1;
		e.texture = "firesmoke";
		return true;
	case 0x2014:
		e.vmin = {-0.2f, -0.2f, -0.2f};
		e.vmax = {0.2f, 0.2f, 0.2f};
		e.cc = 80;
		e.v130 = {-10.0f, 0.0f, 0.0f};
		e.d0 = 10;
		e.ec = 45;
		e.dc = 15;
		e.e4 = 3;
		e.s = 1.0f;
		e.texture = "link";
		return true;
	case 0x2015:
	case 0x2016:
	case 0x2017:
	case 0x201a:
		e.additive = true;
		e.flags |= 3u;
		e.cc = 90;
		e.d0 = 1;
		e.ec = type == 0x201a ? 4 : 15;
		e.dc = 15;
		e.vmin = {-0.2f, -0.2f, -1.0f};
		e.vmax = {0.2f, 0.2f, 0.0f};
		e.e4 = 1;
		e.s = 1.0f;
		e.texture = type == 0x2015 ? "protectiona" : type == 0x2016 ? "protectione" : type == 0x2017 ? "protectionf" : "antimagic";
		return true;
	case 0x2018:
		e.additive = true;
		e.d0 = 80;
		e.ec = 15;
		e.e4 = 2;
		e.cp.assign(10, Control());
		for (int i = 0; i < 10; ++i) {
			e.cp[size_t(i)].v6 = {float(std::sin(i * 0.62832)), float(std::cos(i * 0.62832)), 0.0f};
			e.cp[size_t(i)].d = 14;
		}
		e.texture = "clayring";
		return true;
	case 0x2019:
		e.d0 = 20;
		e.d8 = 320;
		e.ec = 14;
		e.e4 = 1;
		e.cp.assign(1, Control());
		e.texture = "teleport";
		return true;
	case 0x2027:
	case 0x2028:
	case 0x2029:
	case 0x202a:
		e.flags |= 0x13u;
		e.bone = 0;  // carrier_point: the cast point (mouth / hand) for 0x2027..0x2029
		e.d0 = type == 0x202a ? 6 : 20;
		e.ec = 5;
		e.e4 = type == 0x2028 || type == 0x202a ? 1 : 5;
		if (type == 0x202a) {
			e.bone = 2;  // the head, 1 m up
			e.additive = true;
		}
		e.texture = type == 0x2027 ? "firesmoke" : type == 0x2028 ? "casting8" : type == 0x2029 ? "casting7" : "casting4";
		return true;
	case 0x202b:
	case 0x202c:
	case 0x202d:
	case 0x202e:
		e.flags |= 3u;
		e.vmin = {-0.04f, -0.04f, -0.04f};
		e.vmax = {0.04f, 0.04f, 0.04f};
		e.d0 = 10;
		e.e4 = 1;
		e.d8 = 600;
		e.ec = type == 0x202b || type == 0x202d ? 2 : 1;  // orbiters
		e.texture = type == 0x202b ? "casting2" : type == 0x202c ? "casting3" : type == 0x202d ? "casting6" : "casting1";
		return true;
	case 0x2000:
		e.ec = 15;
		e.dc = 15;
		e.vmin = {-0.2f, -0.2f, -1.0f};
		e.vmax = {0.2f, 0.2f, 0.0f};
		e.cc = 88;
		e.d0 = 1;
		e.d4 = 0.09f;
		e.e4 = 1;
		e.s = 0.8f;
		e.m114 = 0.94f;
		e.texture = "firesmoke";
		return true;
	case 0x2002:
		e.vmin = {-0.02f, -0.02f, -0.02f};
		e.vmax = {0.02f, 0.02f, 0.02f};
		e.d0 = 60;
		e.d8 = 600;
		e.ec = 15;
		e.e4 = 1;
		e.s = 0.6f;
		e.a110 = 1.0f;
		e.m114 = 0.8f;
		e.texture = "explosion";
		e.cp.assign(15, Control());
		blastDebris(e);
		return true;
	case 0x2007:
	case 0x2008:
		e.cc = 50;
		e.d0 = 1;
		e.d8 = 0x7fffffff;
		e.ec = 0xca4;
		e.dc = 15;
		e.e4 = 1;
		e.texture = "poisoncloud";
		return true;
	case 0x200a:
		// alpha 0x19, the sun's rgb (the caller's; white here); six controls
		// up the funnel, control 0 [9] height 12, [0xa] lean 0.5, [0xb] radius x 0.99.
		e.d0 = 4;
		e.d8 = 800;
		e.a110 = 0.2f;
		e.e4 = 0x19ffffff;
		e.cp.assign(6, Control());
		for (int i = 0; i < 6; ++i) e.cp[size_t(i)].v.z = float(i) * 12.0f * 0.2f;
		e.cp[0].v9 = {12.0f, 0.5f, 0.99f};
		e.texture = "tornado";
		return true;
	case 0x200c:
		e.d0 = 0x80;
		e.d8 = 400;
		e.ec = -1;
		e.e4 = 1;
		e.a110 = 1.0f;
		e.cp.assign(1, Control());
		e.texture = "acidray";
		return true;
	case 0x200e:
	case 0x2052:
		e.d0 = 10;
		e.d8 = 4000;
		e.ec = -1;
		e.e4 = 1;
		e.a110 = 1.0f;
		e.cp.assign(1, Control());
		e.cp[0].c = -1;  // the control is made by the first spawn
		e.texture = "changehero";
		return true;
	case 0x2011:
	case 0x204e:
		e.ec = 15;
		e.dc = 15;
		e.vmin = {-0.2f, -0.2f, -0.2f};
		e.vmax = {0.2f, 0.2f, 0.2f};
		e.d0 = 1;
		e.d4 = 0.06f;
		e.e4 = 1;
		e.s = 0.3f;
		e.m114 = 1.03f;
		e.texture = type == 0x204e ? "rikarrowsmoke" : "firearrowsmoke";
		return true;
	case 0x2012:
		e.ec = 15;
		e.dc = 15;
		e.vmin = {-1.0f, -1.0f, -1.0f};
		e.vmax = {1.0f, 1.0f, 1.0f};
		e.d0 = 1;
		e.d4 = 0.06f;
		e.e4 = 1;
		e.s = 0.3f;
		e.texture = "acidray";
		return true;
	case 0x2013:
		e.flags |= 3u;
		e.vmin = {-1.0f, -1.0f, -1.0f};
		e.vmax = {1.0f, 1.0f, 1.0f};
		e.cc = 80;
		e.d0 = 5;
		e.ec = 45;
		e.dc = 15;
		e.e4 = 3;
		e.s = 1.0f;
		e.texture = "stench";
		return true;
	case 0x201b:
	case 0x201c:
	case 0x201d:
	case 0x201e:
	case 0x201f:
	case 0x2020:
	case 0x2021:
	case 0x2022:
	case 0x2023:
	case 0x2024:
	case 0x2025:
	case 0x2026:
		e.flags |= 3u;
		e.d0 = 80;
		e.ec = 14;
		e.e4 = 2;
		e.texture = "stun";
		return true;
	case 0x2030:
		e.ec = 15;
		e.dc = 15;
		e.vmin = {-0.2f, -0.2f, -0.2f};
		e.vmax = {0.2f, 0.2f, 0.2f};
		e.cc = 88;
		e.d0 = 250;
		e.d8 = 600;
		e.e4 = 1;
		e.s = 1.0f;
		e.additive = true;
		e.cp.assign(10, Control());
		e.texture = "tendrilight";
		return true;
	case 0x2038:
		e.flags |= Skip;
		e.d0 = 10;
		e.d8 = 600;
		e.k118 = 5.0f;
		e.k11c = 5.0f;
		e.texture = "zoneexit";
		return true;
	case 0x203d:
		e.d0 = 1;
		e.d8 = 1;
		e.texture = "casting6";
		return true;
	case 0x203e:
		e.d0 = 50;
		e.d8 = 800;
		e.ec = 10;
		e.e4 = 3;
		e.additive = true;
		e.cp.assign(1, Control());
		e.texture = "teleport";
		return true;
	case 0x204d:
		// The wisp's ambient stars (native 48836f), held by the figure centre.
		e.additive = true;
		e.flags |= 0x12u;
		e.bone = 0;
		e.d0 = 1;
		e.d8 = 300;
		e.texture = "stun";
		return true;
	case 0x2041:
	case 0x2042:
		e.flags |= 0x13u;
		e.bone = 7;
		e.d0 = 1;
		e.ec = 15;
		e.texture = type == 0x2041 ? "firearrowsmoke" : "acidray";
		return true;
	case 0x2043:
		e.additive = true;
		e.flags |= 0x13u;
		e.bone = 7;
		e.d0 = 10;
		e.d8 = 300;
		e.texture = "casting6";
		return true;
	case 0x2044:
	case 0x2045:
	case 0x2046:
	case 0x204c:
		e.additive = true;
		e.flags |= 0x13u;
		e.bone = 2;
		e.d0 = 3;
		e.ec = type == 0x204c ? 3 : type - 0x2044;  // the frame; 1: five circling stars
		e.texture = "stun";
		return true;
	case 0x2048:
		e.additive = true;
		e.flags |= 0x13u;
		e.bone = 7;
		e.d0 = 4;
		e.d8 = 300;
		e.texture = "stun";
		return true;
	case 0x2049:
		e.additive = true;
		e.flags |= 0x13u;
		e.bone = 1;
		e.d0 = 5;
		e.d8 = 300;
		e.texture = "link";
		return true;
	case 0x204a:
	case 0x204b:
		e.additive = true;
		e.flags |= 3u;
		e.d0 = 8;
		e.d8 = 300;
		e.cp.assign(2, Control());
		for (int i = 0; i < 2; ++i) {
			e.cp[size_t(i)].c = -1;
			e.cp[size_t(i)].d = i;  // 0 the left foot, 1 the right
		}
		e.ec = type == 0x204a ? 0xff : 0xff0000;  // the rgb: slow blue, speed red
		e.texture = "visionfog";
		return true;
	case 0x2039:
		// The move path dots (one burst along the ghost's path).
		e.d0 = 2500;
		e.d8 = 2500;
		e.texture = "shapechange";
		return true;
	case 0x203a:
	case 0x203b:
		// The target's mark: a green ring (reached) or a red ring and cross.
		e.d0 = type == 0x203a ? 0x80 : 0x100;
		e.d8 = e.d0;
		e.cp.assign(1, Control());
		e.cp[0].c = type == 0x203a ? 0x40ff40 : 0xff4040;
		e.texture = "shapechange";
		return true;
	case 0x203c:
		// "Bag": the quest messenger's swarm (CEffectMoshka), 80 midges and their trail.
		e.flags |= 3u;
		e.d0 = 100;
		e.d8 = 800;
		e.cp.assign(80, Control());
		e.texture = "bag";
		return true;
	case 0x2051:
		e.flags |= 0x13u;
		e.bone = 7;
		e.d0 = 1;
		e.d8 = 300;
		e.cp.assign(1, Control());
		e.cp[0].d = 30;
		e.cp[0].v6 = {0.0f, 1.0f, 0.0f};
		e.texture = "zoneexit";
		return true;
	default:
		return false;
	}
}

void attach(Emitter& e, bool carrier) {
	if (!carrier && e.hasCarrier) e.ofs = e.wp;
	e.hasCarrier = carrier;
}

void scale(Emitter& e, float k) {
	e.vmin = {e.vmin.x * k, e.vmin.y * k, e.vmin.z * k};
	e.vmax = {e.vmax.x * k, e.vmax.y * k, e.vmax.z * k};
	e.s *= k;
	e.k128 *= k;
	e.a110 *= k;
	e.d4 *= k;
}

void stop(Emitter& e) { e.flags &= ~5u; }

int typeByName(const std::string& name) {
	static const std::map<std::string, int> names = {
		{"fireball", 0x2000}, {"campfire", 0x2001}, {"fireblast", 0x2002}, {"fire", 0x2003}, {"smoke", 0x2004},
		{"vulcansmoke", 0x2005}, {"healing", 0x2006}, {"poisonfog", 0x2007}, {"geyser", 0x2009}, {"tornado", 0x200a},
		{"casting", 0x200b}, {"nuke", 0x200c}, {"mushroom", 0x200e}, {"firearrow", 0x2011}, {"acidray", 0x2012},
		{"bluegas", 0x2013}, {"link", 0x2014}, {"sphereacid", 0x2015}, {"sphereelectricity", 0x2016},
		{"spherefire", 0x2017}, {"clayring", 0x2018}, {"teleport", 0x2019}, {"antimagic", 0x201a},
		{"modifier1", 0x201b}, {"modifier2", 0x201c}, {"modifier3", 0x201d}, {"modifier4", 0x201e},
		{"modifier5", 0x201f}, {"modifier6", 0x2020}, {"modifier7", 0x2021}, {"modifier8", 0x2022},
		{"modifier9", 0x2023}, {"modifier10", 0x2024}, {"modifier11", 0x2025}, {"modifier12", 0x2026},
		{"castingfire", 0x2027}, {"castingelectricity", 0x2028}, {"castingacid", 0x2029},
		{"castingdivination", 0x202a}, {"castingillusion", 0x202b}, {"castingdomination", 0x202c},
		{"castingenchantment", 0x202d}, {"castinghealing", 0x202e}, {"lightningblast", 0x2030},
		{"zoneexit", 0x2038}, {"portalstar", 0x203d}, {"portal", 0x203e}, {"cylinder1", 0x203f},
		{"cylinder2", 0x2040}, {"firestar", 0x2041}, {"acidstar", 0x2042}, {"sparks", 0x2043},
		{"visionstar1", 0x2044}, {"visionstar2", 0x2045}, {"visionstar3", 0x2046}, {"regeneration", 0x2047},
		{"silence", 0x2048}, {"feeblemind", 0x2049}, {"feetcloud1", 0x204a}, {"feetcloud2", 0x204b},
		{"cursestars", 0x204f}, {"curseholder", 0x2050}, {"starttrans", 0x2051}, {"transform", 0x2052},
	};
	const auto it = names.find(lower(name));
	return it == names.end() ? 0 : it->second;
}

bool oneShot(int type) {
	static const int types[] = {0x2002, 0x2006, 0x200b, 0x200c, 0x200d, 0x200e, 0x200f, 0x2018, 0x2019,
		0x201b, 0x201c, 0x201d, 0x201e, 0x201f, 0x2020, 0x2021, 0x2022, 0x2023, 0x2024, 0x2025, 0x2026,
		0x2030, 0x2031, 0x2032, 0x2033, 0x203f, 0x2040, 0x2041, 0x2042, 0x2043};
	return std::find(std::begin(types), std::end(types), type) != std::end(types);
}

Vec3 moveStep(const Vec3& from, const Vec3& to, int ticks, int& n) {
	n = std::max(1, ticks);
	const float k = float(n);
	return {(to.x - from.x) / k, (to.y - from.y) / k, (to.z - from.z) / k};
}

namespace {
// sp_fire
void spawnFire(Emitter& e, Particle& p) {
	float k = 0.0f;
	p.color = White;
	p.life = e.ec;
	p.frame = e.type == 0x2004 ? 8 : 0;
	p.frameTimer = e.e4;
	p.size = e.s;
	if (int(e.rnd() % 100u) + 1 <= 40) {
		p.size = e.s * 0.5f;
		k = e.s * 0.3f;
	}
	const float vx = e.rr(e.vmin.x - k, e.vmax.x + k);
	const float vy = e.rr(e.vmin.y - k, e.vmax.y + k);
	p.vel = {vx * 0.5f, vy * 0.5f, 0.0f};
	p.pos = {e.wp.x + p.vel.x, e.wp.y + p.vel.y, e.wp.z + e.u01() * e.a110};
	p.aux = {0.0f, 0.0f, e.a110};
}

// up_fire
bool updateFire(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	if (--p.frameTimer == 0) {
		if (++p.frame >= e.dc) return false;
		p.frameTimer = e.e4;
		if (p.frame > 7) {
			if (e.type == 0x2003 || e.type == 0x2010) return false;
			p.frameTimer = e.e4 << 2;
			if ((e.rnd() & 3u) == 0) return false;
		}
		if (p.frame == 8) p.aux.z *= 0.5f;
	}
	p.pos.z += p.aux.z;
	if (p.frame < 2) p.pos = {p.pos.x + p.vel.x, p.pos.y + p.vel.y, p.pos.z + p.vel.z};
	if (p.frame < 7) {
		p.size *= e.m114;
		return true;
	}
	p.size *= 1.06f;
	const float w = p.size * e.windS * 0.15f;
	p.pos = {p.pos.x + e.wind.x * w, p.pos.y + e.wind.y * w, p.pos.z + e.wind.z * w};
	return true;
}

float u2(Emitter& e) { return float(e.rnd()) * 4.656613e-10f - 1.0f; }

// The original's 10-try rejection loop for a point in the unit ball.
Vec3 ball(Emitter& e) {
	Vec3 v;
	for (int i = 0; i < 10; ++i) {
		v.x = u2(e);
		v.y = e.rr(-1.0f, 1.0f);
		v.z = e.rr(-1.0f, 1.0f);
		if (v.x * v.x + v.y * v.y + v.z * v.z < 1.0f) break;
	}
	return v;
}

const int BloodAlpha[8] = {0, 64, 128, 192, 255, 255, 255, 255};  // T_BLOOD_A

// sp_blood: a burst in random directions from the struck bone.
void spawnBlood(Emitter& e, Particle& p) {
	if (e.cp[0].c < 0) {
		const int n = std::max(1, int(std::lround(e.k118 * 8.0f)));
		e.e4 = n;
		e.d0 = n * 10;
		const int frame = e.cp[0].d;
		e.cp.assign(size_t(n), Control());
		for (Control& c : e.cp) {
			Vec3 v = ball(e);
			const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
			c.v = len > 0.0001f ? Vec3{v.x / len, v.y / len, v.z / len} : Vec3{0.0f, 0.0f, 1.0f};
			c.c = 0;
			c.d = frame;
		}
	}
	p.color = White;
	p.life = e.ec;
	p.frame = e.cp[0].d;
	const Control& c = e.cp[e.rnd() % uint32_t(e.cp.size())];
	p.pos = e.wp;
	p.size = e.k11c;
	const float dx = e.s * (float(e.rnd()) * 1.3969838e-11f - 0.03f + c.v.x);
	const float dy = e.s * (float(e.rnd()) * 1.3969838e-11f - 0.03f + c.v.y);
	const float dz = e.s * (float(e.rnd()) * 1.3969838e-11f - 0.03f + c.v.z);
	float k = (1.0f / std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 0.0001f)) * e.s * 0.16666667f;
	if ((e.rnd() & 7u) == 0) k *= 1.5f;
	p.aux = {dx * k, dy * k, dz * k};
	p.vel.x = 0.9f;  // velocity damping
	p.vel.y = 0.8f;  // size factor
	const float u = e.u01();
	p.pos = {p.pos.x + p.aux.x * u, p.pos.y + p.aux.y * u, p.pos.z + p.aux.z * u};
}

// up_blood: the drops fly, fade in, shrink and fall.
bool updateBlood(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	p.pos = {p.pos.x + p.aux.x, p.pos.y + p.aux.y, p.pos.z + p.aux.z};
	p.color = (uint32_t(BloodAlpha[std::clamp(p.life, 0, 7)]) << 24) | 0xffffffu;
	p.size *= p.vel.y;
	p.aux = {p.aux.x * p.vel.x, p.aux.y * p.vel.x, p.aux.z * p.vel.x};
	p.aux.z -= e.s * 0.05f;
	return true;
}

// ct_blood: the emitter stops after 5 ticks and lets go of the unit.
void controlBlood(Emitter& e, Control& c) {
	if (++c.c > 5) {
		e.flags &= ~Emit;
		attach(e, false);
	}
}

bool isBlood(int type) { return type == 0x200f || (type >= 0x2031 && type <= 0x2033); }

// ---- the spell emitters (FxTypes 0x2006..0x202e)
constexpr float Deg = 0.017453292f;  // DEG
constexpr float Tau = 6.2831855f;    // TAU_
constexpr uint32_t Rgb = 0xffffffu;  // RGB: white, alpha 0
constexpr int Fading = 0x10000;      // healing / casting: a stream head's fading end

const float TSphere[16] = {0.01f, 0.02f, 0.03f, 0.035f, 0.035f, 0.035f, 0.035f, 0.035f, 0.035f, 0.035f, 0.035f, 0.035f, 0.035f, 0.03f, 0.02f, 0.01f};
const float TAntimagic[8] = {0.01f, 0.015f, 0.02f, 0.03f, 0.015f, 0.01f, 0.5f, 0.3f};
const float TClayIn[15] = {0.0f, 0.025f, 0.056f, 0.092f, 0.136f, 0.188f, 0.251f, 0.326f, 0.417f, 0.525f, 0.656f, 0.812f, 1.0f, 1.0f, 1.0f};
const int TClayA[16] = {0, 128, 255, 255, 255, 255, 255, 255, 255, 160, 80, 32, 0, 0, 0, 0};
const int TCastA[16] = {0, 255, 255, 255, 255, 255, 255, 255, 224, 192, 128, 64, 32, 16, 0, 0};
const int TCastDiv[16] = {0, 32, 64, 112, 160, 208, 255, 255, 224, 192, 128, 64, 32, 16, 0, 0};
const int TCastCtl[14] = {0, 32, 64, 112, 160, 208, 255, 0, 32, 64, 112, 160, 208, 255};
const int TOrbitA[8] = {0, 0, 32, 64, 112, 160, 208, 255};

template <typename T, size_t N>
T tab(const T (&t)[N], int i) { return t[std::clamp(i, 0, int(N) - 1)]; }
uint32_t alpha(int a, uint32_t rgb = Rgb) { return (uint32_t(std::clamp(a, 0, 255)) << 24) | rgb; }
int alphaOf(const Particle& p) { return int((p.color >> 24) & 0xffu); }
Vec3 vadd(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 vmul(const Vec3& a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float vdot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float vlen(const Vec3& a) { return std::sqrt(vdot(a, a)); }
Vec3 vnorm(const Vec3& a) {  // Vector3.normalized (zero stays zero)
	const float l = vlen(a);
	return l == 0.0f ? Vec3{} : Vec3{a.x / l, a.y / l, a.z / l};
}
float groundAt(const Emitter& e, float x, float y) { return e.ground ? e.ground(x, y) : 0.0f; }

// FxTypes.carrier_size: (centre height, radius); none without a carrier.
void carrierSize(const Emitter& e, float& centre, float& radius) {
	centre = e.hasCarrier ? e.carrierCentre : 0.0f;
	radius = e.hasCarrier ? e.carrierRadius : 0.1f;
}

// sp_healing / sp_casting: n streams up from the carrier's lower sphere,
// 36 / 45 ticks; [3] radius, [4] angle, [5] rise per tick, [6..8] base.
void streams(Emitter& e, int n, int d) {
	e.cp.assign(size_t(std::max(n, 0)), Control());
	const float step = Deg * (360.0f / float(n));
	float centre, r;
	carrierSize(e, centre, r);
	const float r11 = r * 1.1f, h2 = r + r;
	e.a110 = r11 * 0.027777778f + r11 * 0.027777778f;
	float ang = 0.0f;
	for (Control& c : e.cp) {
		c.c = 0;
		c.d = d;
		const float z = e.rr(h2 * -0.1f, h2 * 0.1f);
		c.v6 = {0.0f, 0.0f, centre - r + z};
		c.v = c.v6;
		c.v3 = {0.0f, ang, (h2 - z) * 0.027777778f};
		ang += step;
	}
	e.c12c = 0;
}

// A sparkle next to a random stream head (sp_healing k 0.15, sp_casting 0.1 + 0.001).
void sparkle(Emitter& e, Particle& p, float k, float add) {
	const Control& c = e.cp[e.rnd() % uint32_t(e.cp.size())];
	p.color = White;
	p.frameTimer = 1;
	p.tag = -1;
	const float j = c.v3.x * k + add;
	p.pos.x = e.rr(-j, j) + c.v.x + e.wp.x;
	p.pos.y = e.rr(-j, j) + c.v.y + e.wp.y;
	p.pos.z = c.v.z - e.u01() * -j + e.wp.z - j;
}

// A stream head following control c12c.
void streamHead(Emitter& e, Particle& p) {
	const Control& c = e.cp[size_t(e.c12c)];
	p.color = White;
	p.frame = 0;
	p.life = 36;
	p.frameTimer = 1;
	p.tag = e.c12c;
	p.pos = vadd(c.v, e.wp);
	++e.c12c;
}

// sp_healing: streams on a spiral around the carrier, heads then sparkles.
bool spawnHealing(Emitter& e, Particle& p) {
	if (e.cp.empty()) {
		if (!e.hasCarrier) return false;
		const int n = int(std::lround(e.s * 6.0f + 2.0f));
		e.d0 = n;
		if (n == 0) return false;
		streams(e, n, 0x24);
		e.m114 = (e.s + 1.0f) * 0.0069444445f;
		e.d0 *= 3;
	}
	const int n = int(e.cp.size());
	if (n < e.c12c) {
		sparkle(e, p, 0.15f, 0.0f);
		p.frame = 8;
		p.life = 8;
		p.size = (e.s + 1.0f) * 0.07f;
		return true;
	}
	if (e.c12c != n) {
		streamHead(e, p);
		p.size = (e.s + 1.0f) * 0.1f;
		return true;
	}
	++e.c12c;
	return false;
}

// up_healing: a head grows then shrinks and ends as a fading sparkle.
bool updateHealing(Emitter& e, Particle& p) {
	if (--p.life == 0) {
		if (p.tag >= 0 && p.tag != Fading) {
			p.tag = Fading;
			p.life = 8;
			return true;
		}
		return false;
	}
	if (p.tag == Fading) {
		p.color = alpha(alphaOf(p) - 30);
		return true;
	}
	if (p.tag >= 0) {
		if (++p.frame > 7) p.frame = 0;
		p.frameTimer = 1;
		p.size = p.life < 0x12 ? p.size - e.m114 : e.m114 + p.size;
		p.pos = vadd(e.wp, e.cp[size_t(p.tag)].v);
		return true;
	}
	++p.frame;
	p.color = alpha(alphaOf(p) - 30);
	return alphaOf(p) > 0;
}

// ct_healing: each stream turns 10 degrees a tick, radius out then in, rising.
void controlHealing(Emitter& e, Control& c) {
	if (--c.d == 0) {
		e.flags &= ~Emit;
		return;
	}
	c.v3.x = c.d < 0x12 ? c.v3.x - e.a110 : e.a110 + c.v3.x;
	c.v3.y += Deg * 10.0f;
	c.v.x = std::sin(c.v3.y) * c.v3.x + c.v6.x;
	c.v.y = std::cos(c.v3.y) * c.v3.x + c.v6.y;
	c.v.z = c.v3.z + c.v.z;
}

// sp_fireworks: a base particle, rocket trails while a control bursts, else sparks.
bool spawnFireworks(Emitter& e, Particle& p) {
	const uint32_t ci = e.rnd() % uint32_t(e.cp.size());
	p.color = White;
	p.pos = e.wp;
	if (e.parts.empty()) {
		p.size = 0.0f;
		p.tag = 1;
		p.frame = 15;
		return true;
	}
	p.tag = 0;
	const Control& c = e.cp[ci];
	p.frame = int(e.rnd() % 12u);
	const float sz = e.s * 0.2f;
	p.life = 20;
	if (c.d > 0) {
		p.life = 0x7fffffff;
		const float yaw = Deg * (float(e.rnd()) * 9.313226e-09f - 20.0f) + c.v.x;
		const float pitch = Deg * (float(e.rnd()) * 4.656613e-09f - 10.0f) + c.v.y;
		const float sp = float(e.rnd()) * 4.656613e-11f + c.v.z - 0.1f;
		p.aux = {std::sin(yaw) * std::sin(pitch) * sp * e.a110, std::cos(yaw) * std::sin(pitch) * sp * e.a110, std::cos(pitch) * sp * e.a110};
		p.pos.x = e.rr(e.vmin.x, e.vmax.x) + p.pos.x;
		p.pos.y = e.rr(e.vmin.y, e.vmax.y) + p.pos.y;
		p.pos.z = e.rr(e.vmin.z, e.vmax.z) + p.pos.z;
		p.size = 0.0f;
		p.vel.x = sz;
		return true;
	}
	p.life = 1;
	p.aux = {};
	p.pos.x = e.rr(e.vmin.x * 0.5f, e.vmax.x * 0.5f) + p.pos.x;
	p.pos.y = e.rr(e.vmin.y * 0.5f, e.vmax.y * 0.5f) + p.pos.y;
	p.size = e.s * 0.01f;
	return true;
}

// up_fireworks
bool updateFireworks(Emitter& e, Particle& p) {
	if (p.tag != 0) {
		if ((e.flags & Emit) == 0) {
			p.size = 0.0f;
			return false;
		}
		p.size = (float(e.rnd()) * 6.2864277e-11f + 0.03f) * e.s;
		return true;
	}
	if (alphaOf(p) < 10) return false;
	if (--p.life < 1) return false;
	const float sz = p.vel.x;
	p.vel.x = sz * 0.9f;
	p.pos = vadd(p.pos, p.aux);
	const int f = p.frame;
	p.frame = ((f + 1) & 3) | (f & ~3);
	p.size = sz * 0.9f;
	p.color = alpha(alphaOf(p) - 9);
	p.aux.z -= e.a110 * 0.06f;
	return true;
}

// ct_fireworks: each rocket waits 3..36 ticks, then bursts for 1..7 ticks.
void controlFireworks(Emitter& e, Control& c) {
	if (c.d < 1) {
		if (--c.c < 1) {
			c.d = int(e.rnd() % 7u) + 1;
			c.v.x = Deg * float(e.rnd()) * 8.381903e-08f;
			c.v.y = Deg * float(e.rnd()) * 2.3283064e-09f;
			c.v.z = float(e.rnd()) * 1.3969838e-10f + 0.4f;
		}
	} else if (--c.d == 0) {
		c.c = int(e.rnd() % 0x22u) + 3;
	}
}

// sp_casting: three spiral streams for 45 ticks, then a ring burst.
bool spawnCasting(Emitter& e, Particle& p) {
	if (e.cp.empty()) {
		if (!e.hasCarrier) return false;
		e.d0 = 3;
		e.m114 = 0.0f;
		streams(e, 3, 0x2d);
		e.d0 *= 9;
	}
	const int n = int(e.cp.size());
	if (e.c12c <= n) {
		if (e.c12c == n) {
			++e.c12c;
			return false;
		}
		streamHead(e, p);
		p.size = e.s * 0.0015f;
		return true;
	}
	const Control& c0 = e.cp[0];
	if (c0.d < 9) {
		// ring burst at the end
		e.d0 = 0x48;
		const float rad = c0.v3.x;
		const float ang = e.u01() * Tau;
		const int k = std::min(c0.d, 5);
		p.color = White;
		p.frame = 1;
		p.frameTimer = 1;
		p.tag = -1;
		p.life = int(e.rnd() % 4u) + k + 1;
		const float lo = (rad - e.a110 * 20.0f) * 0.5f + rad;
		const float r = e.rr(lo, rad);
		p.pos = {e.wp.x + c0.v.x + std::sin(ang) * r, e.wp.y + c0.v.y + std::cos(ang) * r, e.wp.z + c0.v.z};
		p.size = e.s * 0.1f;
		return true;
	}
	sparkle(e, p, 0.1f, 0.001f);
	p.frame = 1;
	p.life = 7;
	p.size = e.s * 0.1f;
	return true;
}

// up_casting
bool updateCasting(Emitter& e, Particle& p) {
	if (--p.life == 0) {
		if (p.tag >= 0 && p.tag != Fading) {
			p.tag = Fading;
			p.life = 8;
			return true;
		}
		return false;
	}
	if (p.tag == Fading) {
		p.size *= 0.7692308f;
		p.color = alpha(alphaOf(p) - 31);
		return true;
	}
	if (p.tag >= 0) {
		p.frameTimer = 1;
		p.size = p.life < 0x24 && p.life > 0x11 ? p.size - e.m114 : e.m114 + p.size;
		p.pos = vadd(e.wp, e.cp[size_t(p.tag)].v);
		return true;
	}
	return ++p.frame < 16;
}

// ct_casting: out, in, then the ring settles at a110 x 20.
void controlCasting(Emitter& e, Control& c) {
	if (--c.d == 0) {
		e.flags &= ~Emit;
		return;
	}
	if (c.d < 0x1b) {
		if (c.d < 9) {
			const float f = e.a110 * 20.0f;
			c.v3.x = (c.v3.x - f) * 0.5f + f;
		} else {
			c.v3.x -= e.a110;
		}
	} else {
		c.v3.x = e.a110 + c.v3.x;
	}
	if (c.d > 8) {
		c.v3.y += Deg * 10.0f;
		c.v.x = std::sin(c.v3.y) * c.v3.x + c.v6.x;
		c.v.y = std::cos(c.v3.y) * c.v3.x + c.v6.y;
		c.v.z = c.v3.z + c.v.z;
	}
}

// sp_link: a beam of particles along v130 (controls: [6] length, [7] 1 /
// length, 1..3 the beam's direction and two normals).
bool spawnLink(Emitter& e, Particle& p) {
	if (e.cp.empty()) {
		e.cp.assign(4, Control());
		const Vec3 v = e.v130;
		const float len = vlen(v);
		e.cp[0].v6.x = len;
		e.cp[0].v6.y = 1.0f / std::max(len, 0.0001f);
		Vec3 a{v.y, -v.x, 0.0f};
		if (vlen(a) < 1e-10f) a = {v.y - v.z, -v.x, v.x};
		a = vnorm(a);
		const Vec3 b = vnorm({a.y * v.z - a.z * v.y, a.z * v.x - a.x * v.z, a.x * v.y - a.y * v.x});
		const float m = std::max(len, 0.0001f);
		e.cp[1].v6 = {v.x / m, v.y / m, v.z / m};
		e.cp[2].v6 = a;
		e.cp[3].v6 = b;
		e.cp[0].d = 0xff;
	}
	p.color = Rgb;
	const float x = u2(e);
	const float y = u2(e);
	const float z = u2(e);
	p.vel = {x * e.vmin.x, y * e.vmin.y, z * e.vmin.z};
	const float r = std::sqrt(x * x + y * y);
	p.ext.x = std::cos(r * 0.2f);
	p.ext.y = std::sin(r * 0.2f);
	if ((e.rnd() & 3u) != 0 || r >= 0.5f) {
		p.aux.y = e.rr(0.17f, 0.25f);
		p.aux.z = e.rr(0.1f, 0.12f) * e.s;
	} else {
		p.aux.y = e.rr(0.1f, 0.12f);
		p.aux.z = e.rr(0.1f, 0.125f) * e.s;
	}
	p.aux.x = 0.0f;
	p.size = p.aux.z;
	p.frame = int(e.rnd() % uint32_t(e.dc + 1));
	p.pos = e.wp;
	return true;
}

// up_link: travels along the beam with an arc and a spiral.
bool updateLink(Emitter& e, Particle& p) {
	p.frame = (p.frame + 1) % e.dc;
	const float along = p.aux.y + p.aux.x;
	p.aux.x = along;
	const Control& c0 = e.cp[0];
	if (c0.v6.x < along) return false;
	const float t = along * c0.v6.y;
	const float vx = p.vel.x, vy = p.vel.y;
	const float sp = vx * p.ext.y + vy * p.ext.x;
	p.vel.x = p.ext.x * vx - vy * p.ext.y;
	p.vel.y = sp;
	const Vec3 &d = e.cp[1].v6, &a = e.cp[2].v6, &b = e.cp[3].v6;
	const float arc = 0.9f * c0.v6.x * (0.25f - (t - 0.5f) * (t - 0.5f));
	p.pos = {e.wp.x + e.v130.x * t + a.x * p.vel.x + b.x * sp + d.x * p.vel.z,
		e.wp.y + e.v130.y * t + a.y * p.vel.x + b.y * sp + d.y * p.vel.z,
		e.wp.z + e.v130.z * t + a.z * p.vel.x + b.z * sp + d.z * p.vel.z + arc};
	p.size = p.aux.z;
	p.color = alpha(std::min(c0.d, int(std::lround(std::min(t, 1.0f - t) * 4.0f * 255.0f))));
	return true;
}

// ct_link: fades out after emission stops.
void controlLink(Emitter& e, Control& c) {
	if ((e.flags & Emit) == 0) c.d -= 0x10;
	c.d = std::max(0, c.d);
}

// _sphere_base: control 0 [2] the centre height, [6] the radius, [8] the
// motion length; control 1 [0..2] the damped motion, [6], [7] the turn.
void sphereBase(Emitter& e) {
	float centre, radius;
	carrierSize(e, centre, radius);
	const float rad = radius * 1.2f;
	if (e.cp.empty()) {
		e.cp.assign(2, Control());
		e.cp[1].v6.x = std::cos(0.01f);
		e.cp[1].v6.y = std::sin(0.01f);
		e.cp[0].v.z = centre;
		e.cp[0].v6.x = rad;
	}
	Control& c = e.cp[0];
	c.v.z = centre * 0.1f + c.v.z * 0.9f;
	c.v6.x = c.v6.x * 0.9f + rad * 0.1f;
	e.d0 = int(std::lround(e.s * (e.type == 0x201a ? 24.0f : 6.0f)));
	Control& m = e.cp[1];
	m.v = {m.v.x * 0.7f + e.dl.x, m.v.y * 0.7f + e.dl.y, m.v.z * 0.7f + e.dl.z};
	c.v6.z = vlen(m.v);
	if (c.v6.z < 0.01f) c.v6.z = 0.0f;
}

// _sphere_squash: squashes a point of the sphere along the carrier's motion.
Vec3 sphereSquash(const Emitter& e, const Vec3& v) {
	const Control &c = e.cp[0], &m = e.cp[1];
	if (c.v6.z <= 0.01f) return v;
	const Vec3 dir{m.v.x / c.v6.z, m.v.y / c.v6.z, m.v.z / c.v6.z};
	const float dot = vdot(v, dir);
	const float k = std::clamp(-dot / std::max(vlen(v), 0.0001f), 0.0f, 1.0f);
	const float f = dot * k * std::min(c.v6.z, 1.0f);
	return {v.x - dir.x * f, v.y - dir.y * f, v.z - dir.z * f};
}

// _sphere_size
void sphereSize(const Emitter& e, Particle& p) {
	const float rad = e.cp[0].v6.x;
	switch (e.type) {
	case 0x2017: p.size = tab(TSphere, p.life) * p.aux.x * rad * 2.0f; break;
	case 0x201a: p.size = tab(TAntimagic, p.life) * p.aux.x * rad; break;
	case 0x2016: p.size = tab(TSphere, p.life) * p.aux.x * rad; break;
	default: p.size = tab(TSphere, p.life) * p.aux.x * rad * 1.6f; break;
	}
}

void spherePlace(const Emitter& e, Particle& p) {
	const Vec3 q = sphereSquash(e, p.vel);
	p.pos = {e.wp.x + q.x, e.wp.y + q.y, e.wp.z + e.cp[0].v.z + q.z};
	sphereSize(e, p);
}

// sp_sphere
bool spawnSphere(Emitter& e, Particle& p, int idx) {
	if (idx == 0) {
		if (!e.hasCarrier) return false;
		sphereBase(e);
	}
	if (e.cp.empty()) return false;
	const float rad = e.cp[0].v6.x;
	float k;
	if (e.rnd() % 11u == 0) k = e.u01() + (e.type == 0x201a ? 2.5f : e.type == 0x2016 ? 3.5f : 1.5f);
	else k = float(e.rnd()) * 1.3969838e-10f + 0.7f;
	p.aux.x = k;
	const Vec3 v = ball(e);
	p.vel = vmul(v, (rad * 0.65f) / std::max(vlen(v), 0.0001f));
	p.color = White;
	p.frame = int(e.rnd() % 11u);
	p.life = e.ec;
	p.frameTimer = 1;
	spherePlace(e, p);
	return true;
}

// up_sphere: the sphere turns 0.01 rad a tick about z.
bool updateSphere(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	p.frame = (p.frame + 1) % e.dc;
	const float cs = e.cp[1].v6.x, sn = e.cp[1].v6.y, vx = p.vel.x;
	p.vel.x = cs * vx - sn * p.vel.y;
	p.vel.y = vx * sn + cs * p.vel.y;
	spherePlace(e, p);
	return true;
}

// sp_clay: a head per control point on the first tick (frame 0), then
// sparks along the points' last step.
bool spawnClay(Emitter& e, Particle& p, int idx) {
	const int k = e.cp[0].d;
	p.color = alpha(tab(TClayA, k));
	p.life = e.ec;
	p.frame = 1;
	p.frameTimer = e.e4;
	if (k == 0xd && idx < int(e.cp.size())) {
		p.vel = {};
		p.size = 0.2f;
		p.frame = 0;
		p.tag = idx;
		return true;
	}
	const Control& c = e.cp[e.rnd() % uint32_t(e.cp.size())];
	p.life = 5;
	const float t = e.u01();
	p.vel = {c.v.x * t + c.v3.x * (1.0f - t), c.v.y * t + c.v3.y * (1.0f - t), c.v.z * t + c.v3.z * (1.0f - t)};
	p.ext.x = float(e.rnd()) * 4.656613e-11f - 0.1f;
	p.ext.y = float(e.rnd()) * 4.656613e-11f - 0.1f;
	p.ext.z = float(e.rnd()) * 4.656613e-11f - 0.1f;
	p.pos = p.vel;
	p.size = 0.1f;
	p.tag = -1;
	return true;
}

// up_clay: a head follows its point (life kept at 2, so it outlives the
// ring at alpha 0); a spark drifts, shrinks and fades.
bool updateClay(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	if (p.frame == 0 && p.tag >= 0) {
		p.color = alpha(tab(TClayA, e.cp[0].d));
		p.pos = e.cp[size_t(p.tag)].v;
		p.size = 0.2f;
		p.life = 2;
		return true;
	}
	if (--p.frameTimer == 0) {
		if (++p.frame >= e.dc) return false;
		p.frameTimer = e.e4;
	}
	p.ext = vmul(p.ext, 0.9f);
	p.pos = vadd(p.vel, p.ext);
	p.size *= 0.9f;
	p.color = alpha(alphaOf(p) - 0x30);
	return true;
}

// ct_clay: the ring grows (s >= 0) or shrinks (s < 0) and turns, 1 m above the ground.
void controlClay(Emitter& e, Control& c) {
	const int k = --c.d;
	if (k < 0) {
		e.flags &= ~Emit;
		return;
	}
	c.v3 = c.v;
	const float f = e.s >= 0.0f ? tab(TClayIn, 13 - k) : tab(TClayIn, k);
	const float sz = std::fabs(e.s);
	c.v.x = sz * c.v6.x * f + e.wp.x;
	c.v.y = sz * c.v6.y * f + e.wp.y;
	c.v.z = groundAt(e, c.v.x, c.v.y) + 1.0f;
	const float x = c.v6.x;
	c.v6.x = c.v6.y * 0.31225f + c.v6.x * 0.95f;
	c.v6.y = c.v6.y * 0.95f - x * 0.31225f;
	if (c.v3.x == 0.0f && c.v3.y == 0.0f) c.v3 = c.v;
}

// sp_teleport: a column rising (s > 0) or falling in (s <= 0, fading in).
bool spawnTeleport(Emitter& e, Particle& p) {
	p.color = White;
	p.life = e.ec;
	p.frame = 0;
	p.frameTimer = e.e4;
	const float sz = std::fabs(e.s);
	const float f1 = e.u01() + 1.0f;
	const float f = f1 * e.u01() * 0.5f;
	const float a = float(e.rnd()) * 1.4629215e-09f;
	p.pos.x = sz * f * std::sin(a) + e.wp.x;
	p.pos.y = sz * f * std::cos(a) + e.wp.y;
	p.size = 0.0f;
	p.pos.z = (float(e.rnd()) * 4.656613e-11f - 0.4f) * sz + e.wp.z;
	p.ext.x = (2.0f - f) * 0.2f;
	if (e.u01() <= f) p.frame = int(e.rnd() & 3u);
	else p.frame = int(e.rnd() % 12u) + 4;
	if (e.s <= 0.0f) {
		p.color = Rgb;
		p.vel.x = 0.8333333f;
		p.tag = 19;
		p.vel.z = ((1.0f - f) + 3.0f) * sz * 2.25f;
	} else {
		p.vel.x = 1.2f;
		p.tag = 0;
		p.vel.z = ((1.0f - f) + 3.0f) * sz * 0.15f;
	}
	p.pos.z = p.vel.z + p.pos.z;
	return true;
}

// up_teleport: the rise grows by [8] a tick; alpha + [0x15].
bool updateTeleport(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	if (--p.frameTimer == 0) {
		++p.frame;
		if (p.frame == 4) p.frame = 0;
		if (p.frame == 0x10) p.frame = 4;
		p.frameTimer = e.e4;
	}
	p.pos.z -= p.vel.z;
	p.vel.z = p.vel.x * p.vel.z;
	p.pos.z = p.vel.z + p.pos.z;
	p.size = p.life == 1 ? 0.0f : p.ext.x;
	p.color = alpha(std::min(255, alphaOf(p) + p.tag));
	return true;
}

// ct_teleport: emits for 35 ticks.
void controlTeleport(Emitter& e, Control& c) {
	if (++c.d > 0x23) e.flags &= ~Emit;
}

// sp_castel: particles fall in on the caster from a sphere around it
// (control 0: [0xc] alpha, [0xd] fade step, [6] radius, [7] size, [3] growth;
// 1..ec: wandering attractors [6..8] with velocity [9..0xb]).
bool spawnCastEl(Emitter& e, Particle& p) {
	const bool div = e.type == 0x202a;
	if (e.cp.empty()) {
		if (!e.hasCarrier) return false;
		const float h = e.carrierHeight;
		const float rad = (div ? h * 2.0f : h * 3.0f) * 0.8f;
		e.cp.assign(size_t(e.ec + 1), Control());
		Control& c0 = e.cp[0];
		c0.c = 0xff;
		c0.d = 6;
		c0.v6.x = rad;
		c0.v6.y = div ? 0.07f : 0.08f;
		c0.v3.x = div ? 1.05f : 1.07f;
		c0.v.x = 1.0f;
		for (int i = 1; i <= e.ec; ++i) {
			Control& c = e.cp[size_t(i)];
			c.v6 = vmul(ball(e), 10.0f);
			c.v9 = vmul(ball(e), 0.1f);
			c.v.x = 0.0f;
		}
		if (div) {
			// the centre glow
			p.color = Rgb;
			p.frame = 0;
			p.tag = 1;
			p.pos = e.wp;
			p.size = 0.0f;
			return true;
		}
	}
	const Control& c0 = e.cp[0];
	p.color = Rgb;
	p.frame = 14;
	p.life = 13;
	p.tag = 0;
	p.frameTimer = 1;
	Vec3 v;
	for (int i = 0; i < 20; ++i) {
		v.x = u2(e);
		v.y = u2(e);
		v.z = u2(e);
		const float l = vdot(v, v);
		if (l <= 1.0f && l > 0.0f) break;
	}
	const int k = int(e.rnd() % uint32_t(e.e4 * e.ec + 1));
	if (k > 0) v = vadd(v, e.cp[size_t((k - 1) % e.ec + 1)].v6);
	v = vnorm(v);
	p.vel = v;
	const float rad = c0.v6.x * 0.6f;
	p.ext = {rad, rad * (div ? 0.03846154f : 0.07692308f), c0.v3.x};
	p.pos = vadd(e.wp, vmul(v, rad));
	p.size = (float(e.rnd()) * 1.862645e-10f + 0.6f) * c0.v6.y * rad;
	return true;
}

// up_castel
bool updateCastEl(Emitter& e, Particle& p) {
	const Control& c0 = e.cp[0];
	if (c0.c == 0) return false;
	if (p.tag != 0) {
		p.pos = e.wp;
		p.size = (float(e.rnd()) * 6.984918e-11f + 0.85f) * c0.v6.x * 0.3f;
		p.color = alpha(c0.c);
		return true;
	}
	if (--p.life == 0) return false;
	p.color = alpha(std::min(e.type == 0x202a ? tab(TCastDiv, p.life) : tab(TCastA, p.life), c0.c));
	if (e.type == 0x2027 && (p.life & 3) == 0) ++p.frame;
	p.ext.x -= p.ext.y;
	if (--p.frame < 0) p.frame = 0;
	p.pos = vadd(e.wp, vmul(p.vel, p.ext.x));
	p.size *= p.ext.z;
	return true;
}

// ct_castel: the attractor points wander; the control alpha fades at the end.
void controlCastEl(Emitter& e, Control& c) {
	if (c.v.x == 0.0f) {
		c.v6 = vadd(c.v9, c.v6);
		c.v9.x = (c.v9.x * 0.95f + e.u01() * 0.2f - 0.1f) - c.v6.x * 0.0005f;
		c.v9.y = (c.v9.y * 0.95f + e.u01() * 0.2f - 0.1f) - c.v6.y * 0.0005f;
		c.v9.z = (c.v9.z * 0.95f + e.u01() * 0.2f - 0.1f) - c.v6.z * 0.0005f;
	} else if ((e.flags & Emit) == 0 || !e.hasCarrier) {
		if (c.d > 0) --c.d;
		c.c = tab(TCastCtl, c.d);
	}
}

// sp_orbit: an orbiter per control (ec of them), then trails behind them
// (orbiter: [6..8] offset, [9..0xb] previous point, [3], [4] the turn, [5] dir x height).
bool spawnOrbit(Emitter& e, Particle& p) {
	if (int(e.cp.size()) >= e.ec) {
		const uint32_t ci = e.rnd() % uint32_t(e.ec);
		const Control& o = e.cp[ci];
		p.color = White;
		p.frame = 12;
		p.life = 28;
		p.frameTimer = 1;
		p.tag = int(ci);
		const float f = e.u01();
		p.ext.y = 1.03f;
		p.ext.z = (float(e.rnd()) * 8.149073e-11f + 0.85f) * o.v3.z * 0.03f;
		Vec3 v;
		v.x = e.rr(e.vmin.x, e.vmax.x);
		v.y = e.rr(e.vmin.y, e.vmax.y);
		v.z = e.rr(e.vmin.z, e.vmax.z);
		p.pos = vadd(o.v9, v);
		p.vel = {o.v.x * (1.0f - f) + o.v9.x * f + v.x, o.v.y * (1.0f - f) + o.v9.y * f + v.y, o.v.z * (1.0f - f) + o.v9.z * f + v.z};
		p.size = (float(e.rnd()) * 1.862645e-10f + 0.6f) * e.s * 0.2f;
		return true;
	}
	if (!e.hasCarrier) return false;
	float centre, radius;
	carrierSize(e, centre, radius);
	const float rad = radius * 0.5f;
	const float h = e.carrierHeight;
	const int i = int(e.cp.size());
	e.cp.push_back(Control());
	Control& o = e.cp.back();
	const double ang = (i * 3.141592653589793 + i * 3.141592653589793) / e.ec;
	float z = h * 0.4f, turn = 0.3f, dir = 1.0f;
	if (e.type == 0x202c) {
		turn = 0.5f;
		z = h * 1.6f;
		dir = -1.0f;
	} else if (e.type == 0x202e) {
		turn = 0.5f;
	}
	o.c = 0;
	o.d = 1;
	o.v6 = {float(std::cos(ang)) * rad, float(std::sin(ang)) * rad, z};
	o.v = vadd(e.wp, o.v6);
	o.v9 = o.v;
	o.v3 = {std::cos(turn), std::sin(turn), dir * h};
	p.color = White;
	p.frame = 0;
	p.life = 6;
	p.frameTimer = 1;
	p.tag = -1 - i;
	p.pos = o.v;
	p.size = 0.0f;
	return true;
}

// up_orbit: an orbiter fades over 8 ticks once released; a trail rises (or
// falls: 0x202c) and fades over its last 6 ticks.
bool updateOrbit(Emitter& e, Particle& p) {
	if (p.tag < 0) {
		const Control& o = e.cp[size_t(-1 - p.tag)];
		p.pos = o.v;
		p.size = (float(e.rnd()) * 9.313226e-11f + 0.8f) * e.s * 0.4f;
		if ((e.flags & Emit) == 0 || !e.hasCarrier) {
			if (p.life < 0) return false;
			p.color = alpha(tab(TOrbitA, p.life + 1));
			--p.life;
		}
		return true;
	}
	if (--p.life == 0) return false;
	if (p.life < 7) p.color = alpha(tab(TOrbitA, p.life));
	if (++p.frame == 0x10) p.frame = 0xc;
	p.pos = p.vel;
	p.size *= 0.97f;
	p.vel.z += p.ext.z;
	p.ext.z = p.ext.y * p.ext.z;
	return true;
}

// ct_orbit: the orbiters turn around the caster.
void controlOrbit(Emitter& e, Control& c) {
	const float x = c.v6.x;
	c.v9 = c.v;
	c.v6.x = c.v6.y * c.v3.y + c.v6.x * c.v3.x;
	c.v6.y = c.v3.x * c.v6.y - x * c.v3.y;
	c.v = vadd(e.wp, c.v6);
}

// ---- the missiles, blasts, clouds and status emitters (FxTypes 0x2000..0x2052)
const int TExplA[16] = {255, 255, 207, 175, 128, 128, 128, 128, 128, 175, 207, 192, 128, 48, 0, 0};
const float TAcidR[16] = {0.0f, 0.85f, 0.93f, 1.0f, 0.97f, 0.93f, 0.87f, 0.8f, 0.73f, 0.65f, 0.55f, 0.43f, 0.3f, 0.2f, 0.0f, 0.0f};
const float TAcidS[16] = {1.1f, 0.85f, 0.93f, 1.0f, 0.97f, 0.93f, 0.87f, 0.8f, 0.73f, 0.65f, 0.55f, 0.43f, 0.3f, 0.2f, 0.0f, 0.0f};
const int TModIn[16] = {0, 32, 64, 128, 255, 255, 255, 255, 255, 255, 255, 128, 0, 0, 0, 0};
const int TModOut[16] = {0, 128, 255, 255, 255, 255, 255, 255, 192, 128, 64, 32, 0, 0, 0, 0};
const int TBoltA[16] = {0, 80, 176, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
const int TExitA[16] = {0, 80, 176, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 128, 64};
const int TSparkA[8] = {0, 64, 128, 255, 255, 255, 255, 255};
const int TFadeIn[23] = {0, 32, 64, 128, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
constexpr float Pi = 3.1415927f;

Vec3 vsub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 vcross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 lerp3(const Vec3& a, const Vec3& b, float t) { return {a.x * t + b.x * (1.0f - t), a.y * t + b.y * (1.0f - t), a.z * t + b.z * (1.0f - t)}; }
// A velocity across this tick's motion (sd x a + upv x b).
Vec3 across(const Emitter& e, float a, float b) { return {e.sd.x * a + e.upv.x * b, e.sd.y * a + e.upv.y * b, e.sd.z * a + e.upv.z * b}; }
Vec3 unitBall(Emitter& e) { return vnorm(ball(e)); }  // ball(e).normalized()

// FxEmitter.push: a particle linked with its previous state equal to the current.
void push(Emitter& e, Particle p) {
	p.prevPos = p.pos;
	p.prevSize = p.size;
	p.prevFrame = p.frame;
	p.prevColor = p.color;
	e.parts.push_back(p);
}

// The frame timer: the next frame every e4 ticks; false past the last (dc).
bool advanceFrame(const Emitter& e, Particle& p) {
	if (--p.frameTimer == 0) {
		if (++p.frame >= e.dc) return false;
		p.frameTimer = e.e4;
	}
	return true;
}

// frames 0..3 cycle within their row of four
int cycle4(int f) { return ((f + 1) & 3) | (f & ~3); }

// sp_fireball: the head (idx 0) at the emitter, then puffs along this tick's
// path, pushed across it.
bool spawnFireball(Emitter& e, Particle& p, int idx) {
	p.color = White;
	p.life = e.ec;
	p.frame = 0;
	p.frameTimer = e.e4;
	p.pos = e.wp;
	const float h = e.s * 0.5f;
	float t = 0.0f;
	if (idx == 0) {
		p.tag = 1;
		p.size = e.s * 1.2f;
	} else {
		p.size = h;
		p.tag = 0;
		t = e.u01() - 1.0f;  // somewhere along this tick's path
	}
	if (e.moved <= 1e-5f) {
		p.vel = {};
		return true;
	}
	p.pos = vadd(p.pos, vmul(e.dl, t));
	const float a = e.rr(e.vmin.x - h, e.vmax.x + h);
	const float b = e.rr(e.vmin.y - h, e.vmax.y + h);
	p.vel = across(e, a, b);
	if (p.tag == 0) p.pos = vadd(p.pos, p.vel);
	return true;
}

// up_fireball: shrinks by m114, drifts out, slowing; the head halves once.
bool updateFireball(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	if (!advanceFrame(e, p)) return false;
	p.size = e.m114 * p.size;
	if (p.tag == 0) {
		p.pos = vsub(p.pos, p.vel);
	} else {
		p.tag = 0;
		p.size *= 0.5f;
	}
	p.vel = vmul(p.vel, 0.95f);
	p.pos = vadd(p.pos, p.vel);
	return true;
}

// FxTypes.create 0x2002: 15 debris points thrown up and out ([3..5] the
// velocity, [6] growth with step [7] x [8] a tick, [9] frame 8 when 0, [0xa] size x 2 when 1).
void blastDebris(Emitter& e) {
	for (Control& c : e.cp) {
		Vec3 d;
		float l = 1.0f;
		for (int i = 0; i < 10; ++i) {
			d.x = u2(e);
			d.y = e.rr(-1.0f, 1.0f);
			d.z = e.rr(-1.0f, 1.0f) + 0.7f;
			l = vdot(d, d);
			if (l < 1.0f) break;
		}
		d = vmul(d, 1.0f / std::max(std::sqrt(l), 0.0001f));
		const float k = float(e.rnd()) * 9.313226e-11f + 0.8f;
		c.v3 = {d.x * k * 0.8f, d.y * k * 0.8f, d.z * k * 0.8f};
		c.c = 0;
		c.v6 = {0.0f, 0.4f, 0.7f};
		c.v9.x = float(e.rnd() % 6u);
		c.v9.y = float(e.rnd() & 1u);
	}
}

// sp_blast: the flash first, then puffs on the debris (k >= 0) or in the
// ball of radius s x control 0 [6] (fire inside, smoke frame 8 at the rim).
bool spawnBlast(Emitter& e, Particle& p) {
	const int k = int(e.rnd() % 0x1du) - 0xe;
	p.color = White;
	if (e.parts.empty() && e.cp[0].c == 1) {
		p.tag = -1;
		p.pos = e.wp;
		p.frame = 15;
		p.size = 0.0f;
		return true;
	}
	if (k >= 0) {
		const Control& c = e.cp[size_t(k)];
		p.frame = int(e.rnd() % 3u);
		if (c.v9.x == 0.0f) p.frame = 8;
		const float f = e.u01();
		p.pos = {e.wp.x + c.v.x, e.wp.y + c.v.y, e.wp.z + c.v.z - f * c.v3.z * e.s};
		p.size = (c.v6.x * 0.14285715f + 0.3f) * (0.3f - f * 0.15f) * (float(e.rnd()) * 1.8626451e-10f + 0.7f);
		p.size = p.size * (c.v9.y + 1.0f) * e.s;
		p.vel.x = e.rr(e.vmin.x, e.vmax.x);
		p.vel.y = e.rr(e.vmin.y, e.vmax.y);
		p.vel.z = e.rr(e.vmin.z, e.vmax.z);
		p.tag = -2;
		p.ext.x = p.size;
		p.ext.y = float(p.frame);
		p.ext.z = float(e.rnd()) * 8.149072e-11f + 0.35f;
		return true;
	}
	p.life = 0;
	const Vec3 v = ball(e);
	const float q = 1.0f - vdot(v, v);
	const Control& c0 = e.cp[0];
	p.pos = vadd(e.wp, vmul(vmul(v, e.s), c0.v6.x != 0.0f ? c0.v6.x : 1.0f));
	p.size = 0.0f;
	const float lim = float(c0.c / 7) + 0.2f;
	p.tag = -2;
	p.frame = q < lim ? 8 : int(e.rnd() % 3u);
	p.ext.x = e.s * (float(e.rnd()) * 9.313226e-11f + 0.8f) * 0.6f;
	p.ext.y = float(p.frame);
	if (q < lim) p.ext.z = float(e.rnd()) * 8.149072e-11f + 0.35f;
	else p.ext.z = (q * 0.35f) / lim + float(e.rnd()) * 8.149072e-11f * 0.5f + 0.175f;
	return true;
}

// up_blast: a puff grows and runs its frames at [0xd] (x 1.02) up to 14,
// slowing by control 0 [8] - 0.03; the flash blinks until the third tick.
bool updateBlast(Emitter& e, Particle& p) {
	if (p.tag == -2 && p.frame < 0xe) {
		++p.life;
		p.pos = vadd(p.pos, p.vel);
		const float sz = p.ext.x;
		p.size = p.frame < 8 ? sz * 1.01f : sz * 1.03f;
		p.ext.y += p.ext.z;
		p.ext.z *= 1.02f;
		p.frame = int(std::lround(p.ext.y));
		p.ext.x = p.size;
		p.vel = vmul(p.vel, e.cp[0].v6.z - 0.03f);
		p.color = alpha(tab(TExplA, p.frame));
		return true;
	}
	if (p.tag == -1) {
		p.size = p.size == 0.0f ? e.s * 2.3f : 0.0f;
		return e.cp[0].c < 3;
	}
	return false;
}

// ct_blast: the debris points fly out and fall; emission ends after 6 ticks.
void controlBlast(Emitter& e, Control& c) {
	++c.c;
	c.v6.x += c.v6.y;
	c.v6.y = c.v6.z * c.v6.y;
	if (c.c > 6) e.flags &= ~Emit;
	c.v = vadd(c.v, vmul(c.v3, e.s));
	c.v3.x *= 0.75f;
	c.v3.y *= 0.75f;
	c.v3.z = c.v3.z * 0.75f - 0.03f;
}

// sp_fog: the whole cloud at once on the first successful spawn, a 1 m grid
// (jittered 0.25) inside radius s on the ground; the spawn itself adds none.
bool spawnFog(Emitter& e) {
	if (!e.parts.empty()) return false;
	const float r = e.s;
	const int n = int(r);
	for (int iy = -n; iy <= n; ++iy)
		for (int ix = -n; ix <= n; ++ix) {
			const float x = e.u01() * 0.5f - 0.25f + float(ix);
			const float y = e.u01() * 0.5f - 0.25f + float(iy);
			if (x * x + y * y >= r * r) continue;
			Particle q;
			q.pos.x = x + e.ofs.x;
			q.pos.y = y + e.ofs.y;
			q.size = float(e.rnd()) * 1.1641532e-10f + 1.0f - 0.25f;
			q.pos.z = groundAt(e, q.pos.x, q.pos.y) + q.size;
			q.color = e.type == 0x2008 ? White : alpha(std::min(255, int(std::lround(e.k118 * 160.0f))));
			q.life = e.ec;
			q.frame = int(e.rnd() % uint32_t(e.dc));
			q.frameTimer = e.e4;
			push(e, q);
		}
	return false;
}

// up_fog: the frames loop; once stopped the cloud fades by k118 x 4.5 a tick.
bool updateFog(Emitter& e, Particle& p) {
	if (--p.frameTimer == 0) {
		if (++p.frame >= e.dc) p.frame = 0;
		p.frameTimer = e.e4;
	}
	if ((e.flags & Emit) == 0) {
		const int a = alphaOf(p);
		if (a < 10) return false;
		const int k = std::max(1, int(std::lround(e.k118 * 4.5f)));
		p.color = alpha(a - k, e.type == 0x2008 ? 0xffaf7fu : Rgb);
	}
	return true;
}

// sp_tornado: at height share h on a ring round the funnel axis (controls
// lerped at h x 5); dust (frames 0..11, two in three) or small bits (12..15).
// [0xb] h, [0xc] fade, [8] angle, [9] radius, [0xe] spin, [0xf] radius factor, [0x10] rise.
bool spawnTornado(Emitter& e, Particle& p) {
	const float h = e.u01();
	p.tag = int(e.rnd() % 3u);
	p.color = uint32_t(e.e4);
	const Control& c0 = e.cp[0];
	p.pos = {e.wp.x, e.wp.y, e.wp.z + c0.v.z};
	p.life = int(e.rnd() % 9u) + 100;
	const int i = std::min(int(std::lround(h * 5.0f)), int(e.cp.size()) - 2);
	const float f = std::min(h * 5.0f - float(i), 1.0f);
	const Control &a = e.cp[size_t(i)], &b = e.cp[size_t(i + 1)];
	p.ext.y = 0.1f;
	p.ext.x = h;
	const float ang = float(e.rnd()) * Tau * 2.3283064e-10f - Pi;
	const float q = 1.0f - h;
	const float r = 2.0f * (q * q * q * q + 0.2f) * (float(e.rnd()) * 2.7939677e-10f + 0.8f);
	p.vel.x = ang;
	p.vel.y = r;
	p.aux.x = (1.1f - q * q) * ((Pi * 0.07f - Pi * 0.06f) * float(e.rnd()) * 2.3283064e-10f + Pi * 0.06f) * 1.5f;
	p.aux.z = 0.0f;
	p.aux.y = c0.v9.z;
	p.pos.x = std::sin(ang) * r + p.pos.x + ((1.0f - f) * a.v.x + f * b.v.x);
	p.pos.y = std::cos(ang) * r + (f * b.v.y + (1.0f - f) * a.v.y) + p.pos.y;
	p.pos.z = h * c0.v9.x + p.pos.z;
	if (p.tag != 0) {
		p.size = (r + 0.3f) * e.s;
		p.frame = int(e.rnd() % 12u);
	} else {
		p.frame = int(e.rnd() & 3u) + 12;
		p.size = e.s * 0.15f;
	}
	return true;
}

// up_tornado: rises faster and faster, spins up (x 1.01) and narrows (radius
// x control 0 [0xb]); alpha sqrt(1 - h) x fade (+0.1 a tick to 1) x 255.
bool updateTornado(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	p.ext.x += p.aux.z;
	p.aux.z += 0.0001f;
	if (p.ext.x > 1.0f) return false;
	const float h = p.ext.x;
	const int i = std::min(int(h * 5.0f), int(e.cp.size()) - 2);
	const float f = std::min(h * 5.0f - float(i), 1.0f);
	const Control &a = e.cp[size_t(i)], &b = e.cp[size_t(i + 1)], &c0 = e.cp[0];
	p.vel.x += p.aux.x;
	p.aux.x *= 1.01f;
	const float r = p.aux.y * p.vel.y;
	p.vel.y = r;
	p.pos.x = std::sin(p.vel.x) * r + e.wp.x + ((1.0f - f) * a.v.x + f * b.v.x);
	p.pos.y = std::cos(p.vel.x) * r + e.wp.y + f * b.v.y + (1.0f - f) * a.v.y;
	p.pos.z = c0.v9.x * h + (c0.v.z + e.wp.z);
	if (p.life < 9) p.ext.y = 0.1f < p.ext.y ? p.ext.y : 0.1f;
	else p.ext.y = std::min(p.ext.y + 0.1f, 1.0f);
	p.color = (p.color & Rgb) | (uint32_t(std::lround(std::sqrt(1.0f - h) * p.ext.y * 255.0f)) << 24);
	if (p.tag != 0) {
		p.size = (r + 0.3f) * e.s;
		p.frame = (p.frame + 1) % 12;
	} else {
		p.frame = ((p.frame + 1) & 3) + 12;
	}
	return true;
}

// ct_tornado (control 0 only): its z 1 m over the ground below the emitter;
// with a lean the funnel bends against the motion, without one the controls
// lie on a quarter cosine and a released funnel stops emitting.
void controlTornado(Emitter& e, Control& c) {
	if (&c != &e.cp[0]) return;
	const int n = int(e.cp.size());
	const float g = groundAt(e, e.wp.x, e.wp.y);
	if (c.v9.y == 0.0f) {
		const Vec3 d = vsub(c.v, e.dl);
		for (int i = 0; i < n; ++i) {
			const float k = std::cos(float(i) / float(n - 1) * Pi * 0.5f);
			e.cp[size_t(i)].v = {d.x * 0.95f * k, d.y * 0.95f * k, k * 0.0f};
		}
		e.cp[0].v.z = g - e.wp.z + 1.0f;
	} else {
		c.v.z = g - e.wp.z + 1.0f;
		Vec3 v = vmul(vadd(vmul(e.dl, 20.0f), c.v), -1.0f);
		const float l = vlen(v);
		if (l != 0.0f) v = {v.x / l, v.y / l, v.z / l};
		v = vmul(v, std::min(l * 0.5f, 0.01f));
		const Vec3 base = c.v;
		const float lean = c.v9.y;
		for (int i = 0; i < n; ++i) {
			const float t = float(i) / float(n - 1);
			const float w = ((1.0f - t) * lean + std::cos(t * Pi) + 1.0f) * 0.4f;
			e.cp[size_t(i)].v = vmul(vadd(v, base), w);
		}
	}
	if (!e.hasCarrier && e.cp[0].v9.y == 0.0f && !e.parts.empty()) e.flags &= ~5u;
}

// sp_nuke: k = control 0's tick; drops thrown up (fewer, higher and fainter
// late: alpha 4^k) from a 0.2 s disc, living 41 - k ticks.
bool spawnNuke(Emitter& e, Particle& p) {
	const int k = e.cp[0].d;
	const float r = e.u01() * e.s * 0.2f;
	const float a = e.u01() * Tau;
	p.aux.x = std::sin(a);
	p.aux.y = std::cos(a);
	p.pos.x = r * std::sin(a) + e.wp.x;
	p.pos.y = r * std::cos(a) + e.wp.y;
	p.pos.z = e.u01() * (e.s + e.s) + e.wp.z;
	p.size = e.s * 0.2f;
	p.aux.z = float(11 - k) * e.s * 0.1f;
	p.life = 41 - k;
	p.frame = k / 3;
	p.tag = 0;
	p.color = alpha(int(std::min(255.0, std::pow(4.0, k))));
	return true;
}

// up_nuke: rises and falls; below s / 2 it splashes outward, growing and fading.
bool updateNuke(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	if (p.tag == 0) {
		p.aux.z = p.aux.z * 0.85f - 0.055f;
		p.pos.z = p.aux.z + p.pos.z;
		if (p.aux.z < 0.0f && p.pos.z < e.s * 0.5f + e.wp.z) {
			p.tag = 1;
			p.aux.x = std::fabs(p.aux.z) * p.aux.x;
			p.aux.y = std::fabs(p.aux.z) * p.aux.y;
		}
		return true;
	}
	if (p.frame < 0xe) {
		++p.frame;
		p.pos.x += p.aux.x;
		p.pos.y += p.aux.y;
		p.aux.x *= 0.85f;
		p.aux.y *= 0.85f;
		p.size *= 1.13f;
		p.color = alpha(std::max(0, alphaOf(p) - 0x10));
		return true;
	}
	return false;
}

// ct_nuke: the attempts halve each tick down to 8; emission ends at tick 13.
void controlNuke(Emitter& e, Control& c) {
	++c.d;
	if (e.d0 > 8) e.d0 /= 2;
	if (c.d == 0xd) e.flags &= ~Emit;
}

// sp_mushroom: the first spawn makes the control ([0] radius, [2] rise, [6..8]
// the centre); a puff starts 0.8..1 radius out along a random upward
// direction, moving 0.06 s along it.
bool spawnMushroom(Emitter& e, Particle& p) {
	Control& c = e.cp[0];
	if (c.c < 0) {
		c.c = 0;
		c.d = 0;
		c.v.x = 0.0f;
		c.v.z = 0.0f;
		c.v6 = e.wp;
	}
	const float r = (float(e.rnd()) * 9.313226e-11f + 0.8f) * c.v.x;
	float x = u2(e);
	float y = u2(e);
	float z = float(e.rnd()) * 2.0954757e-10f + 0.1f;
	const float inv = 1.0f / std::sqrt(x * x + y * y + z * z);
	x *= inv;
	y *= inv;
	z = z * inv + 0.12f;
	const int k = c.d;
	p.pos = {x * r + e.wp.x, y * r + e.wp.y, z * r + e.wp.z + c.v.z};
	p.aux = {x * e.s * 0.06f, y * e.s * 0.06f, z * e.s * 0.06f};
	p.size = (float(k) * 0.008f + 0.1f) * e.s;
	p.life = int(e.rnd() & 3u) + 0x10;
	p.frameTimer = 2;
	p.frame = std::max(0, k / 10 + int(e.rnd() % 3u) - 1);
	p.color = alpha(0x40);
	return true;
}

// up_mushroom: frames to 14 (x 1.1 below 8); alpha +0x40 a tick, + 0xc0 as a
// wrapping byte in the last four (so the last tick is opaque again);
// velocity x 0.7; below the rise pulled 0.02 s toward the axis.
bool updateMushroom(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	if (p.frame < 0xe) {
		if (--p.frameTimer == 0) {
			p.frameTimer = 1;
			++p.frame;
		}
		if (p.frame < 8) p.size *= 1.1f;
	}
	int a = alphaOf(p);
	a = p.life < 5 ? (a + 0xc0) & 0xff : std::min(a + 0x40, 0xff);
	p.color = alpha(a);
	p.pos = vadd(p.pos, p.aux);
	p.aux = vmul(p.aux, 0.7f);
	const Control& c = e.cp[0];
	const float dx = p.pos.x - c.v6.x, dy = p.pos.y - c.v6.y;
	const float d = std::sqrt(dx * dx + dy * dy);
	if (p.pos.z - c.v6.z < c.v.z && d > 0.0f) {
		p.aux.x -= dx * e.s * 0.02f / d;
		p.aux.y -= dy * e.s * 0.02f / d;
	}
	return true;
}

// ct_mushroom: 0x200e shakes the camera on its first control tick; radius
// ln(k + 2) x 0.2 s, rising 0.12 s a tick; emission ends after 30 ticks.
void controlMushroom(Emitter& e, Control& c) {
	if (c.c < 0) return;
	const int k = c.d;
	if (e.type == 0x200e && k == 0) e.shakes.push_back({e.wp.x, e.wp.y, 5.0f, e.s, 0.25f});
	c.d = k + 1;
	c.v.x = std::log(float(k + 2)) * e.s * 0.2f;
	c.v.z += e.s * 0.12f;
	if (k + 1 == 30) e.flags &= ~Emit;
}

// sp_arrow: the head (tag 2, once) rides ahead of the missile; trail puffs
// along this tick's path, three in ten still (tag 1), the rest pushed across.
bool spawnArrow(Emitter& e, Particle& p, int idx) {
	p.color = White;
	p.life = e.ec;
	p.frameTimer = e.e4;
	p.pos = e.wp;
	p.size = 1.0f;
	float t = 0.0f;
	if (idx == 0 && e.c12c == 0) {
		e.c12c = 1;
		p.tag = 2;
		p.frame = 0;
		p.size = e.s * 0.4f;
	} else {
		p.size = e.s * 0.2f;
		t = e.u01() - 1.0f;
		p.tag = e.rnd() % 100u > 0x46u ? 1 : 0;
		p.frame = int(e.rnd() & 1u) + 2;
	}
	if (e.moved <= 1e-5f) {
		p.vel = {};
		return true;
	}
	p.pos = vadd(p.pos, vmul(e.dl, t));
	const float a = e.rr(e.vmin.x, e.vmax.x);
	const float b = e.rr(e.vmin.y, e.vmax.y);
	p.vel = across(e, a, b);
	if (p.tag == 0) p.pos = vadd(p.pos, p.vel);
	return true;
}

// up_arrow: the head one step ahead (until stopped); a puff grows x 1.4 to
// frame 6 (then x m114), drifting out faster (x 1.1) or, still, not at all.
bool updateArrow(Emitter& e, Particle& p) {
	if (p.tag == 2) {
		p.pos = vadd(e.dl, e.wp);
		p.frame = int(e.rnd() % 3u);
		return (e.flags & Emit) != 0;
	}
	if (--p.life == 0) return false;
	if (!advanceFrame(e, p)) return false;
	if (p.tag == 0) {
		p.size = p.frame < 6 ? p.size * 1.4f : e.m114 * p.size;
		p.pos = vsub(p.pos, p.vel);
		p.vel = vmul(p.vel, 1.1f);
		p.pos = vadd(p.pos, p.vel);
		return true;
	}
	if (p.frame < 6) p.size *= 1.4f;
	p.vel = vmul(p.vel, 0.95f);
	return true;
}

// The acid ray puff at its age: [0xe..0x10] its point on the path, out along
// vel by T_ACID_R x s, size T_ACID_S x s.
void acidPlace(const Emitter& e, Particle& p) {
	const int age = e.ec - p.life;
	p.pos = vadd(p.aux, vmul(vmul(p.vel, e.s), tab(TAcidR, age)));
	p.size = tab(TAcidS, age) * e.s;
}

// sp_acidray: a puff on this tick's path with a direction across it.
bool spawnAcidRay(Emitter& e, Particle& p) {
	p.color = White;
	p.life = e.ec;
	p.frameTimer = e.e4;
	p.pos = e.wp;
	p.size = 1.0f;
	const float t = e.u01() - 1.0f;
	p.tag = 0;
	p.frame = int(e.rnd() & 1u);
	if (e.moved <= 1e-5f) {
		p.vel = {};
	} else {
		p.pos = vadd(p.pos, vmul(e.dl, t));
		const float a = u2(e);
		const float b = u2(e);
		p.vel = across(e, a, b);
	}
	p.aux = p.pos;
	acidPlace(e, p);
	return true;
}

// up_acidray
bool updateAcidRay(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	acidPlace(e, p);
	return advanceFrame(e, p);
}

// sp_stench: the first spawn sizes the cloud from the carrier (control 0:
// [2] centre, [6] radius 0.3 r, [8] height 2 r; d0 round(s x 5)); wisps on a
// disc turning [0xe], [0xf] by 0.3 rad at the rim, rising [0x10].
bool spawnStench(Emitter& e, Particle& p) {
	if (e.cp.empty()) {
		if (!e.hasCarrier) return false;
		float centre, radius;
		carrierSize(e, centre, radius);
		e.cp.assign(1, Control());
		e.cp[0].v.z = centre;
		e.cp[0].v6.x = radius * 0.3f;
		e.cp[0].v6.z = radius + radius;
		e.d0 = std::max(1, int(std::lround(e.s * 5.0f)));
	}
	const Control& c = e.cp[0];
	const float rad = c.v6.x, h = c.v6.z;
	const float r = e.u01() * rad;
	const float a = e.u01() * Tau;
	const float turn = (r * 0.3f) / std::max(rad, 0.0001f);
	p.color = White;
	p.frame = 0;
	p.life = e.ec;
	p.frameTimer = e.e4;
	p.vel = {std::sin(a) * r, std::cos(a) * r, 0.0f};
	p.aux.x = std::sin(turn);
	p.aux.y = std::cos(turn);
	p.aux.z = e.rr(h * 0.02f, h * 0.03f);
	p.pos = vadd(vadd(e.wp, c.v), p.vel);
	p.size = rad * 0.7f * e.s;
	return true;
}

// up_stench: wisps turn around z and rise faster and faster (x 1.02), fading
// over the last 8 ticks.
bool updateStench(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	if (!advanceFrame(e, p)) return false;
	p.pos = vsub(p.pos, p.vel);
	const float vx = p.vel.x;
	p.vel.x = p.aux.y * vx - p.vel.y * p.aux.x;
	p.vel.y = p.vel.y * p.aux.y + vx * p.aux.x;
	p.vel.z = p.aux.z + p.vel.z;
	p.aux.z *= 1.02f;
	p.pos = vadd(p.pos, p.vel);
	p.size *= 1.01f;
	if (p.life < 8) p.color = alpha(alphaOf(p) - 32);
	return true;
}

// sp_modifier: the first spawn places |s| points 2 r out around the carrier
// (across viewDir for 0x201f..0x2022, anywhere for 0x2023..0x2026, else
// around z; 0x201c / 0x201d higher, 0x201e lower; vmin.x the height; s < 0 at
// 1/23 of it); on that tick a head per point (frame type - 0x201b), then
// sparks along the points' last step.
bool spawnModifier(Emitter& e, Particle& p, int idx) {
	p.color = White;
	p.life = e.ec;
	p.frameTimer = e.e4;
	if (e.cp.empty()) {
		if (!e.hasCarrier) return false;
		const int n = std::max(1, int(std::fabs(e.s)));
		e.cp.assign(size_t(n), Control());
		float centre, radius;
		carrierSize(e, centre, radius);
		const float rad = radius + radius;
		float zoff = radius;
		Vec3 axis{0.0f, 0.0f, 1.0f};
		switch (e.type) {
		case 0x201c: case 0x201d: zoff += rad * 0.4f; break;
		case 0x201e: zoff -= rad * 0.4f; break;
		case 0x201f: case 0x2020: case 0x2021: case 0x2022: axis = e.viewDir; break;
		case 0x2023: case 0x2024: case 0x2025: case 0x2026: axis = {}; break;
		default: break;
		}
		e.vmin.x = zoff;
		for (Control& c : e.cp) {
			c.d = 0;
			Vec3 v;
			for (int i = 0; i < 20; ++i) {
				v.x = u2(e);
				v.y = u2(e);
				v.z = u2(e);
				v = vsub(v, vmul(axis, vdot(axis, v)));
				if (vdot(v, v) > 0.0f) break;
			}
			float k = rad / std::max(vlen(v), 0.0001f);
			if (e.s < 0.0f) k *= 0.04347826f;
			v = vmul(v, k);
			c.v6 = v;
			c.v = {v.x + e.wp.x, v.y + e.wp.y, v.z + e.wp.z + zoff};
		}
	}
	if (e.cp[0].d == 0 && idx < int(e.cp.size())) {
		p.frame = e.type - 0x201b;
		p.tag = idx;
		p.pos = e.cp[size_t(idx)].v;
		p.size = e.s >= 0.0f ? 0.125f : 0.2f;
		return true;
	}
	// (on the first tick the previous point [3..5] is still 0, as in the remake)
	const Control& c = e.cp[e.rnd() % uint32_t(e.cp.size())];
	p.vel = lerp3(c.v, c.v3, e.u01());
	p.ext.x = float(e.rnd()) * 1.8626451e-11f - 0.04f;
	p.ext.y = float(e.rnd()) * 1.8626451e-11f - 0.04f;
	p.ext.z = float(e.rnd()) * 1.8626451e-11f - 0.04f;
	p.pos = p.vel;
	p.size = 0.06f;
	p.frame = 12 + int(e.rnd() & 3u);
	p.tag = -1;
	return true;
}

// up_modifier: a head follows its point, growing (x 1.07, T_MOD_IN) or
// shrinking (x 0.935, T_MOD_OUT); a spark drifts, shrinks and fades 0x30 a tick.
bool updateModifier(Emitter& e, Particle& p) {
	if (--p.life == 0) return false;
	if (p.frame < 0xc && p.tag >= 0) {
		const Control& c = e.cp[size_t(p.tag)];
		p.pos = c.v;
		if (e.s < 0.0f) {
			p.size *= 0.9345794f;
			p.color = alpha(tab(TModOut, c.d));
		} else {
			p.size *= 1.07f;
			p.color = alpha(tab(TModIn, c.d));
		}
		return true;
	}
	if (--p.frameTimer == 0) {
		if (++p.frame >= e.dc) p.frame = 12;
		p.frameTimer = e.e4;
	}
	p.ext = vmul(p.ext, 0.9f);
	p.pos = vadd(p.ext, p.vel);
	p.size *= 0.9f;
	p.color = alpha(alphaOf(p) - 0x30);
	return true;
}

// ct_modifier: the points converge (s >= 0, x 0.714) or spread (x 1.4) for
// 10 ticks, then emission ends.
void controlModifier(Emitter& e, Control& c) {
	if (++c.d > 10) {
		e.flags &= ~Emit;
		return;
	}
	c.v3 = c.v;
	c.v = {e.wp.x + c.v6.x, e.wp.y + c.v6.y, e.wp.z + c.v6.z + e.vmin.x};
	c.v6 = vmul(c.v6, e.s >= 0.0f ? 0.71428573f : 1.4f);
}

// sp_lblast: the first spawn drops the 10 bolt points on the ground within
// 0.3 s ([3..5] velocity out and up, [6..8] the previous point, [9] made);
// then each point and its glow (control 0 [0xc] counts them), ground sparks
// round the centre (200 live at most, first 5 ticks), sparks on the bolts.
bool spawnLightningBlast(Emitter& e, Particle& p) {
	if (e.cp[0].v9.x == 0.0f) {
		for (Control& c : e.cp) {
			const float r = e.rr(0.0f, 1.0f);
			const float a = e.rr(0.0f, 6.2831855f);
			const Vec3 v{std::sin(a) * r * e.s, std::cos(a) * r * e.s, 0.0f};
			Vec3 q = vadd(e.wp, vmul(v, 0.3f));
			q.z = groundAt(e, q.x, q.y);
			const float l = std::sqrt(v.x * v.x + v.y * v.y + 0.25f);
			c.v = q;
			c.v3 = {v.x / l * 0.5f, v.y / l * 0.5f, 0.5f / l * 0.5f};
			c.v6 = q;
			c.v9.x = 1.0f;
			c.c = 0;
			c.d = 0;
		}
	}
	const int n = int(e.cp.size());
	Control& c0 = e.cp[0];
	p.color = White;
	if (c0.c < n * 2) {
		const int i = c0.c / 2;
		p.frame = 0;
		p.life = 10;
		p.frameTimer = c0.c & 1;  // 1: the glow
		p.tag = i + 1;
		p.pos = e.cp[size_t(i)].v;
		++c0.c;
		if (p.frameTimer != 0) {
			p.ext.x = (float(e.rnd()) * 2.0954757e-10f + 0.5f) * e.s * 0.2f;
			p.frame = int(e.rnd() & 3u) + 0xc;
		} else {
			p.ext.x = e.s * 0.4f;
		}
		p.size = p.ext.x;
		return true;
	}
	p.tag = 0;
	if (e.parts.size() < 200 && c0.d < 5) {
		p.color = alpha(0x3f);
		p.frame = 8;
		const float f = 1.0f - e.u01() * e.u01();
		const float a = float(e.rnd()) * 1.4621765e-09f;
		p.aux = {std::cos(a) * f * (e.s * 0.3f), std::sin(a) * f * (e.s * 0.3f), 0.0f};
		p.pos = {c0.v.x + p.aux.x, c0.v.y + p.aux.y, (1.0f - f) * e.s * 0.1f + c0.v.z};
		p.size = 0.0f;
		p.frameTimer = 0;
		p.life = int(std::lround(9.0f - f * 3.0f));
		p.ext.x = (2.0f - f) * (float(e.rnd()) * 9.313226e-12f + 0.1f) * e.s;
		return true;
	}
	const Control& c = e.cp[e.rnd() % uint32_t(n)];
	p.frame = 1;
	p.life = 6;
	p.frameTimer = 1;
	p.ext.x = float(e.rnd()) * 2.3283064e-12f * 3.0f + 0.06f;
	p.pos = c.v;
	p.size = 0.0f;
	p.vel = lerp3(c.v, c.v6, e.u01());
	return true;
}

// up_lblast: sparks fade by T_BOLT_A / 4 and shrink x 0.9 (ground sparks
// slide out, x 0.6); a bolt point follows its control, its glow blinking.
bool updateLightningBlast(Emitter& e, Particle& p) {
	if (--p.life < 0) return false;
	if (p.tag == 0) {
		p.color = ((uint32_t(tab(TBoltA, p.life)) << 22) & 0xff000000u) | Rgb;
		if (p.frameTimer != 0) {
			++p.frame;
			p.pos = p.vel;
		} else {
			p.frame = cycle4(p.frame);
			p.pos = vadd(p.pos, p.aux);
			p.aux = vmul(p.aux, 0.6f);
		}
		p.size = p.ext.x;
		p.ext.x *= 0.9f;
		return true;
	}
	const Control& c = e.cp[size_t(p.tag - 1)];
	p.pos = c.v;
	if (p.frameTimer == 0) {
		p.size = p.ext.x;
		return true;
	}
	if (p.size == 0.0f) {
		e.d0 = 0x32;
		p.size = p.ext.x;
	} else {
		p.size = 0.0f;
	}
	return true;
}

// ct_lblast: the bolt points fall (gravity 0.075) for 10 ticks; 50 attempts a tick.
void controlLightningBlast(Emitter& e, Control& c) {
	e.d0 = 0x32;
	c.v6 = c.v;
	++c.d;
	c.v = vadd(c.v, c.v3);
	c.v3.z -= 0.075f;
	if (c.d > 9) e.flags &= ~Emit;
}

constexpr uint32_t ExitSeatBlocked = 0x00ffb040u;
// sp_exit: stars in the exit rectangle (half extents k118 x k11c, turned by
// k120 / k124) on the ground, white (open) or red (v130.x != 0, closed).
// GH-314: v130.x 2 is an exit open to the party that this seat cannot lead it out of (a co-op guest in the campaign):
// amber, so it is not taken for the story's red.
bool spawnExit(Emitter& e, Particle& p) {
	e.d0 = std::min(40, int(std::lround(e.k118 * e.k11c)));
	p.color = e.v130.x == 0.0f ? White : e.v130.x == 2.0f ? ExitSeatBlocked : 0x00ff6060u;
	p.life = 15;
	p.frame = int(e.rnd() & 15u);
	p.frameTimer = 1;
	p.tag = 0;
	const float x = u2(e);
	const float y = u2(e);
	const float px = (x * e.k118 * e.k120 + e.wp.x) - y * e.k124 * e.k11c;
	const float py = y * e.k120 * e.k11c + e.k124 * e.k118 * x + e.wp.y;
	p.pos = {px, py, groundAt(e, px, py) + 0.1f};
	p.size = 0.0f;
	p.ext.x = (float(e.rnd()) * 1.3969838e-10f + 0.7f) * ((1.9f - x * x) - y * y) * 0.05f;
	return true;
}

// up_exit: a star rises 0.05 a tick, alpha T_EXIT_A, 16 ticks.
bool updateExit(Emitter&, Particle& p) {
	p.color = alpha(tab(TExitA, p.life), p.color & Rgb);
	if (--p.life < 0) return false;
	p.pos.z += 0.05f;
	p.frame = cycle4(p.frame);
	p.size = p.ext.x;
	return true;
}

// sp_wisp: a star at its birth place in the ball of 0.8 x the carrier's
// radius round the figure centre, 20 ticks (5 while the wisp runs, four a
// tick); a dead or lost carrier stops the stars and lets go.
bool spawnWisp(Emitter& e, Particle& p) {
	p.color = Rgb;
	p.frame = 3;
	const float radius = (e.hasCarrier ? e.carrierRadius : 0.1f) * 0.8f;
	Vec3 v;
	for (int i = 0; i < 10; ++i) {
		v.x = float(e.rnd()) * 4.656613e-10f - 1.0f;
		v.y = float(e.rnd()) * 4.656613e-10f - 1.0f;
		v.z = e.rr(-1.0f, 1.0f);
		if (v.x * v.x + v.y * v.y + v.z * v.z < 1.0f) break;
	}
	p.pos = {e.wp.x + v.x * radius, e.wp.y + v.y * radius, e.wp.z + v.z * radius};
	p.size = 0.0f;
	p.ext.x = float(e.rnd()) * 1.3969838e-10f + 0.7f;
	p.life = 20;
	if (!e.hasCarrier) {
		stop(e);
		attach(e, false);
		return false;
	}
	if (e.carrierGait >= 0) {
		e.d0 = e.carrierGait == 3 ? 4 : 1;
		if (e.d0 == 4) p.life = 5;
		if (e.carrierDead) {
			stop(e);
			attach(e, false);
		}
	}
	return true;
}

// up_wisp: white, twinkling at 0.8..1.2 x s x its own scale (0.7..1.3), until its life ends.
bool updateWisp(Emitter& e, Particle& p) {
	if (--p.life < 0) {
		p.color = Rgb;
		p.size = 0.0f;
		return false;
	}
	p.color = White;
	p.size = (float(e.rnd()) * 9.313226e-11f + 0.8f) * e.s * p.ext.x;
	if (!e.hasCarrier) {
		stop(e);
		attach(e, false);
	}
	return true;
}

// sp_pstar / up_pstar: one twinkling star on the emitter until stopped.
bool spawnPortalStar(Emitter& e, Particle& p) {
	p.color = Rgb;
	p.life = 15;
	p.frame = 0;
	p.pos = e.wp;
	p.size = 0.0f;
	return true;
}

bool updatePortalStar(Emitter& e, Particle& p) {
	if ((e.flags & Emit) == 0) return false;
	p.color = White;
	p.size = (float(e.rnd()) * 9.313226e-11f + 0.8f) * e.s;
	p.pos = e.wp;
	return true;
}

// sp_portal: a glow 6.4 m up first, then a spiral rising to 8 m ([0xb], [0xc]
// the offset turned by [8], [9]; [10] the rise, x 1.03 a tick; [0xd] size).
bool spawnPortal(Emitter& e, Particle& p) {
	if (e.parts.empty()) {
		p.pos = e.wp;
		p.size = 0.0f;
		p.color = 0x60ffffffu;
		p.tag = 1;
		p.frame = 15;
		p.pos.z += 6.4f;
		return true;
	}
	p.tag = 0;
	p.color = Rgb;
	p.life = e.ec;
	p.frameTimer = e.e4;
	const float f1 = e.u01() + 1.0f;
	const float f = f1 * e.u01() * 0.5f;
	const float a = float(e.rnd()) * 1.4629215e-09f;
	const float r = f * 2.5f * std::fabs(e.s);
	p.pos = {std::sin(a) * r + e.wp.x, std::cos(a) * r + e.wp.y, e.wp.z};
	p.size = 0.0f;
	p.ext.z = (2.0f - f) * 0.3f;
	float turn;
	if (e.u01() <= f) {
		p.frame = int(e.rnd() & 3u);
		turn = -0.1f;
	} else {
		p.frame = int(e.rnd() % 11u) + 4;
		turn = 0.1f;
	}
	p.vel.x = std::cos(turn);
	p.vel.y = std::sin(turn);
	p.ext.x = p.pos.x - e.wp.x;
	p.ext.y = p.pos.y - e.wp.y;
	p.vel.z = ((1.0f - f) + 3.0f) * 2.5f * 0.015f;
	p.pos.z = (e.u01() - 0.5f) * p.vel.z + p.pos.z;
	p.life = 1;  // a flag here: 0 once above 8 m
	return true;
}

// up_portal
bool updatePortal(Emitter& e, Particle& p) {
	if (p.tag == 0) {
		if (p.life == 0) return false;
		const float x = p.vel.x * p.ext.x + p.ext.y * p.vel.y;
		const float y = p.ext.y * p.vel.x - p.ext.x * p.vel.y;
		p.ext.x = x;
		p.ext.y = y;
		p.pos.x = x + e.wp.x;
		p.pos.y = y + e.wp.y;
		p.pos.z = e.s * p.vel.z + p.pos.z;
		p.vel.z *= 1.03f;
		if (--p.frameTimer == 0) {
			++p.frame;
			if (p.frame == 4) p.frame = 0;
			if (p.frame == 15) p.frame = 4;
			p.frameTimer = e.e4;
		}
		const float h = p.pos.z - e.wp.z;
		if (h > 8.0f) {
			p.size = 0.0f;
			p.life = 0;
			p.color = Rgb;
			return true;
		}
		p.size = p.ext.z;
		p.color = alpha(std::min(0x40, (int(std::lround((8.0f - h) * 25.0f)) + 0x37) >> 2));
		return true;
	}
	if ((e.flags & Emit) == 0) return false;
	p.size = e.s >= 1.0f ? float(e.rnd()) * 9.313226e-11f * 1.5f + 1.2f : 0.0f;
	return true;
}

// sp_firewall: a fire particle moved t in [-1, 1) along the wall's half
// vector v130 and set on the ground there (the fire's rise kept).
void spawnFirewall(Emitter& e, Particle& p) {
	spawnFire(e, p);
	const float t = u2(e);
	p.pos.x = t * e.v130.x + p.pos.x;
	p.pos.y = t * e.v130.y + p.pos.y;
	p.pos.z = p.pos.z - e.wp.z + groundAt(e, p.pos.x, p.pos.y);
}

// ct_firewall: attempts per tick from the wall length, 6 .. d8 / 16.
void controlFirewall(Emitter& e, Control&) {
	const float len = std::sqrt(e.v130.x * e.v130.x + e.v130.y * e.v130.y + e.v130.z * e.v130.z);
	const int n = std::max(6, int(std::lround(len * 20.0f / std::max(e.k128, 0.01f))));
	e.d0 = std::min(n, e.d8 >> 4);
}

// ct_portal: the attempts follow the size (50 x s / k128, 0..4).
void controlPortal(Emitter& e, Control&) { e.d0 = int(std::lround(50.0f * std::clamp(e.s / std::max(e.k128, 0.01f), 0.0f, 4.0f))); }

// sp_star / up_star: one star (frame ec) on the struck unit, emission ends
// at once; it shrinks x 0.9 for 3 ticks.
bool spawnStar(Emitter& e, Particle& p) {
	p.color = White;
	p.life = 3;
	p.frame = e.ec;
	p.pos = e.wp;
	p.size = e.s;
	e.flags &= ~Emit;
	return true;
}

bool updateStar(Emitter& e, Particle& p) {
	if (--p.life < 0) return false;
	p.pos = e.wp;
	p.size *= 0.9f;
	return true;
}

// sp_sparks: a flash (tag 1) then sparks thrown out of the unit; emission ends
// with the first spark.
bool spawnSparks(Emitter& e, Particle& p) {
	if (e.parts.empty()) {
		p.color = White;
		p.pos = e.wp;
		p.size = 0.0f;
		p.frame = 0;
		p.tag = 1;
		return true;
	}
	e.flags &= ~Emit;
	p.color = White;
	const float k = float(e.rnd()) * 1.3969838e-10f + 0.8f;
	const Vec3 v = unitBall(e);
	const float sp = k * e.s * k * 0.2f;
	p.aux = vmul(v, sp);
	p.pos = vadd(e.wp, vmul(p.aux, e.u01()));
	p.size = (float(e.rnd()) * 9.313226e-11f + 0.8f) * e.s * 0.2f;
	p.life = 6;
	p.tag = 0;
	p.frame = int(e.rnd() % 3u) + 1;
	return true;
}

// up_sparks: a spark slows (x 0.6), shrinks and fades in by T_SPARK_A; the
// flash shows for one tick.
bool updateSparks(Emitter& e, Particle& p) {
	if (p.tag == 0) {
		if (--p.life < 0) return false;
		p.color = alpha(tab(TSparkA, p.life));
		p.pos = vadd(p.pos, p.aux);
		p.size *= 0.9f;
		p.aux = vmul(p.aux, 0.6f);
		return ++p.frame < 16;
	}
	if (p.size == 0.0f) {
		p.size = (float(e.rnd()) * 9.313226e-11f + 0.8f) * e.s * 0.55f;
		return true;
	}
	p.size = 0.0f;
	return false;
}

// sp_vstar: up to 5 stars circling 0.5 m out over the head (ec 1), else one
// star; frame ec.
bool spawnVisionStar(Emitter& e, Particle& p) {
	const int n = int(e.parts.size());
	if (n > 4 || (n > 0 && e.ec != 1)) return false;
	p.color = Rgb;
	p.frame = e.ec;
	p.pos = e.wp;
	p.size = 0.0f;
	if (e.ec != 1) return true;
	const float a = Tau * 0.2f * float(n);
	p.vel = {std::cos(a) * 0.5f, std::sin(a) * 0.5f, 0.0f};
	p.pos = vadd(p.pos, p.vel);
	return true;
}

// up_vstar: the stars turn 0.07 rad a tick (0x204c 0.7 m higher), growing to
// a twinkling size; stopped or released, s drops to 0 and they shrink away.
bool updateVisionStar(Emitter& e, Particle& p) {
	const float sz = p.size;
	p.color = White;
	p.pos = e.wp;
	float k = 0.3f;
	if (e.ec == 1) {
		k = 0.17f;
		const float vx = p.vel.x;
		p.vel.x = vx * std::cos(0.07f) - p.vel.y * std::sin(0.07f);
		p.vel.y = p.vel.y * std::cos(0.07f) + vx * std::sin(0.07f);
		p.pos = vadd(p.pos, p.vel);
	}
	if (e.type == 0x204c) p.pos.z += 0.7f;
	float s2 = sz * 0.95f + (float(e.rnd()) * 4.1909515e-10f + 0.1f) * e.s * k * 0.05f;
	if ((e.flags & Emit) == 0 || !e.hasCarrier) {
		s2 *= 0.95f;
		e.s = 0.0f;
		if (s2 < 0.03f) {
			p.size = 0.0f;
			p.color = Rgb;
			return false;
		}
	}
	p.size = s2;
	return true;
}

// sp_silence (the regeneration 0x2048): two orbiters (phases pi and 0; [8],
// [0xb] the angles stepping [9], [0xc]; [0xd] radius), then sparkles left
// behind on a random orbiter's last step.
bool spawnRegeneration(Emitter& e, Particle& p) {
	const int n = int(e.parts.size());
	if (n < 2) {
		p.color = Rgb;
		p.frame = 6;
		p.pos = e.wp;
		p.size = 0.0f;
		const float ph = n == 0 ? 3.1416f : 0.0f;
		p.vel.x = ph;
		p.ext.x = ph;
		p.vel.y = 0.1f;
		p.ext.y = 0.12f;
		p.ext.z = 1.0f;
		p.tag = 1;
		return true;
	}
	const Particle o = e.parts[e.rnd() & 1u];
	const float f = e.u01();
	const Vec3 v = ball(e);
	const float r = o.size;
	p.size = 0.0f;
	p.pos = vsub(vadd(vmul(v, r * 0.8f), o.pos), vmul(o.aux, f));
	p.color = White;
	p.frame = 6;
	p.tag = 0;
	p.life = 7;
	p.vel.x = (float(e.rnd()) * 9.313226e-11f + 0.8f) * e.s * 0.08f;
	return true;
}

// up_silence: an orbiter circles at half the carrier radius ([0xe..0x10] its
// step); a sparkle shrinks x 0.8 for 6 ticks; stopped or released, each
// orbiter shrinks s by x 0.85 and all go below 0.02.
bool updateRegeneration(Emitter& e, Particle& p) {
	if ((e.flags & Emit) == 0 || !e.hasCarrier) {
		if (p.tag != 0) e.s *= 0.85f;
		if (e.s < 0.02f) {
			p.size = 0.0f;
			p.color = Rgb;
			return false;
		}
	}
	if (p.tag != 0) {
		float r = p.ext.z;
		if (e.hasCarrier) {
			float centre, radius;
			carrierSize(e, centre, radius);
			r = radius * 0.5f;
			p.ext.z = r;
		}
		const Vec3 a{std::cos(p.vel.x), std::sin(p.vel.x), std::sin(p.ext.x) * 0.5f};
		const float k = r / std::max(vlen(a), 0.0001f);
		const Vec3 pos{k * a.x + e.wp.x, k * a.y + e.wp.y, r * 0.5f + k * a.z + e.wp.z};
		p.aux = vsub(pos, p.pos);
		p.pos = pos;
		p.color = White;
		p.vel.x = p.vel.y + p.vel.x;
		p.ext.x = p.ext.y + p.ext.x;
		p.size = (float(e.rnd()) * 4.656614e-11f + 0.9f) * e.s * 0.22f;
		return true;
	}
	if (--p.life < 1) {
		p.size = 0.0f;
		return false;
	}
	p.size = p.vel.x;
	p.vel.x *= 0.8f;
	return true;
}

// sp_feeble: motes spiralling out from the head (d0 round(2 s)), 21 ticks.
bool spawnFeeble(Emitter& e, Particle& p) {
	e.d0 = int(std::lround(e.s + e.s));
	p.color = Rgb;
	p.frame = int(e.rnd() & 0xfu);
	p.pos = e.wp;
	p.size = 0.0f;
	p.life = 20;
	const float a = e.u01() * 6.2831855f;
	p.vel = {std::cos(a) * 0.05f, std::sin(a) * 0.05f, 0.0f};
	p.pos = vadd(p.pos, p.vel);
	p.ext.z = (float(e.rnd()) * 4.656614e-11f + 0.9f) * e.s * 0.035f;
	return true;
}

// up_feeble: spirals outward, turning 0.07 rad x 1.1, rising 0.05, growing x 1.04.
bool updateFeeble(Emitter&, Particle& p) {
	if (--p.life < 0) return false;
	p.color = alpha(tab(TFadeIn, p.life));
	p.pos = vsub(p.pos, p.vel);
	const float vx = p.vel.x;
	p.vel.x = (p.vel.y * std::sin(0.07f) + vx * std::cos(0.07f)) * 1.1f;
	p.vel.y = (p.vel.y * std::cos(0.07f) - vx * std::sin(0.07f)) * 1.1f;
	p.pos.x += p.vel.x;
	p.pos.y += p.vel.y;
	p.size = p.ext.z;
	p.frame = (p.frame + 1) & 0xf;
	p.pos.z = p.vel.z + p.pos.z + 0.05f;
	p.ext.z *= 1.04f;
	return true;
}

// sp_feet: puffs at a random foot (control [0xd] 0 left, 1 right; d0
// round(8 s)), [0xe..0x10] the drift, [0xb..0xd] its sum, [8] size, [9] follow weight.
// GitHub #287: EmitFeetCloud (game.exe 0x495a30) scales the drift (0.1 R s) and the size (0.4 R s) by the foot
// control's radius, which TickFeetCloud (0x495e00) sets each tick to the carrier's (0x485280: half its bounds'
// diagonal, 0.1 without one). The port had 0.02 s and 0.1 s^2 (R fixed at 0.2 and at s / 4): a human's Haste and
// Slow clouds were a quarter of the size, at the ankles, a thin outline.
bool spawnFeet(Emitter& e, Particle& p) {
	const float radius = e.hasCarrier ? e.carrierRadius : 0.1f;
	e.d0 = int(std::lround(e.s * 8.0f));
	p.color = Rgb;
	p.frame = int(e.rnd() & 0xfu);
	const uint32_t ci = e.rnd() & 1u;
	const Control& c = e.cp[ci];
	p.pos = c.c < 0 ? e.wp : c.v;
	p.size = 0.0f;
	Vec3 v;
	for (int i = 0; i < 10; ++i) {
		v.x = u2(e);
		v.y = u2(e);
		v.z = 0.0f;
		if (vdot(v, v) < 1.0f) break;
	}
	p.aux = vmul(v, 0.1f * radius * e.s);
	p.ext = {};
	p.vel.y = 1.0f;
	p.life = 10;
	p.tag = int(ci);
	p.vel.x = e.s * radius * 0.4f;
	p.pos.z = p.vel.x * 1.2f + p.pos.z;
	return true;
}

// up_feet: a puff follows its foot less and less (x 0.98), drifting, its
// size x 0.8 a tick; colour T_FADE_IN, rgb ec; stopped or released, 8 ticks left.
bool updateFeet(Emitter& e, Particle& p) {
	if (--p.life < 0) return false;
	if (((e.flags & Emit) == 0 || !e.hasCarrier) && p.life > 8) p.life = 8;
	p.color = (uint32_t(tab(TFadeIn, p.life)) << 24) | (uint32_t(e.ec) & Rgb);
	p.ext = vadd(p.aux, p.ext);
	const Control& c = e.cp[size_t(p.tag)];
	const float w = p.vel.y;
	p.pos.y = (1.0f - w) * p.pos.y + (p.ext.y + c.v.y) * w;
	p.pos.x = (1.0f - w) * p.pos.x + (p.ext.x + c.v.x) * w;
	p.pos.z = (1.0f - w) * p.pos.z + (p.ext.z + c.v.z) * w;
	p.size = p.vel.x;
	p.vel.x *= 0.8f;
	p.vel.y *= 0.98f;
	p.aux = vmul(p.aux, 0.9f);
	return true;
}

// ct_feet: the two clouds follow the feet (the caller's feet points).
void controlFeet(Emitter& e, Control& c) {
	c.v = e.hasCarrier && e.hasFeet ? e.feet[c.d & 1] : e.wp;
	c.c = 0;
}

const uint32_t BagRgb[12] = {0xfbfe8f, 0xfce395, 0xfcc99a, 0xffb09a, 0xff9ba3, 0xfc98b0, 0xfa96c3, 0xf795d4,
	0xf393ed, 0xef90f9, 0xef90f9, 0xef90f9};       // T_BAG_RGB
const int BagAlpha[10] = {0, 64, 112, 255, 255, 255, 255, 255, 255, 255};  // T_BAG_A
// _bag_t: the size per control step, 0.93^i (i clamped to 0..11).
float bagSize(int i) { return std::pow(0.93f, float(std::clamp(i, 0, 11))); }

// sp_bag: the first 80 particles are the midges, one per control point (its
// index); beyond that a trail mote on a random midge's last step (pos + u x
// step, u in [-1, 0]), its colour, frame 4 and min(steps left + 1, 5) ticks.
bool spawnBag(Emitter& e, Particle& p) {
	const int live = int(e.parts.size());
	if (live < 80) {
		p.frame = int(e.rnd() & 3u);
		p.tag = live;
		p.color = Rgb;
		p.life = 15;
		p.pos = e.wp;
		p.size = 0.0f;
		return true;
	}
	const Control& c = e.cp[e.rnd() % 80u];
	p.color = tab(BagRgb, c.c);
	p.life = std::min(c.d + 1, 5);
	p.frame = 4;
	p.tag = -1;
	const float f = e.u01() - 1.0f;
	p.pos = vadd(c.v, vmul(c.v3, f));
	p.size = bagSize(c.c) * e.s * 0.1f;
	return true;
}

// up_bag: trail motes fade by T_BAG_A over their life; a midge sits on its
// control point (size 0.15 x 0.93^step, the step's colour) and dies with it.
bool updateBag(Emitter& e, Particle& p) {
	if (p.tag < 0) {
		if (--p.life <= 0) return false;
		++p.frame;
		p.color = alpha(tab(BagAlpha, p.life), p.color & Rgb);
		return true;
	}
	const Control& c = e.cp[size_t(p.tag) % e.cp.size()];
	if (c.d == -13) return false;
	p.frame = (p.frame + 1) & 3;
	p.pos = c.v;
	p.size = bagSize(c.c) * e.s * 0.15f;
	p.color = alpha(tab(BagAlpha, std::min(p.life, 9)), tab(BagRgb, c.c));
	if (c.v3.x == 0.0f && c.v3.y == 0.0f && c.v3.z == 0.0f) {
		// A fresh midge: no interpolation from its old spot.
		p.prevPos = p.pos;
		p.prevSize = p.size;
		p.prevColor = p.color;
		p.size = e.s * 0.15f;
	}
	return true;
}

const float TPathA[16] = {0.0f, 0.15f, 0.3f, 0.45f, 0.6f, 0.75f, 0.9f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
const int TTargetA[16] = {0, 64, 144, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 128, 64};
const float TTargetDx[4] = {0.707f, -0.707f, -0.707f, 0.707f};
const float TTargetDy[4] = {0.707f, -0.707f, 0.707f, -0.707f};

// FxTypes.under_water: below the water's surface (the original's depth test
// hides what is drawn there).
bool underWater(const Emitter& e, float x, float y, float z) { return e.water && e.water(x, y) > z; }

// sp_path: one dot per ghost tick at path[idx] (up to k11c), skipping a repeat
// of the last point, 0.15 above the ground, frame 15 of the atlas; the colour
// by k118 (0 grey, 1 green, 2 orange) kept in the control point made with the first dot.
bool spawnPath(Emitter& e, Particle& p, int idx) {
	if (e.cp.empty()) {
		e.cp.assign(1, Control());
		e.cp[0].v6 = {-1.0f, -1.0f, -1.0f};
		e.cp[0].c = e.k118 == 0.0f ? 0xb0b0b0 : e.k118 == 1.0f ? 0x40ff40 : e.k118 == 2.0f ? 0xff8028 : 0;
	}
	if (e.path.empty() || e.k11c < float(idx)) return false;
	const Vec3 q = e.path[size_t(std::min(idx, int(e.path.size()) - 1))];
	Control& c = e.cp[0];
	if (c.v6.x == q.x && c.v6.y == q.y && c.v6.z == q.z) return false;
	c.v6 = q;
	const float surface = e.pathHasSurfaceHeights ? q.z : groundAt(e, q.x, q.y);
	p.pos = {q.x, q.y, surface + 0.15f};
	p.size = 0.07f;
	p.frame = 15;
	p.life = -10;
	p.frameTimer = idx;
	p.color = uint32_t(c.c);
	return true;
}

// up_path: the first update gives life idx x 8 / live + 7 (the nearest dots
// fade first), then alpha T_PATH_A by the life left.
bool updatePath(Emitter& e, Particle& p) {
	if (p.life == -10) p.life = p.frameTimer * 8 / std::max(1, int(e.parts.size())) + 7;
	if (--p.life < 0) return false;
	int a = int(std::lround(tab(TPathA, p.life) * 255.0f));
	if (underWater(e, p.pos.x, p.pos.y, p.pos.z)) a = throughAlpha(a, e.through);
	p.color = alpha(a, p.color & Rgb);
	return true;
}

// ct_path: the dots come in one burst (the control point exists from the first spawn).
void controlPath(Emitter& e) { e.flags &= ~Emit; }

// sp_target: 128 dots on a ring growing from the target (angle i x
// 0.0491), for 0x203b also four diagonal lines of 32 (the cross); 7 ticks.
bool spawnTarget(Emitter& e, Particle& p, int idx) {
	Vec3 v;
	if (idx < 0x80) {
		v.x = std::sin(float(idx) * 0.049140625f) * 0.1f;
		v.y = std::cos(float(idx) * 0.049140625f) * 0.1f;
	} else {
		const int k = (idx - 0x80) & 31, j = std::clamp((idx - 0x80) >> 5, 0, 3);
		v.x = float(k) * 0.0032258064f * TTargetDx[j];
		v.y = float(k) * 0.0032258064f * TTargetDy[j];
	}
	p.pos = e.wp;
	p.size = 0.0f;
	p.vel = v;
	p.life = 6;
	p.frame = 15;
	p.ext.x = 0.07f;
	p.ext.y = 1.0f;
	p.color = uint32_t(e.cp[0].c);
	return true;
}

// up_target: alpha T_TARGET_A; it moves out x 1.05 a tick, kept 0.1 above the
// ground and above the plane at the target (control v3.x the height, v6 the
// normal's x, y and 1 / z).
bool updateTarget(Emitter& e, Particle& p) {
	if (--p.life < 0) return false;
	p.color = alpha(tab(TTargetA, p.life), p.color & Rgb);
	p.pos = vadd(p.pos, p.vel);
	const Control& c = e.cp[0];
	const float g = groundAt(e, p.pos.x, p.pos.y) + 0.1f;
	const float pl = c.v3.x - ((p.pos.y - e.wp.y) * c.v6.y + (p.pos.x - e.wp.x) * c.v6.x) * c.v6.z + 0.1f;
	p.pos.z = std::max(g, pl);
	if (underWater(e, p.pos.x, p.pos.y, p.pos.z)) p.color = alpha(throughAlpha(int(p.color >> 24), e.through), p.color & Rgb);
	p.size = p.ext.x;
	p.vel = {p.vel.x * 1.05f, p.vel.y * 1.05f, p.vel.z * 1.05f};
	p.ext.x *= p.ext.y;
	return true;
}

// ct_target: on the first tick the plane at the target (the remake's highest
// object plane over the point; here the ground's, its normal from the slope
// either side), emitting stops after two ticks.
void controlTarget(Emitter& e, Control& c) {
	if (c.d == 0) {
		const float x = e.wp.x, y = e.wp.y;
		c.v3.x = groundAt(e, x, y);
		Vec3 n{(groundAt(e, x - 0.5f, y) - groundAt(e, x + 0.5f, y)), (groundAt(e, x, y - 0.5f) - groundAt(e, x, y + 0.5f)), 1.0f};
		n = vnorm(n);
		c.v6 = {n.x, n.y, n.z != 0.0f ? 1.0f / n.z : 0.0f};
		// A target on a walkable floor over the ground (a bridge deck, GitHub #129):
		// the mark lies flat on it, not on the ground beneath where the deck hides it.
		if (e.pathHasSurfaceHeights && e.wp.z > c.v3.x + 0.05f) {
			c.v3.x = e.wp.z;
			c.v6 = {0.0f, 0.0f, 1.0f};
		}
	}
	if (++c.d > 1) e.flags &= ~Emit;
}

// ct_bag: a midge's steps count down; at the end it restarts within +-0.2 x
// size of the carrier with colour step rand % 3, a velocity ball x size x
// 0.2 and 7..9 steps (no carrier: -13, it dies). Each step: colour + 1, one
// time in six a kick ball x size x 0.05, position += velocity (the step).
void controlBag(Emitter& e, Control& c) {
	if (--c.d < 0) {
		if (!e.hasCarrier) {
			c.d = -13;
			return;
		}
		c.c = int(e.rnd() % 3u);
		const float a = e.s * 0.2f, b = e.s * -0.2f;
		Vec3 q = e.wp;
		q.x += e.u01() * (a - b) + b;
		q.y += e.u01() * (a - b) + b;
		q.z += e.u01() * (a - b) + b;
		c.v = q;
		c.v6 = vmul(ball(e), e.s * 0.2f);
		c.d = int(e.rnd() % 3u) + 7;
		c.v3 = {};
		return;
	}
	++c.c;
	if (e.rnd() % 6u == 0u) c.v6 = vadd(c.v6, vmul(ball(e), e.s * 0.05f));
	c.v = vadd(c.v, c.v6);
	c.v3 = c.v6;
}

// sp_trans: the head (tag 1, the first) on the unit, then stars falling in
// from a sphere of radius s over 18 ticks.
bool spawnTrans(Emitter& e, Particle& p) {
	if (e.parts.empty()) {
		p.life = 4;
		p.tag = 1;
		p.frame = 12;
		p.pos = e.wp;
	} else {
		p.life = 15;
		p.tag = 0;
		p.frame = int(e.rnd() % 12u);
		p.vel = vmul(unitBall(e), e.s);
		p.pos = vadd(e.wp, p.vel);
		const float d = float(p.life + 3);
		p.aux = {-p.vel.x / d, -p.vel.y / d, -p.vel.z / d};
		p.ext.x = e.s * 0.05f;
	}
	p.color = Rgb;
	p.size = 0.0f;
	return true;
}

// up_trans: a star falls in, alpha T_EXIT_A (4 ticks left once released);
// the head twinkles at control 0 [6], then fades x 0.6 when released.
bool updateTrans(Emitter& e, Particle& p) {
	if (p.tag == 0) {
		if (--p.life < 0) return false;
		if (!e.hasCarrier && p.life > 3) p.life = 4;
		p.frame = cycle4(p.frame);
		p.pos = vadd(p.pos, p.aux);
		p.size = p.ext.x;
		p.color = alpha(tab(TExitA, p.life));
		return true;
	}
	if (!e.hasCarrier) {
		if (--p.life < 0) return false;
		p.color = alpha(tab(TExitA, p.life));
		p.size *= 0.6f;
		return true;
	}
	p.pos = e.wp;
	p.color = White;
	p.size = (float(e.rnd()) * 9.313226e-11f + 0.8f) * e.cp[0].v6.x;
	return true;
}

// ct_trans: the head grows for 30 ticks and the attempts with it (to 8),
// then the emitter lets go of the unit.
void controlTrans(Emitter& e, Control& c) {
	if (--c.d < 0) {
		e.flags &= ~5u;
		attach(e, false);
	}
	c.v6.x = e.s * 0.02f + c.v6.x;
	c.v6.y += 0.4f;
	e.d0 = std::min(8, int(std::lround(c.v6.y)));
}

bool isModifier(int type) { return type >= 0x201b && type <= 0x2026; }
bool isVisionStar(int type) { return (type >= 0x2044 && type <= 0x2046) || type == 0x204c; }

// The type's callbacks (FxTypes.create: spawn_fn, upd_fn, ctl_fn).
bool spawnFor(Emitter& e, Particle& p, int idx) {
	switch (e.type) {
	case 0x2006: return spawnHealing(e, p);
	case 0x2009: return spawnFireworks(e, p);
	case 0x200b: return spawnCasting(e, p);
	case 0x2014: return spawnLink(e, p);
	case 0x2015: case 0x2016: case 0x2017: case 0x201a: return spawnSphere(e, p, idx);
	case 0x2018: return spawnClay(e, p, idx);
	case 0x2019: return spawnTeleport(e, p);
	case 0x2027: case 0x2028: case 0x2029: case 0x202a: return spawnCastEl(e, p);
	case 0x202b: case 0x202c: case 0x202d: case 0x202e: return spawnOrbit(e, p);
	case 0x2000: return spawnFireball(e, p, idx);
	case 0x2002: return spawnBlast(e, p);
	case 0x2007: case 0x2008: return spawnFog(e);
	case 0x200a: return spawnTornado(e, p);
	case 0x200c: return spawnNuke(e, p);
	case 0x200e: case 0x2052: return spawnMushroom(e, p);
	case 0x2011: case 0x204e: return spawnArrow(e, p, idx);
	case 0x2012: return spawnAcidRay(e, p);
	case 0x2013: return spawnStench(e, p);
	case 0x2030: return spawnLightningBlast(e, p);
	case 0x2038: return spawnExit(e, p);
	case 0x203d: return spawnPortalStar(e, p);
	case 0x203e: return spawnPortal(e, p);
	case 0x2041: case 0x2042: return spawnStar(e, p);
	case 0x2043: return spawnSparks(e, p);
	case 0x204d: return spawnWisp(e, p);
	case 0x2048: return spawnRegeneration(e, p);
	case 0x2049: return spawnFeeble(e, p);
	case 0x204a: case 0x204b: return spawnFeet(e, p);
	case 0x2051: return spawnTrans(e, p);
	case 0x203c: return spawnBag(e, p);
	case 0x2039: return spawnPath(e, p, idx);
	case 0x203a: case 0x203b: return spawnTarget(e, p, idx);
	case 0x2010: spawnFirewall(e, p); return true;
	default:
		if (isModifier(e.type)) return spawnModifier(e, p, idx);
		if (isVisionStar(e.type)) return spawnVisionStar(e, p);
		if (isBlood(e.type)) spawnBlood(e, p);
		else spawnFire(e, p);
		return true;
	}
}

bool updateFor(Emitter& e, Particle& p) {
	switch (e.type) {
	case 0x2006: return updateHealing(e, p);
	case 0x2009: return updateFireworks(e, p);
	case 0x200b: return updateCasting(e, p);
	case 0x2014: return updateLink(e, p);
	case 0x2015: case 0x2016: case 0x2017: case 0x201a: return updateSphere(e, p);
	case 0x2018: return updateClay(e, p);
	case 0x2019: return updateTeleport(e, p);
	case 0x2027: case 0x2028: case 0x2029: case 0x202a: return updateCastEl(e, p);
	case 0x202b: case 0x202c: case 0x202d: case 0x202e: return updateOrbit(e, p);
	case 0x2000: return updateFireball(e, p);
	case 0x2002: return updateBlast(e, p);
	case 0x2007: case 0x2008: return updateFog(e, p);
	case 0x200a: return updateTornado(e, p);
	case 0x200c: return updateNuke(e, p);
	case 0x200e: case 0x2052: return updateMushroom(e, p);
	case 0x2011: case 0x204e: return updateArrow(e, p);
	case 0x2012: return updateAcidRay(e, p);
	case 0x2013: return updateStench(e, p);
	case 0x2030: return updateLightningBlast(e, p);
	case 0x2038: return updateExit(e, p);
	case 0x203d: return updatePortalStar(e, p);
	case 0x203e: return updatePortal(e, p);
	case 0x2041: case 0x2042: return updateStar(e, p);
	case 0x2043: return updateSparks(e, p);
	case 0x204d: return updateWisp(e, p);
	case 0x2048: return updateRegeneration(e, p);
	case 0x2049: return updateFeeble(e, p);
	case 0x204a: case 0x204b: return updateFeet(e, p);
	case 0x2051: return updateTrans(e, p);
	case 0x203c: return updateBag(e, p);
	case 0x2039: return updatePath(e, p);
	case 0x203a: case 0x203b: return updateTarget(e, p);
	default:
		if (isModifier(e.type)) return updateModifier(e, p);
		if (isVisionStar(e.type)) return updateVisionStar(e, p);
		return isBlood(e.type) ? updateBlood(e, p) : updateFire(e, p);
	}
}

void controlFor(Emitter& e, Control& c) {
	switch (e.type) {
	case 0x2006: controlHealing(e, c); break;
	case 0x2009: controlFireworks(e, c); break;
	case 0x200b: controlCasting(e, c); break;
	case 0x2014: controlLink(e, c); break;
	case 0x2018: controlClay(e, c); break;
	case 0x2019: controlTeleport(e, c); break;
	case 0x2027: case 0x2028: case 0x2029: case 0x202a: controlCastEl(e, c); break;
	case 0x202b: case 0x202c: case 0x202d: case 0x202e: controlOrbit(e, c); break;
	case 0x2002: controlBlast(e, c); break;
	case 0x200a: controlTornado(e, c); break;
	case 0x200c: controlNuke(e, c); break;
	case 0x200e: case 0x2052: controlMushroom(e, c); break;
	case 0x2030: controlLightningBlast(e, c); break;
	case 0x203e: controlPortal(e, c); break;
	case 0x204a: case 0x204b: controlFeet(e, c); break;
	case 0x2051: controlTrans(e, c); break;
	case 0x203c: controlBag(e, c); break;
	case 0x2039: controlPath(e); break;
	case 0x203a: case 0x203b: controlTarget(e, c); break;
	case 0x2010: controlFirewall(e, c); break;
	default:
		if (isModifier(e.type)) controlModifier(e, c);
		else if (isBlood(e.type)) controlBlood(e, c);
		break;
	}
}

// _spawn: a particle linked with its previous state equal to the current.
void spawnOne(Emitter& e, int idx) {
	Particle p;
	if (spawnFor(e, p, idx)) push(e, p);
}
}  // namespace

bool update(Emitter& e, const Vec3* carrierPoint) {
	// The carrier is gone: the emitter stays where it was, as an explicit release leaves it (AUD-be71a6d: the offset
	// was read as a world position, a held campfire jumping to near the map origin).
	if (e.hasCarrier && !carrierPoint) attach(e, false);
	const Vec3 at = e.hasCarrier ? Vec3{carrierPoint->x + e.ofs.x, carrierPoint->y + e.ofs.y, carrierPoint->z + e.ofs.z} : e.ofs;
	e.dl = {at.x - e.wp.x, at.y - e.wp.y, at.z - e.wp.z};
	e.wp = at;
	e.moved = std::sqrt(e.dl.x * e.dl.x + e.dl.y * e.dl.y + e.dl.z * e.dl.z);
	// update_pre: the side and up vectors across the motion.
	if (e.moved <= 0.001f) {
		e.sd = {};
		e.upv = {};
	} else {
		Vec3 sd{e.dl.y, -e.dl.x, 0.0f};
		if (vlen(sd) < 1e-10f) sd = {e.dl.y - e.dl.z, -e.dl.x, e.dl.x};
		e.sd = vnorm(sd);
		e.upv = vnorm(vcross(e.dl, e.sd));
	}
	// The control points first (update_sim_script); a release keeps wp.
	for (size_t i = 0; i < e.cp.size(); ++i) controlFor(e, e.cp[i]);
	// Particles that died last tick go now; the rest keep their previous state.
	e.parts.erase(std::remove_if(e.parts.begin(), e.parts.end(), [](const Particle& p) { return p.dead; }), e.parts.end());
	for (Particle& p : e.parts) {
		p.prevPos = p.pos;
		p.prevColor = p.color;
		p.prevSize = p.size;
		p.prevFrame = p.frame;
		if (!updateFor(e, p)) {
			p.dead = true;
			p.pos = p.prevPos;
			p.frame = p.prevFrame;
			p.size = p.prevSize;
			p.color = p.prevColor;
		}
	}
	// _spawn_particles
	int n = e.d4 != 0.0f ? int(std::lround(e.moved / e.d4)) : 0;
	if (n <= e.d0) n = e.d0;
	if ((e.flags & Emit) && ((e.flags & NeedsCarrier) == 0 || e.hasCarrier)) {
		int spawned = 0;
		for (int tries = 0; tries < n; ++tries) {
			if (int(e.parts.size()) >= e.d8) break;
			if (int(e.rnd() % 100u) < e.cc) spawnOne(e, spawned++);
		}
		if (spawned == 0 && e.cc > 50 && n > 0 && int(e.parts.size()) < e.d8) spawnOne(e, 0);
	}
	if (!e.hasCarrier) return (e.flags & Keep) ? true : !e.parts.empty();
	return !((e.flags & Emit) == 0 && e.parts.empty());
}

std::array<float, 4> atlasRect(int frame) {
	const int f = frame & 15, cx = f & 3, ry = f >> 2;
	const float inset = 0.001953125f;
	return {cx * 0.25f + inset, 1.0f - ((ry + 1) * 0.25f - inset), (cx + 1) * 0.25f - inset, 1.0f - (ry * 0.25f + inset)};
}

float softRange(int type, float halfExtent, bool enabled) {
	if (!enabled || type == 0x2039 || type == 0x203a || type == 0x203b) return 0.0f;
	return std::max(std::min(SoftDistance, halfExtent), 0.02f);
}

Sprite sprite(const Particle& p, float t) {
	Sprite s;
	s.centre = {p.prevPos.x + (p.pos.x - p.prevPos.x) * t, p.prevPos.y + (p.pos.y - p.prevPos.y) * t, p.prevPos.z + (p.pos.z - p.prevPos.z) * t};
	s.halfExtent = std::fabs(p.prevSize + (p.size - p.prevSize) * t) * SizeK;
	auto ch = [&](int shift) {
		const float a = float((p.prevColor >> shift) & 255u) / 255.0f, b = float((p.color >> shift) & 255u) / 255.0f;
		return a + (b - a) * t;
	};
	s.r = ch(16);
	s.g = ch(8);
	s.b = ch(0);
	s.a = ch(24);
	s.frame = p.prevFrame & 15;
	return s;
}
}  // namespace fx

namespace wind {
namespace {
// GDScript floats are 64-bit: the clock, noise and drive use double; Vector2
// and Vector4 (direction, stored frame) are single precision.
constexpr double TravelD = 0.6375;
constexpr double TauD = 6.283185307179586;

double latticeD(uint32_t seed, int64_t cell) {
	// mul32 is the low 32 bits of the product (unsigned wrap here).
	uint32_t h = seed ^ (uint32_t(uint64_t(cell)) * 0x9e3779b1u) ^ (uint32_t(uint64_t(cell) >> 32) * 0x85ebca77u);
	h = (h ^ (h >> 16)) * 0x7feb352du;
	h = (h ^ (h >> 15)) * 0x846ca68bu;
	h ^= h >> 16;
	return double(h >> 8) / 16777216.0;
}

double noiseD(uint32_t seed, double x) {
	const double fl = std::floor(x);
	const int64_t cell = int64_t(fl);  // floori
	const double f = x - fl;
	const double u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);  // quintic fade
	const double a = latticeD(seed, cell);
	return a + (latticeD(seed, cell + 1) - a) * u;
}

double smoothstepD(double a, double b, double x) {  // Godot smoothstep: clamped cubic Hermite
	const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

double fposmodD(double x, double m) {
	double v = std::fmod(x, m);
	if ((v < 0 && m > 0) || (v > 0 && m < 0)) v += m;
	return v + 0.0;
}

float fposmodF(float x, float m) {
	float v = std::fmod(x, m);
	if ((v < 0 && m > 0) || (v > 0 && m < 0)) v += m;
	return v + 0.0f;
}
}  // namespace

uint32_t mapSeed(const std::string& name) {
	uint32_t h = 0x811c9dc5u;
	for (unsigned char byte : name) h = (h ^ byte) * 0x01000193u;
	return h;
}

float lattice(uint32_t seed, int64_t cell) { return float(latticeD(seed, cell)); }

float noise(uint32_t seed, float x) { return float(noiseD(seed, x)); }

// weather_wind.gd sample.
Frame sample(double seconds, uint32_t seed, float gradX, float gradY, float force, float rain, float snow, bool sheltered) {
	const double storm = sheltered ? 0.0 : std::clamp(std::max(double(rain), 0.8 * double(snow)), 0.0, 1.0);
	const double spell = 0.65 * noiseD(seed, seconds / 150.0) + 0.35 * noiseD(seed ^ 0x5bd1e995u, seconds / 50.0 + 17.0);
	const double windy = smoothstepD(0.52, 0.78, spell);
	const double speed = 0.85 + 0.6 * windy + 0.9 * storm;
	const double strength = speed <= 1.0 ? speed : 1.0 + 0.25 * (1.0 - std::exp(-(speed - 1.0) / 0.25));
	const double gust = std::clamp(0.1 + 0.4 * windy + 0.6 * storm, 0.0, 1.0);
	double f = std::clamp(double(force), 0.0, 1.0);
	if (f < 0.3) f = 0.15 + f * f / 0.6;
	// Keep the existing 4 cm cover envelope, including storms at force 1.
	const double amplitude = std::min((0.06 + 0.5 * f) * strength / 0.4, 1.0) * (sheltered ? 0.2 : 1.0);
	// Vector2.normalized, with the Vector2(1, -1) fallback for a ~zero gradient.
	float x = gradX, y = gradY;
	const float lengthSquared = x * x + y * y;
	if (!(double(lengthSquared) > 1e-12)) { x = 1; y = -1; }
	const float length = std::sqrt(x * x + y * y);
	x /= length;
	y /= length;
	// Vector2.rotated (single precision).
	const float angle = float((0.2 + 0.15 * storm) * (2.0 * noiseD(seed ^ 0xb5297a4du, seconds / 80.0 + 5.0) - 1.0));
	const float s = std::sin(angle), c = std::cos(angle);
	Frame out;
	out.dirX = x * c - y * s;
	out.dirY = x * s + y * c;
	out.amplitude = float(amplitude);
	out.gust = float(gust);
	// Wrap each phase separately: wrapping seconds would jump at an hour.
	out.phases[0] = float(fposmodD(seconds * TravelD, TauD));
	out.phases[1] = float(fposmodD(seconds * TravelD * 0.47, TauD));
	out.phases[2] = float(fposmodD(seconds * 0.85, TauD));
	out.phases[3] = float(fposmodD(seconds * 2.6, TauD));
	return out;
}

// weather_wind.gd SWAY (ei_vegetation_sway): two broad travelling fronts;
// |result| <= 1 for gust in [0, 1]. The shaders displace by dir * this.
float sway(float px, float pz, float seed, const Frame& f) {
	const float along = px * f.dirX + pz * f.dirY;
	const float storm = std::clamp((f.gust - 0.1f) / 0.9f, 0.0f, 1.0f);
	return (0.32f + 0.06f * storm
		+ (0.18f + 0.03f * storm) * std::sin(along * 0.78539816f - f.phases[0] + seed * 0.18f)
		+ (0.10f + 0.06f * storm) * std::sin(along * 0.36959914f - f.phases[1])) / 0.75f;
}

// figure.gd sways(): the alpha cut-out samples of one rendered part.
void countCutOut(SwayCount& c, const Image& albedo, const std::vector<Vec2>& uv, const std::vector<uint32_t>& indices) {
	if (!albedo.valid()) return;
	const int w = albedo.width, h = albedo.height;
	const std::vector<uint8_t>& px = albedo.rgba();
	if (px.size() < size_t(w) * size_t(h) * 4) return;
	const float third = 1.0f / 3.0f;  // Vector3(1, 1, 1) / 3.0
	const float weights[4][3] = {{third, third, third}, {0.6f, 0.2f, 0.2f}, {0.2f, 0.6f, 0.2f}, {0.2f, 0.2f, 0.6f}};
	for (size_t i = 0; i + 2 < indices.size(); i += 3) {
		const uint32_t a = indices[i], b = indices[i + 1], d = indices[i + 2];
		if (a >= uv.size() || b >= uv.size() || d >= uv.size()) continue;
		for (const auto& k : weights) {
			// Vector2 arithmetic and posmod(1.0) are single precision.
			const float u = fposmodF(uv[a].x * k[0] + uv[b].x * k[1] + uv[d].x * k[2], 1.0f);
			const float v = fposmodF(uv[a].y * k[0] + uv[b].y * k[1] + uv[d].y * k[2], 1.0f);
			const int tx = int(double(u) * w) % w, ty = int(double(v) * h) % h;
			++c.total;
			// get_pixel().a < 0.5 on RGBA8: byte / 255 < 0.5, i.e. byte < 128.
			if (px[(size_t(ty) * size_t(w) + size_t(tx)) * 4 + 3] < 128) ++c.cut;
		}
	}
}
}  // namespace wind

namespace marks {
std::vector<PrintRow> printRows(const Database& db, const std::string& table) {
	std::vector<PrintRow> out;
	for (const DbRow& r : db.table(table)) {
		PrintRow p;
		auto it = r.find("normal");
		if (it != r.end() && it->second.record.size() >= 3) {
			p.alpha = float(it->second.record[0].n);
			p.life = int(it->second.record[1].n);
			p.fade = int(it->second.record[2].n);
		}
		out.push_back(p);
	}
	return out;
}

Mark blood(const PrintRow& row, float x, float y, float r0, float r1, int code, bool splash, uint32_t angleRand, uint32_t turnRand) {
	Mark m;
	m.x = x;
	m.y = y;
	m.a = m.b = r0;
	m.life = row.life;
	m.fade = row.fade;
	m.alpha0 = row.alpha;
	m.growLeft = std::max(std::min(m.life / 2, 45), 1);
	m.grow = (r1 - r0) / float(m.growLeft);
	m.turn = int(turnRand % 4u);
	m.angle = float(angleRand % uint32_t(std::lround(6.283185307179586 * 1000.0))) * 0.001f;
	m.spin = float(3.141592653589793 / 180.0 * (30.0 / double(m.life)));
	m.blood = code >> 16;
	m.splash = splash;
	m.code = code;
	return m;
}

int update(Mark& m) {
	if (!m.foot) {
		if (--m.growLeft < 0) m.grow = 0.0f;
		m.angle += m.spin;
	}
	--m.life;
	m.a += m.grow;
	m.b += m.grow;
	return m.life;
}

float opacity(const Mark& m) {
	const float f = float(m.fade - m.life) / float(m.fade);
	const float a = std::clamp((1.0f - std::max(f, 0.0f)) * m.alpha0, 0.0f, 1.0f);
	return 1.0f - std::pow(1.0f - a, 2.2f);
}

std::array<float, 3> bloodCell(int code) {
	const float u0 = float((code >> 16) & 1) * 0.5f + float(code & 1) * 0.25f;
	const float v0 = float(code >> 17) * 0.5f + float((code & 0xffff) >> 1) * 0.25f;
	return {u0, v0, 0.25f};
}

float hitRadius(float extX, float extY) { return (extX + extY) * 0.5f * 0.3f; }

PoolRecord poolRecord(const PrintRow& row, float x, float y, float r, int code, uint32_t angleRand, uint32_t turnRand) {
	PoolRecord p;
	p.x = x;
	p.y = y;
	p.r = r;
	p.life = row.life;
	p.fade = row.fade;
	p.alpha = row.alpha;
	p.code = code;
	p.turn = int(turnRand % 4u);
	p.angle = float(angleRand % uint32_t(std::lround(6.283185307179586 * 1000.0))) * 0.001f;
	return p;
}

bool validPool(const PoolRecord& p) {
	if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.r) || !std::isfinite(p.alpha) || !std::isfinite(p.angle)) return false;
	const int cell = p.code & 0xffff;
	return p.r > 0 && p.r < 100 && p.life > 0 && p.fade > 0 && p.age >= 0 && p.age < p.life && p.alpha > 0 && p.alpha <= 1
		&& p.turn >= 0 && p.turn < 4 && (p.code >> 16) >= 0 && (p.code >> 16) < 4 && (cell == 2 || cell == 3);
}

bool validPoolSite(const PoolRecord& pool, double width, double height) {
	// Native and Godot pool recipes store a rotation seed of one revolution.
	return pool.x >= 0.f && pool.x < width && pool.y >= 0.f && pool.y < height
		&& std::abs(pool.angle) <= 6.284f;
}

bool validPoolLedger(int64_t epoch, int64_t baseline, int64_t revision,
                     int64_t activeEpoch, int64_t activeBaseline, int64_t receivedRevision,
                     const PoolLedgerRow* rows, size_t count) {
	if (epoch <= 0 || baseline <= 0 || epoch != activeEpoch || baseline != activeBaseline
		|| revision < 0 || revision <= receivedRevision || count > MaxPoolLedger || (count && !rows)) return false;
	int64_t last = 0;
	for (size_t i = 0; i < count; ++i) {
		const auto& row = rows[i];
		if (row.id <= last || row.id > revision || !validPool(row.pool)) return false;
		last = row.id;
	}
	return true;
}

Mark restorePool(const PoolRecord& p) {
	Mark m;
	m.x = p.x;
	m.y = p.y;
	m.life = p.life - p.age;
	m.fade = p.fade;
	m.alpha0 = p.alpha;
	const int growth = std::max(std::min(p.life / 2, 45), 1);
	m.grow = p.r * 2.0f / float(growth);
	m.a = m.b = p.r + m.grow * float(std::min(p.age, growth));
	m.growLeft = growth - p.age;
	if (m.growLeft < 0) m.grow = 0.0f;
	m.spin = float(3.141592653589793 / 180.0 * (30.0 / double(p.life)));
	m.angle = p.angle + m.spin * float(p.age);
	m.blood = p.code >> 16;
	m.code = p.code;
	m.turn = p.turn;
	return m;
}

bool passed(float prev, float cur, float f) { return cur > prev ? (prev < f && f <= cur) : (prev < f || f <= cur); }

int stepCrossed(const std::array<int32_t, 4>& steps, float prev, float cur, bool reverse) {
	if (cur == prev) return -1;
	// Negation makes a descending stride advance through the same loop test.
	const float direction = reverse ? -1.0f : 1.0f;
	for (int i = 0; i < 4; ++i) {
		const int f = steps[i] - 1;
		if (f == 0) break;
		if (f < 0) continue;
		if (passed(direction * prev, direction * cur, direction * float(f))) return i;
	}
	return -1;
}

bool stepLeft(int index, bool firstStepRight) { return ((index & 1) == 0) != firstStepRight; }

void facePrint(Sole& s, float fx, float fy) {
	// The original's pi - acos(dir.y), negated for dir.x < 0. The cell's top (sin, -cos) is its toe.
	if (fx == 0.0f && fy == 0.0f) return;
	s.angle = std::atan2(fy, fx) + 1.5707963267948966f;
}

Sole sole(const std::vector<Vec3>& points, float forwardX, float forwardY) {
	Sole s;
	if (points.empty()) return s;
	const float len = std::sqrt(forwardX * forwardX + forwardY * forwardY);
	float fx = 0.0f, fy = -1.0f;  // a degenerate facing: Vector2.UP
	if (len > 1e-6f) {
		fx = forwardX / len;
		fy = forwardY / len;
	}
	const float ax = fy, ay = -fx;  // across = (forward.y, -forward.x)
	float bottom = INFINITY;
	for (const Vec3& p : points) bottom = std::min(bottom, p.z);
	float loA = INFINITY, loF = INFINITY, hiA = -INFINITY, hiF = -INFINITY;
	for (const Vec3& p : points) {
		if (p.z > bottom + 0.035f) continue;
		const float a = p.x * ax + p.y * ay, f = p.x * fx + p.y * fy;
		loA = std::min(loA, a);
		hiA = std::max(hiA, a);
		loF = std::min(loF, f);
		hiF = std::max(hiF, f);
	}
	const float midA = (loA + hiA) * 0.5f, midF = (loF + hiF) * 0.5f;
	s.valid = true;
	s.x = ax * midA + fx * midF;
	s.y = ay * midA + fy * midF;
	s.w = std::clamp((hiA - loA) * 0.5f, 0.025f, 0.32f);
	s.h = std::clamp((hiF - loF) * 0.5f, 0.045f, 0.46f);
	facePrint(s, fx, fy);
	s.height = bottom;
	return s;
}

Sole print(const Sole& contact, const std::vector<Vec3>& posed, const std::vector<Vec3>& rest, float scaleAcross, float scaleAlong) {
	Sole s = contact;
	if (!s.valid || rest.empty() || posed.empty()) return s;
	float rx0 = INFINITY, rx1 = -INFINITY, ry0 = INFINITY, ry1 = -INFINITY;
	for (const Vec3& p : rest) {
		rx0 = std::min(rx0, p.x);
		rx1 = std::max(rx1, p.x);
		ry0 = std::min(ry0, p.y);
		ry1 = std::max(ry1, p.y);
	}
	// The contact's facing, back from its angle (facing angle + pi / 2), and its across axis.
	const float fx = std::sin(s.angle), fy = -std::cos(s.angle), ax = fy, ay = -fx;
	float loA = INFINITY, loF = INFINITY, hiA = -INFINITY, hiF = -INFINITY;
	for (const Vec3& p : posed) {
		const float a = p.x * ax + p.y * ay, f = p.x * fx + p.y * fy;
		loA = std::min(loA, a);
		hiA = std::max(hiA, a);
		loF = std::min(loF, f);
		hiF = std::max(hiF, f);
	}
	const float midA = (loA + hiA) * 0.5f, midF = (loF + hiF) * 0.5f;
	s.x = ax * midA + fx * midF;
	s.y = ay * midA + fy * midF;
	s.w = std::clamp((rx1 - rx0) * 0.5f * std::fabs(scaleAcross), 0.025f, 0.32f);
	s.h = std::clamp((ry1 - ry0) * 0.5f * std::fabs(scaleAlong), 0.045f, 0.46f);
	return s;
}

int poolUnder(const std::vector<const Mark*>& blood, float x, float y, float w, float h) {
	const float r = (w + h) * 0.5f;
	for (const Mark* p : blood)
		if (p && !p->splash && (p->x - x) * (p->x - x) + (p->y - y) * (p->y - y) <= (p->a + r) * (p->a + r)) return p->blood;
	return -1;
}

Mark footprint(const PrintRow& row, float x, float y, float w, float h, float angle, int code, int bloody) {
	Mark m;
	m.foot = true;
	m.x = x;
	m.y = y;
	m.a = w;
	m.b = h;
	m.angle = angle;
	m.life = row.life;
	m.fade = row.fade;
	m.alpha0 = row.alpha;
	m.code = code;
	m.blood = bloody;
	return m;
}

std::array<float, 4> footCell(int code) {
	return {float(code >> 16) * 0.0625f + float(code & 7) * 0.125f, float((code & 0xffff) >> 3) * 0.125f, 0.0625f, 0.125f};
}

bool scorch(const PrintRow& row, float x, float y, float a, float b, float angle, float strength, int r, Mark& out) {
	if (!(strength > 0.0f) || row.life <= 0 || row.fade <= 0) return false;
	out = Mark();
	out.foot = true;
	out.x = x;
	out.y = y;
	out.a = a;
	out.b = b;
	out.angle = angle;
	out.life = row.life;
	out.fade = row.fade;
	out.alpha0 = strength;
	out.code = r & 3;
	out.turn = r & 3;
	return true;
}

std::array<float, 4> scorchCell(int r) {
	return {float(r & 1) * 0.5f, float((r >> 1) & 1) * 0.5f, 0.5f, 0.5f};
}

ScorchShape wallScorch(Vec3 v130, float size) {
	const float h = size * 0.5f + 0.3f;
	return {std::sqrt(v130.x * v130.x + v130.y * v130.y) + h, h, std::atan2(v130.y, v130.x)};
}

void afterStep(Feet& feet, int found, uint32_t draw) {
	if (feet.left < 1) feet.bloody = -1;
	else --feet.left;
	if (found >= 0) {
		feet.bloody = found;
		feet.left = int(draw % 4u) + 4;
	}
}

float hitJitter(float unitSize, uint32_t draw) {
	const float big = std::min(unitSize, 1.0f);
	const int k = std::max(int(std::lround(big * 100.0f)), 1);
	return float(draw % uint32_t(k)) * 0.02f - big;
}
}  // namespace marks

namespace waves {
namespace {
float f32(double v) { return float(v); }
}  // namespace

void State::setWind(const Vec3& direction, float strength) {
	force = std::clamp(strength, 0.0f, 1.0f);
	amplitude = f32(0.30000001192092896 * force);
	delta = f32(-0.14959967136383057 * force);
	double x = direction.x, y = direction.y, z = direction.z;
	const double norm = std::sqrt(x * x + y * y + z * z);
	if (norm != 0.0) {
		x = f32(x / norm);
		y = f32(y / norm);
	}
	const double factor = 3.1415927410125732 * 0.5002501606941223 + std::asin(1.0 - force);
	gradX = f32(0.4487989842891693 * x * factor);
	gradY = f32(0.4487989842891693 * y * factor);
}

void State::advance(double dt) {
	acc += dt;
	while (acc >= Tick) {
		acc -= Tick;
		++ticks;
		phase = f32(double(phase) + delta);
	}
}

std::vector<float> phaseGrid(uint32_t seed) {
	std::vector<float> g(33 * 33, 0.0f);
	uint32_t state = seed;
	auto next = [&state]() {
		state = state * 0x343fdu + 0x269ec3u;
		return int((state >> 16) & 0x7fff);
	};
	for (int i = 0; i < 40; ++i) {
		const double cx = next() % 33, cy = next() % 33;
		const double radius = next() % 5 + 1, r2 = radius * radius;
		for (int y = 0; y < 33; ++y)
			for (int x = 0; x < 33; ++x) {
				const double d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
				if (d2 < r2) g[size_t(y * 33 + x)] = f32(double(g[size_t(y * 33 + x)]) + (1.0 - d2 / r2) * 3.1415927410125732 * 0.5);
			}
	}
	// The grid tiles: opposite edges and the corners share their average.
	for (int i = 1; i < 32; ++i) {
		const float a = f32((double(g[size_t(i)]) + g[size_t(1056 + i)]) * 0.5);
		g[size_t(i)] = g[size_t(1056 + i)] = a;
		const float b = f32((double(g[size_t(i * 33)]) + g[size_t(i * 33 + 32)]) * 0.5);
		g[size_t(i * 33)] = g[size_t(i * 33 + 32)] = b;
	}
	const float corner = f32((double(g[1056]) + g[1088] + g[32] + g[0]) * 0.25);
	g[0] = g[32] = g[1056] = g[1088] = corner;
	return g;
}

float sine(float angle) {
	const double v = f32(double(angle) * (256.0 / 3.141592653589793));
	const double lo = std::floor(v);
	const double fraction = v - lo;
	long long i = (long long)lo;
	if (!(fraction < 0.5 || (fraction == 0.5 && (i & 1) == 0))) ++i;
	return f32(std::sin(double(i & 511) * 3.141592653589793 / 256.0));
}

float vertexSine(const State& s, const Vec3& base, float wave, float phase) {
	const double tau = Tau;
	const float travelling = f32(std::fmod(tau + double(base.x) * s.gradX + double(base.y) * s.gradY, tau));
	const float temporal = f32(std::fmod(double(s.phase) * wave, tau));
	const float p = f32(double(travelling) + temporal);
	return sine(f32(double(p) + phase));
}

Vec3 vertex(const State& s, const Vec3& base, int cellX, int cellY, int kind, float wave, float phase, bool negativeDepth) {
	const float sn = vertexSine(s, base, wave, phase);
	const float a = f32(double(s.amplitude) * wave);
	if (kind == 4)
		return negativeDepth ? Vec3{f32(base.x + double(sn) * a), f32(base.y + double(sn) * a), base.z} : base;
	const float t = f32(double(f32(s.timeTicks())) * double(0.05f));
	return {f32(base.x + double(sine(f32(cellX * double(0.7853981f) + t))) * a * 3.0),
		f32(base.y + double(sine(f32(cellY * double(0.7853981f) + t))) * a * 3.0), f32(base.z + double(sn) * a * 0.25)};
}

int specular(float sn, float force, float wave, float colour) {
	if (sn < 0.0f) return 0;
	// terrain.gd wave_specular: the native FISTP's nearest-even bytes, wrapped.
	// In float, as the shader: sine x (wind x wave x 50 x colour).
	const float k = f32(f32(f32(force * wave) * 50.0f) * colour);
	const double m = std::nearbyint(double(f32(sn * k)));
	return int(std::fmod(m, 256.0));
}
}  // namespace waves

namespace weather {
const std::array<int32_t, 32> RainTab = {17, 43, 456, 942, 32, 234, 865, 95, 321, 47, 909, 284, 543, 396, 193, 120,
	98, 784, 633, 10, 259, 77, 118, 66, 921, 849, 356, 80, 475, 235, 213, 826};
const std::array<int32_t, 32> SnowTab = {5417, 2343, 34456, 12942, 8832, 12234, 45865, 8395, 45321, 8847, 99009, 55284,
	76543, 45396, 12193, 98120, 6798, 79784, 11633, 5710, 54259, 3477, 78118, 1266, 97821, 80949,
	35786, 8780, 78475, 72235, 34213, 92826};
namespace {
constexpr double Pi = 3.141592653589793;
// GLSL int(roundEven(v)); out-of-range values (undefined in GLSL) clamp.
int32_t roundEvenInt(float v) {
	const double r = std::nearbyint(double(v));
	if (!(r > -2147483648.0)) return std::numeric_limits<int32_t>::min();
	if (r > 2147483647.0) return std::numeric_limits<int32_t>::max();
	return int32_t(r);
}
// 32-bit wrapping int arithmetic, as GLSL.
int32_t mulW(int32_t a, int32_t b) { return int32_t(uint32_t(a) * uint32_t(b)); }
int32_t addW(int32_t a, int32_t b) { return int32_t(uint32_t(a) + uint32_t(b)); }
float glslMod(float x, float y) { return x - y * std::floor(x / y); }
// Weather.tick / FxRainSnow._process: (1 - cos(f pi)) / 2 (fading in) or
// (1 + cos(f pi)) / 2 (to 0) while f = (now - start) / fade <= 1.
bool fadeLevel(const Shown& s, float now, double& level) {
	if (s.fade == 0.0f) return false;
	const double f = (double(now) - s.start) / s.fade;
	if (f > 1.0) return false;
	const double c = std::cos(f * Pi);
	level = (s.target == 0 ? c + 1.0 : 1.0 - c) * 0.5;
	return true;
}
}  // namespace

int zoneType(const std::string& weather) {
	const std::string w = lower(weather);
	return w == "none" ? 0 : w == "snow" ? 2 : w == "tornado" ? 3 : 1;
}

HostStep hostTick(Host& host, int& countdown, int type, int tick, bool gameZone, const std::function<uint32_t()>& rand) {
	HostStep out;
	if ((tick & 0x3f) != 3 || !gameZone) return out;
	if (type != 0 && type != 3) {
		--countdown;
		if (countdown < 1) {
			if (host.state == 0) {
				if (rand() % 0x65u == 0) {
					countdown = 10;
					host.state = type == 1 ? 1 : 2;
					out.changed = true;
				}
			} else if (rand() % 0x1fu == 0) {
				countdown = 10;
				host.state = 0;
				out.changed = true;
			}
			if (out.changed) out.fade = type == 1 ? 20.0f : 40.0f;
		}
	}
	// (type 3: the tornado objects are world gameplay, game/tornado.gd.)
	if (host.state == 1 && host.lastStrike + 0x14 < tick) {
		host.lastStrike = tick;
		out.strike = true;
	}
	return out;
}

float randf(uint32_t r) { return std::ldexp(float(r), -32); }

Strike strike(const std::function<uint32_t()>& rand, const std::function<float(float, float)>& groundAt) {
	// _strike / _strike_at, in GDScript's double between the draws.
	const double x = double(randf(rand())) * 508.0 + 2.0;
	const double y = double(randf(rand())) * 508.0 + 2.0;
	const double z = double(groundAt(float(x), float(y))) - 5.0;
	const double tx = x + double(randf(rand())) * 4.0 - 2.0;
	const double ty = y + double(randf(rand())) * 4.0 - 2.0;
	Strike s;
	s.x = float(x);
	s.y = float(y);
	s.z = float(z);
	s.tx = float(tx);
	s.ty = float(ty);
	s.tz = float(z + 40.0);
	s.thunderOnly = (rand() & 3u) == 0;
	s.sound = int(rand() % (s.thunderOnly ? 4u : 3u)) + 1;
	return s;
}

std::string strikeSound(const Strike& s) {
	return std::string(s.thunderOnly ? "nature\\thunder\\" : "nature\\lightning\\") + std::to_string(s.sound) + ".wav";
}

void onEvent(Shown& s, int w, float fade, float now) {
	s.target = w;
	if (s.shown == 0) s.shown = w;
	s.start = now;
	s.fade = fade;
}

void tick(Shown& s, float now) {
	double level = 0;
	if (s.shown == 0 || fadeLevel(s, now, level)) return;
	s.shown = s.target;
	s.fade = 0;
}

bool onRainEvent(RainLoop& l, int w) {
	// 0x4e3fc0: the old handle stops when w != 0; rain starts a new one.
	if (w != 0) l.on = false;
	if (w == 1) l.on = true;
	return w == 1;
}

float rainVolume(RainLoop& l, const Shown& s, float now) {
	if (!l.on) return 0.0f;
	// 0x4e40b0: inside the fade the volume is the fade level; after it, rain stands at 100 and nothing shown stops.
	double level = 0;
	if (fadeLevel(s, now, level)) return float(level);
	if (s.shown == 0) {
		l.on = false;
		return 0.0f;
	}
	return s.target == 1 ? 1.0f : 0.0f;
}

int density(const Shown& s, float now) {
	if (s.shown == 0) return 0;
	double level = 0;
	return fadeLevel(s, now, level) ? int(std::lround(level * 64.0)) : 64;
}

float precipitation(const Shown& s, float now, int mode) {
	if (s.shown != mode) return 0.0f;
	if (s.fade <= 0.0f) return s.target == mode ? 1.0f : 0.0f;
	const float f = std::clamp((now - s.start) / s.fade, 0.0f, 1.0f);
	const float amount = (1.0f - std::cos(f * float(Pi))) * 0.5f;
	return s.target == mode ? amount : 1.0f - amount;
}

std::array<int, 81> gridOffsets() {
	std::array<int, 81> o{};
	size_t n = 0;
	for (int i = 40; i > 0; --i) {
		o[n++] = i;
		o[n++] = -i;
	}
	o[80] = 0;
	return o;
}

Drop drop(int mode, int ox, int oy, const Vec3& cam, const Vec3& wind, float tNow, int density) {
	// The SHADER's vertex(): float and wrapping 32-bit int as in GLSL.
	const bool rain = mode == 1;
	const float vz = wind.z - (rain ? 0.5f : 0.1f);
	const float f13 = (cam.z - 40.0f) / vz;
	const int32_t ix = addW(roundEvenInt((cam.x - wind.x * f13) * 2.0f), ox);
	const int32_t iy = addW(roundEvenInt((cam.y - wind.y * f13) * 2.0f), oy);
	const int32_t cell = (rain ? RainTab : SnowTab)[size_t(addW(mulW(ix, ix), iy) & 31)];
	const int32_t h = (rain ? addW(addW(cell, mulW(ix, 0xac)), mulW(iy, 0xd))
		: addW(addW(cell, mulW(ix, -0x7570)), mulW(iy, 0x45b3))) & 0xffff;
	const float period = rain ? 200.0f : 1000.0f;
	const float t = float(h) + tNow;
	const int32_t u = roundEvenInt(t / period);
	Drop d;
	d.on = (u & 63) < density;
	const float tt = t - float(u) * period;
	const float hi = cam.z + 30.0f;
	const float lo = std::max(cam.z - 30.0f, 0.0f);
	float z = tt * vz + 40.0f;
	if (rain) {
		if (z > hi) z -= std::ceil((z - hi) / 60.0f) * 60.0f;
		if (z < lo) z += std::ceil((lo - z) / 60.0f) * 60.0f;
	} else if (z < lo || z > hi) {
		d.on = false;
	}
	const float x = float((mulW(u, -0x3b) & 0xff) - 0x80) * 0.5f * 0.0078125f + tt * wind.x + float(ix) * 0.5f;
	const float y = float((mulW(u, 0x43) & 0xff) - 0x80) * 0.5f * 0.0078125f + tt * wind.y + float(iy) * 0.5f;
	d.frame = u & 3;
	z += float((mulW(u, -0x7f) & 0xff) - 0x80) * 10.0f * 0.0078125f;
	if (rain) {
		d.x = x;
		d.y = y;
		d.z = z;
		return d;
	}
	static const std::array<Curve, 5> c = snowCurves();
	d.x = x + curve(c[0], z) + curve(c[1], glslMod(x + 1000.0f, 50.0f));
	d.y = y + curve(c[2], z) + curve(c[3], glslMod(y + 1000.0f, 50.0f));
	d.z = z + curve(c[4], z);
	return d;
}

std::array<Vec3, 3> rainCorners(const Drop& d, int ox, int oy, const Vec3& wind) {
	Vec3 p0{d.x, d.y, d.z};
	Vec3 p1 = p0;
	if (std::abs(oy) < std::abs(ox)) {
		const float s = ox < 0 ? -0.033f : 0.033f;
		p0.y += s;
		p1.y -= s;
	} else {
		const float s = oy < 1 ? 0.033f : -0.033f;
		p0.x += s;
		p1.x -= s;
	}
	const float vz = wind.z - 0.5f;
	const float wl = std::sqrt(wind.x * wind.x + wind.y * wind.y + vz * vz);
	const Vec3 p2{d.x - wind.x / wl, d.y - wind.y / wl, d.z + 1.0f};
	return {p0, p1, p2};
}

std::array<Curve, 5> snowCurves(int seed) {
	// curve_coefficients: double arithmetic between the PackedFloat32Array stores.
	std::array<Curve, 5> rows{};
	uint32_t state = uint32_t(seed);
	auto next = [&state]() {
		state = state * 0x343fdu + 0x269ec3u;
		return int((state >> 16) & 0x7fff);
	};
	const double blend = double(0.3f);
	const int order[5] = {0, 2, 1, 3, 4};
	for (int row : order) {
		std::array<float, 129> a{};
		for (size_t i = 0; i < 128; ++i) a[i] = float(next() - 0x3fff);
		for (size_t i = 1; i < 128; ++i) a[i] = float(double(a[i]) * blend + double(a[i - 1]) * (1.0 - blend));
		// The reverse pass reads the zeroed slot a[128] (4e3980).
		for (size_t i = 127; i > 1; --i) a[i] = float(double(a[i]) * blend + double(a[i + 1]) * (1.0 - blend));
		for (size_t i = 0; i < 0x6c; ++i) a[i] = a[i + 0x14];
		double ss = 0;
		for (size_t i = 0; i < 128; ++i) ss += double(a[i]) * a[i];
		const double k = 0.5 / std::sqrt(ss / 128.0);
		for (size_t i = 0; i < 128; ++i) a[i] = float(double(a[i]) * k);
		Curve& c = rows[size_t(row)];
		for (size_t i = 0; i < 127; ++i) {
			const double m1 = i == 0 ? double(a[1]) - a[0] : (double(a[i + 1]) - a[i - 1]) * 0.5;
			const double m2 = i == 126 ? double(a[127]) - a[126] : (double(a[i + 2]) - a[i]) * 0.5;
			const double d = float((double(a[i + 1]) - a[i] - m1) * 2.0);
			const double c3 = m2 - m1 - d;
			c[i * 4] = a[i];
			c[i * 4 + 1] = float(m1);
			c[i * 4 + 2] = float((d - c3 * 2.0) * 0.5);
			c[i * 4 + 3] = float(c3);
		}
	}
	return rows;
}

float curve(const Curve& row, float a) {
	if (!(a > -1.0f && a < 124.0f)) return 0.0f;  // int(a) outside 0..123
	const int i = int(a);  // __ftol truncates
	const float f = a - float(i);
	const float* c = &row[size_t(i) * 4];
	return ((c[3] * f + c[2]) * f + c[1]) * f + c[0];
}
namespace tornado {
int add(State& s, Vec2 p, Vec2 v, int life, int age) {
	One t;
	t.id = s.nextId++;
	t.p = p;
	t.v = v;
	t.life = life;
	t.age = std::max(age, 0);
	s.list.push_back(t);
	return t.id;
}

bool validReplica(const std::vector<float>& rows) {
	if (rows.size() % ReplicaRow || rows.size() / ReplicaRow > size_t(MaxReplica)) return false;
	std::vector<int> ids;
	for (size_t i = 0; i < rows.size(); i += ReplicaRow) {
		for (size_t k = 0; k < size_t(ReplicaRow); ++k)
			if (!std::isfinite(rows[i + k]) || std::fabs(rows[i + k]) > 1.0e6f) return false;
		const float id = rows[i];
		if (id < 1.0f || id != std::floor(id) || rows[i + 5] < 0.0f || rows[i + 6] < 0.0f) return false;
		if (std::fabs(rows[i + 3]) > 10.0f || std::fabs(rows[i + 4]) > 10.0f) return false;
		if (std::find(ids.begin(), ids.end(), int(id)) != ids.end()) return false;
		ids.push_back(int(id));
	}
	return true;
}

ReplicaStep applyReplica(State& s, const std::vector<float>& rows) {
	ReplicaStep out;
	if (!validReplica(rows)) return out;
	std::vector<One> next;
	for (size_t i = 0; i < rows.size(); i += ReplicaRow) {
		One t;
		t.id = int(rows[i]);
		t.p = {rows[i + 1], rows[i + 2]};
		t.v = {rows[i + 3], rows[i + 4]};
		t.life = int(rows[i + 5]);
		t.age = int(rows[i + 6]);
		const bool known = std::any_of(s.list.begin(), s.list.end(), [&](const One& o) { return o.id == t.id; });
		if (!known) out.added.push_back(t.id);
		s.nextId = std::max(s.nextId, t.id + 1);
		next.push_back(t);
	}
	for (const One& o : s.list)
		if (std::none_of(next.begin(), next.end(), [&](const One& t) { return t.id == o.id; })) out.removed.push_back(o.id);
	s.list = std::move(next);
	return out;
}

void advanceReplica(State& s) {
	++s.tick;
	for (One& t : s.list) {
		t.p.x += t.v.x;
		t.p.y += t.v.y;
		if (t.life > 0) --t.life;
		++t.age;
	}
}

Step tick(State& s, bool gameZone, const Probe& probe, const std::function<uint32_t()>& rand) {
	Step out;
	++s.tick;
	if (!s.on && s.list.empty()) return out;
	if (s.on && (s.tick & RunMask) == RunAt && gameZone && probe.ground) {
		// _spawn: the draws in Godot's order, each refusal ends the attempt.
		const double px = double(rand()) / 8388608.0, py = double(rand()) / 8388608.0;
		const Vec2 p{float(px), float(py)};
		const int g = probe.ground(p);
		if ((g == 3 || g == 1) && !(probe.wet && probe.wet(p))) {
			const double dx = double(rand()) * 3.259629011913116e-08 - 70.0, dy = double(rand()) * 3.259629011913116e-08 - 70.0;
			const Vec2 to{float(px + dx), float(py + dy)};
			if (dx * dx + dy * dy > 900.0 && (!probe.maxStep || probe.maxStep(p, to) < 1.0)) {
				const double speed = double(rand()) * 9.313226580990458e-11 * 0.12 + 0.096;
				const double dist = std::sqrt(dx * dx + dy * dy);
				out.added.push_back(add(s, p, Vec2{float(dx * speed / dist), float(dy * speed / dist)}, std::max(int(std::llround(dist / speed)), 0)));
			}
		}
	}
	for (size_t i = 0; i < s.list.size();) {
		One& t = s.list[i];
		t.p.x += t.v.x;
		t.p.y += t.v.y;
		++t.age;
		if (t.life > 20 && (t.life & 7) == 0) out.hits.push_back(t.p);
		if (--t.life < 0) {
			out.removed.push_back(t.id);
			s.list.erase(s.list.begin() + std::ptrdiff_t(i));
		} else {
			++i;
		}
	}
	return out;
}
}  // namespace tornado
}  // namespace weather

}  // namespace ei
