#include "EIFormats_gameimport.h"
#include "EIFormats.h"
#include "EIFormats_campaignprofile.h"
#include "EIFormats_modjson.h"

#include <array>
#include <memory>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace ei::gameimport {
namespace {
inline uint16_t ImportU16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
inline uint32_t ImportU32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
inline uint64_t ImportU64(const uint8_t* p) { return uint64_t(ImportU32(p)) | uint64_t(ImportU32(p + 4)) << 32; }
std::string ImportLower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return c < 128 ? char(std::tolower(c)) : char(c); });
	return s;
}
bool ImportCreateParents(const std::filesystem::path& file) {
	std::error_code ec;
	std::filesystem::create_directories(file.parent_path(), ec);
	return !ec;
}
std::string ImportUtf16(const uint8_t* p, size_t bytes) {
	std::string out;
	for (size_t i = 0; i + 1 < bytes; i += 2) {
		uint32_t c = ImportU16(p + i);
		if (c >= 0xD800 && c < 0xDC00 && i + 3 < bytes) {
			const uint32_t low = ImportU16(p + i + 2);
			if (low >= 0xDC00 && low < 0xE000) {
				c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
				i += 2;
			}
		}
		if (c == 0) break;
		if (c < 0x80) out.push_back(char(c));
		else if (c < 0x800) { out.push_back(char(0xC0 | c >> 6)); out.push_back(char(0x80 | (c & 63))); }
		else if (c < 0x10000) { out.push_back(char(0xE0 | c >> 12)); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
		else { out.push_back(char(0xF0 | c >> 18)); out.push_back(char(0x80 | ((c >> 12) & 63))); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
	}
	return out;
}
}  // namespace

const std::vector<std::string>& requiredFiles() {
	static const std::vector<std::string> required = {"res/textures.res", "res/figures.res", "res/redress.res", "res/database.res",
		"res/texts.res", "maps/zone1.mpr", "maps/zone1.mob"};
	return required;
}

// ------------------------------------------------------------- Inno Setup ---
namespace {
constexpr size_t InnoDataEntry = 74;
constexpr uint64_t InnoHeaderLimit = 268435456;
const uint8_t InnoOffsetMagic[12] = {0x72, 0x44, 0x6c, 0x50, 0x74, 0x53, 0xcd, 0xe6, 0xd7, 0x7b, 0x0b, 0x2a};

// One setup-0 block: CRC of the next five bytes, size, compressed flag, then
// 4096-byte pieces each after its own CRC-32. All of them are checked.
bool innoBlock(archives::FileSource& file, uint64_t& at, Bytes& out) {
	uint8_t head[9];
	if (file.read(at, head, 9) != 9 || codec::crc32(head + 4, 5) != ImportU32(head)) return false;
	const uint64_t size = ImportU32(head + 4);
	const bool packed = head[8] != 0;
	if (size > InnoHeaderLimit) return false;
	Bytes raw;
	if (!file.read(at + 9, size_t(size), raw)) return false;
	at += 9 + size;
	Bytes body;
	body.reserve(raw.size());
	size_t p = 0;
	while (p + 4 < raw.size()) {
		const size_t n = std::min<size_t>(4096, raw.size() - p - 4);
		if (codec::crc32(raw.data() + p + 4, n) != ImportU32(raw.data() + p)) return false;
		body.insert(body.end(), raw.begin() + p + 4, raw.begin() + p + 4 + n);
		p += 4 + n;
	}
	if (!packed) {
		out = std::move(body);
		return true;
	}
	return codec::lzma1(body.data(), body.size(), out, -1, size_t(InnoHeaderLimit));
}

struct InnoEntry { std::string dest; uint32_t loc = 0; size_t next = 0; bool ok = false; };

// Ten strings (source, destination, font, assembly, components, tasks, languages,
// check, after, before), a 20-byte version range, then the data entry index.
InnoEntry innoEntry(const Bytes& h, size_t q, size_t chunks) {
	InnoEntry e;
	for (int k = 0; k < 10; ++k) {
		if (q + 4 > h.size()) return e;
		const uint32_t n = ImportU32(&h[q]);
		if (n > 8000 || (n % 2) || q + 4 + n > h.size()) return e;
		if (k == 1) e.dest = ImportUtf16(&h[q + 4], n);
		q += 4 + size_t(n);
	}
	q += 20;
	if (q + 23 > h.size()) return e;
	e.loc = ImportU32(&h[q]);
	if ((e.loc >= chunks && e.loc != 0xFFFFFFFFu) || h[q + 22] > 3) return e;
	e.next = q + 23;
	e.ok = true;
	return e;
}

Problem innoFindFiles(const Bytes& h, InnoSetup& setup) {
	// The longest run of well-formed entries that starts at a "{app}" destination.
	static const uint8_t App[10] = {'{', 0, 'a', 0, 'p', 0, 'p', 0, '}', 0};
	int64_t covered = -1;
	int64_t bestStart = -1;
	int bestCount = 0;
	for (size_t i = 8; i + sizeof(App) < h.size(); ++i) {
		if (h[i] != '{' || h[i + 1] != 0 || std::memcmp(&h[i], App, sizeof(App)) != 0 || int64_t(i) - 8 <= covered) continue;
		size_t q = i - 8;
		int n = 0;
		while (true) {
			const InnoEntry e = innoEntry(h, q, setup.chunks.size());
			if (!e.ok) break;
			++n;
			q = e.next;
		}
		if (n > bestCount) {
			bestCount = n;
			bestStart = int64_t(i) - 8;
		}
		if (n > 0) covered = int64_t(q);
	}
	std::set<std::string> seen;
	size_t q = size_t(bestStart < 0 ? 0 : bestStart);
	for (int k = 0; k < bestCount; ++k) {
		const InnoEntry e = innoEntry(h, q, setup.chunks.size());
		if (!e.ok) break;
		q = e.next;
		static const std::string Prefix = "{app}\\";
		if (e.dest.compare(0, Prefix.size(), Prefix) != 0 || e.dest.back() == '\\' || e.loc >= setup.chunks.size()) continue;
		std::string name = e.dest.substr(Prefix.size());
		std::replace(name.begin(), name.end(), '\\', '/');
		// Windows paths are case-insensitive and the editions differ ("res/", "Res/").
		name = ImportLower(name);
		if (name.compare(0, 10, "__support/") == 0) continue;
		const auto dot = name.rfind('.');
		const std::string extension = dot == std::string::npos ? std::string() : name.substr(dot + 1);
		if ((setup.chunks[e.loc].flags & InnoSetup::FlagCallFilter) || extension == "exe" || extension == "dll" || extension == "asi") continue;  // never read, never unpacked
		if (!archives::safePath(name)) return {"The installer contains an invalid file path.", {}};
		if (!seen.insert(name).second) continue;
		setup.files.push_back({name, e.loc});
	}
	return {};
}
}  // namespace

InnoSetup innoOpen(const std::filesystem::path& path) {
	InnoSetup s;
	s.path = path;
	archives::FileSource file(path);
	if (!file.ok()) {
		s.error = {"Cannot open the installer.", {}};
		return s;
	}
	// The offset table sits in the loader, within its first few megabytes.
	Bytes head;
	if (!file.read(0, size_t(std::min<uint64_t>(file.size(), 8ull << 20)), head)) {
		s.error = {"Cannot open the installer.", {}};
		return s;
	}
	const auto found = std::search(head.begin(), head.end(), std::begin(InnoOffsetMagic), std::end(InnoOffsetMagic));
	if (found == head.end() || size_t(head.end() - found) < 12 + 28) {
		s.error = {"Not an Inno Setup installer (no offset table).", {}};
		return s;
	}
	const uint8_t* t = &*found + 12;
	if (ImportU32(t) != 1) {
		s.error = {"Unsupported installer loader.", {}};
		return s;
	}
	uint64_t at = ImportU32(t + 20);
	s.offset1 = ImportU32(t + 24);
	Bytes versionBytes;
	if (!file.read(at, 64, versionBytes)) {
		s.error = {"Could not read the installer header.", {}};
		return s;
	}
	s.version.assign(reinterpret_cast<const char*>(versionBytes.data()), strnlen(reinterpret_cast<const char*>(versionBytes.data()), 64));
	if (s.version.compare(0, 26, "Inno Setup Setup Data (5.5") != 0) {
		s.error = {"Unsupported installer version: %s", s.version};
		return s;
	}
	at += 64;
	Bytes header, data;
	if (!innoBlock(file, at, header) || !innoBlock(file, at, data) || header.empty() || data.empty()) {
		s.error = {"Could not read the installer header.", {}};
		return s;
	}
	for (size_t i = 0; i + InnoDataEntry <= data.size(); i += InnoDataEntry) {
		const uint8_t* e = &data[i];
		InnoChunk chunk;
		chunk.start = ImportU32(e + 8);
		chunk.sub = ImportU64(e + 12);
		chunk.size = ImportU64(e + 20);
		chunk.packed = ImportU64(e + 28);
		std::memcpy(chunk.sha1.data(), e + 36, 20);
		chunk.flags = ImportU16(e + 72);
		s.chunks.push_back(chunk);
	}
	s.error = innoFindFiles(header, s);
	if (!s.error.empty()) return s;
	if (s.files.empty()) {
		s.error = {"No game files found in the installer.", {}};
		return s;
	}
	std::set<std::string> names;
	uint64_t total = 0;
	std::set<uint32_t> used;
	for (const auto& f : s.files) {
		names.insert(f.name);
		const InnoChunk& c = s.chunks[f.chunk];
		// The whole decoded chunk prefix has to fit in memory: checked before any is decoded.
		if (c.size > MaxFileSize || c.sub > MaxFileSize || c.packed > file.size() || s.offset1 + c.start + 4 + c.packed > file.size()) {
			s.error = {"The installer contains an invalid file size.", {}};
			return s;
		}
		if (used.insert(f.chunk).second) total += c.size;
	}
	if (total > MaxTotalSize) {
		s.error = {"The installer contains an invalid file size.", {}};
		return s;
	}
	for (const auto& rel : requiredFiles()) {
		if (!names.count(rel)) {
			s.error = {"The installer does not contain %s.", rel};
			return s;
		}
	}
	return s;
}

namespace {
Problem innoUnpack(const InnoSetup& setup, uint32_t index, const std::filesystem::path& destination, Progress& progress, int slot) {
	const InnoChunk& ch = setup.chunks[index];
	archives::FileSource file(setup.path);
	if (!file.ok()) return {"Cannot open the installer.", {}};
	uint8_t magic[4];
	static const uint8_t ChunkMagic[4] = {0x7a, 0x6c, 0x62, 0x1a};
	if (file.read(setup.offset1 + ch.start, magic, 4) != 4 || std::memcmp(magic, ChunkMagic, 4) != 0)
		return {"Bad data chunk %d in the installer.", std::to_string(index)};
	Bytes packed;
	if (!file.read(setup.offset1 + ch.start + 4, size_t(ch.packed), packed)) return {"Bad data chunk %d in the installer.", std::to_string(index)};
	const uint64_t size = ch.sub + ch.size;
	Bytes out;
	if (ch.flags & InnoSetup::FlagCompressed) {
		// Inno's LZMA2: one dictionary-size byte, then the chunks. Damage ends here or at the checksum. The decoded
		// bytes count as they come (AUD-4bec6cf: a chunk was credited only when whole, so the bar stood still
		// through the largest ones; inno_setup.gd counts the active decoders).
		codec::Watch watch{&progress.cancel, &progress.decoding[size_t(slot)]};
		const bool ok = !packed.empty() && codec::lzma2(packed.data() + 1, packed.size() - 1, out, size_t(size), watch);
		if (ok) progress.done.fetch_add(size);  // counted as done before the slot clears: the bar never steps back
		progress.decoding[size_t(slot)] = 0;
		if (!ok) {
			if (progress.cancel.load()) return {};
			return {"Checksum mismatch in the installer (chunk %d).", std::to_string(index)};
		}
	} else {
		out = std::move(packed);
		if (out.size() < size) return {"Checksum mismatch in the installer (chunk %d).", std::to_string(index)};
		progress.done.fetch_add(size);
	}
	codec::Sha1 sha;
	sha.update(out.data() + ch.sub, size_t(ch.size));
	if (sha.finish() != ch.sha1) return {"Checksum mismatch in the installer (chunk %d).", std::to_string(index)};
	for (const InnoFile& f : setup.files) {
		if (f.chunk != index) continue;
		if (!archives::writeFile(destination / archives::fromUtf8(f.name), out.data() + ch.sub, size_t(ch.size)))
			return {"Cannot write %s.", f.name};
	}
	return {};
}
}  // namespace

Problem innoExtract(const InnoSetup& setup, const std::filesystem::path& destination, Progress& progress, int threads) {
	std::vector<uint32_t> queue;
	{
		std::set<uint32_t> unique;
		for (const auto& f : setup.files) unique.insert(f.chunk);
		queue.assign(unique.begin(), unique.end());
		std::sort(queue.begin(), queue.end(), [&](uint32_t a, uint32_t b) { return setup.chunks[a].size > setup.chunks[b].size; });
	}
	uint64_t total = 0;
	for (const uint32_t c : queue) total += setup.chunks[c].sub + setup.chunks[c].size;  // every decoded byte
	progress.total = total;
	std::mutex lock;
	Problem failure;
	size_t next = 0;
	const auto work = [&](int slot) {
		while (true) {
			uint32_t chunk;
			{
				std::lock_guard<std::mutex> guard(lock);
				if (next >= queue.size() || !failure.empty() || progress.cancel.load()) return;
				chunk = queue[next++];
			}
			Problem problem = innoUnpack(setup, chunk, destination, progress, slot);
			if (!problem.empty()) {
				std::lock_guard<std::mutex> guard(lock);
				if (failure.empty()) failure = std::move(problem);
			}
		}
	};
	std::vector<std::thread> pool;
	const int workers = std::min(std::max(threads, 1), Progress::Slots);
	for (int i = 1; i < workers; ++i) pool.emplace_back(work, i);
	work(0);
	for (auto& t : pool) t.join();
	return failure;
}

// -------------------------------------------------------- InstallShield 6 ---
namespace {
const char* const DiscDataDirs[] = {"camera", "config", "maps", "movies", "res", "stream"};

std::string discString(const Bytes& data, uint64_t at) {
	if (at >= data.size()) return {};
	const auto* start = reinterpret_cast<const char*>(data.data() + at);
	const size_t max = std::min<size_t>(1024, data.size() - size_t(at));
	const size_t length = strnlen(start, max);
	return length == max ? std::string() : std::string(start, length);
}

Problem discCabinet(const archives::IsoImage& disc, DiscSet& set) {
	Bytes h;
	if (!disc.read("data1.hdr", h) || h.size() < 512 || ImportU32(h.data()) != 0x28635349 || ((ImportU32(&h[4]) >> 12) & 15) != 6)
		return {"The expansion installer format is not supported.", {}};
	const uint64_t base = ImportU32(&h[12]);
	if (base + 48 > h.size()) return {"The expansion installer header is damaged.", {}};
	const uint64_t table = base + ImportU32(&h[base + 12]);
	const uint32_t count = ImportU32(&h[base + 40]);
	const uint32_t dirs = ImportU32(&h[base + 28]);
	const uint64_t entries = table + ImportU32(&h[base + 44]);
	if (count == 0 || count > 20000 || dirs == 0 || dirs > 2000 || table + uint64_t(dirs) * 4 > h.size() || entries + uint64_t(count) * 87 > h.size())
		return {"The expansion installer header is damaged.", {}};
	std::vector<std::string> directories;
	for (uint32_t i = 0; i < dirs; ++i) directories.push_back(discString(h, table + ImportU32(&h[table + i * 4])));
	std::set<std::string> seen, volumes;
	for (uint32_t i = 0; i < count; ++i) {
		const uint8_t* e = &h[entries + uint64_t(i) * 87];
		const uint16_t flags = ImportU16(e);
		const uint64_t offset = ImportU64(e + 18);
		if ((flags & 8) || offset == 0) continue;  // deleted entries and loose installer support
		const uint16_t dir = ImportU16(e + 62);
		if (dir >= dirs) return {"The expansion installer header is damaged.", {}};
		std::string folder = directories[dir];
		std::replace(folder.begin(), folder.end(), '\\', '/');
		folder = ImportLower(folder);
		const std::string top = folder.substr(0, folder.find('/'));
		if (std::none_of(std::begin(DiscDataDirs), std::end(DiscDataDirs), [&](const char* d) { return top == d; })) continue;
		const std::string name = folder + "/" + ImportLower(discString(h, table + ImportU32(e + 58)));
		if (!archives::safePath(name) || !seen.insert(name).second) return {"The disc image contains an invalid file path.", {}};
		if (flags & ~4) return {"The expansion installer format is not supported.", {}};  // v6 compressed or plain; no split or obfuscated files on these discs
		const std::string volume = "data" + std::to_string(ImportU16(e + 85)) + ".cab";
		const auto cabinet = disc.files.find(volume);
		if (cabinet == disc.files.end()) return {"The expansion installer is missing a cabinet.", {}};
		if (volumes.insert(volume).second) {
			archives::FileSource source(disc.path);
			uint8_t signature[8];
			if (!source.ok() || source.read(cabinet->second.offset, signature, 8) != 8 || ImportU32(signature) != 0x28635349 || ImportU32(signature + 4) != ImportU32(&h[4]))
				return {"The expansion installer header is damaged.", {}};
		}
		const uint64_t size = ImportU64(e + 2);
		const uint64_t packed = (flags & 4) ? ImportU64(e + 10) : size;
		if (packed > cabinet->second.size || offset > cabinet->second.size - packed) return {"The disc image is incomplete.", {}};
		DiscFile file;
		file.name = name;
		file.source = disc.path;
		file.offset = cabinet->second.offset + offset;
		file.size = size;
		file.packed = packed;
		file.compressed = (flags & 4) != 0;
		file.hasMd5 = true;
		std::memcpy(file.md5.data(), e + 26, 16);
		set.files.push_back(std::move(file));
	}
	for (const auto& name : requiredFiles()) {
		if (name != "res/speech.res" && !seen.count(name)) return {"These images are not the supported Lost in Astral discs.", {}};
	}
	return {};
}

Problem discExtractFile(const DiscFile& entry, archives::FileSource& source, const std::filesystem::path& destination, Progress& progress) {
	const auto target = destination / archives::fromUtf8(entry.name);
	if (!ImportCreateParents(target)) return {"Could not write imported game data.", {}};
	std::ofstream output(target, std::ios::binary | std::ios::trunc);
	if (!output) return {"Could not write imported game data.", {}};
	codec::Md5 hash;
	uint64_t at = entry.offset, left = entry.packed, written = 0;
	Bytes packed, block;
	while (left > 0) {
		if (progress.cancel.load()) return {"Import cancelled.", {}};
		if (entry.compressed) {
			uint8_t size[2];
			if (left < 2 || source.read(at, size, 2) != 2) return {"The expansion installer data is damaged.", {}};
			at += 2;
			left -= 2;
			const uint32_t n = ImportU16(size);
			if (n == 0 || n > left) return {"The expansion installer data is damaged.", {}};
			if (!source.read(at, n, packed)) return {"The disc image is incomplete.", {}};
			block.clear();
			// Independent raw DEFLATE blocks of at most 64 KiB, sync-flushed.
			if (!codec::inflateRaw(packed.data(), packed.size(), block, 65536, false) || block.empty())
				return {"The expansion installer data is damaged.", {}};
			at += n;
			left -= n;
		} else {
			const size_t n = size_t(std::min<uint64_t>(left, 1048576));
			if (!source.read(at, n, block)) return {"The disc image is incomplete.", {}};
			at += n;
			left -= n;
		}
		written += block.size();
		if (written > entry.size) return {"The expansion installer data is damaged.", {}};
		output.write(reinterpret_cast<const char*>(block.data()), std::streamsize(block.size()));
		if (!output) return {"Not enough space to import game data.", {}};
		hash.update(block.data(), block.size());
		progress.done.fetch_add(block.size());
	}
	output.close();
	if (written != entry.size || (entry.hasMd5 && hash.finish() != entry.md5)) return {"The expansion installer checksum failed.", {}};
	return {};
}
}  // namespace

DiscSet discOpen(const std::vector<std::filesystem::path>& paths) {
	DiscSet set;
	if (paths.size() != 2 || paths[0] == paths[1]) {
		set.error = {"Select both Lost in Astral ISO images together.", {}};
		return set;
	}
	std::vector<archives::IsoImage> discs;
	int install = -1, play = -1;
	for (const auto& path : paths) {
		archives::IsoImage disc = archives::isoOpen(path);
		if (!disc.error.empty()) {
			set.error = {disc.error, {}};
			return set;
		}
		const int index = int(discs.size());
		if (disc.files.count("data1.hdr") && disc.files.count("data2.cab")) {
			if (install >= 0) { set.error = {"Select the install disc and the play disc, not two copies of the same disc.", {}}; return set; }
			install = index;
		} else if (disc.files.count("res/speech.res") && disc.files.count("movies/intro.bik")) {
			if (play >= 0) { set.error = {"Select the install disc and the play disc, not two copies of the same disc.", {}}; return set; }
			play = index;
		} else {
			set.error = {"These images are not the supported Lost in Astral discs.", {}};
			return set;
		}
		discs.push_back(std::move(disc));
	}
	if (install < 0 || play < 0) {
		set.error = {"Select the install disc and the play disc, not two copies of the same disc.", {}};
		return set;
	}
	set.error = discCabinet(discs[size_t(install)], set);
	if (!set.error.empty()) return set;
	std::set<std::string> names;
	for (const auto& entry : set.files) names.insert(entry.name);
	for (const auto& [name, entry] : discs[size_t(play)].files) {
		if (!(name.compare(0, 7, "movies/") == 0 || name == "res/speech.res")) continue;
		if (names.count(name)) {
			set.error = {"The discs contain conflicting game files.", {}};
			return set;
		}
		DiscFile file;
		file.name = name;
		file.source = discs[size_t(play)].path;
		file.offset = entry.offset;
		file.size = entry.size;
		file.packed = entry.size;
		set.files.push_back(std::move(file));
	}
	for (const auto& entry : set.files) {
		if (entry.size > MaxFileSize) {
			set.error = {"The disc image contains an invalid file size.", {}};
			return set;
		}
		set.total += entry.size;
	}
	if (set.total > MaxTotalSize) set.error = {"The disc image contains an invalid file size.", {}};
	return set;
}

Problem discExtract(const DiscSet& set, const std::filesystem::path& destination, Progress& progress) {
	if (!set.error.empty()) return set.error;
	progress.total = set.total;
	std::map<std::filesystem::path, std::unique_ptr<archives::FileSource>> sources;
	for (const auto& entry : set.files) {
		if (progress.cancel.load()) return {"Import cancelled.", {}};
		auto& source = sources[entry.source];
		if (!source) source = std::make_unique<archives::FileSource>(entry.source);
		if (!source->ok()) return {"Cannot open the disc image.", {}};
		Problem problem = discExtractFile(entry, *source, destination, progress);
		if (!problem.empty()) return problem;
	}
	return {};
}

// ------------------------------------------------------------------ .eipack ---
bool isDataPack(const std::filesystem::path& path) {
	archives::FileSource file(path);
	char head[8];
	return file.ok() && file.read(0, head, 8) == 8 && std::memcmp(head, "EIPACK01", 8) == 0;
}

Problem packExtract(const std::filesystem::path& path, const std::filesystem::path& destination, Progress& progress) {
	archives::FileSource file(path);
	if (!file.ok()) return {"The selected document could not be opened.", {}};
	uint8_t head[4];
	if (file.read(8, head, 4) != 4) return {"Invalid data pack header.", {}};
	const uint64_t headerSize = ImportU32(head);
	if (headerSize < 2 || headerSize > 4194304 || headerSize + 12 > file.size()) return {"Invalid data pack header.", {}};
	Bytes header;
	if (!file.read(12, size_t(headerSize), header)) return {"Invalid data pack header.", {}};
	modjson::Value index;
	if (!modjson::parse(std::string(header.begin(), header.end()), index) || !index.isObject() || index.object.empty() || index.object.size() > 20000)
		return {"Invalid data pack index.", {}};
	const uint64_t payload = headerSize + 12;
	// Every path and range before any file.
	uint64_t total = 0;
	std::set<std::string> seen;
	struct Row { std::string name; uint64_t offset, size; };
	std::vector<Row> rows;
	for (const auto& [name, entry] : index.object) {
		if (!entry.isObject()) return {"Invalid data pack entry.", {}};
		const modjson::Value* offset = entry.get("offset");
		const modjson::Value* size = entry.get("size");
		if (!archives::safePath(name) || !seen.insert(ImportLower(name)).second) return {"Invalid data pack path.", {}};
		if (!offset || !size || !offset->isWhole() || !size->isWhole() || offset->number < 0 || size->number < 0 || size->number > double(MaxFileSize))
			return {"Invalid data pack range.", {}};
		const uint64_t o = uint64_t(offset->number), n = uint64_t(size->number);
		if (o > file.size() || n > file.size() || payload + o + n > file.size()) return {"Invalid data pack range.", {}};
		total += n;
		rows.push_back({name, o, n});
	}
	if (total > MaxTotalSize) return {"Invalid data pack range.", {}};
	progress.total = total;
	std::vector<char> buffer(1 << 20);
	for (const Row& row : rows) {
		const auto target = destination / archives::fromUtf8(row.name);
		if (!ImportCreateParents(target)) return {"Could not write imported game data.", {}};
		std::ofstream output(target, std::ios::binary | std::ios::trunc);
		if (!output) return {"Could not write imported game data.", {}};
		uint64_t at = payload + row.offset, left = row.size;
		while (left > 0) {
			if (progress.cancel.load()) return {"Import cancelled.", {}};
			const size_t want = size_t(std::min<uint64_t>(left, buffer.size()));
			if (file.read(at, buffer.data(), want) != want) return {"The data pack is incomplete.", {}};
			output.write(buffer.data(), std::streamsize(want));
			if (!output) return {"Not enough space to import game data.", {}};
			at += want;
			left -= want;
			progress.done.fetch_add(want);
		}
	}
	return {};
}

// ----------------------------------------------------------------- Folders ---
namespace {
// Case-insensitive, like the original: "Res/Textures.res" serves res/textures.res (the runtime's rule, resolveCase).
std::filesystem::path importFind(const std::filesystem::path& root, const std::string& rel) {
	return resolveCase(root, rel);
}
}  // namespace

std::filesystem::path resolveCase(const std::filesystem::path& root, const std::string& rel,
	const std::function<bool(const std::filesystem::path&)>& exists,
	const std::function<std::vector<std::string>(const std::filesystem::path&)>& list) {
	std::filesystem::path current = root;
	size_t start = 0;
	while (start <= rel.size()) {
		size_t slash = rel.find('/', start);
		if (slash == std::string::npos) slash = rel.size();
		const std::string part = rel.substr(start, slash - start);
		start = slash + 1;
		if (part.empty()) continue;
		const std::filesystem::path exact = current / archives::fromUtf8(part);
		if (exists(exact)) {
			current = exact;
			continue;
		}
		const std::string wanted = ImportLower(part);
		std::string found;
		for (const std::string& name : list(current)) {
			if (ImportLower(name) != wanted) continue;
			if (!found.empty()) return {};  // two spellings: never guess between aliases
			found = name;
		}
		if (found.empty()) return {};
		current = current / archives::fromUtf8(found);
	}
	return current;
}

std::filesystem::path resolveCase(const std::filesystem::path& root, const std::string& rel) {
	return resolveCase(root, rel,
		[](const std::filesystem::path& p) { std::error_code ec; return std::filesystem::exists(p, ec); },
		[](const std::filesystem::path& folder) {
			std::vector<std::string> names;
			std::error_code ec;
			for (const auto& item : std::filesystem::directory_iterator(folder, ec)) names.push_back(archives::toUtf8(item.path().filename()));
			return names;
		});
}

Problem verifyFolder(const std::filesystem::path& root) {
	std::error_code ec;
	if (root.empty() || !std::filesystem::is_directory(root, ec)) return {"Folder does not exist.", {}};
	for (const auto& rel : requiredFiles()) {
		const auto found = importFind(root, rel);
		if (found.empty() || !std::filesystem::is_regular_file(found, ec))
			return {"Missing %s - point this at the Evil Islands install folder (the one containing game.exe).", rel};
	}
	const auto res = importFind(root, "res");
	for (const auto& item : std::filesystem::directory_iterator(res, ec)) {
		if (ImportLower(archives::toUtf8(item.path().extension())) != ".res") continue;
		if (!ResArchive::open(archives::toUtf8(item.path()))) return {"Damaged game archive: %s", "res/" + archives::toUtf8(item.path().filename())};
	}
	const auto database = ResArchive::open(archives::toUtf8(importFind(root, "res/database.res")));
	if (!database) return {"Could not read the game archives in res/.", {}};
	const Database db = Database::load(*database);
	if (db.table("race_models").empty() && db.table("monster_prototypes").empty()) return {"Could not read the game archives in res/.", {}};
	for (const char* rel : {"maps/zone1.mpr", "maps/zone1.mob"}) {
		const auto found = importFind(root, rel);
		if (found.empty() || std::filesystem::file_size(found, ec) == 0 || ec) return {"Damaged game file: %s", rel};
	}
	return {};
}

std::string folderCampaign(const std::filesystem::path& root) {
	const auto path = importFind(root, "res/texts.res");
	const auto texts = path.empty() ? nullptr : ResArchive::open(archives::toUtf8(path));
	if (!texts) return {};
	const int page = text::detectCodePage(*texts);
	const auto campaign = daylight::parseCampaign(text::toUtf8(texts->read("map.txt"), page));
	return std::string(campaignprofile::name(campaignprofile::detect(campaign)));
}

bool managedName(const std::string& name) {
	if (name == "game") return true;
	for (const char* prefix : {"game-", "import-"}) {
		const size_t n = std::strlen(prefix);
		if (name.size() > n && name.compare(0, n, prefix) == 0 &&
			std::all_of(name.begin() + n, name.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) return true;
	}
	return false;
}

bool managed(const std::filesystem::path& path, const std::filesystem::path& base) {
	if (path.empty() || base.empty()) return false;
	std::error_code ec;
	const auto full = std::filesystem::weakly_canonical(path, ec);
	if (ec) return false;
	const auto root = std::filesystem::weakly_canonical(base, ec);
	if (ec) return false;
	return full.parent_path() == root && managedName(archives::toUtf8(full.filename()));
}

std::filesystem::path newImportFolder(const std::filesystem::path& base, uint64_t seed) {
	std::error_code ec;
	while (std::filesystem::exists(base / ("game-" + std::to_string(seed)), ec)) ++seed;
	return base / ("game-" + std::to_string(seed));
}

bool discard(const std::filesystem::path& path, const std::filesystem::path& base) {
	if (!managed(path, base)) return false;
	std::error_code ec;
	std::filesystem::remove_all(path, ec);
	return !ec;
}
}  // namespace ei::gameimport
