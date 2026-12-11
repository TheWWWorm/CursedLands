#pragma once
// Bounded readers for untrusted containers: ZIP (ModZip), ISO 9660 (EIISOArchive)
// and 7z (the remake's ModArchiveExtractor, which wraps the LZMA SDK; this is its
// own reader, on EIFormats_codec). Nothing here executes what it reads. Every name
// passes safePath before it can become a file, and every size and range is checked
// before any allocation or read.
#include "EIFormats_codec.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace ei::archives {
using Bytes = codec::Bytes;

// ModSchema.safe_path: a relative "/"-separated UTF-8 path with no empty, "." or
// ".." part, no drive, stream or backslash, no control or wildcard character, no
// part ending in "." or " " and no Windows device name.
bool safePath(const std::string& name);
// std::filesystem from UTF-8, without the locale.
std::filesystem::path fromUtf8(const std::string& name);
std::string toUtf8(const std::filesystem::path& path);
// Creates the parents, then writes to <path>.pending and moves it over `path`.
bool writeFile(const std::filesystem::path& path, const uint8_t* data, size_t size);

// A file read by offset; a failed read returns short.
class FileSource {
public:
	explicit FileSource(const std::filesystem::path& path);
	~FileSource();
	FileSource(const FileSource&) = delete;
	FileSource& operator=(const FileSource&) = delete;
	bool ok() const { return handle_ != nullptr; }
	uint64_t size() const { return size_; }
	size_t read(uint64_t offset, void* into, size_t count);
	bool read(uint64_t offset, size_t count, Bytes& out);
private:
	void* handle_ = nullptr;
	uint64_t size_ = 0;
};

// ---- ZIP (classic central directory; encrypted, multi-disk, ZIP64 and links refused).
struct ZipMember {
	std::string name;
	uint16_t method = 0;
	uint32_t compressed = 0, unpacked = 0, crc = 0, local = 0;
};
struct ZipIndex {
	std::string error;  // English key, empty when readable
	std::map<std::string, ZipMember> files;
	uint64_t total = 0, length = 0;
};
constexpr uint64_t ZipMaxManifest = 1048576;
ZipIndex zipInspect(const std::filesystem::path& path, uint64_t limit, uint64_t fileLimit);
// Inflates one member, checking its local header, size and CRC-32.
std::string zipRead(FileSource& source, const ZipMember& member, Bytes& out);
// GH-307: a ZIP of stored (uncompressed) members, names with '/', as zipInspect and zipRead read it.
Bytes zipStore(const std::vector<std::pair<std::string, Bytes>>& files);

// ---- ISO 9660 (2048-byte sectors, primary ASCII tree).
struct IsoFile { uint64_t offset = 0, size = 0; };
struct IsoImage {
	std::filesystem::path path;
	std::string error;
	std::map<std::string, IsoFile> files;
	bool read(const std::string& name, Bytes& out, uint64_t limit = 16777216) const;
};
IsoImage isoOpen(const std::filesystem::path& path);

// ---- 7z (LZMA, LZMA2, Copy, x86 branch filter, delta). Other methods, or a
// password, make only their own folder unreadable.
struct SevenZipFile {
	std::string name;
	uint64_t size = 0;
	uint32_t crc = 0;
	bool hasCrc = false;
	int folder = -1;      // -1: empty
	uint64_t offset = 0;  // within the folder's output
};
struct SevenZipArchive {
	struct Coder { uint64_t method = 0; Bytes props; };
	struct Folder {
		std::vector<Coder> coders;       // in decoding order, first reads the packed stream
		std::vector<uint64_t> sizes;     // each coder's output size
		uint64_t packOffset = 0, packSize = 0, unpacked = 0;
		size_t packedStreams = 1;
		uint32_t crc = 0;
		bool hasCrc = false;
	};
	std::string error;
	std::vector<SevenZipFile> files;
	std::vector<Folder> folders;
	std::filesystem::path path;
};
struct SevenZipLimits { uint64_t header = 16777216, unpacked = 1073741824, files = 20000; };
SevenZipArchive sevenZipOpen(const std::filesystem::path& path, const SevenZipLimits& limits = {});
// Writes the files `wanted` accepts under `destination`, folder by folder.
std::string sevenZipExtract(const SevenZipArchive& archive, const std::filesystem::path& destination,
	const std::function<bool(const std::string&)>& wanted, codec::Watch watch = {});
}  // namespace ei::archives
