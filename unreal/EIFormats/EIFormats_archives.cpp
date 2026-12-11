#include "EIFormats_archives.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>

namespace ei::archives {
namespace {
inline uint16_t ArchiveU16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
inline uint32_t ArchiveU32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
inline uint64_t ArchiveU64(const uint8_t* p) { return uint64_t(ArchiveU32(p)) | uint64_t(ArchiveU32(p + 4)) << 32; }
std::string ArchiveLower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return c < 128 ? char(std::tolower(c)) : char(c); });
	return s;
}
// Well-formed UTF-8 without overlong forms or surrogates; counts the code points.
bool ArchiveUtf8(const std::string& s, size_t& points) {
	points = 0;
	for (size_t i = 0; i < s.size();) {
		const unsigned char c = s[i++];
		uint32_t cp = c;
		int extra = 0;
		if (c >= 0x80) {
			if (c >= 0xc2 && c <= 0xdf) { extra = 1; cp = c & 31; }
			else if (c >= 0xe0 && c <= 0xef) { extra = 2; cp = c & 15; }
			else if (c >= 0xf0 && c <= 0xf4) { extra = 3; cp = c & 7; }
			else return false;
			if (i + size_t(extra) > s.size()) return false;
			for (int k = 0; k < extra; ++k) {
				const unsigned char d = s[i++];
				if ((d & 0xc0) != 0x80) return false;
				cp = (cp << 6) | (d & 63);
			}
			if ((extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
		}
		++points;
	}
	return true;
}
// A name's case fold for duplicate checks: ASCII, Latin-1, Latin Extended-A, Greek and Cyrillic capitals to their
// small letters (AUD-b4729a8: "Ä.mmp" and "ä.mmp" are one file on a case-insensitive disk). Not valid UTF-8: bytes.
std::string ArchiveFold(const std::string& s) {
	size_t points = 0;
	if (!ArchiveUtf8(s, points)) return ArchiveLower(s);
	std::string out;
	out.reserve(s.size());
	const auto put = [&out](uint32_t cp) {
		if (cp < 0x80) out.push_back(char(cp));
		else if (cp < 0x800) { out.push_back(char(0xc0 | (cp >> 6))); out.push_back(char(0x80 | (cp & 63))); }
		else if (cp < 0x10000) { out.push_back(char(0xe0 | (cp >> 12))); out.push_back(char(0x80 | ((cp >> 6) & 63))); out.push_back(char(0x80 | (cp & 63))); }
		else { out.push_back(char(0xf0 | (cp >> 18))); out.push_back(char(0x80 | ((cp >> 12) & 63))); out.push_back(char(0x80 | ((cp >> 6) & 63))); out.push_back(char(0x80 | (cp & 63))); }
	};
	for (size_t i = 0; i < s.size();) {
		const unsigned char c = s[i++];
		uint32_t cp = c;
		int extra = c < 0x80 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
		if (extra) cp = c & (extra == 1 ? 31 : extra == 2 ? 15 : 7);
		for (int k = 0; k < extra; ++k) cp = (cp << 6) | (uint8_t(s[i++]) & 63);
		if (cp >= 'A' && cp <= 'Z') cp += 32;
		else if (cp >= 0xc0 && cp <= 0xde && cp != 0xd7) cp += 32;
		else if (((cp >= 0x100 && cp <= 0x137) || (cp >= 0x14a && cp <= 0x177)) && !(cp & 1)) cp += 1;
		else if (cp >= 0x139 && cp <= 0x148 && (cp & 1)) cp += 1;
		else if (cp == 0x178) cp = 0xff;
		else if ((cp == 0x179 || cp == 0x17b || cp == 0x17d)) cp += 1;
		else if (cp >= 0x391 && cp <= 0x3ab && cp != 0x3a2) cp += 32;
		else if (cp >= 0x410 && cp <= 0x42f) cp += 32;
		else if (cp >= 0x400 && cp <= 0x40f) cp += 80;
		put(cp);
	}
	return out;
}
}  // namespace

bool safePath(const std::string& name) {
	size_t points = 0;
	if (name.empty() || !ArchiveUtf8(name, points) || points > 240) return false;
	if (name.front() == '/') return false;
	for (const unsigned char c : name) {
		if (c < 32 || c == 127 || c == '\\' || c == ':' || c == '<' || c == '>' || c == '"' || c == '|' || c == '?' || c == '*') return false;
	}
	size_t start = 0;
	while (start <= name.size()) {
		size_t slash = name.find('/', start);
		if (slash == std::string::npos) slash = name.size();
		const std::string part = name.substr(start, slash - start);
		if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ') return false;
		const std::string stem = ArchiveLower(part.substr(0, part.find('.')));
		if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") return false;
		if (stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '1' && stem[3] <= '9') return false;
		start = slash + 1;
	}
	return true;
}

std::filesystem::path fromUtf8(const std::string& name) {
	return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(name.data()), name.size()));
}

