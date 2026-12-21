// The untrusted-input readers: checksums and decoders against Python's zlib and
// liblzma; ZIP, ISO, 7z, Inno Setup, InstallShield and .eipack built here, including
// each way a hostile one can lie; the mod store's rules against mod_schema.gd,
// mod_store.gd and mod_catalog.gd. Files go to a fresh temp folder that is removed.
#include "../EIFormats.h"
#include "../EIFormats_gameimport.h"
#include "../EIFormats_modstore.h"
#include "../EIFormats_particle_lua.h"
#include "ei_test.h"
#include "modformats_vectors.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <thread>

namespace {
namespace fs = std::filesystem;
using ei::codec::Bytes;
using namespace ei::modstore;
namespace gi = ei::gameimport;
namespace ar = ei::archives;
namespace modjson = ei::modjson;

struct TempDir {
	fs::path path;
	TempDir() {
		std::random_device random;
		path = fs::temp_directory_path() / ("ei modformats " + std::to_string(random()) + std::to_string(random()));
		fs::create_directories(path);
	}
	~TempDir() {
		std::error_code ec;
		fs::remove_all(path, ec);
	}
};
void put16(Bytes& b, uint32_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
void put32(Bytes& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (i * 8))); }
void put64(Bytes& b, uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(uint8_t(v >> (i * 8))); }
void putText(Bytes& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }
void writeBytes(const fs::path& path, const Bytes& b) {
	fs::create_directories(path.parent_path());
	std::ofstream f(path, std::ios::binary);
	f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}
void writeText(const fs::path& path, const std::string& s) { writeBytes(path, Bytes(s.begin(), s.end())); }
Bytes bytesOf(const std::string& s) { return Bytes(s.begin(), s.end()); }
Bytes fileBytes(const fs::path& path) {
	std::ifstream f(path, std::ios::binary);
	return Bytes(std::istreambuf_iterator<char>(f), {});
}
template <size_t N> Bytes vec(const uint8_t (&a)[N]) { return Bytes(a, a + N); }

// ---- ZIP, stored members.
struct ZipRow {
	std::string name;
	Bytes data;
	uint16_t flags = 0;
	uint16_t method = 0;
	uint32_t external = 0;
	int32_t lieSize = -1;
	bool badCrc = false;
};
Bytes buildZip(const std::vector<ZipRow>& rows) {
	Bytes out, directory;
	for (const ZipRow& r : rows) {
		const uint32_t offset = uint32_t(out.size());
		const uint32_t crc = ei::codec::crc32(r.data) ^ (r.badCrc ? 1u : 0u);
		const uint32_t unpacked = r.lieSize >= 0 ? uint32_t(r.lieSize) : uint32_t(r.data.size());
		put32(out, 0x04034b50); put16(out, 20); put16(out, r.flags); put16(out, r.method); put16(out, 0); put16(out, 0);
		put32(out, crc); put32(out, uint32_t(r.data.size())); put32(out, unpacked); put16(out, uint16_t(r.name.size())); put16(out, 0);
		putText(out, r.name);
		out.insert(out.end(), r.data.begin(), r.data.end());
		put32(directory, 0x02014b50); put16(directory, 20); put16(directory, 20); put16(directory, r.flags); put16(directory, r.method); put16(directory, 0); put16(directory, 0);
		put32(directory, crc); put32(directory, uint32_t(r.data.size())); put32(directory, unpacked); put16(directory, uint16_t(r.name.size())); put16(directory, 0); put16(directory, 0);
		put16(directory, 0); put16(directory, 0); put32(directory, r.external); put32(directory, offset);
		putText(directory, r.name);
	}
	const uint32_t start = uint32_t(out.size());
	out.insert(out.end(), directory.begin(), directory.end());
	put32(out, 0x06054b50); put16(out, 0); put16(out, 0); put16(out, uint16_t(rows.size())); put16(out, uint16_t(rows.size()));
	put32(out, uint32_t(directory.size())); put32(out, start); put16(out, 0);
	return out;
}
const char* const ManifestTextures = R"({"api":1,"id":"test.tex","version":"1.0.0","title":"Test","description":"d","campaigns":["cursed_lands"],
 "overrides":[{"archive":"textures.res","entry":"a.mmp","file":"assets/a.mmp"}]})";
fs::path zipFile(TempDir& t, const std::string& name, const std::vector<ZipRow>& rows) {
	const fs::path path = t.path / name;
	writeBytes(path, buildZip(rows));
	return path;
}
std::string zipError(TempDir& t, const std::vector<ZipRow>& rows) {
	const fs::path path = zipFile(t, "z.zip", rows);
	return ar::zipInspect(path, MaxExtendedPackage, MaxPackage).error;
}

// ---- A .res archive (res_archive.gd).
Bytes buildRes(const std::map<std::string, Bytes>& entries) {
	Bytes body, table, names;
	const uint32_t tableOffset = 16;
	uint32_t dataAt = tableOffset + uint32_t(entries.size()) * 22;
	for (const auto& [name, data] : entries) dataAt += uint32_t(name.size());
	uint32_t offset = dataAt;
	for (const auto& [name, data] : entries) {
		put32(table, 0xffffffffu); put32(table, uint32_t(data.size())); put32(table, offset); put32(table, 0);
		put16(table, uint16_t(name.size())); put32(table, uint32_t(names.size()));
		putText(names, name);
		offset += uint32_t(data.size());
		body.insert(body.end(), data.begin(), data.end());
	}
	Bytes out;
	put32(out, 0x019CE23C); put32(out, uint32_t(entries.size())); put32(out, tableOffset); put32(out, uint32_t(names.size()));
	out.insert(out.end(), table.begin(), table.end());
	out.insert(out.end(), names.begin(), names.end());
	out.insert(out.end(), body.begin(), body.end());
	return out;
}

// ---- ISO 9660, one directory level of subfolders.
struct IsoBuilder {
	Bytes image = Bytes(2048 * 18, 0);
	static void record(Bytes& dir, const std::string& id, uint32_t sector, uint32_t size, bool folder, uint8_t flagsExtra = 0) {
		const size_t base = 33 + id.size();
		const size_t length = base + (base % 2);
		const size_t room = 2048 - dir.size() % 2048;
		if (length > room) dir.resize(dir.size() + room, 0);
		dir.push_back(uint8_t(length));
		dir.push_back(0);
		put32(dir, sector); for (int i = 3; i >= 0; --i) dir.push_back(uint8_t(sector >> (i * 8)));
		put32(dir, size); for (int i = 3; i >= 0; --i) dir.push_back(uint8_t(size >> (i * 8)));
		dir.insert(dir.end(), 7, 0);
		dir.push_back(uint8_t((folder ? 2 : 0) | flagsExtra));
		dir.push_back(0); dir.push_back(0);
		put16(dir, 1); dir.push_back(0); dir.push_back(1);
		dir.push_back(uint8_t(id.size()));
		putText(dir, id);
		if (base % 2) dir.push_back(0);
	}
	uint32_t add(const Bytes& data) {
		while (image.size() % 2048) image.push_back(0);
		const uint32_t sector = uint32_t(image.size() / 2048);
		image.insert(image.end(), data.begin(), data.end());
		while (image.size() % 2048) image.push_back(0);
		return sector;
	}
	// files: "NAME;1" at the root or "FOLDER/NAME;1".
	Bytes build(const std::map<std::string, Bytes>& files) {
		std::map<std::string, std::vector<std::pair<std::string, const Bytes*>>> tree;
		for (const auto& [name, data] : files) {
			const auto slash = name.find('/');
			if (slash == std::string::npos) tree[""].push_back({name, &data});
			else tree[name.substr(0, slash)].push_back({name.substr(slash + 1), &data});
		}
		Bytes root;
		record(root, std::string(1, '\0'), 0, 0, true);
		record(root, std::string(1, '\1'), 0, 0, true);
		for (const auto& [folder, list] : tree) {
			if (folder.empty()) {
				for (const auto& [name, data] : list) record(root, name, add(*data), uint32_t(data->size()), false);
			} else {
				Bytes dir;
				record(dir, std::string(1, '\0'), 0, 0, true);
				record(dir, std::string(1, '\1'), 0, 0, true);
				for (const auto& [name, data] : list) record(dir, name, add(*data), uint32_t(data->size()), false);
				const uint32_t size = uint32_t((dir.size() / 2048 + 1) * 2048);
				dir.resize(size, 0);
				record(root, folder, add(dir), size, true);
			}
		}
		const uint32_t rootSize = uint32_t((root.size() / 2048 + 1) * 2048);
		root.resize(rootSize, 0);
		const uint32_t rootSector = add(root);
		uint8_t* pvd = &image[16 * 2048];
		pvd[0] = 1; std::memcpy(pvd + 1, "CD001", 5); pvd[6] = 1;
		pvd[128] = 0; pvd[129] = 8;
		pvd[156] = 34;
		for (int i = 0; i < 4; ++i) { pvd[158 + i] = uint8_t(rootSector >> (i * 8)); pvd[166 + i] = uint8_t(rootSize >> (i * 8)); }
		uint8_t* end = &image[17 * 2048];
		end[0] = 255; std::memcpy(end + 1, "CD001", 5); end[6] = 1;
		return image;
	}
};

// ---- InstallShield 6 header and cabinet (astral_disc_import.gd's layout).
struct CabFile { std::string folder, name; Bytes data; bool compressed = false; bool badMd5 = false; };
void buildCabinet(const std::vector<CabFile>& files, Bytes& hdr, Bytes& cab) {
	const uint32_t magic = 0x28635349, version = 6u << 12;
	put32(cab, magic); put32(cab, version);
	cab.resize(512, 0);
	std::vector<std::string> folders;
	for (const CabFile& f : files) if (std::find(folders.begin(), folders.end(), f.folder) == folders.end()) folders.push_back(f.folder);
	Bytes strings;
	const uint32_t tableAt = uint32_t(folders.size()) * 4;
	std::vector<uint32_t> folderAt, nameAt;
	const uint32_t entriesOffset = tableAt;
	const uint32_t stringsOffset = entriesOffset + uint32_t(files.size()) * 87;
	for (const auto& folder : folders) {
		folderAt.push_back(stringsOffset + uint32_t(strings.size()));
		putText(strings, folder);
		strings.push_back(0);
	}
	for (const CabFile& f : files) {
		nameAt.push_back(stringsOffset + uint32_t(strings.size()));
		putText(strings, f.name);
		strings.push_back(0);
	}
	Bytes table;
	for (const uint32_t at : folderAt) put32(table, at);
	for (size_t i = 0; i < files.size(); ++i) {
		const CabFile& f = files[i];
		const uint64_t offset = cab.size();
		Bytes packed = f.data;
		if (f.compressed) {
			// One stored DEFLATE block per chunk, with its u16 size.
			packed.clear();
			Bytes block;
			block.push_back(1);
			put16(block, uint16_t(f.data.size()));
			put16(block, uint16_t(~f.data.size()));
			block.insert(block.end(), f.data.begin(), f.data.end());
			put16(packed, uint16_t(block.size()));
			packed.insert(packed.end(), block.begin(), block.end());
		}
		cab.insert(cab.end(), packed.begin(), packed.end());
		ei::codec::Md5 md5;
		md5.update(f.data.data(), f.data.size());
		auto digest = md5.finish();
		if (f.badMd5) digest[0] ^= 1;
		put16(table, f.compressed ? 4 : 0);
		put64(table, f.data.size());
		put64(table, packed.size());
		put64(table, offset);
		table.insert(table.end(), digest.begin(), digest.end());
		table.insert(table.end(), 16, 0);
		put32(table, nameAt[i]);
		const auto folder = std::find(folders.begin(), folders.end(), f.folder) - folders.begin();
		put16(table, uint16_t(folder));
		table.insert(table.end(), 85 - 64, 0);
		put16(table, 2);
	}
	table.insert(table.end(), strings.begin(), strings.end());
	const uint32_t base = 32, descriptor = 48;
	put32(hdr, magic); put32(hdr, version); put32(hdr, 0); put32(hdr, base);
	hdr.resize(base, 0);
	const uint32_t tableOffset = descriptor;
	Bytes d;
	put32(d, 0); put32(d, 0); put32(d, 0); put32(d, tableOffset);
	put32(d, 0); put32(d, 0); put32(d, 0); put32(d, uint32_t(folders.size()));
	put32(d, 0); put32(d, 0); put32(d, uint32_t(files.size())); put32(d, entriesOffset);
	hdr.insert(hdr.end(), d.begin(), d.end());
	hdr.insert(hdr.end(), table.begin(), table.end());
	if (hdr.size() < 512) hdr.resize(512, 0);
}

// ---- Inno Setup 5.5, stored or LZMA2 chunks, stored header blocks.
struct InnoRow { std::string dest; Bytes data; bool compressed = false; bool badSha = false; uint16_t extraFlags = 0; };
void innoBlockBytes(Bytes& out, const Bytes& body) {
	Bytes framed;
	for (size_t p = 0; p < body.size();) {
		const size_t n = std::min<size_t>(4096, body.size() - p);
		put32(framed, ei::codec::crc32(body.data() + p, n));
		framed.insert(framed.end(), body.begin() + p, body.begin() + p + n);
		p += n;
	}
	Bytes head;
	put32(head, uint32_t(framed.size()));
	head.push_back(0);
	put32(out, ei::codec::crc32(head));
	out.insert(out.end(), head.begin(), head.end());
	out.insert(out.end(), framed.begin(), framed.end());
}
void innoString(Bytes& b, const std::string& s) {
	put32(b, uint32_t(s.size() * 2));
	for (const char c : s) { b.push_back(uint8_t(c)); b.push_back(0); }
}
Bytes buildInno(const std::vector<InnoRow>& rows, const std::string& version = "Inno Setup Setup Data (5.5.0) (u)") {
	Bytes loader(0x400, 0);
	Bytes header, data, payload;
	for (size_t i = 0; i < rows.size(); ++i) {
		const InnoRow& row = rows[i];
		Bytes chunk;
		if (row.compressed) {
			chunk.push_back(0x10);  // dictionary byte, then stored LZMA2 chunks
			for (size_t p = 0; p < row.data.size();) {
				const size_t n = std::min<size_t>(65536, row.data.size() - p);
				chunk.push_back(p == 0 ? 1 : 2);
				chunk.push_back(uint8_t((n - 1) >> 8));
				chunk.push_back(uint8_t(n - 1));
				chunk.insert(chunk.end(), row.data.begin() + p, row.data.begin() + p + n);
				p += n;
			}
			chunk.push_back(0);
		} else chunk = row.data;
		const uint32_t start = uint32_t(payload.size());
		payload.push_back(0x7a); payload.push_back(0x6c); payload.push_back(0x62); payload.push_back(0x1a);
		payload.insert(payload.end(), chunk.begin(), chunk.end());
		put32(data, 0); put32(data, 0);
		put32(data, start);
		put64(data, 0);
		put64(data, row.data.size());
		put64(data, chunk.size());
		ei::codec::Sha1 sha;
		sha.update(row.data.data(), row.data.size());
		auto digest = sha.finish();
		if (row.badSha) digest[0] ^= 1;
		data.insert(data.end(), digest.begin(), digest.end());
		data.insert(data.end(), 72 - 56, 0);
		put16(data, uint16_t((row.compressed ? 1 << 7 : 0) | row.extraFlags));
		// The file entry.
		innoString(header, "");
		innoString(header, row.dest);
		for (int k = 0; k < 8; ++k) innoString(header, "");
		header.insert(header.end(), 20, 0);
		put32(header, uint32_t(i));
		header.insert(header.end(), 18, 0);
		header.push_back(0);
	}
	Bytes setup;
	std::string name = version;
	name.resize(64, '\0');
	putText(setup, name);
	innoBlockBytes(setup, header);
	innoBlockBytes(setup, data);
	const uint32_t offset0 = uint32_t(loader.size()) + 64;
	const uint32_t offset1 = offset0 + uint32_t(setup.size());
	static const uint8_t Magic[12] = {0x72, 0x44, 0x6c, 0x50, 0x74, 0x53, 0xcd, 0xe6, 0xd7, 0x7b, 0x0b, 0x2a};
	std::memcpy(&loader[0x100], Magic, 12);
	uint8_t* t = &loader[0x100 + 12];
	const auto set32 = [t](int at, uint32_t v) { for (int i = 0; i < 4; ++i) t[at + i] = uint8_t(v >> (i * 8)); };
	set32(0, 1);
	set32(20, offset0);
	set32(24, offset1);
	Bytes out = loader;
	out.resize(offset0, 0);
	out.insert(out.end(), setup.begin(), setup.end());
	out.insert(out.end(), payload.begin(), payload.end());
	return out;
}
std::vector<InnoRow> innoRequired() {
	std::vector<InnoRow> rows;
	for (const auto& rel : gi::requiredFiles()) {
		std::string dest = "{app}\\" + rel;
		std::replace(dest.begin(), dest.end(), '/', '\\');
		rows.push_back({dest, bytesOf("data of " + rel), rows.size() == 1});
	}
	return rows;
}

// ---- 7z with the Copy coder, one folder per file, plain header.
void szNumber(Bytes& b, uint64_t v) {
	// Always the nine-byte form is legal; small numbers use one.
	if (v < 0x80) { b.push_back(uint8_t(v)); return; }
	b.push_back(0xff);
	put64(b, v);
}
Bytes build7z(const std::vector<std::pair<std::string, Bytes>>& files, uint64_t method = 0, const Bytes& props = {}, bool badCrc = false, uint32_t attribute = 0,
	const std::vector<uint64_t>& substreams = {}) {
	Bytes pack, header;
	for (const auto& [name, data] : files) pack.insert(pack.end(), data.begin(), data.end());
	header.push_back(1);  // header
	header.push_back(4);  // main streams
	header.push_back(6); szNumber(header, 0); szNumber(header, files.size());
	header.push_back(9); for (const auto& [name, data] : files) szNumber(header, data.size());
	header.push_back(0);
	header.push_back(7); header.push_back(11); szNumber(header, files.size()); header.push_back(0);
	for (size_t i = 0; i < files.size(); ++i) {
		header.push_back(1);  // one coder
		if (method == 0) { header.push_back(uint8_t(props.empty() ? 1 : 0x21)); header.push_back(0); }
		else { header.push_back(uint8_t(props.empty() ? 3 : 0x23)); header.push_back(uint8_t(method >> 16)); header.push_back(uint8_t(method >> 8)); header.push_back(uint8_t(method)); }
		if (!props.empty()) { szNumber(header, props.size()); header.insert(header.end(), props.begin(), props.end()); }
	}
	header.push_back(12); for (const auto& [name, data] : files) szNumber(header, data.size());
	header.push_back(10); header.push_back(1);
	for (const auto& [name, data] : files) put32(header, ei::codec::crc32(data) ^ (badCrc ? 1u : 0u));
	header.push_back(0);
	if (!substreams.empty()) {
		// SubStreamsInfo: each folder's count of files, the first count - 1 one byte each (the last takes the rest).
		header.push_back(8); header.push_back(13);
		for (uint64_t c : substreams) szNumber(header, c);
		header.push_back(9);
		for (uint64_t c : substreams) for (uint64_t k = 0; k + 1 < c; ++k) szNumber(header, 1);
		header.push_back(0);
	}
	header.push_back(0);  // end of streams
	header.push_back(5); szNumber(header, files.size());
	Bytes names;
	names.push_back(0);
	for (const auto& [name, data] : files) {
		for (const char c : name) { names.push_back(uint8_t(c)); names.push_back(0); }
		names.push_back(0); names.push_back(0);
	}
	header.push_back(17); szNumber(header, names.size()); header.insert(header.end(), names.begin(), names.end());
	if (attribute) {
		Bytes a;
		a.push_back(1); a.push_back(0);
		for (size_t i = 0; i < files.size(); ++i) put32(a, attribute);
		header.push_back(21); szNumber(header, a.size()); header.insert(header.end(), a.begin(), a.end());
	}
	header.push_back(0);
	header.push_back(0);
	Bytes out = {'7', 'z', 0xBC, 0xAF, 0x27, 0x1C, 0, 4};
	Bytes start;
	put64(start, pack.size());
	put64(start, header.size());
	put32(start, ei::codec::crc32(header));
	put32(out, ei::codec::crc32(start));
	out.insert(out.end(), start.begin(), start.end());
	out.insert(out.end(), pack.begin(), pack.end());
	out.insert(out.end(), header.begin(), header.end());
	return out;
}
}  // namespace

