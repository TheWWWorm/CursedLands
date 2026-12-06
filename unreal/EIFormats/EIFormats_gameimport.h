#pragma once
// The original game's installers as data (ei/inno_setup.gd, ei/astral_disc_import.gd,
// platform/data_import.gd, platform/data_switch.gd). Nothing is run: the files are
// decompressed straight out of the installer, disc images or data pack. All names and
// sizes are checked before anything is written; every file's checksum afterwards.
#include "EIFormats_archives.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace ei::gameimport {
using archives::Bytes;

// GameFiles._resolve: each part of rel ('/'-separated) under root by its own spelling, else the one entry of the
// folder whose name matches it ignoring case ("Res/textures.res" serves res/textures.res on a case-sensitive
// volume). No entry, or two spellings of it (an alias is never guessed), gives an empty path. exists and list are
// the file system's (tests give their own); list answers a folder's entry names.
std::filesystem::path resolveCase(const std::filesystem::path& root, const std::string& rel,
	const std::function<bool(const std::filesystem::path&)>& exists,
	const std::function<std::vector<std::string>(const std::filesystem::path&)>& list);
std::filesystem::path resolveCase(const std::filesystem::path& root, const std::string& rel);

// Messages are English keys for the front end's table; "%s" and "%d" take `arg`.
struct Problem {
	std::string key, arg;
	bool empty() const { return key.empty(); }
};

// GameData.REQUIRED
const std::vector<std::string>& requiredFiles();

constexpr uint64_t MaxFileSize = 2147483648ull, MaxTotalSize = 8589934592ull;

struct Progress {
	std::atomic<bool> cancel{false};
	std::atomic<uint64_t> total{0}, done{0};
	// The bytes decoded so far of each innoExtract worker's current chunk, counted before the chunk is done
	// (AUD-4bec6cf: the largest chunks showed no progress until whole; inno_setup.gd counts its active decoders).
	static constexpr int Slots = 8;
	std::array<std::atomic<uint64_t>, Slots> decoding{};
	uint64_t counted() const {
		uint64_t n = done.load();
		for (const auto& d : decoding) n += d.load();
		return n;
	}
	float fraction() const {
		const uint64_t t = total.load();
		return t ? float(std::min(1.0, double(counted()) / double(t))) : 0.0f;
	}
};

// ---- Inno Setup 5.5 unicode (GOG). See ei/inno_setup.gd for the layout.
struct InnoChunk {
	uint32_t start = 0;
	uint64_t sub = 0, size = 0, packed = 0;
	std::array<uint8_t, 20> sha1{};
	uint16_t flags = 0;
};
struct InnoFile { std::string name; uint32_t chunk = 0; };
struct InnoSetup {
	static constexpr uint16_t FlagCallFilter = 1 << 4, FlagCompressed = 1 << 7;
	std::filesystem::path path;
	Problem error;
	std::string version;
	uint64_t offset1 = 0;
	std::vector<InnoChunk> chunks;
	std::vector<InnoFile> files;
};
InnoSetup innoOpen(const std::filesystem::path& path);
Problem innoExtract(const InnoSetup& setup, const std::filesystem::path& destination, Progress& progress, int threads = 4);
// innoExtract's workers: one fewer than the processors, at least one, at most two on a handheld and four elsewhere.
// Each holds a whole chunk packed and decoded at once (the Russian installer's four largest: about 845 MiB);
// inno_setup.gd caps handhelds at two (AUD-4bec6cf: four everywhere).
inline int extractThreads(unsigned processors, bool handheld) {
	const int n = int(processors) - 1;
	return n < 1 ? 1 : n > (handheld ? 2 : 4) ? (handheld ? 2 : 4) : n;
}

// ---- Lost in Astral's two CDs: InstallShield 6 cabinets and loose speech and movies.
struct DiscFile {
	std::string name;
	std::filesystem::path source;
	uint64_t offset = 0, size = 0, packed = 0;
	bool compressed = false, hasMd5 = false;
	std::array<uint8_t, 16> md5{};
};
struct DiscSet {
	Problem error;
	std::vector<DiscFile> files;
	uint64_t total = 0;
};
DiscSet discOpen(const std::vector<std::filesystem::path>& paths);
Problem discExtract(const DiscSet& set, const std::filesystem::path& destination, Progress& progress);

// ---- A private .eipack (PrivateDataImport._pack).
bool isDataPack(const std::filesystem::path& path);
Problem packExtract(const std::filesystem::path& path, const std::filesystem::path& destination, Progress& progress);

// ---- DataSwitch
// "" when `root` is a complete, readable copy of the game (verify): the required files,
// every res/*.res index and range, the database, the first map. Opens only its own readers.
Problem verifyFolder(const std::filesystem::path& root);
// The story in that folder's texts ("cursed_lands" / "lost_in_astral"), "" unreadable.
std::string folderCampaign(const std::filesystem::path& root);
// A copy the game unpacked itself: directly under `base`, named game, game-<n> or import-<n>.
bool managedName(const std::string& name);
bool managed(const std::filesystem::path& path, const std::filesystem::path& base);
// A new, empty folder name for an import under `base`.
std::filesystem::path newImportFolder(const std::filesystem::path& base, uint64_t seed);
// Removes a managed folder; anything else is refused and left alone.
bool discard(const std::filesystem::path& path, const std::filesystem::path& base);
}  // namespace ei::gameimport