std::string toUtf8(const std::filesystem::path& path) {
	const std::u8string text = path.generic_u8string();
	return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

bool writeFile(const std::filesystem::path& path, const uint8_t* data, size_t size) {
	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);
	if (ec) return false;
	auto pending = path;
	pending += ".pending";
	{
		std::ofstream f(pending, std::ios::binary | std::ios::trunc);
		if (!f) return false;
		if (size) f.write(reinterpret_cast<const char*>(data), std::streamsize(size));
		f.flush();
		if (!f) {
			f.close();
			std::filesystem::remove(pending, ec);
			return false;
		}
	}
	std::filesystem::rename(pending, path, ec);
	if (ec) {
		std::filesystem::remove(pending, ec);
		return false;
	}
	return true;
}

FileSource::FileSource(const std::filesystem::path& path) {
#ifdef _WIN32
	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"rb") != 0) f = nullptr;
#else
	FILE* f = std::fopen(path.c_str(), "rb");
#endif
	if (!f) return;
	std::error_code ec;
	size_ = std::filesystem::file_size(path, ec);
	if (ec) {
		std::fclose(f);
		return;
	}
	handle_ = f;
}

FileSource::~FileSource() {
	if (handle_) std::fclose(static_cast<FILE*>(handle_));
}

size_t FileSource::read(uint64_t offset, void* into, size_t count) {
	if (!handle_ || offset > size_ || count == 0) return 0;
	FILE* f = static_cast<FILE*>(handle_);
#ifdef _WIN32
	if (_fseeki64(f, int64_t(offset), SEEK_SET) != 0) return 0;
#else
	if (fseeko(f, off_t(offset), SEEK_SET) != 0) return 0;
#endif
	return std::fread(into, 1, count, f);
}

bool FileSource::read(uint64_t offset, size_t count, Bytes& out) {
	out.clear();
	if (offset > size_ || count > size_ - offset) return false;
	out.resize(count);
	if (count && read(offset, out.data(), count) != count) {
		out.clear();
		return false;
	}
	return true;
}

// ------------------------------------------------------------------- ZIP ----
ZipIndex zipInspect(const std::filesystem::path& path, uint64_t limit, uint64_t fileLimit) {
	ZipIndex index;
	FileSource file(path);
	if (!file.ok() || file.size() < 22 || file.size() > limit) {
		index.error = "Package cannot be read or is too large.";
		return index;
	}
	const uint64_t length = file.size();
	index.length = length;
	const uint64_t tailAt = length > 65557 ? length - 65557 : 0;
	Bytes tail;
	if (!file.read(tailAt, size_t(length - tailAt), tail)) {
		index.error = "Package cannot be read or is too large.";
		return index;
	}
	int64_t end = -1;
	for (int64_t i = int64_t(tail.size()) - 22; i >= 0; --i) {
		if (ArchiveU32(&tail[size_t(i)]) == 0x06054b50 && uint64_t(i) + 22 + ArchiveU16(&tail[size_t(i) + 20]) == tail.size()) {
			end = i;
			break;
		}
	}
	if (end < 0) {
		index.error = "Invalid ZIP directory.";
		return index;
	}
	const uint8_t* e = &tail[size_t(end)];
	const uint32_t count = ArchiveU16(e + 10);
	const uint64_t size = ArchiveU32(e + 12), start = ArchiveU32(e + 16);
	if (ArchiveU16(e + 4) != 0 || ArchiveU16(e + 6) != 0 || ArchiveU16(e + 8) != count || count > 4096 || start + size > tailAt + uint64_t(end)) {
		index.error = "Unsupported ZIP directory.";
		return index;
	}
	Bytes directory;
	if (!file.read(start, size_t(size), directory)) {
		index.error = "Damaged ZIP directory.";
		return index;
	}
	std::set<std::string> seen;
	size_t at = 0;
	for (uint32_t i = 0; i < count; ++i) {
		if (at + 46 > directory.size() || ArchiveU32(&directory[at]) != 0x02014b50) {
			index.error = "Damaged ZIP directory.";
			return index;
		}
		const uint8_t* h = &directory[at];
		const uint16_t flags = ArchiveU16(h + 8), method = ArchiveU16(h + 10);
		const uint32_t compressed = ArchiveU32(h + 20), unpacked = ArchiveU32(h + 24);
		const size_t nameSize = ArchiveU16(h + 28), extra = size_t(ArchiveU16(h + 30)) + ArchiveU16(h + 32);
		const uint32_t mode = (ArchiveU32(h + 38) >> 16) & 0xf000;
		const uint32_t local = ArchiveU32(h + 42);
		if ((flags & 1) || (method != 0 && method != 8) || mode == 0xa000 || ArchiveU16(h + 34) != 0 || local >= start ||
			compressed > fileLimit || unpacked > fileLimit || compressed == 0xffffffffu || unpacked == 0xffffffffu) {
			index.error = "Encrypted, linked or oversized ZIP entry.";
			return index;
		}
		if (at + 46 + nameSize + extra > directory.size()) {
			index.error = "Unpacked package exceeds the size limit.";
			return index;
		}
		const std::string raw(reinterpret_cast<const char*>(h + 46), nameSize);
		const bool isDirectory = !raw.empty() && raw.back() == '/';
		const std::string name = isDirectory ? raw.substr(0, raw.size() - 1) : raw;
		if (!safePath(name) || !seen.insert(ArchiveFold(name)).second) {
			index.error = "Unsafe or duplicate ZIP path.";
			return index;
		}
		index.total += unpacked;
		if (index.total > limit) {
			index.error = "Unpacked package exceeds the size limit.";
			return index;
		}
		if (!isDirectory) index.files[name] = ZipMember{name, method, compressed, unpacked, ArchiveU32(h + 16), local};
		at += 46 + nameSize + extra;
	}
	if (at != directory.size()) {
		index.error = "Invalid ZIP directory length.";
		return index;
	}
	const auto manifest = index.files.find("mod.json");
	if (manifest == index.files.end() || manifest->second.unpacked > ZipMaxManifest) {
		index.error = "Missing or oversized mod.json.";
		return index;
	}
	return index;
}