EI_TEST_CASE(testModCodecChecksums, "mod codec checksums match the published values") {
	const Bytes abc = bytesOf("abc");
	CHECK(ei::codec::crc32(abc) == 891568578u);
	ei::codec::Md5 md5;
	md5.update(abc.data(), 3);
	CHECK(ei::codec::hex(md5.finish()) == "900150983cd24fb0d6963f7d28e17f72");
	ei::codec::Sha1 sha1;
	sha1.update(abc.data(), 3);
	CHECK(ei::codec::hex(sha1.finish()) == "a9993e364706816aba3e25717850c26c9cd0d89d");
	CHECK(ei::codec::sha256Hex(abc.data(), 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	// Across block boundaries, fed in pieces.
	const Bytes many(1000, 'a');
	ei::codec::Sha256 pieces;
	for (size_t i = 0; i < many.size(); i += 7) pieces.update(many.data() + i, std::min<size_t>(7, many.size() - i));
	CHECK(ei::codec::hex(pieces.finish()) == ei::codec::sha256Hex(many.data(), many.size()));
}

EI_TEST_CASE(testModCodecDecoders, "mod codec decoders match zlib and liblzma, and refuse damage") {
	using namespace modvectors;
	const Bytes expected = vec(plain);
	for (const Bytes& deflated : {vec(deflateFixed), vec(deflateDynamic), vec(deflateStored)}) {
		Bytes out;
		CHECK(ei::codec::inflateRaw(deflated.data(), deflated.size(), out, expected.size()));
		CHECK(out == expected);
		// One byte short of the data, and truncated: both refused, never past the limit.
		out.clear();
		CHECK(!ei::codec::inflateRaw(deflated.data(), deflated.size(), out, expected.size() - 1));
		out.clear();
		CHECK(!ei::codec::inflateRaw(deflated.data(), deflated.size() / 2, out, expected.size()));
	}
	{
		// InstallShield's chunks: sync-flushed, no final block.
		const Bytes sync = vec(deflateSync);
		Bytes out;
		CHECK(ei::codec::inflateRaw(sync.data(), sync.size(), out, 65536, false));
		CHECK(out == Bytes(expected.begin(), expected.begin() + 4000));
		out.clear();
		CHECK(!ei::codec::inflateRaw(sync.data(), sync.size(), out, 65536, true));
	}
	{
		Bytes out;
		const Bytes lz = vec(lzma1);
		CHECK(ei::codec::lzma1(lz.data(), lz.size(), out, int64_t(expected.size()), expected.size()));
		CHECK(out == expected);
		// Unknown size: stops at the input's end (Inno's header blocks).
		CHECK(ei::codec::lzma1(lz.data(), lz.size(), out, -1, expected.size() * 2));
		CHECK(out.size() >= expected.size() && std::equal(expected.begin(), expected.end(), out.begin()));
		// A limit below the real size is damage, not truncation.
		CHECK(!ei::codec::lzma1(lz.data(), lz.size(), out, -1, 100));
		CHECK(!ei::codec::lzma1(lz.data(), 3, out, 10, 10));
		Bytes bad = lz;
		bad[5] = 1;  // the range coder's first byte must be zero
		CHECK(!ei::codec::lzma1(bad.data(), bad.size(), out, int64_t(expected.size()), expected.size()));
	}
	{
		Bytes out;
		const Bytes raw = vec(lzmaRaw), props = vec(lzmaRawProps);
		CHECK(ei::codec::lzmaRaw(props.data(), props.size(), raw.data(), raw.size(), out, expected.size()));
		CHECK(out == expected);
	}
	{
		Bytes out;
		const Bytes l2 = vec(lzma2Stream);
		CHECK(ei::codec::lzma2(l2.data(), l2.size(), out, expected.size()));
		CHECK(out == expected);
		CHECK(!ei::codec::lzma2(l2.data(), l2.size(), out, expected.size() - 1));
		CHECK(!ei::codec::lzma2(l2.data(), l2.size() / 2, out, expected.size()));
		Bytes noReset = l2;
		noReset[0] = 0x80;  // a first chunk with no dictionary reset
		CHECK(!ei::codec::lzma2(noReset.data(), noReset.size(), out, expected.size()));
	}
	{
		Bytes filtered = vec(x86Filtered);
		ei::codec::x86Decode(filtered.data(), filtered.size());
		CHECK(filtered == vec(x86Plain));
	}
}

EI_TEST_CASE(testModSafePath, "archive names cannot leave their folder") {
	for (const char* good : {"mod.json", "assets/textures.res/a.mmp", "Res/Zone 1.mpr", "a.b/c.d", "русский/файл.txt"}) CHECK(ar::safePath(good));
	for (const char* bad : {"", "/etc/passwd", "../up", "a/../../b", "a/./b", "a//b", "a/", "C:/x", "C:x", "a\\b", "..\\x", "file.", "dir /x", "con", "CON.txt", "a/nul.res",
		"com1.dat", "lpt9", "a?b", "a*b", "a|b", "a<b", "a>b", "a\"b", "a\tb", "stream:data"}) CHECK(!ar::safePath(bad));
	CHECK(!ar::safePath(std::string(241, 'x')));
	CHECK(ar::safePath(std::string(240, 'x')));
	CHECK(!ar::safePath(std::string("\xff\xfe")));
	CHECK(!ar::safePath(std::string("a\0b", 3)));
}

EI_TEST_CASE(testModZipRefusals, "ModZip refuses hostile packages before unpacking") {
	TempDir t;
	const ZipRow manifest{"mod.json", bytesOf(ManifestTextures)};
	const Bytes asset = bytesOf("MMP!");
	CHECK(zipError(t, {manifest, {"assets/a.mmp", asset}}).empty());
	CHECK(zipError(t, {manifest, {"../evil.dll", asset}}) == "Unsafe or duplicate ZIP path.");
	CHECK(zipError(t, {manifest, {"/abs/evil", asset}}) == "Unsafe or duplicate ZIP path.");
	CHECK(zipError(t, {manifest, {"C:\\evil", asset}}) == "Unsafe or duplicate ZIP path.");
	CHECK(zipError(t, {manifest, {"Mod.JSON", asset}}) == "Unsafe or duplicate ZIP path.");
	CHECK(zipError(t, {manifest, {"x", asset, 1}}) == "Encrypted, linked or oversized ZIP entry.");
	CHECK(zipError(t, {manifest, {"x", asset, 0, 12}}) == "Encrypted, linked or oversized ZIP entry.");
	CHECK(zipError(t, {manifest, {"x", asset, 0, 0, 0xA1FF0000u}}) == "Encrypted, linked or oversized ZIP entry.");
	CHECK(zipError(t, {manifest, {"x", asset, 0, 0, 0, int32_t(MaxPackage + 1)}}) == "Encrypted, linked or oversized ZIP entry.");
	CHECK(zipError(t, {{"other.txt", asset}}) == "Missing or oversized mod.json.");
	CHECK(zipError(t, {{"mod.json", Bytes(size_t(ar::ZipMaxManifest + 1), 'x')}}) == "Missing or oversized mod.json.");
	// A truncated directory, a lying count, too many members, not a zip at all.
	Bytes zip = buildZip({manifest});
	writeBytes(t.path / "cut.zip", Bytes(zip.begin(), zip.end() - 3));
	CHECK(ar::zipInspect(t.path / "cut.zip", MaxExtendedPackage, MaxPackage).error == "Invalid ZIP directory.");
	Bytes lying = zip;
	lying[lying.size() - 12 - 2] = 9;  // the total entry count differs from this disk's
	writeBytes(t.path / "count.zip", lying);
	CHECK(ar::zipInspect(t.path / "count.zip", MaxExtendedPackage, MaxPackage).error == "Unsupported ZIP directory.");
	writeBytes(t.path / "small.zip", bytesOf("PK"));
	CHECK(ar::zipInspect(t.path / "small.zip", MaxExtendedPackage, MaxPackage).error == "Package cannot be read or is too large.");
	CHECK(ar::zipInspect(t.path / "absent.zip", MaxExtendedPackage, MaxPackage).error == "Package cannot be read or is too large.");
	// Package over the whole limit.
	CHECK(ar::zipInspect(t.path / "cut.zip", 4, 4).error == "Package cannot be read or is too large.");
}

EI_TEST_CASE(testModZipReading, "ModZip reads stored and deflated members and checks them") {
	TempDir t;
	const Bytes plainText = vec(modvectors::plain);
	const Bytes deflated = vec(modvectors::deflateDynamic);
	ZipRow compressed{"d.bin", deflated, 0, 8};
	compressed.lieSize = int32_t(plainText.size());
	// The CRC of the unpacked data.
	Bytes zip = buildZip({{"mod.json", bytesOf(ManifestTextures)}, compressed});
	writeBytes(t.path / "a.zip", zip);
	ar::ZipIndex index = ar::zipInspect(t.path / "a.zip", MaxExtendedPackage, MaxPackage);
	CHECK(index.error.empty());
	ar::FileSource source(t.path / "a.zip");
	Bytes out;
	CHECK(!ar::zipRead(source, index.files.at("d.bin"), out).empty());  // that CRC was of the packed bytes
	index.files.at("d.bin").crc = ei::codec::crc32(plainText);
	CHECK(ar::zipRead(source, index.files.at("d.bin"), out).empty());
	CHECK(out == plainText);
	// The declared size is the ceiling: a member that inflates past it is refused.
	index.files.at("d.bin").unpacked = 10;
	CHECK(!ar::zipRead(source, index.files.at("d.bin"), out).empty());
	// A bad CRC, and a local header naming another file.
	writeBytes(t.path / "b.zip", buildZip({{"mod.json", bytesOf("{}"), 0, 0, 0, -1, true}}));
	index = ar::zipInspect(t.path / "b.zip", MaxExtendedPackage, MaxPackage);
	ar::FileSource badCrc(t.path / "b.zip");
	CHECK(!ar::zipRead(badCrc, index.files.at("mod.json"), out).empty());
	Bytes renamed = buildZip({{"mod.json", bytesOf("{}")}});
	renamed[30] = 'x';
	writeBytes(t.path / "c.zip", renamed);
	index = ar::zipInspect(t.path / "c.zip", MaxExtendedPackage, MaxPackage);
	ar::FileSource badName(t.path / "c.zip");
	CHECK(!ar::zipRead(badName, index.files.at("mod.json"), out).empty());
}

EI_TEST_CASE(testIsoArchive, "EIISOArchive indexes a disc and refuses damage") {
	TempDir t;
	IsoBuilder builder;
	const Bytes image = builder.build({{"README.TXT;1", bytesOf("hello")}, {"RES/SPEECH.RES;1", bytesOf("speech")}, {"MOVIES/INTRO.BIK;1", bytesOf("movie")}});
	writeBytes(t.path / "a.iso", image);
	ar::IsoImage iso = ar::isoOpen(t.path / "a.iso");
	CHECK(iso.error.empty());
	CHECK(iso.files.size() == 3);
	Bytes out;
	CHECK(iso.read("res/speech.res", out) && out == bytesOf("speech"));
	CHECK(iso.read("readme.txt", out) && out == bytesOf("hello"));
	CHECK(!iso.read("readme.txt", out, 2));
	CHECK(!iso.read("absent", out));
	// Hostile names in the directory.
	for (const char* hostile : {"..", "C:EVIL", "A\\B", "CON"}) {
		IsoBuilder evil;
		writeBytes(t.path / "e.iso", evil.build({{std::string(hostile) + ";1", bytesOf("x")}}));
		CHECK(ar::isoOpen(t.path / "e.iso").error == "The disc image contains an invalid file path.");
	}
	// A file past the image's end.
	Bytes cut = image;
	cut.resize(19 * 2048);
	writeBytes(t.path / "cut.iso", cut);
	CHECK(!ar::isoOpen(t.path / "cut.iso").error.empty());
	writeBytes(t.path / "not.iso", Bytes(4096, 0));
	CHECK(ar::isoOpen(t.path / "not.iso").error == "This is not a supported ISO disc image.");
	CHECK(ar::isoOpen(t.path / "absent.iso").error == "Cannot open the disc image.");
}

EI_TEST_CASE(testSevenZipSubstreamTotal, "7z reader caps the files of all folders together before it sizes their tables") {
	// PAR-18eb5d0: each folder's substream count was capped at limits.files, not their total, so a small header of
	// 4096 folders could size tables of 81.9 M files before the file list's own cap refused it. Two folders of three
	// files under a limit of five: refused as too many files, before the tables are sized.
	TempDir t;
	writeBytes(t.path / "many.7z", build7z({{"a", bytesOf("abc")}, {"b", bytesOf("def")}}, 0, {}, false, 0, {3, 3}));
	ei::archives::SevenZipLimits limits;
	limits.files = 5;
	CHECK(ei::archives::sevenZipOpen(t.path / "many.7z", limits).error == "The archive has too many files.");
	limits.files = 6;  // within the limit, the counts are read on (the file list then names two files: not a valid archive)
	CHECK(ei::archives::sevenZipOpen(t.path / "many.7z", limits).error != "The archive has too many files.");
}

EI_TEST_CASE(testSevenZip, "7z reader extracts and refuses unsafe or damaged archives") {
	TempDir t;
	writeBytes(t.path / "a.7z", build7z({{"root/one.txt", bytesOf("one")}, {"root/two.txt", bytesOf("second")}}));
	ar::SevenZipArchive archive = ar::sevenZipOpen(t.path / "a.7z");
	CHECK(archive.error.empty());
	CHECK(archive.files.size() == 2);
	const fs::path out = t.path / "out";
	CHECK(ar::sevenZipExtract(archive, out, [](const std::string& name) { return name == "root/two.txt"; }).empty());
	CHECK(fileBytes(out / "root/two.txt") == bytesOf("second"));
	CHECK(!fs::exists(out / "root/one.txt"));
	// As 7-Zip writes it: a solid LZMA2 folder with substreams and an LZMA-encoded header (liblzma's).
	writeBytes(t.path / "solid.7z", vec(modvectors::sevenZipSolid));
	archive = ar::sevenZipOpen(t.path / "solid.7z");
	CHECK(archive.error.empty());
	CHECK(archive.files.size() == 3);
	CHECK(ar::sevenZipExtract(archive, t.path / "solid", [](const std::string&) { return true; }).empty());
	const Bytes whole = vec(modvectors::plain);
	CHECK(fileBytes(t.path / "solid/Pack/one.txt") == Bytes(whole.begin(), whole.begin() + 3000));
	CHECK(fileBytes(t.path / "solid/Pack/two.bin") == Bytes(whole.begin() + 3000, whole.end()));
	CHECK(fileBytes(t.path / "solid/Pack/three.txt") == bytesOf("three"));
	// Traversal, an absolute name, a duplicate, a link, a bad CRC, a bad header CRC, an unknown method.
	for (const char* hostile : {"../evil.dll", "/evil", "C:/evil", "a\\b"}) {
		writeBytes(t.path / "e.7z", build7z({{hostile, bytesOf("x")}}));
		CHECK(ar::sevenZipOpen(t.path / "e.7z").error == "The archive contains an unsafe entry.");
	}
	writeBytes(t.path / "dup.7z", build7z({{"A.txt", bytesOf("x")}, {"a.TXT", bytesOf("y")}}));
	CHECK(ar::sevenZipOpen(t.path / "dup.7z").error == "The archive contains an unsafe entry.");
	writeBytes(t.path / "link.7z", build7z({{"a", bytesOf("x")}}, 0, {}, false, 0x8000u | (0xA1FFu << 16)));
	CHECK(ar::sevenZipOpen(t.path / "link.7z").error == "The archive contains an unsafe entry.");
	writeBytes(t.path / "crc.7z", build7z({{"a", bytesOf("x")}}, 0, {}, true));
	archive = ar::sevenZipOpen(t.path / "crc.7z");
	CHECK(archive.error.empty());
	CHECK(ar::sevenZipExtract(archive, out, [](const std::string&) { return true; }) == "The archive is damaged.");
	CHECK(!fs::exists(out / "a"));
	Bytes broken = build7z({{"a", bytesOf("x")}});
	broken.back() ^= 1;
	writeBytes(t.path / "hdr.7z", broken);
	CHECK(ar::sevenZipOpen(t.path / "hdr.7z").error == "The archive is damaged.");
	writeBytes(t.path / "ppmd.7z", build7z({{"a", bytesOf("x")}}, 0x030401));
	archive = ar::sevenZipOpen(t.path / "ppmd.7z");
	CHECK(archive.error.empty());
	CHECK(ar::sevenZipExtract(archive, out, [](const std::string&) { return true; }) == "The archive uses an unsupported compression method.");
	writeBytes(t.path / "not.7z", bytesOf("this is not an archive, not even close to one"));
	CHECK(ar::sevenZipOpen(t.path / "not.7z").error == "This is not a 7z archive.");
	// Declared sizes past the limit are refused before any allocation.
	writeBytes(t.path / "big.7z", build7z({{"a", bytesOf("xxxxxxxxxxxx")}}));
	ar::SevenZipLimits small;
	small.unpacked = 4;
	CHECK(ar::sevenZipOpen(t.path / "big.7z", small).error == "The archive is too large.");
}

EI_TEST_CASE(testInnoSetupImport, "EIInnoSetup unpacks without running, refuses damage") {
	TempDir t;
	std::vector<InnoRow> rows = innoRequired();
	rows.push_back({"{app}\\Res\\Extra.RES", bytesOf("extra")});
	rows.push_back({"{app}\\game.exe", bytesOf("MZ never unpacked")});
	rows.push_back({"{app}\\__support\\x.txt", bytesOf("support")});
	rows.push_back({"{tmp}\\y.txt", bytesOf("elsewhere")});
	writeBytes(t.path / "setup.exe", buildInno(rows));
	gi::InnoSetup setup = gi::innoOpen(t.path / "setup.exe");
	CHECK(setup.error.empty());
	CHECK(setup.files.size() == gi::requiredFiles().size() + 1);
	const fs::path out = t.path / "game";
	gi::Progress progress;
	CHECK(gi::innoExtract(setup, out, progress).empty());
	CHECK(fileBytes(out / "res/figures.res") == bytesOf("data of res/figures.res"));
	CHECK(fileBytes(out / "res/extra.res") == bytesOf("extra"));
	CHECK(!fs::exists(out / "game.exe"));
	CHECK(!fs::exists(out / "__support"));
	CHECK(progress.fraction() > 0.99f);
	// AUD-4bec6cf: two workers at most on a handheld, four elsewhere, one fewer than the processors.
	CHECK(gi::extractThreads(8, true) == 2 && gi::extractThreads(8, false) == 4);
	CHECK(gi::extractThreads(2, false) == 1 && gi::extractThreads(1, true) == 1 && gi::extractThreads(0, false) == 1);
	CHECK(gi::extractThreads(3, false) == 2 && gi::extractThreads(16, false) == 4);
	{
		// A chunk's decoded bytes count while it decodes: a cancel taken at the first credit stops inside the chunk
		// (before: nothing counted until the whole chunk was decoded, so the chunk was written regardless).
		std::vector<InnoRow> big = innoRequired();
		Bytes large(48u << 20);
		for (size_t i = 0; i < large.size(); ++i) large[i] = uint8_t(i * 2654435761u >> 24);
		big.push_back({"{app}\\res\\big.res", large});
		big.back().compressed = true;
		writeBytes(t.path / "big.exe", buildInno(big));
		const gi::InnoSetup bigSetup = gi::innoOpen(t.path / "big.exe");
		CHECK(bigSetup.error.empty());
		gi::Progress watched;
		std::atomic<bool> finished{false};
		std::thread watcher([&] {
			while (!finished.load()) {
				if (watched.counted() > 0) { watched.cancel = true; return; }
			}
		});
		const gi::Problem p = gi::innoExtract(bigSetup, t.path / "big", watched, 1);
		finished = true;
		watcher.join();
		CHECK(p.empty());
		CHECK(watched.counted() < watched.total.load() && watched.fraction() < 1.0f);
		CHECK(!fs::exists(t.path / "big/res/big.res"));
	}
	// A wrong SHA-1 stops the import.
	std::vector<InnoRow> bad = innoRequired();
	bad[2].badSha = true;
	writeBytes(t.path / "sha.exe", buildInno(bad));
	setup = gi::innoOpen(t.path / "sha.exe");
	CHECK(setup.error.empty());
	gi::Progress second;
	CHECK(gi::innoExtract(setup, t.path / "sha", second).key == "Checksum mismatch in the installer (chunk %d).");
	// Traversal and absolute destinations.
	for (const char* hostile : {"{app}\\..\\..\\evil.res", "{app}\\C:\\evil.res", "{app}\\a\\..\\b"}) {
		std::vector<InnoRow> evil = innoRequired();
		evil.push_back({hostile, bytesOf("x")});
		writeBytes(t.path / "evil.exe", buildInno(evil));
		CHECK(gi::innoOpen(t.path / "evil.exe").error.key == "The installer contains an invalid file path.");
	}
	// Not an installer, an unsupported version, a missing required file.
	writeBytes(t.path / "not.exe", bytesOf("MZ nothing here"));
	CHECK(gi::innoOpen(t.path / "not.exe").error.key == "Not an Inno Setup installer (no offset table).");
	writeBytes(t.path / "old.exe", buildInno(innoRequired(), "Inno Setup Setup Data (5.1.0) (u)"));
	CHECK(gi::innoOpen(t.path / "old.exe").error.key == "Unsupported installer version: %s");
	std::vector<InnoRow> missing = innoRequired();
	missing.pop_back();
	writeBytes(t.path / "missing.exe", buildInno(missing));
	CHECK(gi::innoOpen(t.path / "missing.exe").error.key == "The installer does not contain %s.");
	CHECK(gi::innoOpen(t.path / "absent.exe").error.key == "Cannot open the installer.");
	// A flipped byte in a header block fails its piece CRC.
	Bytes flipped = buildInno(innoRequired());
	flipped[0x440 + 64 + 9 + 4 + 10] ^= 1;
	writeBytes(t.path / "flip.exe", flipped);
	CHECK(gi::innoOpen(t.path / "flip.exe").error.key == "Could not read the installer header.");
	// A chunk claiming more than the cap is refused before it is decoded.
	Bytes huge = buildInno(innoRequired());
	writeBytes(t.path / "huge.exe", huge);
	gi::InnoSetup big = gi::innoOpen(t.path / "huge.exe");
	CHECK(big.error.empty());
}

EI_TEST_CASE(testAstralDiscImport, "EIAstralDiscImport reads both discs and refuses damage") {
	TempDir t;
	std::vector<CabFile> files;
	for (const auto& rel : gi::requiredFiles()) {
		const auto slash = rel.find('/');
		std::string folder = rel.substr(0, slash);
		std::transform(folder.begin(), folder.end(), folder.begin(), [](unsigned char c) { return char(std::toupper(c)); });
		files.push_back({folder, rel.substr(slash + 1), bytesOf("cab " + rel), files.size() % 2 == 0});
	}
	files.push_back({"Support", "setup.dll", bytesOf("skipped")});
	Bytes hdr, cab;
	buildCabinet(files, hdr, cab);
	IsoBuilder installBuilder, playBuilder;
	writeBytes(t.path / "install.iso", installBuilder.build({{"DATA1.HDR;1", hdr}, {"DATA2.CAB;1", cab}}));
	const Bytes intro = bytesOf("the intro");
	writeBytes(t.path / "play.iso", playBuilder.build({{"RES/SPEECH.RES;1", bytesOf("speech")}, {"MOVIES/INTRO.BIK;1", intro}, {"SETUP.EXE;1", bytesOf("MZ")}}));
	gi::DiscSet set = gi::discOpen({t.path / "play.iso", t.path / "install.iso"});
	CHECK(set.error.empty());
	CHECK(set.files.size() == gi::requiredFiles().size() + 2);
	gi::Progress progress;
	const fs::path out = t.path / "game";
	CHECK(gi::discExtract(set, out, progress).empty());
	CHECK(fileBytes(out / "res/figures.res") == bytesOf("cab res/figures.res"));
	CHECK(fileBytes(out / "maps/zone1.mob") == bytesOf("cab maps/zone1.mob"));
	CHECK(fileBytes(out / "movies/intro.bik") == intro);
	CHECK(fileBytes(out / "res/speech.res") == bytesOf("speech"));
	CHECK(!fs::exists(out / "setup.exe"));
	CHECK(!fs::exists(out / "support"));
	// The pair.
	CHECK(gi::discOpen({t.path / "play.iso"}).error.key == "Select both Lost in Astral ISO images together.");
	CHECK(gi::discOpen({t.path / "play.iso", t.path / "play.iso"}).error.key == "Select both Lost in Astral ISO images together.");
	IsoBuilder copyBuilder;
	writeBytes(t.path / "copy.iso", copyBuilder.build({{"RES/SPEECH.RES;1", bytesOf("speech")}, {"MOVIES/INTRO.BIK;1", intro}}));
	CHECK(gi::discOpen({t.path / "play.iso", t.path / "copy.iso"}).error.key == "Select the install disc and the play disc, not two copies of the same disc.");
	IsoBuilder otherBuilder;
	writeBytes(t.path / "other.iso", otherBuilder.build({{"OTHER.TXT;1", bytesOf("x")}}));
	CHECK(gi::discOpen({t.path / "play.iso", t.path / "other.iso"}).error.key == "These images are not the supported Lost in Astral discs.");
	// A wrong MD5 stops the import.
	std::vector<CabFile> damaged = files;
	damaged[1].badMd5 = true;
	hdr.clear(); cab.clear();
	buildCabinet(damaged, hdr, cab);
	IsoBuilder badBuilder;
	writeBytes(t.path / "bad.iso", badBuilder.build({{"DATA1.HDR;1", hdr}, {"DATA2.CAB;1", cab}}));
	set = gi::discOpen({t.path / "play.iso", t.path / "bad.iso"});
	CHECK(set.error.empty());
	gi::Progress second;
	CHECK(gi::discExtract(set, t.path / "bad", second).key == "The expansion installer checksum failed.");
	// Traversal through the cabinet's folder and file names.
	for (const char* hostileName : {"..\\..\\evil.res", "C:\\evil.res"}) {
		std::vector<CabFile> evil = files;
		evil.push_back({"RES", hostileName, bytesOf("x")});
		hdr.clear(); cab.clear();
		buildCabinet(evil, hdr, cab);
		IsoBuilder evilBuilder;
		writeBytes(t.path / "evil.iso", evilBuilder.build({{"DATA1.HDR;1", hdr}, {"DATA2.CAB;1", cab}}));
		CHECK(gi::discOpen({t.path / "play.iso", t.path / "evil.iso"}).error.key == "The disc image contains an invalid file path.");
	}
	// A file claiming bytes past its cabinet.
	std::vector<CabFile> plain = files;
	hdr.clear(); cab.clear();
	buildCabinet(plain, hdr, cab);
	cab.resize(cab.size() - 10);  // the skipped support file and part of the file before it
	IsoBuilder cutBuilder;
	writeBytes(t.path / "cut.iso", cutBuilder.build({{"DATA1.HDR;1", hdr}, {"DATA2.CAB;1", cab}}));
	CHECK(gi::discOpen({t.path / "play.iso", t.path / "cut.iso"}).error.key == "The disc image is incomplete.");
}

EI_TEST_CASE(testDataPack, "PrivateDataImport's data pack validates before writing") {
	TempDir t;
	const auto pack = [&t](const std::string& index, const std::string& payload) {
		Bytes out = bytesOf("EIPACK01");
		put32(out, uint32_t(index.size()));
		putText(out, index);
		putText(out, payload);
		const fs::path path = t.path / "p.eipack";
		writeBytes(path, out);
		return path;
	};
	const auto run = [&t](const fs::path& path) {
		std::error_code ec;
		fs::remove_all(t.path / "out", ec);
		gi::Progress progress;
		return gi::packExtract(path, t.path / "out", progress).key;
	};
	const fs::path good = pack(R"({"res/a.res":{"offset":0,"size":3},"maps/b.mob":{"offset":3,"size":2}})", "abcde");
	CHECK(gi::isDataPack(good));
	CHECK(run(good).empty());
	CHECK(fileBytes(t.path / "out/res/a.res") == bytesOf("abc"));
	CHECK(fileBytes(t.path / "out/maps/b.mob") == bytesOf("de"));
	CHECK(run(pack(R"({"../evil":{"offset":0,"size":1}})", "x")) == "Invalid data pack path.");
	CHECK(!fs::exists(t.path / "evil"));
	CHECK(run(pack(R"({"/abs":{"offset":0,"size":1}})", "x")) == "Invalid data pack path.");
	CHECK(run(pack(R"({"a\\b":{"offset":0,"size":1}})", "x")) == "Invalid data pack path.");
	CHECK(run(pack(R"({"a":{"offset":5,"size":100}})", "x")) == "Invalid data pack range.");
	CHECK(run(pack(R"({"a":{"offset":-1,"size":1}})", "x")) == "Invalid data pack range.");
	CHECK(run(pack(R"({"a":{"offset":0,"size":3000000000}})", "x")) == "Invalid data pack range.");
	CHECK(run(pack(R"({"a":1})", "x")) == "Invalid data pack entry.");
	CHECK(run(pack(R"([1,2])", "x")) == "Invalid data pack index.");
	writeText(t.path / "plain.txt", "not a pack");
	CHECK(!gi::isDataPack(t.path / "plain.txt"));
}

EI_TEST_CASE(testManagedFolders, "DataSwitch deletes only copies the game unpacked") {
	TempDir t;
	CHECK(gi::managedName("game") && gi::managedName("game-123") && gi::managedName("import-9"));
	CHECK(!gi::managedName("game-") && !gi::managedName("game-1a") && !gi::managedName("games") && !gi::managedName("saves"));
	const fs::path base = t.path / "Saved";
	fs::create_directories(base / "game-7");
	fs::create_directories(base / "SaveGames");
	fs::create_directories(t.path / "game-8");
	writeText(base / "game-7/x", "x");
	CHECK(gi::managed(base / "game-7", base));
	CHECK(!gi::managed(base / "SaveGames", base));
	CHECK(!gi::managed(t.path / "game-8", base));
	CHECK(!gi::managed(base / "game-7/../../game-8", base));
	CHECK(!gi::discard(base / "SaveGames", base) && fs::exists(base / "SaveGames"));
	CHECK(!gi::discard(t.path / "game-8", base) && fs::exists(t.path / "game-8"));
	CHECK(gi::discard(base / "game-7", base) && !fs::exists(base / "game-7"));
	CHECK(gi::newImportFolder(base, 5).filename() == "game-5");
	fs::create_directories(base / "game-5");
	CHECK(gi::newImportFolder(base, 5).filename() == "game-6");
}

EI_TEST_CASE(testVerifyFolder, "DataSwitch.verify checks a whole copy of the game") {
	TempDir t;
	CHECK(gi::verifyFolder(t.path / "absent").key == "Folder does not exist.");
	CHECK(gi::verifyFolder(t.path).key == "Missing %s - point this at the Evil Islands install folder (the one containing game.exe).");
	const Bytes res = buildRes({{"x.txt", bytesOf("x")}});
	for (const char* rel : {"res/textures.res", "res/figures.res", "res/redress.res", "res/database.res", "res/texts.res"}) writeBytes(t.path / rel, res);
	writeBytes(t.path / "maps/zone1.mpr", bytesOf("x"));
	writeBytes(t.path / "maps/zone1.mob", bytesOf("x"));
	CHECK(gi::verifyFolder(t.path).key == "Could not read the game archives in res/.");  // an empty database
	writeBytes(t.path / "res/broken.res", bytesOf("not an archive"));
	const auto damaged = gi::verifyFolder(t.path);
	CHECK(damaged.key == "Damaged game archive: %s" && damaged.arg == "res/broken.res");
	fs::remove(t.path / "res/broken.res");
	fs::remove(t.path / "maps/zone1.mob");
	CHECK(gi::verifyFolder(t.path).key == "Missing %s - point this at the Evil Islands install folder (the one containing game.exe).");
}

EI_TEST_CASE(testModManifestSchema, "ModSchema accepts the contract and refuses the rest") {
	const auto error = [](const std::string& text) {
		Json m;
		CHECK(modjson::parse(text, m));
		return manifestError(m).english();
	};
	const std::string base = R"("api":1,"id":"a.b","version":"1.0","title":"T","campaigns":["cursed_lands"])";
	CHECK(error("{" + base + "}").empty());
	CHECK(error("[]") == "The manifest must be an object.");
	CHECK(error(R"({"api":9})") == "This mod needs a different mod API version.");
	CHECK(error(R"({"api":1.5})") == "This mod needs a different mod API version.");
	// PAR-76d3444: the same archive entry (any case) or database field twice is refused at install, with its name
	// (before: accepted, then every profile enabling it was refused as a conflict of the mod with itself).
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"textures.res","entry":"a.mmp","file":"f"},{"archive":"textures.res","entry":"A.mmp","file":"g"}]})") == "Duplicate archive override: textures.res/a.mmp");
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"textures.res","entry":"a.mmp","file":"f"},{"archive":"redress.res","entry":"a.mmp","file":"g"}]})").empty());
	CHECK(error("{" + base + R"(,"shop_rules":"other"})") == "Damaged manifest.");
	CHECK(error("{" + base + R"(,"shop_rules":true})") == "Damaged manifest.");
	CHECK(error("{" + base + R"(,"shop_rules":"four_mixed"})").empty());
	CHECK(error("{" + base + R"(,"lua":"x"})") == "This build supports texture packages, not legacy gameplay mods.");
	CHECK(error("{" + base + R"(,"files":[]})") == "This build supports texture packages, not legacy gameplay mods.");
	// ModSchema's formula block: package API 3, formula API 1, declared .lua modules, known hooks once each.
	const std::string formula = R"({"api":3,"id":"a","version":"1","title":"T","description":"D","translations":{"ru":{"title":"T","description":"D"},"de":{"title":"T","description":"D"}},"campaigns":["cursed_lands"],"script":{"api":1,"modules":{"m":"m.lua"},"entry":"m","hooks":["experience_reward"]})";
	CHECK(error(formula + "}") == "");
	CHECK(error(R"({"api":2,"id":"a","version":"1","title":"T","campaigns":["cursed_lands"],"script":{"api":1,"modules":{"m":"m.lua"},"entry":"m","hooks":["experience_reward"]}})") == "Formula scripts require package API 3.");
	CHECK(error(R"({"api":3,"id":"a","version":"1","title":"T","campaigns":["cursed_lands"],"script":{"api":2,"modules":{"m":"m.lua"},"entry":"m","hooks":["experience_reward"]}})") == "Unsupported formula API.");
	CHECK(error(R"({"api":3,"id":"a","version":"1","title":"T","campaigns":["cursed_lands"],"script":{"api":1,"modules":{"m":"m.lua"},"entry":"x","hooks":["experience_reward"]}})") == "Invalid formula entry module.");
	CHECK(error(R"({"api":3,"id":"a","version":"1","title":"T","campaigns":["cursed_lands"],"script":{"api":1,"modules":{"m":"../m.lua"},"entry":"m","hooks":["experience_reward"]}})") == "Invalid formula module path.");
	CHECK(error(R"({"api":3,"id":"a","version":"1","title":"T","campaigns":["cursed_lands"],"script":{"api":1,"modules":{"m":"m.txt"},"entry":"m","hooks":["experience_reward"]}})") == "Invalid formula module path.");
	CHECK(error(R"({"api":3,"id":"a","version":"1","title":"T","campaigns":["cursed_lands"],"script":{"api":1,"modules":{"m":"m.lua"},"entry":"m","hooks":["experience_reward","experience_reward"]}})") == "Invalid formula hooks.");
	CHECK(error(R"({"api":3,"id":"a","version":"1","title":"T","campaigns":["cursed_lands"],"script":{"api":1,"modules":{"m":"m.lua"},"entry":"m","hooks":["spawn"]}})") == "Invalid formula hooks.");
	CHECK(error(formula + R"(,"modes":["original_multiplayer"]})").empty());
	CHECK(error(formula + R"(,"modes":["unknown"]})") == "Unknown game mode.");
	{ei::modjson::Value fm; CHECK(ei::modjson::parse(formula + "}", fm) && ei::modstore::assetFiles(fm) == std::vector<std::string>{"m.lua"});}
	CHECK(error(R"({"api":1,"id":"A B","version":"1","title":"T","campaigns":["cursed_lands"]})") == "Invalid mod id.");
	CHECK(error(R"({"api":1,"id":"..","version":"1","title":"T","campaigns":["cursed_lands"]})") == "Invalid mod id.");
	CHECK(error(R"({"api":1,"id":"a","version":"../1","title":"T","campaigns":["cursed_lands"]})") == "Invalid mod version.");
	CHECK(error(R"({"api":1,"id":"a","version":"1","campaigns":["cursed_lands"]})") == "Invalid mod title.");
	CHECK(error(R"({"api":1,"id":"a","version":"1","title":"T"})") == "Declare the supported campaigns.");
	CHECK(error(R"({"api":1,"id":"a","version":"1","title":"T","campaigns":["mine"]})") == "Custom campaigns are not supported by API 1.");
	CHECK(error("{" + base + R"(,"modes":["x"]})") == "Unknown game mode.");
	CHECK(error("{" + base + R"(,"requires":["a.b"]})") == "Invalid dependency or conflict.");
	for (const char* path : {"../x.mmp", "/x.mmp", "C:/x.mmp", "a\\x.mmp"}) {
		CHECK(error("{" + base + R"(,"overrides":[{"archive":"textures.res","entry":"x.mmp","file":")" + modjson::canonical(Json::makeString(path)).substr(1)
			+ R"(}]})") == "Invalid override path.");
	}
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"materials.res","entry":"x.mmp","file":"f"}]})") == "Mods can replace and add files in textures.res, redress.res, menus.res, figures.res, texts.res, textslmp.res, database.res, databaselmp.res, sfx.res, speech.res, outro.res, gfx.res, aiinfo.res, movies, maps, config, camera, stream and res.");
	// GH-308: database.res takes the game's database files (before: refused as another archive), and such a package
	// is a gameplay package.
	for (const char* entry : {"units.udb", "ITEMS.IDB", "perks.pdb", "spells.sdb", "quests.qdb", "levers.ldb", "prints.db", "unhufe.adb", "newbeast.adb"})
		CHECK(error("{" + base + R"(,"overrides":[{"archive":"database.res","entry":")" + std::string(entry) + R"(","file":"f"}]})").empty());
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"database.res","entry":"x.mmp","file":"f"}]})") == "Database overrides must be the game's database files (UDB, IDB, PDB, SDB, QDB, LDB, DB or ADB).");
	{
		Json m;
		CHECK(modjson::parse("{" + base + R"(,"shop_rules":"four_mixed"})", m) && gameplay(m));
		CHECK(modjson::parse("{" + base + R"(,"overrides":[{"archive":"database.res","entry":"units.udb","file":"f"}]})", m) && gameplay(m));
		// GH-308: databaselmp.res, the original's multiplayer database: the same files, and a gameplay package too
		// (before: refused as another archive).
		CHECK(modjson::parse("{" + base + R"(,"overrides":[{"archive":"databaselmp.res","entry":"items.idb","file":"f"}]})", m) && manifestError(m).empty() && gameplay(m));
		CHECK(error("{" + base + R"(,"overrides":[{"archive":"databaselmp.res","entry":"map-lmp.txt","file":"f"}]})") == "Database overrides must be the game's database files (UDB, IDB, PDB, SDB, QDB, LDB, DB or ADB).");
		CHECK(modjson::parse("{" + base + R"(,"overrides":[{"archive":"figures.res","entry":"a.mod","file":"f"}]})", m) && !gameplay(m));
	}
	// GH-308: menus.res takes its layout and the signposts' models besides textures; other archives of textures only MMP.
	for (const char* entry : {"menus.reg", "MENUS.REG", "unmoco2.mod", "unmoco1.anm", "unmoco2.bon", "sign.fig", "board.mmp"})
		CHECK(error("{" + base + R"(,"overrides":[{"archive":"menus.res","entry":")" + std::string(entry) + R"(","file":"f"}]})").empty());
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"menus.res","entry":"menus.txt","file":"f"}]})") == "Menu overrides must be MMP files, menus.reg or model files (MOD, FIG, BON, ANM).");
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"textures.res","entry":"menus.reg","file":"f"}]})") == "Texture overrides must be MMP files.");
	{
		Json m;
		CHECK(modjson::parse("{" + base + R"(,"overrides":[{"archive":"menus.res","entry":"menus.reg","file":"f"}]})", m) && !gameplay(m));
	}
	// GH-308 stage 1: figures.res takes a model's files (before: refused as another archive).
	for (const char* entry : {"unmobi.mod", "UNMOBI.BON", "newbeast.anm", "newbeast.fig"})
		CHECK(error("{" + base + R"(,"overrides":[{"archive":"figures.res","entry":")" + std::string(entry) + R"(","file":"f"}]})").empty());
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"figures.res","entry":"x.mmp","file":"f"}]})") == "Figure overrides must be MOD, FIG, BON or ANM files.");
	// GH-308 stage 1: texts.res and textslmp.res take text entries by their names (spaces, no extension).
	for (const char* archive : {"texts.res", "textslmp.res"})
		CHECK(error("{" + base + R"(,"overrides":[{"archive":")" + std::string(archive) + R"(","entry":"quest q72h","file":"f"}]})").empty());
	// GH-333: the two zone lists are gameplay data, each in its own archive.
	for (const char* row : {R"({"archive":"texts.res","entry":"Map.txt","file":"f"})",
		R"({"archive":"textslmp.res","entry":"map-LMP.txt","file":"f"})"}) {
		Json m;
		CHECK(modjson::parse("{" + base + R"(,"overrides":[)" + row + "]}", m));
		CHECK(manifestError(m).empty() && gameplay(m));
	}
	CHECK(!error("{" + base + R"(,"overrides":[{"archive":"texts.res","entry":"map-lmp.txt","file":"f"}]})").empty());
	CHECK(!error("{" + base + R"(,"overrides":[{"archive":"textslmp.res","entry":"map.txt","file":"f"}]})").empty());
	CHECK(overlaidArchives() == std::vector<std::string>({"textures.res", "redress.res", "menus.res", "figures.res", "texts.res", "textslmp.res"}));
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"textures.res","entry":"x.dll","file":"f"}]})") == "Texture overrides must be MMP files.");
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"sfx.res","entry":"a.wav","file":"f"}]})").empty());
	// CL-205: flip_vertical is a texture override's (or the package's) true or false.
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"textures.res","entry":"x.mmp","file":"f","flip_vertical":true}]})").empty());
	CHECK(error("{" + base + R"(,"flip_vertical":false,"overrides":[{"archive":"textures.res","entry":"x.mmp","file":"f"}]})").empty());
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"textures.res","entry":"x.mmp","file":"f","flip_vertical":1}]})") == "Invalid archive overrides.");
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"sfx.res","entry":"a.wav","file":"f","flip_vertical":true}]})") == "Invalid archive overrides.");
	CHECK(error("{" + base + R"(,"flip_vertical":"yes"})") == "Invalid archive overrides.");
	// GitHub #141: the films by name, BIK only (before: refused as an unknown archive).
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"movies","entry":"Intro.BIK","file":"f"}]})").empty());
	CHECK(error("{" + base + R"(,"overrides":[{"archive":"movies","entry":"intro.avi","file":"f"}]})") == "Movie overrides must be BIK files.");
	CHECK(error("{" + base + R"(,"patches":[{"table":"weapons","record":"x","field":"hp","value":1}]})") == "Unsupported database table.");
	CHECK(error("{" + base + R"(,"patches":[{"table":"perks","record":"x","field":"hp","value":1}]})") == "Unsupported database field.");
	CHECK(error("{" + base + R"(,"patches":[{"table":"perks","record":"x","field":"cost","value":-1}]})") == "Invalid database value.");
	CHECK(error("{" + base + R"(,"patches":[{"table":"perks","record":"X","field":"cost","value":1},{"table":"perks","record":"x","field":"cost","value":2}]})") == "Duplicate database patch: campaign/perks/x/cost");  // PAR-76d3444
	CHECK(error("{" + base + R"(,"patches":[{"table":"perks","record":"x","field":"cost","value":1},{"table":"perks","record":"x","field":"cost","value":2,"database":"multiplayer"}]})").empty());
	CHECK(error("{" + base + R"(,"patches":[{"table":"perks","record":"x","field":"cost","value":5}]})").empty());
	CHECK(error("{" + base + R"(,"options":[{"id":"o","label":"L","type":"number","min":1,"max":30,"default":5,"binding":"nope"}]})") == "Unsupported capability: nope");
	CHECK(error("{" + base + R"(,"options":[{"id":"o","label":"L","type":"number","min":1,"max":90,"default":5,"binding":"revival.seconds"}]})") == "Unsupported capability range.");
	CHECK(error("{" + base + R"(,"options":[{"id":"o","label":"L","type":"number","min":1,"max":30,"default":99,"binding":"revival.seconds"}]})") == "o: Value is outside the allowed range.");
	CHECK(error("{" + base + R"(,"options":[{"id":"o","label":"L","type":"number","min":1,"max":30,"default":2,"binding":"revival.seconds"}]})").empty());
	CHECK(error(R"({"api":3,"id":"a","version":"1","title":"T","description":"D","campaigns":["cursed_lands"]})") == "Package API 3 requires English, Russian and German text.");
	CHECK(error(R"({"api":3,"id":"a","version":"1","title":"T","description":"D","campaigns":["cursed_lands"],"translations":{"ru":{"title":"Т","description":"Д"},"de":{"title":"T","description":"D"}}})").empty());
	CHECK(error(R"({"api":2,"id":"a","version":"1","title":"T","campaigns":["cursed_lands"],"patches":[{"table":"perks","record":"x","field":"cost","value":5}]})") == "Package API 2 currently supports texture packs only.");
}

