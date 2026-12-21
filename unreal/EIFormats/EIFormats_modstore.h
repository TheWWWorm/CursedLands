#pragma once
// game/mod_schema.gd, mod_store.gd, mod_catalog.gd and mod_download.gd as pure rules:
// the manifest contract, immutable installed packages, dependency order, mounting
// and the reviewed download catalog. Packages are data, except formula scripts:
// their declared Lua modules run only in EIFormats_modlua's bounded kernel
// (ModFormula). The HTTP transport and the interface live in the Unreal module (EIMods*).
#include "EIFormats_archives.h"
#include "EIFormats_modjson.h"
#include "EIFormats_modlua.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace ei::effectdata { struct Record; }

namespace ei::modstore {
using archives::Bytes;
using Json = modjson::Value;

constexpr int Api = 1, PackageApi = 3;
constexpr uint64_t MaxManifest = 1048576, MaxPackage = 134217728, MaxExtendedPackage = 1073741824;
constexpr size_t MaxLinkResponse = 16384;

// An English key for the front end's table with its %s arguments, in order.
struct Msg {
	std::string key;
	std::vector<std::string> args;
	bool empty() const { return key.empty(); }
	explicit operator bool() const { return !key.empty(); }
	Msg() = default;
	Msg(const char* k) : key(k) {}
	Msg(std::string k) : key(std::move(k)) {}
	Msg(std::string k, std::vector<std::string> a) : key(std::move(k)), args(std::move(a)) {}
	std::string english() const;
};

// ---- ModSchema
bool identifier(const std::string& value);
inline bool identifier(const Json* value) { return value && value->isString() && identifier(value->string); }
Msg manifestError(const Json& manifest);
bool resourceEntry(const std::string& archive, const std::string& entry);
std::vector<std::string> assetFiles(const Json& manifest);
bool gameplay(const Json& manifest);
// The game's archives a mount lays its overrides over, by name (GH-308 stage 1: figures.res too, so a mod replaces a
// model's .mod / .fig / .bon / .anm or adds a new model). sfx.res, speech.res and the films are read by name elsewhere.
const std::vector<std::string>& overlaidArchives();
// A figures.res override's file: a model, its figure (parts and textures), bones or animations.
bool figureEntry(const std::string& entry);
// GH-308: texts.res and textslmp.res, the game's text entries ("quest q72h", "UNIT ..."), replaced or new.
bool textArchive(const std::string& archive);
// GH-308: a file of database.res the game reads (units.udb, items.idb, perks.pdb, spells.sdb, quests.qdb,
// levers.ldb, prints.db, acks.db ...), by its extension. A package that replaces one is a gameplay package.
bool databaseEntry(const std::string& entry);
// GH-308: the game's loose folders a mod may replace or add files in ("maps": MOB, MPR and MQ files; "config": the
// lighting files lights*.ini and the AI settings ai.reg, a gameplay file; "camera": CAM camera paths; "stream": MP3 music tracks; "res": the music table music.reg and its markers streamsn.reg), and whether an entry fits its folder. looseOverrides gives the mounted ones by their
// path in the game folder ("maps/zone1.mob").
bool looseFolder(const std::string& archive);
bool looseEntry(const std::string& archive, const std::string& entry);
std::map<std::string, std::string> looseOverrides(const std::map<std::string, std::map<std::string, std::string>>& overrides);
std::string digest(const Json& value);
// A translated title or description, else the manifest's own.
std::string text(const Json& manifest, const std::string& key, const std::string& language);
uint64_t packageLimit(int api);

// ---- Installed packages
struct Package {
	Json manifest;
	std::string key, id, version, digest;
	std::filesystem::path root;
	// Declared override files that are not in the folder: those overrides are skipped and the rest of the mod
	// still loads (CL-208). Attachments and script modules stay required.
	std::vector<std::string> missing;
	// Already read for the package digest. Travels with a staging folder on install.
	std::map<std::string, std::string> assetHashes;
	std::string title() const;
};
using Catalog = std::map<std::string, Package>;
bool allowsCosmeticMultiplayer(const Catalog& catalog, const std::vector<std::string>& order, const std::string& mode);
// GH-306: no package of order changes the rules: every one is installed and none is gameplay (an empty order too).
bool cosmeticOnly(const Catalog& catalog, const std::vector<std::string>& order);

struct Inspection {
	Msg error;
	Package package;
};
// Read-only, safe on a worker: sizes and hashes of everything the manifest declares.
Inspection inspectPackage(const std::filesystem::path& base, const Json& manifest, const std::atomic<bool>* cancel = nullptr);
// How many asset files inspectPackage has hashed in full in this process. A file whose path, size and write time
// match its last hash is not read again (load audit LDP: every rescan hashed every installed asset).
uint64_t assetHashReads();

struct Staged {
	Msg error;
	Json manifest;
};
// GH-307: an installed package's folder as a package archive (stored ZIP: mod.json and the declared files it
// holds, sorted; PAR-d00fb05), for a guest that lacks it: what stagePackage reads back to the same content digest. At most 4096 files and
// MaxPackage bytes; links and unreadable files refuse it.
Msg packInstalled(const std::filesystem::path& folder, Bytes& out);
// ModZip.inspect, then one member at a time into `staging`. `installed`: the store's root,
// refused if this version is already there. `tolerateMissingOverrides`: a host's package for a guest, which may
// lack a file only an override names (PAR-d00fb05); an import still needs every declared file.
Staged stagePackage(const std::filesystem::path& zip, const std::filesystem::path& staging,
	const std::filesystem::path& installed, const std::atomic<bool>* cancel = nullptr, bool tolerateMissingOverrides = false);

class Store {
public:
	explicit Store(std::filesystem::path root) : root_(std::move(root)) {}
	const std::filesystem::path& root() const { return root_; }
	const Catalog& catalog() const { return catalog_; }
	const std::vector<Msg>& errors() const { return errors_; }
	void rescan();
	// Moves a staged, inspected package into place.
	Msg publish(const std::filesystem::path& staging, const Json& manifest, const Inspection* inspected = nullptr);
	Msg importPackage(const std::filesystem::path& zip, const std::string& nonce, const std::atomic<bool>* cancel = nullptr);
	// Removes an installed package's folder, inside this store only.
	Msg remove(const std::string& key);
private:
	std::filesystem::path root_;
	Catalog catalog_;
	std::vector<Msg> errors_;
};
void removeTree(const std::filesystem::path& path);

// ---- Profiles: which packages each named rules profile enables.
struct ProfileMods {
	std::vector<std::string> packages;
	std::map<std::string, double> values;
};
struct Settings {
	std::map<std::string, ProfileMods> profiles;
};
std::string encodeSettings(const Settings& settings);
bool decodeSettings(const std::string& text, Settings& out);
class SettingsFile {
public:
	explicit SettingsFile(std::filesystem::path path);
	const Settings& data() const { return data_; }
	bool bad() const { return bad_; }
	Msg commit(Settings next, uint64_t stamp);
	static const ProfileMods& none();
	const ProfileMods& of(const std::string& profile) const;
private:
	std::filesystem::path path_;
	Settings data_;
	bool bad_ = false;
};
// GH-306 (owner's option A): textures, sounds, films and other cosmetic packages stay on the default profile and its
// saves. When the selection (order, resolved from packages) is cosmetic only, the default profile's entry takes it
// (its option values dropped: a cosmetic package has none) and this returns true; otherwise next is unchanged and
// the caller makes a separate profile for the gameplay mods.
bool chooseDefaultPackages(Settings& next, const Catalog& catalog, const std::vector<std::string>& packages,
	const std::vector<std::string>& order);

// ---- ModStore.resolve and mount
struct Resolved {
	Msg error;
	std::vector<std::string> order;
};
Resolved resolve(const Catalog& catalog, const std::vector<std::string>& packages, const std::string& campaign);

struct OptionDef {
	std::string key, modId, id, title, label, help, type, binding;
	double min = 0, max = 0, step = 1, def = 0;
};
std::vector<OptionDef> optionDefinitions(const Catalog& catalog, const std::vector<std::string>& order, const std::string& language);
Msg valueError(const OptionDef& definition, double value);
Msg valuesError(const std::vector<OptionDef>& definitions, const std::map<std::string, double>& values);

struct Patch {
	bool multiplayer = false;
	std::string package, table, record, field;
	double value = 0;
};
struct Mounted {
	Msg error;
	bool fourMixedShops = false;
	// Source text by lower-case MOB file stem. The package owning the MOB selects its own sidecar.
	std::map<std::string, std::string> missions;
	// Lower-case effect stems and hook filenames. Never overlay executable source as loose data.
	std::map<std::string, std::shared_ptr<const effectdata::Record>> effects;
	std::map<std::string, std::string> effectScripts;
	std::map<std::string, std::string> spellScripts;  // lower-case Res/spells filenames, including .lua
	std::vector<std::string> order;
	std::map<std::string, std::map<std::string, std::string>> overrides;  // archive -> lower-case entry -> file
	std::map<std::string, std::set<std::string>> flipped;  // archive -> lower-case entries drawn upside down (CL-205)
	std::map<std::string, std::string> artHashes;  // mounted texture path -> content fingerprint
	std::vector<std::string> skipped;  // "<mod title>: <file>" for each override left out because its file is missing (CL-208)
	std::vector<Patch> patches;
	std::map<std::string, double> capabilities;
	// ModFormula.mount: the formula packages in order, their sources read and
	// checked as UTF-8 (the kernel's activation check is the caller's).
	std::vector<modlua::Bundle> formulas;
	uint64_t revision = 0;
};
// ModStore limits for formula packages.
constexpr uint64_t FormulaModuleBytes = 1048576, FormulaBundleBytes = 4194304;
constexpr size_t FormulaPackages = 8;
// Lua FileExists sees active logical names only. No path reaches the filesystem.
bool hasModFile(const Mounted& mounted, const std::string& path);
Mounted mount(const Catalog& catalog, const ProfileMods& profile, const std::string& campaign);
// Binds a profile's option values to a mount: its capabilities and each formula package's options (AUD-13d9da4:
// a switch to a profile with the same packages keeps the mount and takes the new profile's values).
Msg bindValues(Mounted& mounted, const Catalog& catalog, const std::map<std::string, double>& values);
// mod_store.gd editable("revive") for mod options in play (AUD-1d1ed6d): the host changes them, outside an original
// multiplayer match, loading or a scene, at camp. Empty when the change is allowed.
Msg campEditError(bool host, bool originalMultiplayer, bool busy, bool camp);
// A run's values with an edit merged over them; an option in neither takes its default (session.apply_mod_rules).
std::map<std::string, double> runValues(const std::vector<OptionDef>& definitions, const std::map<std::string, double>& base,
	const std::map<std::string, double>& edit);
// ModSchema.CAPABILITIES' default.
double capabilityDefault(const std::string& binding);
// True when a patched field holds a whole number in the database's schema.
bool patchFieldWhole(const std::string& table, const std::string& field);

// A save's record of what it needs.
Json snapshot(const Catalog& catalog, const std::vector<std::string>& order, const std::map<std::string, double>& values,
	const std::string& campaign, const std::string& profile);
std::string contentSignature(const Json& config);
// mod_store.gd progress_signature: the content signature and the options' values.
std::string progressSignature(const Json& config);
std::string requiredSummary(const Json& config);
// GH-307, session.gd's hello: a joining seat's setup (`guest`, its snapshot) against the host's (`host`, canonical
// snapshot JSON): the host's gameplay packages (the message names them), then the options' values. One rule for both
// seats: the host refuses with it and the guest words the refusal with it. Empty when they match; cosmetic packages
// and the profile's name do not count.
Msg joinError(const std::string& host, const std::string& guest, const std::vector<OptionDef>& definitions);
// The same match as one digest (the gameplay packages and their options' values), for a manifest compared whole.
std::string multiplayerSignature(const Json& config);
// GH-306: a save's record names no gameplay package (cosmetic rows are fine); an unreadable record is not unmodded.
bool unmoddedRecord(const Json& config);
// ModStore.saved_error: empty `saved` means a save from before mods, which needs no gameplay package.
Msg savedError(const std::string& saved, const Json& current, const std::vector<OptionDef>& definitions, std::map<std::string, double>* values = nullptr);
Msg modeError(const Catalog& catalog, const std::vector<std::string>& order, const std::string& mode);

// ---- ModCatalog: reviewed, version-pinned downloads. Nothing is fetched by opening the menu.
struct ResourceRecipe {
	std::string source, archive;
	std::vector<std::string> entries;  // empty: all of them
};
struct DownloadSource {
	std::string url, resolver;
	std::vector<std::string> hosts;
};
struct CatalogEntry {
	std::string id, version, title, author, description, notes, source, sha256, format, folder;
	DownloadSource primary, fallback;
	uint64_t bytes = 0, space = 0;
	std::vector<std::string> campaigns, attachments, conflicts;
	std::vector<ResourceRecipe> resources;
	bool standIn = false;  // a developer's local stand-in: loopback URLs only
	std::string key() const { return id + "@" + version; }
};
const std::vector<CatalogEntry>& catalogEntries();
const CatalogEntry* findCatalogEntry(const std::vector<CatalogEntry>& entries, const std::string& id);

// GH-307: what a guest refused for its mods has of the host's setup (`host`, its snapshot): each of the host's
// gameplay packages (id@version) installed here with the host's content, installed under that version with other
// content, offered by the catalog (that id and version), or nowhere; and the host's values of their options.
struct JoinPlan {
	Msg error;  // an unreadable setup
	bool hostShares = true;
	std::vector<std::string> keys, installed, differ, catalog, missing;
	std::map<std::string, std::string> digests;  // each key's content digest on the host
	std::map<std::string, double> values;
	// What is missing here is all offered by the catalog: the guest can download it, then take the setup.
	bool downloadable() const { return !error && !catalog.empty() && differ.empty() && missing.empty(); }
	// What is missing here can all be had: from the catalog where it offers that version, the rest from the host.
	bool obtainable() const { return !error && differ.empty() && (missing.empty() ? !catalog.empty() : hostShares); }
	// Every one of the host's gameplay packages is here as the host has it: the guest can take the setup now.
	bool ready() const { return !error && !keys.empty() && installed.size() == keys.size(); }
};
std::string joinOffer(const std::string& host, bool share);
JoinPlan planJoin(const std::string& host, const Catalog& installed, const std::vector<CatalogEntry>& entries);
// GH-307: a package (id@version) a joining seat must have of this setup (`config`, a snapshot): a gameplay package or
// one a gameplay package needs. The host sends only these.
bool joinRequired(const Json& config, const std::string& key);
// The packages a guest turns on for the host's setup: the host's gameplay packages, then its own cosmetic ones from
// `current` (each seat's own choice).
std::vector<std::string> adoptedPackages(const JoinPlan& plan, const Catalog& installed, const std::vector<std::string>& current);
// allowed_url: HTTPS, on a reviewed host, no user info, port, fragment or backslash.
bool allowedUrl(const std::string& url, const std::vector<std::string>& hosts);
// Only for a stand-in entry: http://127.0.0.1:<port>/...
bool standInUrl(const std::string& url);
bool urlAllowed(const CatalogEntry& item, const std::string& url, const std::vector<std::string>& hosts);
Msg unavailable(const CatalogEntry& item, const std::string& campaign, bool platformSupported);
// A developer's local catalog (the stand-in), from JSON text. Hosts are ignored: loopback only.
bool parseStandInCatalog(const std::string& text, std::vector<CatalogEntry>& out);

// ---- ModDownload's worker, with the transport injected.
struct FetchResult {
	bool transportOk = false;  // the request ran to a response
	bool cancelled = false, stalled = false;
	int code = 0;
	std::string location;      // on a redirect
	Bytes body;                // when no file was asked for
};
// `toFile` empty: the body goes to memory. At most `limit` body bytes are accepted.
// `received`: running count of body bytes. No redirect is ever followed by the transport.
using Fetcher = std::function<FetchResult(const std::string& url, const std::filesystem::path& toFile, uint64_t limit,
	std::atomic<uint64_t>& received, const std::atomic<bool>& cancel)>;

struct DownloadStatus {
	std::mutex lock;
	std::string text;
	std::atomic<float> fraction{0.0f};
	std::atomic<uint64_t> received{0}, hashed{0};
	std::atomic<bool> cancel{false};
	void set(const std::string& status, float value) {
		std::lock_guard<std::mutex> guard(lock);
		text = status;
		fraction = value;
	}
	std::string get() {
		std::lock_guard<std::mutex> guard(lock);
		return text;
	}
};
struct DownloadResult {
	Msg error;
	Json manifest;
	Inspection inspected;
	std::filesystem::path staged;
};
// Downloads into `work`, verifies size and hash, prepares the package there. The store
// stays untouched; the caller publishes the result on its own thread.
DownloadResult downloadAndPrepare(const CatalogEntry& item, const std::filesystem::path& work,
	const std::filesystem::path& installed, const Fetcher& fetch, DownloadStatus& status);
// _resources: the recipe's raw .res entries into a texture package at `stage`.
Staged installResources(const CatalogEntry& item, const std::filesystem::path& source, const std::filesystem::path& stage, DownloadStatus& status);
// The Yandex Disk answer's expiring link, "" when it is not a plain GET of an unapproved kind.
std::string yandexLink(const Bytes& body);
}  // namespace ei::modstore