Bytes zipStore(const std::vector<std::pair<std::string, Bytes>>& files) {
	Bytes out, directory;
	const auto put16 = [](Bytes& b, uint32_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); };
	const auto put32 = [](Bytes& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (i * 8))); };
	for (const auto& [name, data] : files) {
		const uint32_t offset = uint32_t(out.size()), crc = codec::crc32(data), size = uint32_t(data.size());
		put32(out, 0x04034b50); put16(out, 20); put16(out, 0); put16(out, 0); put16(out, 0); put16(out, 0x21);
		put32(out, crc); put32(out, size); put32(out, size); put16(out, uint32_t(name.size())); put16(out, 0);
		out.insert(out.end(), name.begin(), name.end());
		out.insert(out.end(), data.begin(), data.end());
		put32(directory, 0x02014b50); put16(directory, 20); put16(directory, 20); put16(directory, 0); put16(directory, 0);
		put16(directory, 0); put16(directory, 0x21); put32(directory, crc); put32(directory, size); put32(directory, size);
		put16(directory, uint32_t(name.size())); put16(directory, 0); put16(directory, 0); put16(directory, 0); put16(directory, 0);
		put32(directory, 0); put32(directory, offset);
		directory.insert(directory.end(), name.begin(), name.end());
	}
	const uint32_t start = uint32_t(out.size());
	out.insert(out.end(), directory.begin(), directory.end());
	put32(out, 0x06054b50); put16(out, 0); put16(out, 0); put16(out, uint32_t(files.size())); put16(out, uint32_t(files.size()));
	put32(out, uint32_t(directory.size())); put32(out, start); put16(out, 0);
	return out;
}

std::string zipRead(FileSource& source, const ZipMember& member, Bytes& out) {
	const std::string damaged = "Damaged or empty package member: %s";
	out.clear();
	uint8_t head[30];
	if (source.read(member.local, head, 30) != 30 || ArchiveU32(head) != 0x04034b50 || (ArchiveU16(head + 6) & 1) || ArchiveU16(head + 8) != member.method) return damaged;
	const uint64_t nameSize = ArchiveU16(head + 26), extra = ArchiveU16(head + 28);
	Bytes name;
	if (!source.read(member.local + 30, size_t(nameSize), name) || std::string(name.begin(), name.end()) != member.name) return damaged;
	const uint64_t data = member.local + 30 + nameSize + extra;
	Bytes packed;
	if (!source.read(data, member.compressed, packed)) return damaged;
	if (member.method == 0) {
		if (member.compressed != member.unpacked) return damaged;
		out = std::move(packed);
	} else {
		out.reserve(member.unpacked);
		if (!codec::inflateRaw(packed.data(), packed.size(), out, member.unpacked)) return damaged;
	}
	if (out.size() != member.unpacked || codec::crc32(out) != member.crc) {
		out.clear();
		return damaged;
	}
	return {};
}

// ------------------------------------------------------------------- ISO ----
namespace {
constexpr uint64_t IsoSector = 2048;
struct IsoWalk {
	FileSource& file;
	IsoImage& image;
	std::set<uint64_t> visited;
	std::string directory(uint64_t offset, uint64_t length, const std::string& prefix, int depth) {
		if (depth > 16 || length == 0 || length > 8388608 || offset + length > file.size() || !visited.insert(offset).second)
			return "The disc image has a damaged directory.";
		Bytes data;
		if (!file.read(offset, size_t(length), data)) return "The disc image is incomplete.";
		size_t at = 0;
		while (at < length) {
			const size_t size = data[at];
			if (size == 0) {
				at = (at / IsoSector + 1) * IsoSector;
				continue;
			}
			if (size < 34 || at + size > length || at % IsoSector + size > IsoSector || size_t(data[at + 32]) + 33 > size)
				return "The disc image has a damaged directory.";
			const size_t idSize = data[at + 32];
			const uint8_t* id = &data[at + 33];
			if (!(idSize == 1 && (id[0] == 0 || id[0] == 1))) {
				std::string name(reinterpret_cast<const char*>(id), idSize);
				name = name.substr(0, name.find(';'));
				if (!name.empty() && name.back() == '.') name.pop_back();
				name = ArchiveLower(name);
				if (!safePath(name) || name.find('/') != std::string::npos) return "The disc image contains an invalid file path.";
				name = prefix.empty() ? name : prefix + "/" + name;
				const uint64_t pos = uint64_t(ArchiveU32(&data[at + 2])) * IsoSector;
				const uint64_t bytes = ArchiveU32(&data[at + 10]);
				if (pos + bytes > file.size() || data[at + 1] != 0 || data[at + 26] != 0 || data[at + 27] != 0 || (data[at + 25] & 0x80))
					return "The disc image is incomplete or uses an unsupported layout.";
				if (data[at + 25] & 2) {
					const std::string problem = directory(pos, bytes, name, depth + 1);
					if (!problem.empty()) return problem;
				} else {
					if (image.files.count(name) || image.files.size() >= 20000) return "The disc image has a damaged directory.";
					image.files[name] = IsoFile{pos, bytes};
				}
			}
			at += size;
		}
		return {};
	}
};
}  // namespace