EI_TEST_CASE(testModJson, "the manifest reader is strict and canonical") {
	Json v;
	CHECK(modjson::parse(R"( {"b":[1,2.5,true,null,"x\n\u0416"],"a":{}} )", v));
	CHECK(modjson::canonical(v) == "{\"a\":{},\"b\":[1.0,2.5,true,null,\"x\\n\xD0\x96\"]}");
	for (const char* bad : {"", "{", "[1,]", "{\"a\":1,}", "{\"a\":1,\"a\":2}", "01", "1.", "\"\\x\"", "\"\t\"", "nul", "1 2", "\"\xff\"", "\"\\ud800\"", "1e999"}) CHECK(!modjson::parse(bad, v));
	const std::string deep(100, '[');
	CHECK(!modjson::parse(deep + std::string(100, ']'), v));
}

EI_TEST_CASE(testModSnapshotNeeded, "GH-307: a snapshot marks the cosmetic packages a gameplay package requires") {
	TempDir t;
	Store store(t.path / "mods");
	store.rescan();
	const std::string look = R"({"api":1,"id":"look.pack","version":"1.0.0","title":"Look","description":"d","campaigns":["cursed_lands"],
	 "overrides":[{"archive":"textures.res","entry":"sub/Grass.mmp","file":"assets/grass.mmp"}]})";
	const std::string other = R"({"api":1,"id":"other.look","version":"1.0.0","title":"Other","description":"d","campaigns":["cursed_lands"],
	 "overrides":[{"archive":"textures.res","entry":"sub/Sand.mmp","file":"assets/sand.mmp"}]})";
	const std::string rules = R"({"api":1,"id":"rules.pack","version":"1.0.0","title":"Rules","description":"d","campaigns":["cursed_lands"],
	 "requires":["look.pack"],
	 "options":[{"id":"sec","label":"Seconds","help":"h","type":"number","min":1,"max":30,"default":9,"binding":"revival.seconds"}]})";
	CHECK(!store.importPackage(zipFile(t, "l.eimod", {{"mod.json", bytesOf(look)}, {"assets/grass.mmp", bytesOf("g")}}), "n1"));
	CHECK(!store.importPackage(zipFile(t, "o.eimod", {{"mod.json", bytesOf(other)}, {"assets/sand.mmp", bytesOf("s")}}), "n2"));
	CHECK(!store.importPackage(zipFile(t, "r.eimod", {{"mod.json", bytesOf(rules)}}), "n3"));
	const Json config = snapshot(store.catalog(), {"look.pack@1.0.0", "other.look@1.0.0", "rules.pack@1.0.0"}, {}, "cursed_lands", "p");
	std::map<std::string, const Json*> rows;
	for (const Json& p : config.get("packages")->array) rows[p.get("id")->string] = &p;
	CHECK(rows.at("look.pack")->get("needed") && rows.at("look.pack")->get("needed")->boolean);
	CHECK(!rows.at("other.look")->get("needed"));
	CHECK(!rows.at("rules.pack")->get("needed"));
	CHECK(!rows.at("look.pack")->get("gameplay")->boolean);
	// The host sends the gameplay package and what it needs, not another cosmetic choice.
	CHECK(joinRequired(config, "rules.pack@1.0.0") && joinRequired(config, "look.pack@1.0.0"));
	CHECK(!joinRequired(config, "other.look@1.0.0") && !joinRequired(config, "rules.pack@2.0.0"));
}

EI_TEST_CASE(testModPackInstalled, "GH-307: an installed package packed for a guest installs there with the same content digest") {
	TempDir t;
	Store host(t.path / "host");
	host.rescan();
	const std::string manifest = R"({"api":1,"id":"a.tex","version":"1.0.0","title":"Tex","description":"d","campaigns":["cursed_lands"],
	 "overrides":[{"archive":"textures.res","entry":"sub/Grass.mmp","file":"assets/grass.mmp"}],
	 "options":[{"id":"sec","label":"Seconds","help":"h","type":"number","min":1,"max":30,"default":9,"binding":"revival.seconds"}]})";
	CHECK(!host.importPackage(zipFile(t, "a.eimod", {{"mod.json", bytesOf(manifest)}, {"assets/grass.mmp", bytesOf("picture")}}), "n1"));
	const std::string digest = host.catalog().at("a.tex@1.0.0").digest;
	Bytes packed;
	CHECK(!packInstalled(t.path / "host/a.tex@1.0.0", packed));
	const ar::ZipIndex index = ar::zipInspect([&] { writeBytes(t.path / "sent.eimod", packed); return t.path / "sent.eimod"; }(), MaxExtendedPackage, MaxPackage);
	CHECK(index.error.empty() && index.files.size() == 2 && index.files.at("assets/grass.mmp").method == 0);
	Store guest(t.path / "guest");
	guest.rescan();
	CHECK(!guest.importPackage(t.path / "sent.eimod", "n2"));
	CHECK(guest.catalog().count("a.tex@1.0.0") == 1 && guest.catalog().at("a.tex@1.0.0").digest == digest);
	CHECK(fileBytes(t.path / "guest/a.tex@1.0.0/assets/grass.mmp") == bytesOf("picture"));
	// Nothing there, or a file over the limit, sends nothing.
	CHECK(packInstalled(t.path / "host/b@1", packed).key == "The package is not installed.");
	CHECK(packed.empty());
}

EI_TEST_CASE(testModPackInstalledOnlyDeclared, "PAR-d00fb05: a host folder with undeclared extras or an absent override file packs to what a guest installs") {
	TempDir t;
	Store host(t.path / "host");
	host.rescan();
	const std::string manifest = R"({"api":1,"id":"a.tex","version":"1.0.0","title":"Tex","description":"d","campaigns":["cursed_lands"],
	 "overrides":[{"archive":"textures.res","entry":"sub/Grass.mmp","file":"assets/grass.mmp"},{"archive":"textures.res","entry":"sub/Sand.mmp","file":"assets/sand.mmp"}]})";
	CHECK(!host.importPackage(zipFile(t, "a.eimod", {{"mod.json", bytesOf(manifest)}, {"assets/grass.mmp", bytesOf("g")}, {"assets/sand.mmp", bytesOf("s")}}), "n1"));
	const fs::path dir = t.path / "host/a.tex@1.0.0";
	// Files a player or a tool left in the installed folder.
	writeBytes(dir / "readme.txt", bytesOf("hi"));
	writeBytes(dir / ".git/HEAD", bytesOf("ref"));
	host.rescan();
	Bytes packed;
	CHECK(!packInstalled(dir, packed));
	writeBytes(t.path / "sent.eimod", packed);
	Store guest(t.path / "guest");
	guest.rescan();
	CHECK(!guest.importPackage(t.path / "sent.eimod", "n2"));  // before: "Undeclared file: .git/HEAD"
	CHECK(guest.catalog().count("a.tex@1.0.0") == 1 && guest.catalog().at("a.tex@1.0.0").digest == host.catalog().at("a.tex@1.0.0").digest);
	// An override's file the host's folder lacks (CL-208 skips that override): the guest's join tolerates it.
	fs::remove(dir / "assets/sand.mmp");
	host.rescan();
	const std::string digest = host.catalog().at("a.tex@1.0.0").digest;
	CHECK(!packInstalled(dir, packed));
	writeBytes(t.path / "sent2.eimod", packed);
	const fs::path staging = t.path / "staging", elsewhere = t.path / "elsewhere";
	const Staged strict = stagePackage(t.path / "sent2.eimod", staging, elsewhere);
	CHECK(strict.error.key == "Missing asset: %s");  // an import still needs every declared file
	removeTree(staging);
	const Staged joined = stagePackage(t.path / "sent2.eimod", staging, elsewhere, nullptr, true);
	CHECK(!joined.error);
	const auto inspected = inspectPackage(staging, joined.manifest);
	CHECK(inspected.package.digest == digest);
	CHECK((inspected.package.missing == std::vector<std::string>{"assets/sand.mmp"}));
}