IsoImage isoOpen(const std::filesystem::path& path) {
	IsoImage image;
	image.path = path;
	FileSource file(path);
	if (!file.ok()) {
		image.error = "Cannot open the disc image.";
		return image;
	}
	for (uint64_t sector = 16; sector < 80; ++sector) {
		Bytes header;
		if (!file.read(sector * IsoSector, size_t(IsoSector), header) || std::memcmp(&header[1], "CD001", 5) != 0 || header[6] != 1) {
			image.error = "This is not a supported ISO disc image.";
			return image;
		}
		if (header[0] == 255) break;
		if (header[0] != 1) continue;
		if (ArchiveU16(&header[128]) != IsoSector || header[156] < 34) {
			image.error = "This is not a supported ISO disc image.";
			return image;
		}
		IsoWalk walk{file, image, {}};
		image.error = walk.directory(uint64_t(ArchiveU32(&header[158])) * IsoSector, ArchiveU32(&header[166]), "", 0);
		return image;
	}
	image.error = "This is not a supported ISO disc image.";
	return image;
}

bool IsoImage::read(const std::string& name, Bytes& out, uint64_t limit) const {
	const auto it = files.find(name);
	if (it == files.end() || it->second.size > limit) return false;
	FileSource file(path);
	return file.ok() && file.read(it->second.offset, size_t(it->second.size), out);
}