EI_TEST_CASE(testModStoreInstall, "ModStore installs, resolves, mounts and removes packages") {
	TempDir t;
	const fs::path root = t.path / "mods";
	Store store(root);
	store.rescan();
	CHECK(store.catalog().empty());
	const Bytes picture = bytesOf("new picture");
	const std::string manifest = R"({"api":1,"id":"a.tex","version":"1.0.0","title":"Tex","description":"d","campaigns":["cursed_lands"],
	 "overrides":[{"archive":"textures.res","entry":"sub/Grass.mmp","file":"assets/grass.mmp"}],
	 "patches":[{"table":"monster_prototypes","record":"Wolf","field":"hp","value":77}],
	 "options":[{"id":"sec","label":"Seconds","help":"h","type":"number","min":1,"max":30,"default":9,"binding":"revival.seconds"}]})";
	const fs::path zip = zipFile(t, "a.eimod", {{"mod.json", bytesOf(manifest)}, {"assets/grass.mmp", picture}});
	CHECK(!store.importPackage(zip, "n1"));
	CHECK(store.catalog().count("a.tex@1.0.0") == 1);
	CHECK(fileBytes(root / "a.tex@1.0.0/assets/grass.mmp") == picture);
	const auto mountedArt = [&]() {
		ProfileMods selected;
		selected.packages = {"a.tex@1.0.0"};
		const auto active = mount(store.catalog(), selected, "cursed_lands");
		return active.artHashes.at(active.overrides.at("textures.res").at("sub/grass.mmp"));
	};
	// CL-1001. Publishing moved the directory. Use the inspected bytes, without re-reading
	// that asset or looking up the hash of an earlier install at the destination path.
	const auto firstArt = mountedArt();
	CHECK(firstArt.size() == 64);
	// No staging left, the original package untouched.
	size_t folders = 0;
	for (const auto& item : fs::directory_iterator(root)) { (void)item; ++folders; }
	CHECK(folders == 1);
	CHECK(fs::exists(zip));
	CHECK(store.importPackage(zip, "n2").key == "This version is already installed. Use a new version to preserve existing saves.");
	// Files the manifest does not declare, or does and lacks.
	CHECK(store.importPackage(zipFile(t, "b.zip", {{"mod.json", bytesOf(R"({"api":1,"id":"b","version":"1","title":"B","campaigns":["cursed_lands"]})")}, {"run.exe", bytesOf("MZ")}}), "n3").english() == "Undeclared file: run.exe");
	CHECK(store.importPackage(zipFile(t, "c.zip", {{"mod.json", bytesOf(R"({"api":1,"id":"c","version":"1","title":"C","campaigns":["cursed_lands"],"overrides":[{"archive":"textures.res","entry":"x.mmp","file":"x.mmp"}]})")}}), "n4").english() == "Missing asset: x.mmp");
	CHECK(store.importPackage(zipFile(t, "d.zip", {{"mod.json", bytesOf(R"({"api":1,"id":"d","version":"1","title":"D","campaigns":["cursed_lands"],"overrides":[{"archive":"textures.res","entry":"x.mmp","file":"x.mmp"}]})")}, {"x.mmp", {}}}), "n5").english() == "Damaged or empty package member: x.mmp");
	CHECK(!fs::exists(root / "b@1"));
	// Survives a rescan with the same digest; a changed file is reported and not mounted.
	const std::string digestBefore = store.catalog().at("a.tex@1.0.0").digest;
	CHECK(digestBefore.size() == 64);
	store.rescan();  // the import hashed the staged copy; the first rescan hashes the installed one
	CHECK(store.catalog().at("a.tex@1.0.0").digest == digestBefore);
	const uint64_t readsBefore = assetHashReads();
	store.rescan();
	CHECK(store.catalog().at("a.tex@1.0.0").digest == digestBefore);
	// Load audit LDP: an unchanged installed asset is not hashed again on a rescan.
	CHECK(assetHashReads() == readsBefore);
	CHECK(mountedArt() == firstArt && assetHashReads() == readsBefore);
	{
		// The same size, other bytes, a later write time: hashed again, and the digest follows the bytes.
		const fs::path grass = root / "a.tex@1.0.0/assets/grass.mmp";
		const auto when = fs::last_write_time(grass);
		std::ofstream(grass, std::ios::binary) << "old picture";
		fs::last_write_time(grass, when + std::chrono::seconds(2));
		store.rescan();
		CHECK(assetHashReads() == readsBefore + 1);
		CHECK(store.catalog().count("a.tex@1.0.0") == 1 && store.catalog().at("a.tex@1.0.0").digest != digestBefore);
		CHECK(mountedArt() != firstArt);
		std::ofstream(grass, std::ios::binary) << "new picture";
		fs::last_write_time(grass, when + std::chrono::seconds(4));
		store.rescan();
		CHECK(store.catalog().at("a.tex@1.0.0").digest == digestBefore);
	}
	// Mounted: overrides by lower-case entry, patches, options at their value.
	ProfileMods profile;
	profile.packages = {"a.tex@1.0.0"};
	Mounted mounted = mount(store.catalog(), profile, "cursed_lands");
	CHECK(mounted.error.empty());
	CHECK(mounted.overrides.at("textures.res").count("sub/grass.mmp") == 1);
	CHECK(mounted.flipped["textures.res"].empty());
	// CL-205: the package's flip_vertical is each texture's default; an override's own value wins.
	CHECK(store.importPackage(zipFile(t, "flip.zip", {{"mod.json", bytesOf(R"({"api":1,"id":"f.flip","version":"1","title":"F","campaigns":["cursed_lands"],"flip_vertical":true,"overrides":[{"archive":"textures.res","entry":"Up.mmp","file":"up.png"},{"archive":"redress.res","entry":"keep.mmp","file":"keep.png","flip_vertical":false}]})")}, {"up.png", bytesOf("u")}, {"keep.png", bytesOf("k")}}), "nflip").empty());
	ProfileMods flipProfile;
	flipProfile.packages = {"f.flip@1"};
	Mounted flipMounted = mount(store.catalog(), flipProfile, "cursed_lands");
	CHECK(flipMounted.error.empty());
	CHECK(flipMounted.flipped["textures.res"].count("up.mmp") == 1);
	CHECK(flipMounted.flipped["redress.res"].empty());
	// CL-208: an installed mod whose override file is missing still loads; only that override is left out.
	std::error_code removed;
	fs::remove(root / "f.flip@1/keep.png", removed);
	store.rescan();
	CHECK(store.catalog().count("f.flip@1") == 1);
	if (store.catalog().count("f.flip@1")) {
		CHECK(store.catalog().at("f.flip@1").missing == std::vector<std::string>{"keep.png"});
		Mounted partial = mount(store.catalog(), flipProfile, "cursed_lands");
		CHECK(partial.error.empty() && partial.overrides["textures.res"].count("up.mmp") == 1 && !partial.overrides["redress.res"].count("keep.mmp"));
		CHECK(partial.skipped == std::vector<std::string>{"F: keep.png"});
		CHECK(store.importPackage(zipFile(t, "provider.zip", {{"mod.json", bytesOf(R"({"api":1,"id":"g.provider","version":"1","title":"G","campaigns":["cursed_lands"],"overrides":[{"archive":"redress.res","entry":"keep.mmp","file":"provided.png"}]})")}, {"provided.png", bytesOf("g")}}), "nprovider").empty());
		for (const bool providerFirst : {false, true}) {
			ProfileMods together;
			together.packages = {"f.flip@1", "g.provider@1"};
			if (providerFirst) std::swap(together.packages[0], together.packages[1]);
			const Mounted supplied = mount(store.catalog(), together, "cursed_lands");
			CHECK(supplied.error.empty());
			if (supplied.error.empty()) {
				CHECK(supplied.overrides.at("redress.res").at("keep.mmp") == ei::archives::toUtf8(root / "g.provider@1/provided.png"));
				CHECK(supplied.overrides.at("textures.res").count("up.mmp") == 1);
			}
		}
	}
	CHECK(mounted.patches.size() == 1 && mounted.patches[0].value == 77);
	CHECK(mounted.capabilities.at("revival.seconds") == 9);
	profile.values["a.tex:sec"] = 12;
	CHECK(mount(store.catalog(), profile, "cursed_lands").capabilities.at("revival.seconds") == 12);
	profile.values["a.tex:sec"] = 99;
	CHECK(mount(store.catalog(), profile, "cursed_lands").error.key == "%s: %s");
	{
		// AUD-13d9da4: profiles A (8 s) and B (21 s) with the same package. A switch keeps the mount, which takes B's
		// values; a refused value leaves the bound ones; an empty profile binds the defaults.
		ProfileMods a = profile;
		a.values = {{"a.tex:sec", 8}};
		Mounted shared = mount(store.catalog(), a, "cursed_lands");
		CHECK(shared.error.empty() && shared.capabilities.at("revival.seconds") == 8);
		CHECK(bindValues(shared, store.catalog(), {{"a.tex:sec", 21}}).empty());
		CHECK(shared.capabilities.at("revival.seconds") == 21);
		CHECK(bindValues(shared, store.catalog(), {{"a.tex:sec", 99}}).key == "%s: %s");
		CHECK(shared.capabilities.at("revival.seconds") == 21);
		CHECK(bindValues(shared, store.catalog(), {}).empty() && shared.capabilities.at("revival.seconds") == 9);
	}
	profile.values.clear();
	// Not this campaign, a missing package.
	CHECK(mount(store.catalog(), profile, "lost_in_astral").error.key == "%s does not support this campaign.");
	profile.packages = {"gone@1"};
	CHECK(mount(store.catalog(), profile, "cursed_lands").error.english() == "Missing package: gone@1");
	// Saves: gameplay packages must match; a texture-only pack would not count.
	profile.packages = {"a.tex@1.0.0"};
	const std::vector<std::string> order = {"a.tex@1.0.0"};
	const auto definitions = optionDefinitions(store.catalog(), order, "en");
	const Json with = snapshot(store.catalog(), order, profile.values, "cursed_lands", "p1");
	const Json without = snapshot(store.catalog(), {}, {}, "cursed_lands", "p1");
	std::map<std::string, double> values;
	CHECK(savedError(modjson::canonical(with), with, definitions, &values).empty());
	CHECK(values.at("a.tex:sec") == 9);
	{
		// AUD-1d1ed6d: in play the panel shows and edits the run's values. A save made with 12 s while the profile says
		// 20: the run's values are the save's; an edit at camp merges over them and its save reloads with it.
		const Json saved = snapshot(store.catalog(), order, {{"a.tex:sec", 12}}, "cursed_lands", "p1");
		std::map<std::string, double> run;
		CHECK(savedError(modjson::canonical(saved), with, definitions, &run).empty() && run.at("a.tex:sec") == 12);
		CHECK(runValues(definitions, run, {}).at("a.tex:sec") == 12);
		CHECK(runValues(definitions, {}, {}).at("a.tex:sec") == 9);
		const auto edited = runValues(definitions, run, {{"a.tex:sec", 15}});
		CHECK(edited.at("a.tex:sec") == 15);
		std::map<std::string, double> reloaded;
		const Json resaved = snapshot(store.catalog(), order, edited, "cursed_lands", "p1");
		CHECK(savedError(modjson::canonical(resaved), with, definitions, &reloaded).empty() && reloaded.at("a.tex:sec") == 15);
		// mod_store.gd editable("revive"): host, campaign play, no loading or scene, at camp.
		CHECK(campEditError(true, false, false, true).empty());
		CHECK(campEditError(false, false, false, true).english() == "Only the host can change this rule.");
		CHECK(campEditError(true, true, false, true).english() == "This rule applies to campaign play.");
		CHECK(campEditError(true, false, true, true).english() == "Wait for loading or the scene to finish.");
		CHECK(campEditError(true, false, false, false).english() == "Change this rule at camp.");
	}
	CHECK(savedError(modjson::canonical(with), without, {}).key == "Required setup: %s. Select a matching mod profile first.");
	CHECK(savedError("", with, definitions).key == "Required setup: %s. Select a matching mod profile first.");
	CHECK(savedError("", without, {}).empty());
	CHECK(savedError("not json", without, {}).key == "Unsupported saved mod configuration.");
	CHECK(requiredSummary(without) == "Current defaults (no gameplay mods)");
	CHECK(requiredSummary(with).find("a.tex 1.0.0 [") == 0);
	// Removal restores: the package is gone and mounting nothing overrides nothing.
	CHECK(!store.remove("a.tex@1.0.0"));
	CHECK(!fs::exists(root / "a.tex@1.0.0"));
	CHECK(store.remove("a.tex@1.0.0").key == "Missing package: %s");
	CHECK(mount(store.catalog(), ProfileMods{}, "cursed_lands").overrides.empty());
}

EI_TEST_CASE(testModResolve, "ModStore.resolve orders dependencies and refuses clashes") {
	TempDir t;
	Store store(t.path / "mods");
	const auto install = [&](const std::string& id, const std::string& version, const std::string& extra) {
		const std::string manifest = R"({"api":1,"id":")" + id + R"(","version":")" + version + R"(","title":")" + id + R"(","campaigns":["cursed_lands"])" + extra + "}";
		CHECK(!store.importPackage(zipFile(t, id + version + ".zip", {{"mod.json", bytesOf(manifest)}}), id + version));
	};
	install("base", "1", "");
	install("base", "2", "");
	install("uses", "1", R"(,"requires":["base"])");
	install("later", "1", R"(,"after":["uses"])");
	install("rival", "1", R"(,"conflicts":["base"])");
	install("loop1", "1", R"(,"requires":["loop2"])");
	install("loop2", "1", R"(,"requires":["loop1"])");
	install("p1", "1", R"(,"patches":[{"table":"perks","record":"X","field":"cost","value":1}])");
	install("p2", "1", R"(,"patches":[{"table":"perks","record":"x","field":"cost","value":2}])");
	const auto& c = store.catalog();
	const Resolved ok = resolve(c, {"later@1", "uses@1", "base@1"}, "cursed_lands");
	CHECK(ok.error.empty());
	CHECK(ok.order == (std::vector<std::string>{"base@1", "uses@1", "later@1"}));
	CHECK(resolve(c, {"base@1", "base@2"}, "cursed_lands").error.english() == "Choose one version of base");
	CHECK(resolve(c, {"uses@1"}, "cursed_lands").error.english() == "uses requires base");
	CHECK(resolve(c, {"rival@1", "base@1"}, "cursed_lands").error.english() == "rival conflicts with base");
	CHECK(resolve(c, {"loop1@1", "loop2@1"}, "cursed_lands").error.key == "The mod dependency order contains a cycle.");
	CHECK(resolve(c, {"p1@1", "p2@1"}, "cursed_lands").error.key == "Conflict on %s between %s and %s");
	// Formula packages' own options have no binding (ModFormula): two of them with the same option id
	// resolve, and their definitions carry an empty binding.
	const auto formula = [&](const std::string& id) {
		const std::string tr = R"({"title":"F","description":"D","options":{"k":{"label":"K","help":"H"}}})";
		const std::string manifest = R"({"api":3,"id":")" + id + R"(","version":"1","title":"F","description":"D","translations":{"ru":)" + tr + R"(,"de":)" + tr +
			R"(},"campaigns":["cursed_lands"],"options":[{"id":"k","label":"K","help":"H","type":"number","min":1,"max":5,"default":2}],)" +
			R"("script":{"api":1,"modules":{"m":"m.lua"},"entry":"m","hooks":["experience_reward"]}})";
		CHECK(!store.importPackage(zipFile(t, id + ".zip", {{"mod.json", bytesOf(manifest)}, {"m.lua", bytesOf("function experience_reward(v) return v end")}}), id));
	};
	formula("fa");
	formula("fb");
	const Resolved scripts = resolve(store.catalog(), {"fa@1", "fb@1"}, "cursed_lands");
	CHECK(scripts.error.empty());
	const std::vector<OptionDef> defs = optionDefinitions(store.catalog(), scripts.order, "en");
	CHECK(defs.size() == 2 && defs[0].binding.empty() && defs[1].binding.empty());
	// AUD-13d9da4: each formula package's options follow the bound profile, its own and no other's.
	ProfileMods both;
	both.packages = {"fa@1", "fb@1"};
	both.values = {{"fa:k", 4}};
	Mounted run = mount(store.catalog(), both, "cursed_lands");
	CHECK(run.error.empty() && run.formulas.size() == 2);
	const auto option = [&](const std::string& id) {
		for (const auto& b : run.formulas)
			if (b.id == id) return b.options.at("k");
		return -1.0;
	};
	CHECK(option("fa") == 4 && option("fb") == 2);
	CHECK(bindValues(run, store.catalog(), {{"fb:k", 5}}).empty());
	CHECK(option("fa") == 2 && option("fb") == 5);
	CHECK(run.capabilities.empty());
}

EI_TEST_CASE(testModSettingsRecovery, "A damaged mod profile file is kept, not overwritten") {
	TempDir t;
	const fs::path path = t.path / "EIModProfiles.json";
	{
		SettingsFile file(path);
		CHECK(!file.bad());
		Settings next;
		next.profiles["p1"].packages = {"a@1"};
		next.profiles["p1"].values["a:o"] = 2.5;
		CHECK(!file.commit(next, 1));
	}
	{
		SettingsFile file(path);
		CHECK(file.of("p1").packages.size() == 1 && file.of("p1").values.at("a:o") == 2.5);
		CHECK(file.of("p2").packages.empty());
	}
	writeText(path, "{damaged");
	SettingsFile file(path);
	CHECK(file.bad());
	CHECK(!file.commit({}, 42));
	CHECK(fileBytes(t.path / "EIModProfiles.json.recovery-42") == bytesOf("{damaged"));
	Settings parsed;
	CHECK(decodeSettings(encodeSettings({}), parsed));
	CHECK(!decodeSettings(R"({"version":2,"profiles":{}})", parsed));
	CHECK(!decodeSettings(R"({"version":1,"profiles":{"../x":{"packages":[],"values":{}}}})", parsed));
}

EI_TEST_CASE(testModCatalogUrls, "ModCatalog allows reviewed HTTPS hosts only") {
	const std::vector<std::string> hosts = {"allods.gipat.ru", "*.storage.yandex.net"};
	CHECK(allowedUrl("https://allods.gipat.ru/files/x.7z", hosts));
	CHECK(allowedUrl("https://ALLODS.gipat.ru/?a=1", hosts));
	CHECK(allowedUrl("https://s1.storage.yandex.net/x", hosts));
	for (const char* bad : {"http://allods.gipat.ru/x", "ftp://allods.gipat.ru/x", "https://evil.example/x", "https://allods.gipat.ru.evil.example/x",
		"https://user@allods.gipat.ru/x", "https://allods.gipat.ru:8443/x", "https://allods.gipat.ru%2eevil/x", "https://allods.gipat.ru\\@evil/x",
		"https://allods.gipat.ru/x#f", "https://storage.yandex.net/x", "https://evilstorage.yandex.net/x", ""}) CHECK(!allowedUrl(bad, hosts));
	// The stand-in is loopback only and only for an entry marked as one.
	CHECK(standInUrl("http://127.0.0.1:8080/a.7z"));
	for (const char* bad : {"http://localhost:8080/a", "http://127.0.0.1/a", "http://127.0.0.1:80a/a", "http://127.0.0.1:80", "https://127.0.0.1:80/a", "http://evil@127.0.0.1:80/a", "http://127.0.0.1.evil:80/a"}) CHECK(!standInUrl(bad));
	const auto& entries = catalogEntries();
	CHECK(entries.size() == 1);
	const CatalogEntry& hd = entries[0];
	CHECK(hd.key() == "community.hd-lands-textures@1.5.0");
	CHECK(hd.resources.size() == 44);
	CHECK(!hd.standIn && allowedUrl(hd.primary.url, hd.primary.hosts) && allowedUrl(hd.fallback.url, hd.fallback.hosts));
	CHECK(!urlAllowed(hd, "http://127.0.0.1:80/a", hd.primary.hosts));
	CHECK(unavailable(hd, "cursed_lands", true).empty());
	CHECK(unavailable(hd, "lost_in_astral", true).key == "This download is for Cursed Lands.");
	CHECK(unavailable(hd, "cursed_lands", false).key == "This build does not include the archive installer.");
	std::vector<CatalogEntry> parsed;
	CHECK(parseStandInCatalog(R"({"entries":[{"id":"x","version":"1","url":"http://127.0.0.1:1/a"}]})", parsed) && parsed[0].standIn);
	CHECK(!parseStandInCatalog(R"({"entries":[{"id":"x","version":"1","url":"https://allods.gipat.ru/a"}]})", parsed));
	CHECK(yandexLink(bytesOf(R"({"href":"https://a/b","method":"GET","templated":false})")) == "https://a/b");
	for (const char* bad : {R"({"href":"https://a/b","method":"POST","templated":false})", R"({"href":"https://a/b","method":"GET","templated":true})", R"({"method":"GET"})", "nope"}) CHECK(yandexLink(bytesOf(bad)).empty());
}

namespace {
// A scripted transport: what each URL answers, and what was asked.
struct FakeWeb {
	std::map<std::string, FetchResult> answers;
	std::map<std::string, Bytes> files;
	std::vector<std::string> asked;
	Fetcher fetcher() {
		return [this](const std::string& url, const fs::path& toFile, uint64_t limit, std::atomic<uint64_t>& received, const std::atomic<bool>&) {
			asked.push_back(url);
			FetchResult result;
			const auto file = files.find(url);
			if (file != files.end()) {
				result.transportOk = true;
				result.code = 200;
				if (file->second.size() > limit) {
					result.transportOk = false;
					return result;
				}
				received = file->second.size();
				if (toFile.empty()) result.body = file->second;
				else writeBytes(toFile, file->second);
				return result;
			}
			const auto answer = answers.find(url);
			if (answer != answers.end()) return answer->second;
			result.transportOk = true;
			result.code = 404;
			return result;
		};
	}
};
FetchResult redirectTo(const std::string& where) {
	FetchResult r;
	r.transportOk = true;
	r.code = 302;
	r.location = where;
	return r;
}
CatalogEntry eimodEntry(const Bytes& package) {
	CatalogEntry e;
	e.id = "web.pack";
	e.version = "1";
	e.title = "Web";
	e.format = "eimod";
	e.primary.url = "https://a.example/p.eimod";
	e.primary.hosts = {"a.example", "cdn.example"};
	e.bytes = package.size();
	e.sha256 = ei::codec::sha256Hex(package.data(), package.size());
	e.campaigns = {"cursed_lands"};
	return e;
}
}  // namespace

EI_TEST_CASE(testModDownload, "ModDownload verifies, follows only approved redirects, tries the backup once") {
	TempDir t;
	const Bytes package = buildZip({{"mod.json", bytesOf(R"({"api":1,"id":"web.pack","version":"1","title":"Web","campaigns":["cursed_lands"]})")}});
	const fs::path installed = t.path / "mods";
	const auto run = [&](const CatalogEntry& e, FakeWeb& web) {
		std::error_code ec;
		fs::remove_all(t.path / "work", ec);
		fs::create_directories(t.path / "work");
		DownloadStatus status;
		return downloadAndPrepare(e, t.path / "work", installed, web.fetcher(), status);
	};
	CatalogEntry e = eimodEntry(package);
	{
		FakeWeb web;
		web.files[e.primary.url] = package;
		DownloadResult r = run(e, web);
		CHECK(r.error.empty());
		CHECK(r.inspected.error.empty() && r.inspected.package.key == "web.pack@1");
		Store store(installed);
		CHECK(!store.publish(r.staged, r.manifest, &r.inspected));
		CHECK(store.catalog().count("web.pack@1") == 1);
		fs::remove_all(installed);
	}
	{
		// A redirect within the reviewed hosts works; to anywhere else it stops, and is not requested.
		FakeWeb web;
		web.answers[e.primary.url] = redirectTo("https://cdn.example/p");
		web.files["https://cdn.example/p"] = package;
		CHECK(run(e, web).error.empty());
		FakeWeb hostile;
		hostile.answers[e.primary.url] = redirectTo("https://evil.example/p");
		hostile.files["https://evil.example/p"] = package;
		CHECK(run(e, hostile).error.key == "The download redirected to an unapproved source.");
		CHECK(hostile.asked.size() == 1);
		FakeWeb plainHttp;
		plainHttp.answers[e.primary.url] = redirectTo("http://a.example/p");
		CHECK(run(e, plainHttp).error.key == "The download redirected to an unapproved source.");
		FakeWeb loop;
		loop.answers[e.primary.url] = redirectTo(e.primary.url);
		CHECK(run(e, loop).error.key == "The download redirected to an unapproved source.");
		CHECK(loop.asked.size() == 4);
	}
	{
		// The pinned size and hash decide, whatever the server says.
		FakeWeb wrong;
		Bytes other = package;
		other[other.size() - 1] ^= 0;
		other.back() = uint8_t(other.back() + 1);
		wrong.files[e.primary.url] = other;
		CHECK(run(e, wrong).error.key == "The download does not match the verified version. Nothing was installed.");
		FakeWeb shorter;
		shorter.files[e.primary.url] = Bytes(package.begin(), package.end() - 1);
		CHECK(run(e, shorter).error.key == "The download is incomplete. Please try again.");
		FakeWeb oversize;
		oversize.files[e.primary.url] = Bytes(package.size() + 1, 0);
		CHECK(run(e, oversize).error.key == "Download failed. Please try again or visit the source page.");
		CHECK(!fs::exists(installed / "web.pack@1"));
	}
	{
		// The backup, through its resolver's expiring link, must match too.
		CatalogEntry withBackup = e;
		withBackup.fallback.url = "https://api.example/resolve";
		withBackup.fallback.resolver = "yandex-disk";
		withBackup.fallback.hosts = {"api.example", "*.nodes.example"};
		FakeWeb web;
		web.files[withBackup.fallback.url] = bytesOf(R"({"href":"https://n1.nodes.example/f","method":"GET","templated":false})");
		web.files["https://n1.nodes.example/f"] = package;
		CHECK(run(withBackup, web).error.empty());
		CHECK(web.asked.size() == 3 && web.asked[0] == e.primary.url);
		FakeWeb badLink;
		badLink.files[withBackup.fallback.url] = bytesOf(R"({"href":"https://evil.example/f","method":"GET","templated":false})");
		CHECK(run(withBackup, badLink).error.key == "The download redirected to an unapproved source.");
		FakeWeb noLink;
		noLink.files[withBackup.fallback.url] = bytesOf("[]");
		CHECK(run(withBackup, noLink).error.key == "The backup did not provide a download link.");
	}
	{
		CatalogEntry bad = e;
		bad.primary.url = "http://a.example/p";
		FakeWeb web;
		CHECK(run(bad, web).error.key == "The download source is not allowed.");
		CHECK(web.asked.empty());
	}
}

EI_TEST_CASE(testModResourceDownload, "A resource download becomes a texture package from its recipe") {
	TempDir t;
	const Bytes resA = buildRes({{"grass.mmp", bytesOf("hd grass")}, {"rock.mmp", bytesOf("hd rock")}});
	const Bytes resB = buildRes({{"extra.mmp", bytesOf("hd extra")}, {"ignored.mmp", bytesOf("no")}});
	const std::string docs = "readme";
	const Bytes archive = build7z({{"Pack/a.res", resA}, {"Pack/b.res", resB}, {"Pack/readme.txt", bytesOf(docs)}, {"Pack/run.exe", bytesOf("MZ never unpacked")}});
	CatalogEntry e;
	e.id = "web.hd";
	e.version = "2";
	e.title = "HD";
	e.description = "d";
	e.format = "resource-7z";
	e.folder = "Pack";
	e.primary.url = "https://a.example/hd.7z";
	e.primary.hosts = {"a.example"};
	e.bytes = archive.size();
	e.sha256 = ei::codec::sha256Hex(archive.data(), archive.size());
	e.campaigns = {"cursed_lands"};
	e.attachments = {"readme.txt"};
	e.resources.push_back({"a.res", "textures.res", {}});
	e.resources.push_back({"b.res", "textures.res", {"extra.mmp"}});
	FakeWeb web;
	web.files[e.primary.url] = archive;
	fs::create_directories(t.path / "work");
	DownloadStatus status;
	DownloadResult r = downloadAndPrepare(e, t.path / "work", t.path / "mods", web.fetcher(), status);
	CHECK(r.error.empty());
	CHECK(r.manifest.get("overrides")->array.size() == 3);
	CHECK(r.manifest.get("api")->number == 2);
	CHECK(fileBytes(r.staged / "assets/textures.res/rock.mmp") == bytesOf("hd rock"));
	CHECK(fileBytes(r.staged / "documentation/readme.txt") == bytesOf(docs));
	CHECK(!fs::exists(t.path / "work/unpacked/Pack/run.exe"));
	CHECK(!fs::exists(r.staged / "assets/textures.res/ignored.mmp"));
	Store store(t.path / "mods");
	CHECK(!store.publish(r.staged, r.manifest, &r.inspected));
	store.rescan();
	CHECK(store.catalog().count("web.hd@2") == 1);
	ProfileMods profile;
	profile.packages = {"web.hd@2"};
	const Mounted mounted = mount(store.catalog(), profile, "cursed_lands");
	CHECK(mounted.overrides.at("textures.res").size() == 3);
	CHECK(mounted.patches.empty());
	CHECK(!gameplay(store.catalog().at("web.hd@2").manifest));
	{
		// GH-306: a texture pack stays on Current defaults; a gameplay package needs its own profile.
		CHECK(cosmeticOnly(store.catalog(), mounted.order) && cosmeticOnly(store.catalog(), {}));
		CHECK(!cosmeticOnly(store.catalog(), {"missing@1"}));
		Settings next;
		next.profiles["default"].values["old"] = 1;
		CHECK(chooseDefaultPackages(next, store.catalog(), profile.packages, mounted.order));
		CHECK(next.profiles.at("default").packages == profile.packages && next.profiles.at("default").values.empty());
		CHECK(chooseDefaultPackages(next, store.catalog(), {}, {}) && next.profiles.at("default").packages.empty());
		auto scripted = store.catalog();
		scripted.at("web.hd@2").manifest.object["script"] = Json::makeObject();
		Settings untouched;
		CHECK(!cosmeticOnly(scripted, mounted.order));
		CHECK(!chooseDefaultPackages(untouched, scripted, profile.packages, mounted.order) && untouched.profiles.empty());
		// The default profile then mounts the pack, and its saves still copy into a named profile (before: any package
		// in the record refused the copy).
		Settings chosen, stored;
		CHECK(chooseDefaultPackages(chosen, store.catalog(), profile.packages, mounted.order));
		CHECK(decodeSettings(encodeSettings(chosen), stored));
		CHECK(stored.profiles.at("default").packages == profile.packages);
		CHECK(unmoddedRecord(snapshot(store.catalog(), mounted.order, {}, "cursed_lands", "default")));
		CHECK(unmoddedRecord(snapshot(store.catalog(), {}, {}, "cursed_lands", "default")));
		CHECK(!unmoddedRecord(snapshot(scripted, mounted.order, {}, "cursed_lands", "default")));
		CHECK(!unmoddedRecord(Json::makeObject()));
	}
	for (const char* mode : {"campaign_coop", "original_multiplayer"}) {
		CHECK(allowsCosmeticMultiplayer(store.catalog(), mounted.order, mode));
		CHECK(!allowsCosmeticMultiplayer(store.catalog(), {}, mode));
		CHECK(!allowsCosmeticMultiplayer(store.catalog(), {"missing@1", "web.hd@2"}, mode));
		auto catalog = store.catalog();
		catalog.at("web.hd@2").manifest.object["script"] = Json::makeObject();
		CHECK(!allowsCosmeticMultiplayer(catalog, mounted.order, mode));
		catalog = store.catalog();
		Json modes = Json::makeArray();
		modes.array.push_back(Json::makeString("single_player"));
		catalog.at("web.hd@2").manifest.object["modes"] = std::move(modes);
		CHECK(!allowsCosmeticMultiplayer(catalog, mounted.order, mode));
	}
	const auto vanilla = snapshot(store.catalog(), {}, {}, "cursed_lands", "default");
	const auto textured = snapshot(store.catalog(), mounted.order, {}, "cursed_lands", "local-textures");
	CHECK(contentSignature(vanilla) == contentSignature(textured));
	// A recipe entry the archive lacks.
	CatalogEntry missing = e;
	missing.id = "web.hd2";
	missing.resources = {{"a.res", "textures.res", {"absent.mmp"}}};
	std::error_code ec;
	fs::remove_all(t.path / "work", ec);
	fs::create_directories(t.path / "work");
	DownloadStatus second;
	CHECK(downloadAndPrepare(missing, t.path / "work", t.path / "mods", web.fetcher(), second).error.key == "Missing entry in the resource download.");
}

EI_TEST_CASE(testModTextOverrides, "GH-308: a mod replaces and adds the game's text entries") {
	TempDir t;
	const fs::path root = t.path / "mods";
	Store store(root);
	store.rescan();
	const std::string manifest = R"({"api":1,"id":"a.words","version":"1.0.0","title":"Words","description":"d","campaigns":["cursed_lands"],
	 "overrides":[{"archive":"texts.res","entry":"Quest Q72h","file":"texts/q72h.txt"},{"archive":"texts.res","entry":"quest q999","file":"texts/q999.txt"},
	 {"archive":"textslmp.res","entry":"string lmp_pers_new","file":"texts/pers.txt"}]})";
	const fs::path zip = zipFile(t, "w.eimod", {{"mod.json", bytesOf(manifest)}, {"texts/q72h.txt", bytesOf("A new quest text")},
	 {"texts/q999.txt", bytesOf("An added quest")}, {"texts/pers.txt", bytesOf("New hero")}});
	CHECK(!store.importPackage(zip, "n1"));
	CHECK(store.catalog().count("a.words@1.0.0") == 1);
	// Text overrides stay cosmetic: they keep Current defaults and co-op (each seat titles from its own texts).
	CHECK(cosmeticOnly(store.catalog(), {"a.words@1.0.0"}));
	ProfileMods profile;
	profile.packages = {"a.words@1.0.0"};
	Mounted mounted = mount(store.catalog(), profile, "cursed_lands");
	CHECK(mounted.error.empty());
	CHECK(mounted.overrides.at("texts.res").size() == 2 && mounted.overrides.at("texts.res").count("quest q72h") == 1);
	// The game's lookups (GameData::text, texts.res then textslmp.res) read the mounted files.
	writeBytes(t.path / "texts.res", buildRes({{"quest q72h", bytesOf("Original quest")}, {"map.txt", bytesOf("zone1")}}));
	writeBytes(t.path / "textslmp.res", buildRes({{"string lmp_pers_new", bytesOf("Old hero")}}));
	ei::GameData game;
	game.codePage = 1252;
	game.texts = ei::ResArchive::open(ar::toUtf8(t.path / "texts.res"));
	game.textsLmp = ei::ResArchive::open(ar::toUtf8(t.path / "textslmp.res"));
	CHECK(game.text("quest q72h") == "Original quest");
	CHECK(game.text("quest q999").empty());
	game.texts->overrides = std::make_shared<const std::map<std::string, std::string>>(mounted.overrides.at("texts.res"));
	game.textsLmp->overrides = std::make_shared<const std::map<std::string, std::string>>(mounted.overrides.at("textslmp.res"));
	CHECK(game.text("Quest Q72h") == "A new quest text");
	CHECK(game.text("quest q999") == "An added quest");
	CHECK(game.text("string lmp_pers_new") == "New hero");
	CHECK(game.text("map.txt") == "zone1");
}

EI_TEST_CASE(testMissionPackage, "Mission Lua sources are required gameplay data, scoped to their MOB provider") {
	TempDir t;
	Store store(t.path / "mods");
	store.rescan();
	const std::string source = "function WorldScript() end";
	const std::string manifest = R"({"api":3,"id":"a.lua","version":"1","title":"Test","description":"Script",
	 "translations":{"ru":{"title":"Test","description":"Script"},"de":{"title":"Test","description":"Script"}},
	 "campaigns":["cursed_lands"],"overrides":[{"archive":"maps","entry":"Zone1.lua","file":"Maps/Zone1.lua"}]})";
	CHECK(store.importPackage(zipFile(t,"empty.eimod",{{"mod.json",bytesOf(manifest)}}),"empty"));
	CHECK(!store.importPackage(zipFile(t,"lua.eimod",{{"mod.json",bytesOf(manifest)},{"Maps/Zone1.lua",bytesOf(source)}}),"lua"));
	ProfileMods profile;
	profile.packages = {"a.lua@1"};
	auto mounted = mount(store.catalog(),profile,"cursed_lands");
	CHECK(mounted.error.empty() && mounted.missions.size()==1 && mounted.missions.at("zone1")==source);
	CHECK(hasModFile(mounted,"Maps/Zone1.lua") && hasModFile(mounted,"MAPS\\zone1.LUA"));
	for (const char* path : {"", "Maps", "Maps/", "Maps/../Maps/Zone1.lua", "..\\Maps\\Zone1.lua",
		"/Maps/Zone1.lua", "D:/Maps/Zone1.lua", "Maps/Zone1.mob", "mod.json", "Maps/Other.lua"})
		CHECK(!hasModFile(mounted,path));
	CHECK(!hasModFile(mounted,std::string("Maps/Zone1.lua\0x",16)));
	CHECK(!hasModFile(mounted,std::string(4096,'x')));
	CHECK(!hasModFile(mounted,ei::archives::toUtf8(store.catalog().at("a.lua@1").root/"Maps/Zone1.lua")));
	CHECK(mounted.overrides.empty() && !cosmeticOnly(store.catalog(),profile.packages));
	const std::string other = R"({"api":1,"id":"b.mob","version":"1","title":"Test","campaigns":["cursed_lands"],
	 "overrides":[{"archive":"maps","entry":"zone1.mob","file":"world.bin"}]})";
	CHECK(!store.importPackage(zipFile(t,"mob.eimod",{{"mod.json",bytesOf(other)},{"world.bin",bytesOf("map")}}),"mob"));
	profile.packages.push_back("b.mob@1");
	for (int i=0;i<2;++i) {
		mounted = mount(store.catalog(),profile,"cursed_lands");
		CHECK(mounted.error.empty() && mounted.missions.empty());
		CHECK(!hasModFile(mounted,"maps/zone1.lua") && hasModFile(mounted,"Maps/Zone1.mob"));
		CHECK(!hasModFile(mounted,"world.bin"));
		std::reverse(profile.packages.begin(),profile.packages.end());
	}
	profile.packages = {"a.lua@1"};
	writeBytes(store.catalog().at("a.lua@1").root/"Maps/Zone1.lua",bytesOf("\x1bLua"));
	CHECK(mount(store.catalog(),profile,"cursed_lands").error);
}

EI_TEST_CASE(testEffectPackage, "EI-Rebuild effect packages compile inherited records and isolate required cosmetic scripts") {
	TempDir t;
	Store store(t.path / "mods");
	store.rescan();
	const std::string manifest=R"({"api":3,"id":"a.fx","version":"1","title":"Test","description":"Effect",
	 "translations":{"ru":{"title":"Test","description":"Effect"},"de":{"title":"Test","description":"Effect"}},
	 "campaigns":["cursed_lands"],"overrides":[
	    {"archive":"effects","entry":"Arc.effect.json","file":"record"},
	    {"archive":"effects","entry":"Glow.lua","file":"hook"}]})";
	const std::string record=R"({"like":"CastingElectricity","texture":"chainspark","script":"glow.lua",
		"particle":[{"name":"spark","color":"A0D8FF"}]})";
	const std::string hook="return {on_spawn=function(e,p) p:set('alpha',42) end}";
	auto install=[&](std::string nonce,std::string json,std::string text) {
		return store.importPackage(zipFile(t,nonce+".eimod",{{"mod.json",bytesOf(json)},
			{"record",bytesOf(record)},{"hook",bytesOf(text)}}),nonce);
	};
	CHECK(install("binary",manifest,"\x1bLua"));
	CHECK(install("old",std::string(manifest).replace(manifest.find(":3"),2,":2"),hook));
	CHECK(install("nested",std::string(manifest).replace(manifest.find("Arc."),4,"sub/arc."),hook));
	CHECK(install("unknown",std::string(manifest).replace(manifest.find(".json"),5,".txt"),hook));
	CHECK(store.importPackage(zipFile(t,"empty.eimod",{{"mod.json",bytesOf(manifest)},{"hook",bytesOf(hook)}}),"empty"));
	CHECK(!install("ok",manifest,hook));
	ProfileMods profile;
	profile.packages={"a.fx@1"};
	auto mounted=mount(store.catalog(),profile,"cursed_lands");
	CHECK(!mounted.error && mounted.effects.size()==1 && mounted.effectScripts.size()==1);
	CHECK(hasModFile(mounted,"Res/Effects/Arc.effect.toml") && hasModFile(mounted,"res/effects/arc.effect.json"));
	CHECK(hasModFile(mounted,"Res/effects/glow.lua") && !hasModFile(mounted,"res/spells/glow.lua"));
	CHECK(!hasModFile(mounted,"record") && !hasModFile(mounted,"hook"));
	Mounted resources;
	resources.overrides["sfx.res"]["gates/close.wav"]="private/path.bin";
	CHECK(hasModFile(resources,"Res/Sfx/gates/close.wav"));
	CHECK(!hasModFile(resources,"Res/Sfx/gates") && !hasModFile(resources,"private/path.bin"));
	resources.error="mount failed";
	CHECK(!hasModFile(resources,"Res/Sfx/gates/close.wav"));
	if (mounted.error || !mounted.effects.count("arc") || !mounted.effectScripts.count("glow.lua")) return;
	CHECK(mounted.overrides.empty() && mounted.missions.empty() && mounted.spellScripts.empty());
	CHECK(!cosmeticOnly(store.catalog(),profile.packages));
	auto r=mounted.effects.at("arc");
	CHECK(r->texture=="chainspark" && r->attach==ei::effectdata::Attach::AttachedOnly);
	ei::effectdata::CosmeticLua vm({});
	CHECK(vm.Load(r->script,mounted.effectScripts.at("glow.lua")));
	ei::effectdata::ParticleSource source(r,42);
	source.attached=true;
	source.hooks=vm.Attach(r->script);
	CHECK(source.Tick({}) && source.particles.size()==20 && source.particles.front().color==0x2aa0d8ff);
	auto root=store.catalog().at("a.fx@1").root;
	for (auto bad : {"{",R"({"like":"arc"})",R"({"like":"absent"})",R"({"like":"CastingFire","script":"missing.lua"})",
			R"({"like":"CastingFire","emit":{"rate":"bad_variable"}})"}) {
		writeBytes(root/"record",bytesOf(bad));
		CHECK(mount(store.catalog(),profile,"cursed_lands").error);
	}
	writeBytes(root/"record",bytesOf(record));
	writeBytes(root/"hook",bytesOf("\x1bLua"));
	CHECK(mount(store.catalog(),profile,"cursed_lands").error);
}

EI_TEST_CASE(testSpellPackage, "Spell sources require API 3 and stay separate from mission scripts") {
	TempDir t;
	Store store(t.path / "mods");
	store.rescan();
	const std::string source="return {OnCast=function(c) c:Finish() end}";
	const std::string manifest=R"({"api":3,"id":"a.spells","version":"1","title":"Test","description":"Script",
	 "translations":{"ru":{"title":"Test","description":"Script"},"de":{"title":"Test","description":"Script"}},
	 "campaigns":["cursed_lands"],"overrides":[{"archive":"spells","entry":"Fire.lua","file":"data.bin"}]})";
	auto installSource=[&](std::string name,std::string json,std::string data){
		return store.importPackage(zipFile(t,name+".eimod",{{"mod.json",bytesOf(json)},{"data.bin",bytesOf(data)}}),name);
	};
	CHECK(store.importPackage(zipFile(t,"empty.eimod",{{"mod.json",bytesOf(manifest)}}),"empty"));
	CHECK(installSource("bad",manifest,"\x1bLua"));
	CHECK(installSource("old",std::string(manifest).replace(manifest.find(":3"),2,":2"),source));
	CHECK(installSource("nested",std::string(manifest).replace(manifest.find("Fire.lua"),8,"nested/fire.lua"),source));
	CHECK(!installSource("ok",manifest,source));
	ProfileMods profile;
	profile.packages={"a.spells@1"};
	auto mounted=mount(store.catalog(),profile,"cursed_lands");
	CHECK(mounted.error.empty() && mounted.spellScripts.size()==1 && mounted.spellScripts.at("fire.lua")==source);
	CHECK(mounted.missions.empty() && mounted.overrides.empty() && !cosmeticOnly(store.catalog(),profile.packages));
	if (!mounted.error) {
		writeBytes(store.catalog().at("a.spells@1").root/"data.bin",bytesOf("\x1bLua"));
		CHECK(mount(store.catalog(),profile,"cursed_lands").error);
	}
}