// -------------------------------------------------------------------- 7z ----
namespace {
struct SzReader {
	const uint8_t* p;
	const uint8_t* end;
	bool bad = false;
	uint8_t byte() {
		if (p >= end) { bad = true; return 0; }
		return *p++;
	}
	uint64_t number() {
		const uint8_t first = byte();
		uint8_t mask = 0x80;
		uint64_t value = 0;
		for (int i = 0; i < 8; ++i) {
			if ((first & mask) == 0) {
				value |= uint64_t(first & (mask - 1)) << (8 * i);
				return value;
			}
			value |= uint64_t(byte()) << (8 * i);
			mask = uint8_t(mask >> 1);
		}
		return value;
	}
	uint32_t u32() {
		if (end - p < 4) { bad = true; p = end; return 0; }
		const uint32_t v = ArchiveU32(p);
		p += 4;
		return v;
	}
	uint64_t u64() {
		if (end - p < 8) { bad = true; p = end; return 0; }
		const uint64_t v = ArchiveU64(p);
		p += 8;
		return v;
	}
	void skip(uint64_t n) {
		if (uint64_t(end - p) < n) { bad = true; p = end; return; }
		p += n;
	}
	std::vector<bool> bits(uint64_t count) {
		std::vector<bool> out;
		if (count > uint64_t(end - p) * 8 + 8) { bad = true; return out; }
		out.resize(size_t(count));
		uint8_t mask = 0, value = 0;
		for (uint64_t i = 0; i < count; ++i) {
			if (!mask) { value = byte(); mask = 0x80; }
			out[size_t(i)] = (value & mask) != 0;
			mask = uint8_t(mask >> 1);
		}
		return out;
	}
	std::vector<bool> optionalBits(uint64_t count) {
		if (byte()) return std::vector<bool>(size_t(count), true);
		return bits(count);
	}
};

enum : uint64_t {
	SzEnd = 0, SzHeader = 1, SzMainStreams = 4, SzFilesInfo = 5, SzPackInfo = 6, SzUnpackInfo = 7, SzSubStreams = 8,
	SzSize = 9, SzCrc = 10, SzFolder = 11, SzCodersUnpackSize = 12, SzUnpackStream = 13, SzEmptyStream = 14,
	SzEmptyFile = 15, SzAnti = 16, SzNames = 17, SzAttributes = 21, SzEncodedHeader = 23, SzDummy = 25
};
constexpr uint64_t SzCopy = 0, SzDelta = 3, SzLzma2 = 0x21, SzLzma = 0x030101, SzBcjX86 = 0x03030103, SzBcjNew = 4;
constexpr const char* SzDamaged = "The archive is damaged.";
constexpr const char* SzUnsupported = "The archive uses an unsupported compression method.";

bool szMethodKnown(uint64_t method) {
	return method == SzCopy || method == SzDelta || method == SzLzma2 || method == SzLzma || method == SzBcjX86 || method == SzBcjNew;
}

struct SzStreams {
	std::vector<SevenZipArchive::Folder> folders;
	std::vector<uint64_t> packSizes;
	uint64_t packPos = 0;
	std::vector<uint64_t> substreamCounts;
	std::vector<uint64_t> substreamSizes;
	std::vector<uint32_t> substreamCrc;
	std::vector<bool> substreamHasCrc;
};

bool szReadFolder(SzReader& r, SevenZipArchive::Folder& folder, std::string& error) {
	const uint64_t coders = r.number();
	if (r.bad || coders == 0 || coders > 8) { error = SzUnsupported; return false; }
	std::vector<SevenZipArchive::Coder> list(static_cast<size_t>(coders));
	uint64_t totalIn = 0, totalOut = 0;
	for (auto& coder : list) {
		const uint8_t flags = r.byte();
		const int idSize = flags & 15;
		if (flags & 0xC0) { error = SzDamaged; return false; }
		for (int i = 0; i < idSize; ++i) coder.method = (coder.method << 8) | r.byte();
		uint64_t in = 1, out = 1;
		if (flags & 0x10) { in = r.number(); out = r.number(); }
		if (in != 1 || out != 1) error = SzUnsupported;  // BCJ2 and other multi-stream coders
		totalIn += in;
		totalOut += out;
		if (flags & 0x20) {
			const uint64_t size = r.number();
			if (r.bad || size > 64 || size > uint64_t(r.end - r.p)) { error = SzDamaged; return false; }
			coder.props.assign(r.p, r.p + size_t(size));
			r.skip(size);
		}
		if (r.bad || totalIn > 32 || totalOut > 32) { error = SzDamaged; return false; }
	}
	if (totalOut == 0 || totalIn + 1 < totalOut) { error = SzDamaged; return false; }
	const uint64_t pairs = totalOut - 1;
	std::vector<std::pair<uint64_t, uint64_t>> bind(static_cast<size_t>(pairs));
	for (auto& b : bind) { b.first = r.number(); b.second = r.number(); }
	const uint64_t packed = totalIn - pairs;
	std::vector<uint64_t> packedIndex(static_cast<size_t>(packed));
	if (packed == 1) {
		for (uint64_t i = 0; i < totalIn; ++i) {
			if (std::none_of(bind.begin(), bind.end(), [i](const auto& b) { return b.first == i; })) packedIndex[0] = i;
		}
	} else {
		for (auto& v : packedIndex) v = r.number();
	}
	if (r.bad) { error = SzDamaged; return false; }
	folder.packedStreams = size_t(packed);
	folder.sizes.assign(size_t(totalOut), 0);
	if (!error.empty() || packed != 1) {
		// Its sizes are still read below; extraction refuses this folder.
		folder.coders.clear();
		error.clear();
		return true;
	}
	// A chain of single-stream coders, from the packed stream to the unbound output.
	std::vector<size_t> order;
	uint64_t current = packedIndex[0];
	for (uint64_t step = 0; step < coders; ++step) {
		if (current >= coders) { error = SzDamaged; return false; }
		order.push_back(size_t(current));
		const auto next = std::find_if(bind.begin(), bind.end(), [current](const auto& b) { return b.second == current; });
		if (next == bind.end()) break;
		current = next->first;
	}
	if (order.size() != coders) { error = SzDamaged; return false; }
	for (const size_t index : order) folder.coders.push_back(list[index]);
	return true;
}

bool szReadStreams(SzReader& r, SzStreams& s, const SevenZipLimits& limits, std::string& error) {
	uint64_t id = r.number();
	if (id == SzPackInfo) {
		s.packPos = r.number();
		const uint64_t count = r.number();
		if (r.bad || count > 4096) { error = SzDamaged; return false; }
		id = r.number();
		if (id == SzSize) {
			s.packSizes.resize(size_t(count));
			for (auto& v : s.packSizes) v = r.number();
			id = r.number();
		}
		while (id != SzEnd && !r.bad) {
			if (id == SzCrc) {
				const auto defined = r.optionalBits(count);
				for (bool d : defined) if (d) r.u32();
			} else { error = SzDamaged; return false; }
			id = r.number();
		}
		id = r.number();
	}
	if (id == SzUnpackInfo) {
		if (r.number() != SzFolder) { error = SzDamaged; return false; }
		const uint64_t count = r.number();
		if (r.bad || r.byte() != 0 || count > 4096) { error = SzDamaged; return false; }
		s.folders.resize(size_t(count));
		for (size_t i = 0; i < s.folders.size(); ++i) {
			if (!szReadFolder(r, s.folders[i], error)) return false;
		}
		if (r.number() != SzCodersUnpackSize) { error = SzDamaged; return false; }
		for (auto& folder : s.folders) {
			for (auto& size : folder.sizes) size = r.number();
			if (r.bad) { error = SzDamaged; return false; }
			// Chain coders all keep one length: the folder's output.
			uint64_t largest = 0;
			for (const uint64_t size : folder.sizes) {
				if (size > limits.unpacked) { error = "The archive is too large."; return false; }
				largest = std::max(largest, size);
			}
			folder.unpacked = largest;
		}
		id = r.number();
		if (id == SzCrc) {
			const auto defined = r.optionalBits(count);
			for (size_t i = 0; i < s.folders.size() && i < defined.size(); ++i) {
				if (defined[i]) { s.folders[i].hasCrc = true; s.folders[i].crc = r.u32(); }
			}
			id = r.number();
		}
		if (id != SzEnd || r.bad) { error = SzDamaged; return false; }
		id = r.number();
	}
	// Packed stream positions, in folder order.
	uint64_t at = 32 + s.packPos;
	size_t packIndex = 0;
	for (auto& folder : s.folders) {
		if (packIndex + folder.packedStreams > s.packSizes.size()) { error = SzDamaged; return false; }
		folder.packOffset = at;
		folder.packSize = s.packSizes[packIndex];
		for (size_t k = 0; k < folder.packedStreams; ++k) at += s.packSizes[packIndex++];
	}
	s.substreamCounts.assign(s.folders.size(), 1);
	if (id == SzSubStreams) {
		id = r.number();
		if (id == SzUnpackStream) {
			// The files of all folders together, as the file list's own cap: the tables below hold one entry per file
			// (PAR-18eb5d0: before, each folder alone, so 4096 folders could size tables of 81.9 M files).
			uint64_t total = 0;
			for (auto& count : s.substreamCounts) {
				count = r.number();
				if (count > limits.files) { error = SzDamaged; return false; }
				total += count;
				if (total > limits.files) { error = "The archive has too many files."; return false; }
			}
			id = r.number();
		}
		for (size_t f = 0; f < s.folders.size(); ++f) {
			uint64_t used = 0;
			const uint64_t count = s.substreamCounts[f];
			if (!count) continue;
			for (uint64_t k = 0; k + 1 < count; ++k) {
				uint64_t size = 0;
				if (id == SzSize) size = r.number();
				if (size > s.folders[f].unpacked - used) { error = SzDamaged; return false; }
				s.substreamSizes.push_back(size);
				used += size;
			}
			s.substreamSizes.push_back(s.folders[f].unpacked - used);
		}
		if (id == SzSize) id = r.number();
		size_t needed = 0;
		for (size_t f = 0; f < s.folders.size(); ++f) {
			needed += size_t(s.substreamCounts[f] == 1 && s.folders[f].hasCrc ? 0 : s.substreamCounts[f]);
		}
		s.substreamCrc.assign(s.substreamSizes.size(), 0);
		s.substreamHasCrc.assign(s.substreamSizes.size(), false);
		size_t index = 0;
		for (size_t f = 0; f < s.folders.size(); ++f) {
			if (s.substreamCounts[f] == 1 && s.folders[f].hasCrc) {
				s.substreamCrc[index] = s.folders[f].crc;
				s.substreamHasCrc[index] = true;
			}
			index += size_t(s.substreamCounts[f]);
		}
		while (id != SzEnd && !r.bad) {
			if (id == SzCrc) {
				const auto defined = r.optionalBits(needed);
				size_t bit = 0;
				index = 0;
				for (size_t f = 0; f < s.folders.size(); ++f) {
					if (s.substreamCounts[f] == 1 && s.folders[f].hasCrc) { index += 1; continue; }
					for (uint64_t k = 0; k < s.substreamCounts[f]; ++k, ++index, ++bit) {
						if (bit < defined.size() && defined[bit]) { s.substreamHasCrc[index] = true; s.substreamCrc[index] = r.u32(); }
					}
				}
			} else { error = SzDamaged; return false; }
			id = r.number();
		}
		if (r.number() != SzEnd) { error = SzDamaged; return false; }  // the end of the streams
	} else {
		for (size_t f = 0; f < s.folders.size(); ++f) {
			s.substreamSizes.push_back(s.folders[f].unpacked);
			s.substreamCrc.push_back(s.folders[f].crc);
			s.substreamHasCrc.push_back(s.folders[f].hasCrc);
		}
		if (id != SzEnd) { error = SzDamaged; return false; }
	}
	if (r.bad) { error = SzDamaged; return false; }
	return true;
}

// One folder's output, through its coders. The packed stream is read here.
std::string szDecodeFolder(FileSource& file, const SevenZipArchive::Folder& folder, Bytes& out, codec::Watch watch) {
	if (folder.coders.empty()) return SzUnsupported;
	for (const auto& coder : folder.coders) if (!szMethodKnown(coder.method)) return SzUnsupported;
	Bytes input;
	if (!file.read(folder.packOffset, size_t(folder.packSize), input)) return SzDamaged;
	uint64_t remaining = folder.unpacked;
	for (size_t i = 0; i < folder.coders.size(); ++i) {
		const auto& coder = folder.coders[i];
		// Every coder keeps the length, except the compressors, which produce the folder's own.
		remaining = folder.unpacked;
		Bytes output;
		if (coder.method == SzLzma2) {
			if (!codec::lzma2(input.data(), input.size(), output, size_t(remaining), watch)) return watch.stopped() ? "Download cancelled." : SzDamaged;
		} else if (coder.method == SzLzma) {
			if (coder.props.size() < 5 || !codec::lzmaRaw(coder.props.data(), coder.props.size(), input.data(), input.size(), output, size_t(remaining), watch))
				return watch.stopped() ? "Download cancelled." : SzDamaged;
		} else if (coder.method == SzCopy) {
			output = std::move(input);
			if (output.size() < remaining) return SzDamaged;
			output.resize(size_t(remaining));
		} else if (coder.method == SzBcjX86 || coder.method == SzBcjNew) {
			output = std::move(input);
			codec::x86Decode(output.data(), output.size());
		} else {  // delta
			const size_t distance = coder.props.empty() ? 1 : size_t(coder.props[0]) + 1;
			output = std::move(input);
			for (size_t k = distance; k < output.size(); ++k) output[k] = uint8_t(output[k] + output[k - distance]);
		}
		input = std::move(output);
	}
	if (input.size() != folder.unpacked) return SzDamaged;
	if (folder.hasCrc && codec::crc32(input) != folder.crc) return SzDamaged;
	out = std::move(input);
	return {};
}

std::string szUtf8(const uint8_t* p, size_t units) {
	std::string out;
	for (size_t i = 0; i < units; ++i) {
		uint32_t c = ArchiveU16(p + i * 2);
		if (c >= 0xD800 && c < 0xDC00 && i + 1 < units) {
			const uint32_t low = ArchiveU16(p + (i + 1) * 2);
			if (low >= 0xDC00 && low < 0xE000) {
				c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
				++i;
			}
		}
		if (c < 0x80) out.push_back(char(c));
		else if (c < 0x800) { out.push_back(char(0xC0 | c >> 6)); out.push_back(char(0x80 | (c & 63))); }
		else if (c < 0x10000) { out.push_back(char(0xE0 | c >> 12)); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
		else { out.push_back(char(0xF0 | c >> 18)); out.push_back(char(0x80 | ((c >> 12) & 63))); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
	}
	return out;
}

std::string szReadHeader(SzReader& r, SevenZipArchive& archive, const SevenZipLimits& limits) {
	std::string error;
	SzStreams streams;
	uint64_t id = r.number();
	if (id == 2) {  // archive properties
		while (true) {
			const uint64_t type = r.number();
			if (type == SzEnd || r.bad) break;
			r.skip(r.number());
		}
		id = r.number();
	}
	if (id == 3) return SzUnsupported;  // additional streams: not written by 7-Zip
	if (id == SzMainStreams) {
		if (!szReadStreams(r, streams, limits, error)) return error;
		id = r.number();
	}
	std::vector<std::string> names;
	std::vector<bool> empty, emptyFile, anti;
	std::vector<uint32_t> attributes;
	std::vector<bool> hasAttribute;
	uint64_t count = 0;
	if (id == SzFilesInfo) {
		count = r.number();
		if (r.bad || count > limits.files) return "The archive has too many files.";
		names.resize(size_t(count));
		empty.assign(size_t(count), false);
		attributes.assign(size_t(count), 0);
		hasAttribute.assign(size_t(count), false);
		while (true) {
			const uint64_t type = r.number();
			if (type == SzEnd) break;
			if (r.bad) return SzDamaged;
			const uint64_t size = r.number();
			if (r.bad || size > uint64_t(r.end - r.p)) return SzDamaged;
			SzReader field{r.p, r.p + size_t(size)};
			r.skip(size);
			if (type == SzEmptyStream) {
				empty = field.bits(count);
			} else if (type == SzEmptyFile) {
				emptyFile = field.bits(uint64_t(std::count(empty.begin(), empty.end(), true)));
			} else if (type == SzAnti) {
				anti = field.bits(uint64_t(std::count(empty.begin(), empty.end(), true)));
			} else if (type == SzNames) {
				if (field.byte() != 0) return SzUnsupported;
				for (auto& name : names) {
					const uint8_t* start = field.p;
					while (field.end - field.p >= 2 && (field.p[0] || field.p[1])) field.p += 2;
					if (field.end - field.p < 2) return SzDamaged;
					name = szUtf8(start, size_t(field.p - start) / 2);
					field.p += 2;
				}
			} else if (type == SzAttributes) {
				const auto defined = field.optionalBits(count);
				if (field.byte() != 0) return SzUnsupported;
				for (size_t i = 0; i < size_t(count) && i < defined.size(); ++i) {
					if (defined[i]) { hasAttribute[i] = true; attributes[i] = field.u32(); }
				}
			}
			if (field.bad) return SzDamaged;
		}
		id = SzEnd;
	}
	if (id != SzEnd || r.bad) return SzDamaged;
	archive.folders = streams.folders;
	// Files take the folders' substreams in order.
	std::set<std::string> seen;
	size_t folderIndex = 0, substream = 0, withinFolder = 0;
	uint64_t offset = 0, total = 0;
	while (folderIndex < streams.substreamCounts.size() && streams.substreamCounts[folderIndex] == 0) ++folderIndex;
	size_t emptyIndex = 0;
	for (size_t i = 0; i < size_t(count); ++i) {
		const bool isEmpty = empty[i];
		const bool isDirectory = isEmpty && !(emptyIndex < emptyFile.size() && emptyFile[emptyIndex]);
		const bool isAnti = isEmpty && emptyIndex < anti.size() && anti[emptyIndex];
		if (isEmpty) ++emptyIndex;
		if (isAnti) return "The archive contains an unsafe entry.";
		if (hasAttribute[i]) {
			const uint32_t a = attributes[i];
			if ((a & 0x400) || ((a & 0x8000) && ((a >> 16) & 0xf000) == 0xa000)) return "The archive contains an unsafe entry.";
		}
		std::string name = names[i];
		if (!safePath(name)) return "The archive contains an unsafe entry.";
		if (!seen.insert(ArchiveFold(name)).second) return "The archive contains an unsafe entry.";
		if (isDirectory) continue;
		SevenZipFile file;
		file.name = name;
		if (!isEmpty) {
			if (substream >= streams.substreamSizes.size() || folderIndex >= streams.folders.size()) return SzDamaged;
			file.size = streams.substreamSizes[substream];
			file.hasCrc = substream < streams.substreamHasCrc.size() && streams.substreamHasCrc[substream];
			file.crc = substream < streams.substreamCrc.size() ? streams.substreamCrc[substream] : 0;
			file.folder = int(folderIndex);
			file.offset = offset;
			total += file.size;
			if (total > limits.unpacked) return "The archive is too large.";
			offset += file.size;
			++substream;
			if (++withinFolder >= streams.substreamCounts[folderIndex]) {
				withinFolder = 0;
				offset = 0;
				++folderIndex;
				while (folderIndex < streams.substreamCounts.size() && streams.substreamCounts[folderIndex] == 0) ++folderIndex;
			}
		}
		archive.files.push_back(std::move(file));
	}
	return {};
}
}  // namespace

SevenZipArchive sevenZipOpen(const std::filesystem::path& path, const SevenZipLimits& limits) {
	SevenZipArchive archive;
	archive.path = path;
	FileSource file(path);
	static const uint8_t Signature[6] = {'7', 'z', 0xBC, 0xAF, 0x27, 0x1C};
	uint8_t head[32];
	if (!file.ok() || file.read(0, head, 32) != 32 || std::memcmp(head, Signature, 6) != 0) {
		archive.error = "This is not a 7z archive.";
		return archive;
	}
	if (codec::crc32(head + 12, 20) != ArchiveU32(head + 8)) {
		archive.error = SzDamaged;
		return archive;
	}
	const uint64_t nextOffset = ArchiveU64(head + 12), nextSize = ArchiveU64(head + 20);
	if (nextSize == 0) return archive;
	Bytes header;
	if (nextSize > limits.header || !file.read(32 + nextOffset, size_t(nextSize), header) || codec::crc32(header) != ArchiveU32(head + 28)) {
		archive.error = SzDamaged;
		return archive;
	}
	SzReader r{header.data(), header.data() + header.size()};
	uint64_t id = r.number();
	if (id == SzEncodedHeader) {
		SzStreams streams;
		std::string error;
		if (!szReadStreams(r, streams, limits, error) || streams.folders.empty()) {
			archive.error = error.empty() ? SzDamaged : error;
			return archive;
		}
		const auto& folder = streams.folders.front();
		if (folder.unpacked > limits.header) {
			archive.error = SzDamaged;
			return archive;
		}
		Bytes decoded;
		error = szDecodeFolder(file, folder, decoded, {});
		if (!error.empty()) {
			archive.error = error;
			return archive;
		}
		header = std::move(decoded);
		r = SzReader{header.data(), header.data() + header.size()};
		id = r.number();
	}
	archive.error = id == SzHeader ? szReadHeader(r, archive, limits) : std::string(SzDamaged);
	return archive;
}

std::string sevenZipExtract(const SevenZipArchive& archive, const std::filesystem::path& destination,
	const std::function<bool(const std::string&)>& wanted, codec::Watch watch) {
	if (!archive.error.empty()) return archive.error;
	FileSource file(archive.path);
	if (!file.ok()) return "Could not read the download.";
	std::map<int, std::vector<const SevenZipFile*>> byFolder;
	for (const auto& entry : archive.files) {
		if (!wanted(entry.name)) continue;
		if (entry.folder < 0) {
			if (!writeFile(destination / fromUtf8(entry.name), nullptr, 0)) return "Could not write the extracted file.";
			continue;
		}
		byFolder[entry.folder].push_back(&entry);
	}
	for (const auto& [index, entries] : byFolder) {
		if (watch.stopped()) return "Download cancelled.";
		if (index >= int(archive.folders.size())) return SzDamaged;
		Bytes data;
		const std::string error = szDecodeFolder(file, archive.folders[size_t(index)], data, watch);
		if (!error.empty()) return error;
		for (const SevenZipFile* entry : entries) {
			if (watch.stopped()) return "Download cancelled.";
			if (entry->offset > data.size() || entry->size > data.size() - entry->offset) return SzDamaged;
			if (entry->hasCrc && codec::crc32(data.data() + entry->offset, size_t(entry->size)) != entry->crc) return SzDamaged;
			if (!writeFile(destination / fromUtf8(entry->name), data.data() + entry->offset, size_t(entry->size))) return "Could not write the extracted file.";
		}
	}
	return {};
}
}  // namespace ei::archives