EI_TEST_CASE(testModQuestDiscovery, "GH-333: mounted quest names and zone lists follow a profile change") {
	TempDir t;
	ei::GameData game;
	game.root = ar::toUtf8(t.path / "game");
	game.codePage = 1252;
	writeBytes(t.path / "game/Maps/B.MQ", bytesOf("old"));
	writeBytes(t.path / "game/Maps/c.mq", bytesOf("untouched"));
	writeBytes(t.path / "game/Maps/sub/d.mq", bytesOf("nested"));
	writeBytes(t.path / "game/Maps/z.mob", bytesOf("objects"));
	writeBytes(t.path / "game/texts.res", buildRes({{"map.txt", bytesOf("stock")}}));
	game.texts = ei::ResArchive::open(ar::toUtf8(t.path / "game/texts.res"));
	const std::vector<std::string> stock{"b", "c"}, active{"a", "b", "c"};
	CHECK(game.fileStems("maps", ".mq") == stock);
	Store store(t.path / "mods");
	store.rescan();
	const std::string manifest = R"({"api":1,"id":"a.quest","version":"1.0.0","title":"Quest","campaigns":["cursed_lands"],
	 "overrides":[{"archive":"maps","entry":"A.MQ","file":"addition.bin"},{"archive":"maps","entry":"b.mq","file":"replacement.bin"},
	 {"archive":"texts.res","entry":"MAP.TXT","file":"world.txt"},{"archive":"textslmp.res","entry":"map-lmp.txt","file":"network.txt"}]})";
	const fs::path zip = zipFile(t, "quest.eimod", {{"mod.json", bytesOf(manifest)}, {"addition.bin", bytesOf("new")},
		{"replacement.bin", bytesOf("changed")}, {"world.txt", bytesOf("campaign")}, {"network.txt", bytesOf("network")}});
	CHECK(!store.importPackage(zip, "n1"));
	ProfileMods profile;
	profile.packages = {"a.quest@1.0.0"};
	const Mounted mounted = mount(store.catalog(), profile, "cursed_lands");
	CHECK(mounted.error.empty());
	using Files = std::map<std::string, std::string>;
	game.setLooseOverrides(std::make_shared<const Files>(looseOverrides(mounted.overrides)));
	CHECK(game.fileStems("maps", ".mq") == active);
	CHECK(game.readFile("maps/a.mq") == bytesOf("new"));
	CHECK(game.readFile("maps/b.mq") == bytesOf("changed"));
	game.texts->overrides = std::make_shared<const Files>(mounted.overrides.at("texts.res"));
	CHECK(game.text("map.txt") == "campaign");
	ei::ResArchive network;
	network.overrides = std::make_shared<const Files>(mounted.overrides.at("textslmp.res"));
	const Bytes merged = network.read("map-lmp.txt");
	game.texts->entryFilter = [merged](const std::string& key, const Bytes& raw) { return key == "map.txt" ? merged : raw; };
	CHECK(game.text("map.txt") == "network");
	CHECK(game.texts->readMounted("map.txt") == bytesOf("campaign"));
	game.texts->entryFilter = nullptr;
	CHECK(game.text("map.txt") == "campaign");
	game.texts->overrides.reset();
	game.setLooseOverrides(nullptr);
	CHECK(game.text("map.txt") == "stock");
	CHECK(game.fileStems("maps", ".mq") == stock);
	CHECK(game.readFile("maps/a.mq").empty());
	CHECK(game.readFile("maps/b.mq") == bytesOf("old"));
}

EI_TEST_CASE(testModLooseOverrides, "GH-308: a mod replaces and adds map and lighting files in the game folders") {
	TempDir t;
	const fs::path root = t.path / "mods";
	Store store(root);
	store.rescan();
	const std::string manifest = R"({"api":1,"id":"a.maps","version":"1.0.0","title":"Maps","description":"d","campaigns":["cursed_lands"],
	 "overrides":[{"archive":"maps","entry":"Zone9.mob","file":"maps/zone9.mob"},{"archive":"maps","entry":"zone99.mpr","file":"maps/zone99.mpr"},
	 {"archive":"config","entry":"lightsgipat.ini","file":"config/lightsgipat.ini"}]})";
	const fs::path zip = zipFile(t, "m.eimod", {{"mod.json", bytesOf(manifest)}, {"maps/zone9.mob", bytesOf("mod script")},
	 {"maps/zone99.mpr", bytesOf("new terrain")}, {"config/lightsgipat.ini", bytesOf("[light]")}});
	CHECK(!store.importPackage(zip, "n1"));
	CHECK(store.catalog().count("a.maps@1.0.0") == 1);
	// Replaced maps change the game (terrain, scripts, side quests): a gameplay package with its own profile.
	CHECK(!cosmeticOnly(store.catalog(), {"a.maps@1.0.0"}));
	ProfileMods profile;
	profile.packages = {"a.maps@1.0.0"};
	Mounted mounted = mount(store.catalog(), profile, "cursed_lands");
	CHECK(mounted.error.empty());
	const std::map<std::string, std::string> loose = looseOverrides(mounted.overrides);
	CHECK(loose.size() == 3 && loose.count("maps/zone9.mob") == 1 && loose.count("config/lightsgipat.ini") == 1);
	// The game's own files, then the same lookups with the mod mounted.
	writeBytes(t.path / "game/maps/zone9.mob", bytesOf("original script"));
	writeBytes(t.path / "game/maps/zone8.mob", bytesOf("untouched"));
	writeBytes(t.path / "game/config/lightsgipat.ini", bytesOf("[old]"));
	ei::GameData game;
	game.root = ar::toUtf8(t.path / "game");
	CHECK(game.readFile("maps/zone9.mob") == bytesOf("original script"));
	CHECK(game.readFile("maps/zone99.mpr").empty());
	game.looseOverrides = std::make_shared<const std::map<std::string, std::string>>(loose);
	CHECK(game.readFile("maps/zone9.mob") == bytesOf("mod script"));
	CHECK(game.readFile("Maps/ZONE9.mob") == bytesOf("mod script"));
	CHECK(game.readFile("maps/zone99.mpr") == bytesOf("new terrain"));
	CHECK(game.findFile("maps/zone99.mpr") == loose.at("maps/zone99.mpr"));  // archives opened by path read it too
	CHECK(game.readFile("config/lightsgipat.ini") == bytesOf("[light]"));
	CHECK(game.readFile("maps/zone8.mob") == bytesOf("untouched"));
	// A map load borrows the open game's data (GameData::share) and reads the mod's map too.
	ei::GameData borrowed;
	borrowed.share(game);
	CHECK(borrowed.readFile("maps/zone9.mob") == bytesOf("mod script"));
	// Only the folders' own map and lighting files.
	CHECK(looseEntry("maps", "zone1.mq") && looseEntry("config", "lightscaveingos.ini") && looseEntry("camera", "mainmenu.cam"));
	CHECK(!looseEntry("camera", "mainmenu.txt") && looseEntry("config", "AI.reg"));
	// GH-308: the stream folder's music tracks; the music player finds stream/<track>.mp3 through findFile.
	CHECK(looseEntry("stream", "attack.mp3") && looseEntry("stream", "NEWTRACK.MP3"));
	CHECK(!looseEntry("stream", "attack.wav") && !looseEntry("stream", "sub/attack.mp3"));
	{
		ei::GameData music;
		music.root = ar::toUtf8(t.path / "game");
		writeBytes(t.path / "game/stream/attack.mp3", bytesOf("game track"));
		writeBytes(t.path / "mus/attack.mp3", bytesOf("mod track"));
		writeBytes(t.path / "mus/newtrack.mp3", bytesOf("new track"));
		CHECK(music.readFile("stream/attack.mp3") == bytesOf("game track"));  // without the mod, the game's track
		music.looseOverrides = std::make_shared<const std::map<std::string, std::string>>(
			looseOverrides({{"stream", {{"attack.mp3", ar::toUtf8(t.path / "mus/attack.mp3")}, {"newtrack.mp3", ar::toUtf8(t.path / "mus/newtrack.mp3")}}}}));
		CHECK(music.findFile("stream/attack.mp3") == ar::toUtf8(t.path / "mus/attack.mp3"));
		CHECK(music.readFile("stream/attack.mp3") == bytesOf("mod track"));
		CHECK(music.readFile("stream/newtrack.mp3") == bytesOf("new track"));
		Json m;
		CHECK(modjson::parse(R"({"api":1,"id":"a.music","version":"1.0.0","title":"Music","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"stream","entry":"attack.mp3","file":"attack.mp3"}]})", m));
		CHECK(manifestError(m).empty() && !gameplay(m));  // music is presentation: no gameplay profile
		CHECK(modjson::parse(R"({"api":1,"id":"a.music","version":"1.0.0","title":"Music","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"stream","entry":"attack.ogg","file":"attack.ogg"}]})", m));
		CHECK(manifestError(m).key == "Music overrides must be MP3 files.");
		// GH-308: aiinfo.res, the ground types only; such a package changes the walks, so it is a gameplay package.
		CHECK(modjson::parse(R"({"api":1,"id":"a.ground","version":"1.0.0","title":"Ground","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"aiinfo.res","entry":"tileDesc.reg","file":"tiledesc.reg"}]})", m));
		CHECK(manifestError(m).empty() && gameplay(m));
		// GH-308: gfx.res, the lightning noise tables only.
		CHECK(modjson::parse(R"({"api":1,"id":"a.bolts","version":"1.0.0","title":"Bolts","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"gfx.res","entry":"Lightning.dat","file":"lightning.dat"}]})", m));
		CHECK(manifestError(m).empty() && !gameplay(m));
		CHECK(modjson::parse(R"({"api":1,"id":"a.bolts","version":"1.0.0","title":"Bolts","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"gfx.res","entry":"other.dat","file":"other.dat"}]})", m));
		CHECK(manifestError(m).key == "Lightning overrides must be lightning.dat in gfx.res.");
		// GH-308: outro.res, the credits script and its text; anything else in it is refused.
		CHECK(modjson::parse(R"({"api":1,"id":"a.credits","version":"1.0.0","title":"Credits","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"outro.res","entry":"credits.scr","file":"credits.scr"},{"archive":"outro.res","entry":"Outro.RTF","file":"outro.rtf"}]})", m));
		CHECK(manifestError(m).empty() && !gameplay(m));
		CHECK(modjson::parse(R"({"api":1,"id":"a.credits","version":"1.0.0","title":"Credits","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"outro.res","entry":"a.txt","file":"a.txt"}]})", m));
		CHECK(manifestError(m).key == "Credits overrides must be SCR or RTF files.");
		// GH-308: the res folder's music table names the tracks (an added one too) and its stream markers.
		CHECK(looseEntry("res", "music.reg") && looseEntry("res", "STREAMSN.REG"));
		CHECK(!looseEntry("res", "smessbase.reg") && !looseEntry("res", "texts.res") && !looseEntry("res", "sub/music.reg"));
		writeBytes(t.path / "game/res/music.reg", bytesOf("game table"));
		writeBytes(t.path / "mus/music.reg", bytesOf("mod table"));
		CHECK(music.readFile("res/music.reg") == bytesOf("game table"));  // the stream mount alone leaves the table
		music.looseOverrides = std::make_shared<const std::map<std::string, std::string>>(
			looseOverrides({{"res", {{"music.reg", ar::toUtf8(t.path / "mus/music.reg")}}}}));
		CHECK(music.readFile("res/music.reg") == bytesOf("mod table"));
		CHECK(modjson::parse(R"({"api":1,"id":"a.music","version":"1.0.0","title":"Music","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"res","entry":"music.reg","file":"music.reg"}]})", m));
		CHECK(manifestError(m).empty() && !gameplay(m));
		CHECK(modjson::parse(R"({"api":1,"id":"a.music","version":"1.0.0","title":"Music","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"res","entry":"smessbase.reg","file":"smessbase.reg"}]})", m));
		CHECK(manifestError(m).key == "Overrides in the res folder must be music.reg or streamsn.reg.");
	}
	{
		// ai.reg is read when the game data opens: a mount reads it again, and so does the unmount.
		writeBytes(t.path / "game/config/ai.reg", bytesOf("[Global]\nSpeed=1\n"));
		writeBytes(t.path / "ai/ai.reg", bytesOf("[Global]\nSpeed=2\n"));
		// (Text, not the reg magic: a file read again parses empty, so a marker left in ai shows it was not read.)
		ei::GameData rules;
		rules.root = ar::toUtf8(t.path / "game");
		const auto mark = [&rules] { rules.ai["Marker"]["kept"] = ei::reg::Value{}; };
		mark();
		rules.setLooseOverrides(std::make_shared<const std::map<std::string, std::string>>(
			looseOverrides({{"maps", {{"zone9.mob", ar::toUtf8(t.path / "ai/ai.reg")}}}})));
		CHECK(!rules.ai.empty());  // no ai.reg among the overrides: not read again
		rules.setLooseOverrides(std::make_shared<const std::map<std::string, std::string>>(
			looseOverrides({{"config", {{"ai.reg", ar::toUtf8(t.path / "ai/ai.reg")}}}})));
		CHECK(rules.readFile("config/ai.reg") == bytesOf("[Global]\nSpeed=2\n"));
		CHECK(rules.ai.empty());  // read again at the mount
		mark();
		rules.setLooseOverrides(nullptr);
		CHECK(rules.ai.empty());  // and again when the mod goes
		Json m;
		CHECK(modjson::parse(R"({"api":1,"id":"a.ai","version":"1.0.0","title":"AI","description":"d","campaigns":["cursed_lands"],"overrides":[{"archive":"config","entry":"ai.reg","file":"ai.reg"}]})", m));
		CHECK(manifestError(m).empty() && gameplay(m));
	}
	{
		ei::GameData cams;
		cams.root = ar::toUtf8(t.path / "game");
		writeBytes(t.path / "game/camera/mainmenu.cam", bytesOf("game path"));
		writeBytes(t.path / "cam/mainmenu.cam", bytesOf("mod path"));
		cams.looseOverrides = std::make_shared<const std::map<std::string, std::string>>(
			looseOverrides({{"camera", {{"mainmenu.cam", ar::toUtf8(t.path / "cam/mainmenu.cam")}}}}));
		CHECK(cams.readFile("camera/mainmenu.cam") == bytesOf("mod path"));
	}
	CHECK(!looseEntry("maps", "zone1.txt") && !looseEntry("maps", "sub/zone1.mob") && looseEntry("config", "Movie.ini")
		&& looseEntry("config", "keyboard.ini") && !looseEntry("config", "tutorial.ini") && !looseEntry("config", "keyboard.txt"));
	for (const char* bad : {R"({"archive":"maps","entry":"map.txt","file":"x.txt"})", R"({"archive":"config","entry":"tutorial.ini","file":"x.ini"})",
		 R"({"archive":"stream","entry":"a.wav","file":"x.wav"})", R"({"archive":"aiinfo.res","entry":"units.reg","file":"x.reg"})", R"({"archive":"smessbase.reg","entry":"a","file":"x"})"}) {
		Json m;
		CHECK(modjson::parse(std::string(R"({"api":1,"id":"a.bad","version":"1.0.0","title":"Bad","description":"d","campaigns":["cursed_lands"],"overrides":[)") + bad + "]}", m));
		CHECK(!manifestError(m).empty());
	}
}

EI_TEST_CASE(testResArchiveOverrides, "A mounted override replaces an entry and leaves the archive itself alone") {
	TempDir t;
	const Bytes archive = buildRes({{"grass.mmp", bytesOf("original")}, {"rock.mmp", bytesOf("rock")}});
	writeBytes(t.path / "textures.res", archive);
	writeBytes(t.path / "pack/grass.mmp", bytesOf("replacement"));
	writeBytes(t.path / "pack/new.mmp", bytesOf("added"));
	auto res = ei::ResArchive::open(ar::toUtf8(t.path / "textures.res"));
	CHECK(res != nullptr);
	CHECK(res->read("grass.mmp") == bytesOf("original"));
	CHECK(res->namesWithSuffix(".mmp").size() == 2);
	auto map = std::make_shared<std::map<std::string, std::string>>();
	(*map)["grass.mmp"] = ar::toUtf8(t.path / "pack/grass.mmp");
	(*map)["new.mmp"] = ar::toUtf8(t.path / "pack/new.mmp");
	res->overrides = map;
	CHECK(res->read("GRASS.mmp") == bytesOf("replacement"));
	CHECK(res->readOriginal("grass.mmp") == bytesOf("original"));
	CHECK(res->read("rock.mmp") == bytesOf("rock"));
	CHECK(res->read("new.mmp") == bytesOf("added"));
	CHECK(res->has("new.mmp"));
	CHECK(res->namesWithSuffix(".mmp").size() == 3);
	CHECK(res->entries().size() == 2);
	// Removing the mod restores the game.
	res->overrides.reset();
	CHECK(res->read("grass.mmp") == bytesOf("original"));
	CHECK(!res->has("new.mmp"));
	CHECK(fileBytes(t.path / "textures.res") == archive);
}

EI_TEST_CASE(testModJsonRawUtf8, "AUD-0200b17: raw UTF-8 in a manifest is decoded and checked") {
	Json v;
	const auto parses = [&v](const std::string& inner) { return modjson::parse("{\"t\":\"" + inner + "\"}", v); };
	CHECK(!parses("\xc0" "\xaf") && !parses("\xe0" "\x80" "\xaf"));  // overlong
	CHECK(!parses("\xed" "\xa0" "\x80"));                             // an encoded surrogate
	CHECK(!parses("\xf4" "\x90" "\x80" "\x80"));                     // past U+10FFFF
	CHECK(parses("Gr" "\xc3\xbc" "\xc3\x9f" "e " "\xd0\x9f" "\xd1\x80" "\xd0\xb8 " "\xf0\x9f\x98\x80"));  // DE, RU and an emoji
}

EI_TEST_CASE(testZipUnicodeDuplicates, "AUD-b4729a8: ZIP names that differ only in a non-ASCII case are one file") {
	TempDir t;
	const Bytes b = bytesOf("x");
	CHECK(zipError(t, {{"\xc3\x84.mmp", b}, {"\xc3\xa4.mmp", b}}) == "Unsafe or duplicate ZIP path.");
	CHECK(zipError(t, {{"\xd0\x96.mmp", b}, {"\xd0\xb6.mmp", b}}) == "Unsafe or duplicate ZIP path.");  // Cyrillic Zhe
	CHECK(zipError(t, {{"mod.json", bytesOf(ManifestTextures)}, {"\xc3\xa4.mmp", b}, {"\xd0\xb6.mmp", b}, {"Gr\xc3\xbc" "n.mmp", b}}).empty());  // distinct names pass
}

// Port audit AUD-56820a4: the runtime found a file only by its own or an all-lowercase spelling, so the retained
// Lost in Astral layout (Res/textures.res, Config/, Maps/) did not open on a case-sensitive volume although the importer
// classified it. GameData::findFile and the importer share gameimport::resolveCase now (GameFiles._resolve).
EI_TEST_CASE(testResolveCase, "game files resolve each part's case and never guess between aliases") {
    // A case-sensitive volume: the entries as spelled on disk.
    std::vector<std::string> disk = {"/g/Res", "/g/Res/textures.res", "/g/Maps", "/g/Maps/ZONE1.mpr", "/g/maps2", "/g/Twice",
        "/g/twice", "/g/Twice/a.res", "/g/twice/a.res"};
    const auto exists = [&](const std::filesystem::path& p) {
        return std::find(disk.begin(), disk.end(), p.generic_string()) != disk.end();
    };
    const auto list = [&](const std::filesystem::path& folder) {
        std::vector<std::string> names;
        const std::string prefix = folder.generic_string() + "/";
        for (const std::string& e : disk)
            if (e.rfind(prefix, 0) == 0 && e.find('/', prefix.size()) == std::string::npos) names.push_back(e.substr(prefix.size()));
        return names;
    };
    CHECK(gi::resolveCase("/g", "res/textures.res", exists, list).generic_string() == "/g/Res/textures.res");
    CHECK(gi::resolveCase("/g", "maps/zone1.mpr", exists, list).generic_string() == "/g/Maps/ZONE1.mpr");
    CHECK(gi::resolveCase("/g", "Res/textures.res", exists, list).generic_string() == "/g/Res/textures.res");
    CHECK(gi::resolveCase("/g", "res/missing.res", exists, list).empty());
    // Two spellings of one folder: an exact one is taken, a case-folded one is refused.
    CHECK(gi::resolveCase("/g", "twice/a.res", exists, list).generic_string() == "/g/twice/a.res");
    CHECK(gi::resolveCase("/g", "TWICE/a.res", exists, list).empty());
}

EI_TEST_CASE(testModJoinError, "GH-307: a joining seat needs the host's gameplay packages and option values, not its cosmetics") {
	// Snapshots as ModStore.snapshot writes them: two gameplay packages with options, one cosmetic package with its own.
	const auto package = [](const std::string& id, const std::string& version, char fill, bool gameplay) {
		Json p = Json::makeObject();
		p.object["id"] = Json::makeString(id);
		p.object["version"] = Json::makeString(version);
		p.object["digest"] = Json::makeString(std::string(64, fill));
		p.object["gameplay"] = Json::makeBool(gameplay);
		return p;
	};
	const auto config = [&](std::vector<Json> packages, std::map<std::string, double> values, const std::string& profile) {
		Json c = Json::makeObject();
		c.object["api"] = Json::makeNumber(Api);
		c.object["campaign"] = Json::makeString("cursed_lands");
		c.object["profile"] = Json::makeString(profile);
		Json list = Json::makeArray();
		for (Json& p : packages) list.array.push_back(std::move(p));
		c.object["packages"] = std::move(list);
		Json all = Json::makeObject();
		for (const auto& [k, v] : values) all.object[k] = Json::makeNumber(v);
		c.object["values"] = std::move(all);
		return modjson::canonical(c);
	};
	const auto option = [](const std::string& mod, const std::string& id) {
		OptionDef d;
		d.modId = mod;
		d.id = id;
		d.key = mod + ":" + id;
		d.type = "number";
		d.min = 0;
		d.max = 100;
		d.def = 10;
		return d;
	};
	const std::vector<OptionDef> definitions = {option("rules.pack", "xp"), option("look.pack", "glow")};
	const std::string host = config({package("rules.pack", "1.2.0", 'a', true), package("look.pack", "2.0.0", 'c', false)},
		{{"rules.pack:xp", 20}, {"look.pack:glow", 50}}, "p-host");
	// The same gameplay package and value under another profile name, another cosmetic setting: admitted.
	const std::string same = config({package("rules.pack", "1.2.0", 'a', true), package("look.pack", "2.0.0", 'c', false)},
		{{"rules.pack:xp", 20}, {"look.pack:glow", 80}}, "p-guest");
	CHECK(joinError(host, same, definitions).empty());
	// Without the cosmetic package at all: still admitted (each seat's own choice).
	CHECK(joinError(host, config({package("rules.pack", "1.2.0", 'a', true)}, {{"rules.pack:xp", 20}}, "p-guest"),
		{option("rules.pack", "xp")}).empty());
	// A cosmetic package the gameplay package needs (snapshot's "needed") must match as well; its options need not.
	const auto needed = [&](const std::string& version, char fill) {
		Json p = package("look.pack", version, fill, false);
		p.object["needed"] = Json::makeBool(true);
		return p;
	};
	const std::string hostNeeds = config({package("rules.pack", "1.2.0", 'a', true), needed("2.0.0", 'c')},
		{{"rules.pack:xp", 20}, {"look.pack:glow", 50}}, "p-host");
	CHECK(joinError(hostNeeds, config({package("rules.pack", "1.2.0", 'a', true), needed("2.0.0", 'c')},
		{{"rules.pack:xp", 20}, {"look.pack:glow", 80}}, "p-guest"), definitions).empty());
	CHECK(joinError(hostNeeds, config({package("rules.pack", "1.2.0", 'a', true)}, {{"rules.pack:xp", 20}}, "p-guest"),
		{option("rules.pack", "xp")}).key == "Required setup: %s. Select a matching mod profile first.");
	CHECK(!joinError(hostNeeds, config({package("rules.pack", "1.2.0", 'a', true), needed("2.0.0", 'd')},
		{{"rules.pack:xp", 20}, {"look.pack:glow", 50}}, "p-guest"), definitions).empty());
	{
		Catalog none;
		const JoinPlan plan = planJoin(hostNeeds, none, {});
		CHECK((plan.keys == std::vector<std::string>{"rules.pack@1.2.0", "look.pack@2.0.0"}));
		CHECK(plan.values.size() == 1 && plan.values.count("rules.pack:xp") == 1);
	}
	// Missing the gameplay package, or another version or content of it: the host's setup is named.
	const Msg missing = joinError(host, config({}, {}, "default"), {});
	CHECK(missing.key == "Required setup: %s. Select a matching mod profile first.");
	CHECK(!missing.args.empty() && missing.args[0] == "rules.pack 1.2.0 [aaaaaaaa]");
	CHECK(joinError(host, config({package("rules.pack", "1.3.0", 'a', true)}, {{"rules.pack:xp", 20}}, "p"), {option("rules.pack", "xp")}).key ==
		"Required setup: %s. Select a matching mod profile first.");
	CHECK(joinError(host, config({package("rules.pack", "1.2.0", 'b', true)}, {{"rules.pack:xp", 20}}, "p"), {option("rules.pack", "xp")}).key ==
		"Required setup: %s. Select a matching mod profile first.");
	// A gameplay package the host does not have.
	CHECK(joinError(config({}, {}, "default"), same, definitions).key == "Required setup: %s. Select a matching mod profile first.");
	// The same packages with another gameplay value (session.gd: "Mod option values differ").
	CHECK(joinError(host, config({package("rules.pack", "1.2.0", 'a', true)}, {{"rules.pack:xp", 30}}, "p"), {option("rules.pack", "xp")}).key ==
		"Mod option values differ. Match the host's mod options before joining.");
	// Both unmodded: admitted. A record that is not a snapshot: refused.
	CHECK(joinError(config({}, {}, "default"), config({}, {}, "default"), {}).empty());
	CHECK(joinError(host, "", definitions).key == "Invalid mod configuration.");
	CHECK(joinError("not json", same, definitions).key == "Invalid mod configuration.");
	// The content signature leaves out the cosmetic package and the profile's name.
	Json a, b;
	CHECK(modjson::parse(host, a) && modjson::parse(same, b));
	CHECK(contentSignature(a) == contentSignature(b));
}

EI_TEST_CASE(testModJoinPlan, "GH-307: a refused guest's plan for the host's setup: installed, other content, catalog or missing") {
	const auto installedPackage = [](const std::string& id, const std::string& version, char fill, bool gameplayPackage) {
		Package p;
		p.id = id;
		p.version = version;
		p.key = id + "@" + version;
		p.digest = std::string(64, fill);
		p.manifest = Json::makeObject();
		if (gameplayPackage) {
			Json options = Json::makeArray();
			options.array.push_back(Json::makeObject());
			p.manifest.object["options"] = std::move(options);
		}
		return p;
	};
	Catalog here;
	for (const Package& p : {installedPackage("rules.pack", "1.2.0", 'a', true), installedPackage("other.rules", "2.0.0", 'e', true),
			 installedPackage("look.pack", "2.0.0", 'c', false), installedPackage("own.look", "1.0.0", 'd', false)})
		here[p.key] = p;
	const auto row = [](const std::string& id, const std::string& version, char fill, bool gameplayPackage) {
		return std::string(R"({"id":")") + id + R"(","version":")" + version + R"(","digest":")" + std::string(64, fill) +
			R"(","gameplay":)" + (gameplayPackage ? "true" : "false") + "}";
	};
	const auto setup = [](const std::vector<std::string>& rows, const std::string& values) {
		std::string list;
		for (const std::string& r : rows) list += (list.empty() ? "" : ",") + r;
		return R"({"api":1,"campaign":"cursed_lands","profile":"p","packages":[)" + list + R"(],"values":{)" + values + "}}";
	};
	std::vector<CatalogEntry> entries(1);
	entries[0].id = "listed.rules";
	entries[0].version = "3.0.0";
	// Installed as the host has it, installed with other content, in the catalog, nowhere; the cosmetic row is left out.
	const JoinPlan plan = planJoin(setup({row("rules.pack", "1.2.0", 'a', true), row("other.rules", "2.0.0", 'f', true),
		row("listed.rules", "3.0.0", 'b', true), row("gone.rules", "1.0.0", 'b', true), row("look.pack", "2.0.0", 'c', false)},
		R"("rules.pack:xp":20,"look.pack:glow":50,"gone.rules:n":3)"), here, entries);
	CHECK(plan.error.empty());
	CHECK((plan.keys == std::vector<std::string>{"rules.pack@1.2.0", "other.rules@2.0.0", "listed.rules@3.0.0", "gone.rules@1.0.0"}));
	CHECK((plan.installed == std::vector<std::string>{"rules.pack@1.2.0"}));
	CHECK((plan.differ == std::vector<std::string>{"other.rules@2.0.0"}));
	CHECK((plan.catalog == std::vector<std::string>{"listed.rules@3.0.0"}));
	CHECK((plan.missing == std::vector<std::string>{"gone.rules@1.0.0"}));
	CHECK(plan.values.size() == 2 && plan.values.at("rules.pack:xp") == 20 && plan.values.at("gone.rules:n") == 3);
	CHECK(!plan.ready());
	CHECK(plan.digests.at("listed.rules@3.0.0") == std::string(64, 'b') && plan.digests.at("rules.pack@1.2.0") == std::string(64, 'a'));
	// Other content here or a package nowhere: nothing to download that would make the setup whole.
	CHECK(!plan.downloadable());
	const JoinPlan fetch = planJoin(setup({row("rules.pack", "1.2.0", 'a', true), row("listed.rules", "3.0.0", 'b', true)}, ""), here, entries);
	CHECK(fetch.downloadable() && fetch.obtainable() && !fetch.ready());
	// A package nowhere in the catalog comes from the host; one installed with other content blocks it all.
	CHECK(!plan.obtainable());
	const JoinPlan host = planJoin(setup({row("listed.rules", "3.0.0", 'b', true), row("gone.rules", "1.0.0", 'b', true)}, ""), here, entries);
	CHECK(host.obtainable() && !host.downloadable());
	// A server declining direct transfers still permits catalog and local copies.
	const auto privateSetup = [&](const std::string& r) {
		const auto original = setup({r}, "");
		CHECK(joinOffer(original, true) == original);
		return planJoin(joinOffer(original, false), here, entries);
	};
	CHECK(!privateSetup(row("gone.rules", "1.0.0", 'b', true)).obtainable());
	CHECK(privateSetup(row("listed.rules", "3.0.0", 'b', true)).obtainable());
	CHECK(privateSetup(row("rules.pack", "1.2.0", 'a', true)).ready());
	CHECK((fetch.catalog == std::vector<std::string>{"listed.rules@3.0.0"}));
	// The catalog's other version of that package is not the host's.
	CHECK(!planJoin(setup({row("listed.rules", "3.1.0", 'b', true)}, ""), here, entries).downloadable());
	// All installed as the host has it: ready; the guest keeps its own cosmetic package and drops its other gameplay one.
	const JoinPlan ready = planJoin(setup({row("rules.pack", "1.2.0", 'a', true), row("look.pack", "2.0.0", 'c', false)}, R"("rules.pack:xp":20)"), here, entries);
	CHECK(ready.ready());
	CHECK((adoptedPackages(ready, here, {"other.rules@2.0.0", "own.look@1.0.0", "unknown@1"}) ==
		std::vector<std::string>{"rules.pack@1.2.0", "own.look@1.0.0"}));
	// A host with no gameplay package has nothing to take; an unreadable setup says so.
	CHECK(!planJoin(setup({row("look.pack", "2.0.0", 'c', false)}, ""), here, entries).ready());
	CHECK(planJoin("not json", here, entries).error.key == "Invalid mod configuration.");
	CHECK(planJoin(setup({R"({"id":"","version":"1","digest":"x","gameplay":true})"}, ""), here, entries).error.key == "Invalid required package.");
}
