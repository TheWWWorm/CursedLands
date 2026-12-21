#include "EIFormats_modstore.h"
#include "EIFormats_particle_record.h"
#include "EIFormats.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>

namespace ei::modstore {
namespace fs = std::filesystem;

namespace {
const std::vector<std::string> ModResourceArchives = {"textures.res", "redress.res", "menus.res"};
const std::vector<std::string> ModAllModes = {"single_player", "campaign_coop", "original_multiplayer"};
const std::map<std::string, std::vector<std::string>> ModPatchFields = {
	{"monster_prototypes", {"hp", "mana", "damage_min", "damage_max", "experience"}},
	{"spell_prototypes", {"mana", "range", "effect", "duration", "price"}},
	{"perks", {"cost"}},
};
struct ModCapability { double min, max, def; };
const std::map<std::string, ModCapability> ModCapabilities = {
	{"revival.seconds", {1.0, 30.0, 5.0}},
	{"revival.health", {1.0, 100.0, 1.0}},
};

bool ModContains(const std::vector<std::string>& list, const std::string& value) {
	return std::find(list.begin(), list.end(), value) != list.end();
}
std::string ModLower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return c < 128 ? char(std::tolower(c)) : char(c); });
	return s;
}
bool ModEndsWith(const std::string& s, const std::string& suffix) {
	return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
size_t ModPoints(const std::string& s) {
	size_t n = 0;
	for (const unsigned char c : s) if ((c & 0xc0) != 0x80) ++n;
	return n;
}
bool ModValidText(const Json* value, size_t limit) {
	if (!value || !value->isString() || ModPoints(value->string) > limit) return false;
	return value->string.find_first_not_of(" \t\r\n") != std::string::npos;
}
bool ModReadFile(const fs::path& path, uint64_t limit, std::string& out) {
	std::error_code ec;
	const auto size = fs::file_size(path, ec);
	if (ec || size > limit) return false;
	std::ifstream f(path, std::ios::binary);
	if (!f) return false;
	out.resize(size_t(size));
	if (size) f.read(out.data(), std::streamsize(size));
	return bool(f) || size == 0;
}
const Json* ModArrayOr(const Json& m, const char* key) {
	const Json* v = m.get(key);
	return v;
}
// Load audit LDP: Store::rescan hashed every byte of every installed mod at each first data open. A file keeps
// its hash while its path, size and write time are those it had when hashed; any write changes the time.
struct ModHashEntry {
	uint64_t size = 0;
	fs::file_time_type::rep when = 0;
	std::string hash;
};
std::mutex ModHashLock;
std::map<std::string, ModHashEntry> ModHashes;
std::atomic<uint64_t> ModHashReads{0};

bool ModCancelled(const std::atomic<bool>* cancel);

std::string ModAssetHash(const fs::path& path, uint64_t size, const std::atomic<bool>* cancel) {
	std::error_code ec;
	const auto time = fs::last_write_time(path, ec);
	const std::string key = archives::toUtf8(path.lexically_normal());
	if (!ec) {
		std::lock_guard<std::mutex> lock(ModHashLock);
		const auto found = ModHashes.find(key);
		if (found != ModHashes.end() && found->second.size == size && found->second.when == time.time_since_epoch().count()) return found->second.hash;
	}
	++ModHashReads;
	std::string hash = codec::sha256File(path, cancel);
	if (hash.empty() || ec) return hash;
	std::error_code after;
	const auto timeAfter = fs::last_write_time(path, after);
	const auto sizeAfter = fs::file_size(path, after);
	if (after || timeAfter != time || sizeAfter != size) return hash;  // changed while it was read: do not keep it
	std::lock_guard<std::mutex> lock(ModHashLock);
	ModHashes[key] = ModHashEntry{size, time.time_since_epoch().count(), hash};
	return hash;
}

bool ModCancelled(const std::atomic<bool>* cancel) {
	return cancel && cancel->load(std::memory_order_relaxed);
}
}  // namespace

std::string Msg::english() const {
	std::string out = key;
	for (const auto& arg : args) {
		const auto at = out.find("%s");
		if (at == std::string::npos) break;
		out.replace(at, 2, arg);
	}
	return out;
}

// ---------------------------------------------------------------- ModSchema ---
bool identifier(const std::string& value) {
	if (value.empty() || value.size() > 80 || value.front() == '.' || value.find("..") != std::string::npos) return false;
	return std::all_of(value.begin(), value.end(), [](char c) {
		return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
	});
}

const std::vector<std::string>& overlaidArchives() {
	static const std::vector<std::string> out = {"textures.res", "redress.res", "menus.res", "figures.res", "texts.res", "textslmp.res"};
	return out;
}

bool figureEntry(const std::string& entry) {
	const std::string e = ModLower(entry);
	return ModEndsWith(e, ".mod") || ModEndsWith(e, ".fig") || ModEndsWith(e, ".bon") || ModEndsWith(e, ".anm");
}

bool databaseEntry(const std::string& entry) {
	const std::string e = ModLower(entry);
	// GH-308: .adb, a model's animation table (its clips' timing and the height scale), read when a figure loads.
	for (const char* ext : {".udb", ".idb", ".pdb", ".sdb", ".qdb", ".ldb", ".db", ".adb"})
		if (ModEndsWith(e, ext)) return true;
	return false;
}

bool looseFolder(const std::string& archive) {
	return archive == "maps" || archive == "config" || archive == "camera" || archive == "stream" || archive == "res";
}

bool looseEntry(const std::string& archive, const std::string& entry) {
	const std::string e = ModLower(entry);
	if (e.find('/') != std::string::npos || e.find('\\') != std::string::npos) return false;  // the folder's own files
	if (archive == "maps") return ModEndsWith(e, ".mob") || ModEndsWith(e, ".mpr") || ModEndsWith(e, ".mq");
	if (archive == "config") return (e.rfind("lights", 0) == 0 && ModEndsWith(e, ".ini")) || e == "ai.reg" || e == "movie.ini"  // movie.ini: the films of each sequence (start, credits, titles), read when it plays
			|| e == "keyboard.ini";  // keyboard.ini: the Classic key layout's defaults (and the WASD one derived from it)
	if (archive == "camera") return ModEndsWith(e, ".cam");  // the zones' and the main menu's camera paths
	if (archive == "stream") return ModEndsWith(e, ".mp3");  // the music tracks music.reg names (stream/<track>.mp3)
	// The res folder's music table (which track plays where) and its stream markers; its archives have their own entries.
	if (archive == "res") return e == "music.reg" || e == "streamsn.reg";
	return false;
}

std::map<std::string, std::string> looseOverrides(const std::map<std::string, std::map<std::string, std::string>>& overrides) {
	std::map<std::string, std::string> out;
	for (const auto& [folder, files] : overrides)
		if (looseFolder(folder))
			for (const auto& [entry, file] : files) out[folder + "/" + ModLower(entry)] = file;
	return out;
}

bool textArchive(const std::string& archive) {
	return archive == "texts.res" || archive == "textslmp.res";
}

bool resourceEntry(const std::string& archive, const std::string& entry) {
	return ModContains(ModResourceArchives, archive) && ModEndsWith(entry, ".mmp");
}

// Installation and expansion identity are detected from the original map before mounting.
// The selected campaign's playable zones and network travel graph are gameplay data.
static bool ModMapList(const std::string& archive, const Json* entry) {
	return entry && entry->isString() && ((archive == "texts.res" && ModLower(entry->string) == "map.txt")
		|| (archive == "textslmp.res" && ModLower(entry->string) == "map-lmp.txt"));
}

bool gameplay(const Json& m) {
	const auto filled = [&m](const char* key) { const Json* v = m.get(key); return v && v->isArray() && !v->array.empty(); };
	// GH-308: replaced database files change the rules, as patches do, and so do replaced maps (their terrain,
	// scripts and side quests).
	bool database = false;
	if (const Json* overrides = m.get("overrides"); overrides && overrides->isArray())
		for (const Json& a : overrides->array)
			if (const Json* archive = a.isObject() ? a.get("archive") : nullptr; archive && archive->isString()
				&& (archive->string == "database.res" || archive->string == "databaselmp.res" || archive->string == "maps" || archive->string == "spells" || archive->string == "effects" || archive->string == "aiinfo.res"
					|| ModMapList(archive->string, a.get("entry"))
					|| (archive->string == "config" && a.get("entry") && a.get("entry")->isString() && ModLower(a.get("entry")->string) == "ai.reg")))
				database = true;
	return m.has("shop_rules") || m.has("script") || filled("options") || filled("patches") || database;
}

Msg manifestError(const Json& m) {
	if (!m.isObject()) return "The manifest must be an object.";
	const Json* api = m.get("api");
	if (!api || !api->isWhole() || api->number < 1 || api->number > PackageApi) return "This mod needs a different mod API version.";
	for (const char* unsupported : {"lua", "files", "force_script_tutorials", "skip_start_animation"}) {
		if (m.has(unsupported)) return "This build supports texture packages, not legacy gameplay mods.";
	}
	if (const Json* rules = m.get("shop_rules"); rules && (!rules->isString() || rules->string != "four_mixed"))
		return "Damaged manifest.";
	// ModSchema.manifest_error's formula block (package API 3, formula API 1).
	if (const Json* script = m.get("script")) {
		if (api->number != 3) return "Formula scripts require package API 3.";
		const Json* sapi = script->isObject() ? script->get("api") : nullptr;
		if (!sapi || !sapi->isNumber() || sapi->number != 1) return "Unsupported formula API.";
		const Json* modules = script->get("modules");
		if (!modules || !modules->isObject() || modules->object.empty() || modules->object.size() > 16) return "Invalid formula modules.";
		const Json* entry = script->get("entry");
		if (!identifier(entry) || !modules->object.count(entry->string)) return "Invalid formula entry module.";
		for (const auto& [name, path] : modules->object) {
			if (!identifier(name) || !path.isString() || !archives::safePath(path.string) || !ModEndsWith(path.string, ".lua")) return "Invalid formula module path.";
		}
		const Json* hooks = script->get("hooks");
		if (!hooks || !hooks->isArray() || hooks->array.empty() || hooks->array.size() > modlua::hooks().size()) return "Invalid formula hooks.";
		std::set<std::string> seen;
		for (const Json& hook : hooks->array) {
			if (!hook.isString() || !modlua::hook(hook.string) || !seen.insert(hook.string).second) return "Invalid formula hooks.";
		}
	}
	if (!identifier(m.get("id"))) return Msg("Invalid mod %s.", {"id"});
	if (!identifier(m.get("version"))) return Msg("Invalid mod %s.", {"version"});
	const std::string id = m.get("id")->string;
	const Json* title = m.get("title");
	if (!title || !title->isString() || title->string.empty() || ModPoints(title->string) > 100) return "Invalid mod title.";
	if (const Json* d = m.get("description"); d && (!d->isString() || ModPoints(d->string) > 3000)) return "Invalid description.";
	const Json* campaigns = m.get("campaigns");
	if (!campaigns || !campaigns->isArray() || campaigns->array.empty()) return "Declare the supported campaigns.";
	for (const Json& c : campaigns->array) {
		if (!c.isString() || (c.string != "cursed_lands" && c.string != "lost_in_astral")) return "Custom campaigns are not supported by API 1.";
	}
	if (const Json* modes = m.get("modes")) {
		if (!modes->isArray() || modes->array.empty()) return "Invalid game modes.";
		for (const Json& mode : modes->array) {
			if (!mode.isString() || !ModContains(ModAllModes, mode.string)) return "Unknown game mode.";
		}
	}
	for (const char* key : {"requires", "after", "conflicts"}) {
		if (const Json* list = m.get(key)) {
			if (!list->isArray() || list->array.size() > 64) return Msg("Invalid %s.", {key});
			for (const Json& other : list->array) {
				if (!other.isString() || !identifier(other.string) || other.string == id) return "Invalid dependency or conflict.";
			}
		}
	}
	const Json* options = m.get("options");
	if (options && (!options->isArray() || options->array.size() > 64)) return "Too many options.";
	std::set<std::string> ids;
	if (options) {
		for (const Json& o : options->array) {
			if (!o.isObject() || !identifier(o.get("id"))) return "Invalid option ID.";
			const std::string oid = o.get("id")->string;
			if (!ids.insert(oid).second) return Msg("Duplicate option ID: %s", {oid});
			const Json* label = o.get("label");
			if (!label || !label->isString() || label->string.empty() || ModPoints(label->string) > 120) return "Invalid option label.";
			if (const Json* help = o.get("help"); help && (!help->isString() || ModPoints(help->string) > 2000)) return "Invalid option help.";
			const Json* bindingValue = o.get("binding");
			const std::string binding = bindingValue && bindingValue->isString() ? bindingValue->string : std::string();
			// A formula's own option has no binding: its value goes to the script (ModFormula.transform).
			static const ModCapability ScriptOption{-1000000.0, 1000000.0, 0.0};
			const auto capability = ModCapabilities.find(binding);
			const bool bScriptOption = binding.empty() && m.has("script");
			if (capability == ModCapabilities.end() && !bScriptOption) return Msg("Unsupported capability: %s", {binding});
			const ModCapability& range = bScriptOption ? ScriptOption : capability->second;
			const Json* type = o.get("type");
			if (!type || !type->isString() || (type->string != "integer" && type->string != "number")) return "Mod options require a numeric value.";
			const Json* lo = o.get("min");
			const Json* hi = o.get("max");
			const Json* stepValue = o.get("step");
			if (!lo || !hi || !lo->isNumber() || !hi->isNumber() || (stepValue && !stepValue->isNumber())) return "Invalid numeric bounds.";
			const double step = stepValue ? stepValue->number : 1.0;
			if (lo->number < range.min || hi->number > range.max || hi->number < lo->number || step < 0.001) return "Unsupported capability range.";
			OptionDef def;
			def.type = type->string;
			def.min = lo->number;
			def.max = hi->number;
			def.step = step;
			const Json* dflt = o.get("default");
			if (!dflt || !dflt->isNumber()) return Msg("%s: %s", {oid, "Expected a finite number."});
			if (Msg error = valueError(def, dflt->number)) return Msg("%s: %s", {oid, error.key});
		}
	}
	const Json* overrides = m.get("overrides");
	if (overrides && (!overrides->isArray() || overrides->array.size() > 4096)) return "Invalid archive overrides.";
	const double apiNumber = api->number;
	// PAR-76d3444: each archive entry and each database field once. resolve puts a package's writes in one map, so
	// a repeated one was refused as a conflict of the mod with itself whenever a profile enabled it.
	std::set<std::string> writes;
	if (overrides) {
		for (const Json& a : overrides->array) {
			const Json* file = a.get("file");
			const Json* entry = a.get("entry");
			if (!a.isObject() || !file || !entry || !file->isString() || !entry->isString() || !archives::safePath(file->string) || !archives::safePath(entry->string)) return "Invalid override path.";
			const Json* archive = a.get("archive");
			const std::string name = archive && archive->isString() ? archive->string : std::string();
			if (name == "spells" && (apiNumber != 3 || !ModEndsWith(ModLower(entry->string), ".lua")
				|| entry->string.size() <= 4 || entry->string.find_first_of("/\\") != std::string::npos))
				return "Invalid override path.";
			if (name == "effects") {
				const std::string fileName = ModLower(entry->string);
				if (apiNumber != 3 || fileName.size() > 256 || fileName.find_first_of("/\\") != std::string::npos
					|| !((fileName.size() > 4 && ModEndsWith(fileName, ".lua"))
						|| (fileName.size() > 12 && ModEndsWith(fileName, ".effect.json")))) return "Invalid override path.";
			}
			if (name != "spells" && name != "effects" && !ModContains(ModResourceArchives, name) && name != "figures.res" && !textArchive(name) && name != "database.res" && name != "databaselmp.res" && name != "sfx.res" && name != "speech.res" && name != "outro.res" && name != "gfx.res" && name != "aiinfo.res" && name != "movies" && !looseFolder(name)) return "Mods can replace and add files in textures.res, redress.res, menus.res, figures.res, texts.res, textslmp.res, database.res, databaselmp.res, sfx.res, speech.res, outro.res, gfx.res, aiinfo.res, movies, maps, config, camera, stream and res.";
			// GH-308: the maps folder takes MOB, MPR and MQ files, the config folder the lighting files.
			if (name == "maps" && apiNumber == 3 && ModEndsWith(ModLower(entry->string), ".lua")
				&& entry->string.size() > 4 && entry->string.find_first_of("/\\") == std::string::npos) {
				// Checked as a required Lua source below. Never expose a script as loose game data.
			} else if (name == "maps" && !looseEntry(name, entry->string)) return "Map overrides must be MOB, MPR or MQ files in the maps folder.";
			if (name == "config" && !looseEntry(name, entry->string)) return "Config overrides must be the lighting files (lights*.ini), ai.reg, movie.ini or keyboard.ini.";
			if (name == "camera" && !looseEntry(name, entry->string)) return "Camera overrides must be CAM files.";
			if (name == "stream" && !looseEntry(name, entry->string)) return "Music overrides must be MP3 files.";
			if (name == "res" && !looseEntry(name, entry->string)) return "Overrides in the res folder must be music.reg or streamsn.reg.";
			// GH-308: outro.res, the credits: its script (credits.scr, the speed and the text file it names) and the text.
			if (name == "outro.res" && !ModEndsWith(ModLower(entry->string), ".scr") && !ModEndsWith(ModLower(entry->string), ".rtf")) return "Credits overrides must be SCR or RTF files.";
			// GH-308: aiinfo.res, the ground types (tiledesc.reg: each type's step sound and path cost); the port reads
			// nothing else of it. A package that replaces it is a gameplay package (the path costs change the walks).
			if (name == "aiinfo.res" && ModLower(entry->string) != "tiledesc.reg") return "Ground type overrides must be tiledesc.reg in aiinfo.res.";
			// GH-308: gfx.res holds the lightning bolts' noise tables (lightning.dat) only.
			if (name == "gfx.res" && ModLower(entry->string) != "lightning.dat") return "Lightning overrides must be lightning.dat in gfx.res.";
			// GH-308: database.res takes the game's database files; the database is built again from them at the mount.
			// databaselmp.res, the original's multiplayer database, takes the same files (read when a network game
			// on the original's multiplayer maps starts).
			if ((name == "database.res" || name == "databaselmp.res") && !databaseEntry(entry->string)) return "Database overrides must be the game's database files (UDB, IDB, PDB, SDB, QDB, LDB, DB or ADB).";
			if (textArchive(name) && (ModLower(entry->string) == "map.txt" || ModLower(entry->string) == "map-lmp.txt")
				&& !ModMapList(name, entry)) return "Invalid override path.";
			// GH-308: a model file of figures.res, replaced or new.
			if (name == "figures.res" && !figureEntry(entry->string)) return "Figure overrides must be MOD, FIG, BON or ANM files.";
			// GH-308: menus.res also holds the main menu's layout (menus.reg: its boards' rectangles) and the signposts'
			// models (unmoco1, unmoco2), read when the menu is built.
			if (name == "menus.res" && !ModEndsWith(entry->string, ".mmp") && ModLower(entry->string) != "menus.reg" && !figureEntry(entry->string))
				return "Menu overrides must be MMP files, menus.reg or model files (MOD, FIG, BON, ANM).";
			if (ModContains(ModResourceArchives, name) && name != "menus.res" && !ModEndsWith(entry->string, ".mmp")) return "Texture overrides must be MMP files.";
			// CL-205: a texture may be marked as authored upside down (or the whole package, as its default).
			if (const Json* flip = a.get("flip_vertical"); flip && (!flip->isBool() || !ModContains(ModResourceArchives, name))) return "Invalid archive overrides.";
			// GitHub #141: the Movies folder's films (intro, loading, cinematics), by their file name.
			if (name == "movies" && !ModEndsWith(ModLower(entry->string), ".bik")) return "Movie overrides must be BIK files.";
			if (apiNumber == 2 && !resourceEntry(name, entry->string)) return "Package API 2 currently supports texture packs only.";
			const std::string target = name + "/" + ModLower(entry->string);
			if (!writes.insert("asset:" + target).second) return Msg("Duplicate archive override: %s", {target});
		}
	}
	if (const Json* flip = m.get("flip_vertical"); flip && !flip->isBool()) return "Invalid archive overrides.";
	const Json* attachments = m.get("attachments");
	if (attachments && (!attachments->isArray() || attachments->array.size() > 64)) return "Invalid mod documentation.";
	if (apiNumber == 1 && attachments && !attachments->array.empty()) return "Mod documentation needs package API 2.";
	if (attachments) {
		for (const Json& path : attachments->array) {
			if (!path.isString() || !archives::safePath(path.string)) return "Invalid mod documentation path.";
			const std::string lower = ModLower(path.string);
			if (!ModEndsWith(lower, ".txt") && !ModEndsWith(lower, ".md") && !ModEndsWith(lower, ".rst")) return "Invalid mod documentation path.";
		}
	}
	const Json* patches = m.get("patches");
	if (patches && (!patches->isArray() || patches->array.size() > 1024)) return "Invalid database patches.";
	if (patches) {
		for (const Json& p : patches->array) {
			const Json* table = p.get("table");
			if (!p.isObject() || !table || !table->isString() || !ModPatchFields.count(table->string)) return "Unsupported database table.";
			const Json* record = p.get("record");
			if (!record || !record->isString() || record->string.empty() || ModPoints(record->string) > 160) return "Invalid database record.";
			const Json* field = p.get("field");
			if (!field || !field->isString() || !ModContains(ModPatchFields.at(table->string), field->string)) return "Unsupported database field.";
			const Json* value = p.get("value");
			if (!value || !value->isNumber() || value->number < 0 || value->number > 1000000) return "Invalid database value.";
			if (const Json* database = p.get("database"); database && (!database->isString() || (database->string != "campaign" && database->string != "multiplayer"))) return "Invalid database target.";
			const Json* database = p.get("database");
			const std::string target = (database ? database->string : std::string("campaign")) + "/" + table->string + "/" + ModLower(record->string) + "/" + field->string;
			if (!writes.insert("db:" + target).second) return Msg("Duplicate database patch: %s", {target});
		}
	}
	if (apiNumber == 2 && gameplay(m)) return "Package API 2 currently supports texture packs only.";
	if (apiNumber == 3 || m.has("translations")) {
		const Msg need = "Package API 3 requires English, Russian and German text.";
		const Json* translations = m.get("translations");
		if (!translations || !translations->isObject()) return need;
		for (const char* lang : {"ru", "de"}) {
			const Json* tr = translations->get(lang);
			if (!tr || !tr->isObject()) return need;
			if (!ModValidText(m.get("title"), 100) || !ModValidText(tr->get("title"), 100) ||
				!ModValidText(m.get("description"), 3000) || !ModValidText(tr->get("description"), 3000)) return need;
			const Json* trOptions = tr->get("options");
			if (trOptions && !trOptions->isObject()) return "Invalid translated mod options.";
			if (options) {
				for (const Json& o : options->array) {
					const Json* translated = trOptions ? trOptions->get(o.get("id")->string) : nullptr;
					if (!translated || !translated->isObject()) return "Invalid translated mod options.";
					if (!ModValidText(o.get("label"), 120) || !ModValidText(translated->get("label"), 120) ||
						!ModValidText(o.get("help"), 2000) || !ModValidText(translated->get("help"), 2000)) return "Invalid translated mod options.";
				}
			}
		}
	}
	return {};
}

std::string text(const Json& m, const std::string& key, const std::string& language) {
	if (const Json* translations = m.get("translations")) {
		if (const Json* tr = translations->get(language)) {
			if (const Json* value = tr->get(key); value && value->isString()) return value->string;
		}
	}
	const Json* own = m.get(key);
	return own && own->isString() ? own->string : std::string();
}

std::vector<std::string> assetFiles(const Json& m) {
	std::vector<std::string> out;
	if (const Json* attachments = ModArrayOr(m, "attachments")) {
		for (const Json& path : attachments->array) out.push_back(path.string);
	}
	if (const Json* overrides = ModArrayOr(m, "overrides")) {
		for (const Json& a : overrides->array) {
			const std::string& file = a.get("file")->string;
			if (!ModContains(out, file)) out.push_back(file);
		}
	}
	if (const Json* script = m.get("script"); script && script->isObject()) {
		if (const Json* modules = script->get("modules"); modules && modules->isObject()) {
			for (const auto& [name, path] : modules->object) {
				if (path.isString() && !ModContains(out, path.string)) out.push_back(path.string);
			}
		}
	}
	return out;
}

namespace {
bool scriptText(const std::string& source) {
	return !source.empty() && source.front() != '\x1b' && source.find('\0') == std::string::npos
		&& modlua::validUtf8(source);
}

// Mandatory script and data effect sources share the per-file and package limits.
// Missing sources must never be treated as optional texture replacements.
std::vector<std::string> FormulaFiles(const Json& m) {
	std::vector<std::string> out;
	if (const Json* overrides = ModArrayOr(m, "overrides")) {
		for (const Json& a : overrides->array) {
			if (a.get("archive")->string == "effects" ||
				((a.get("archive")->string == "maps" || a.get("archive")->string == "spells")
				&& ModEndsWith(ModLower(a.get("entry")->string), ".lua")))
				out.push_back(a.get("file")->string);
		}
	}
	if (const Json* script = m.get("script"); script && script->isObject()) {
		if (const Json* modules = script->get("modules"); modules && modules->isObject()) {
			for (const auto& [name, path] : modules->object) out.push_back(path.string);
		}
	}
	return out;
}
}  // namespace

std::string digest(const Json& value) {
	return codec::sha256Hex(modjson::canonical(value));
}

uint64_t packageLimit(int api) {
	return api == 2 ? MaxExtendedPackage : MaxPackage;
}

std::string Package::title() const {
	const Json* t = manifest.get("title");
	return t && t->isString() ? t->string : id;
}

// ----------------------------------------------------------------- Packages ---
Inspection inspectPackage(const fs::path& base, const Json& manifest, const std::atomic<bool>* cancel) {
	Inspection result;
	if (Msg error = manifestError(manifest)) {
		result.error = error;
		return result;
	}
	std::string text;
	if (!ModReadFile(base / "mod.json", MaxManifest, text)) {
		result.error = "Missing or oversized mod.json.";
		return result;
	}
	Json onDisk;
	if (!modjson::parse(text, onDisk) || modjson::canonical(onDisk) != modjson::canonical(manifest)) {
		result.error = "The staged manifest does not match the package.";
		return result;
	}
	uint64_t total = text.size();
	const int api = int(manifest.get("api")->number);
	Json hashes = Json::makeObject();
	std::error_code ec;
	uint64_t scriptBytes = 0;
	// Files only an override names may be absent: that override is skipped (CL-208).
	std::set<std::string> required;
	if (const Json* attachments = ModArrayOr(manifest, "attachments")) {
		for (const Json& path : attachments->array) required.insert(path.string);
	}
	const auto sources = FormulaFiles(manifest);
	required.insert(sources.begin(), sources.end());
	for (const std::string& name : assetFiles(manifest)) {
		if (ModCancelled(cancel)) {
			result.error = "Download cancelled.";
			return result;
		}
		const fs::path path = base / archives::fromUtf8(name);
		if (!required.count(name) && !fs::exists(path, ec)) {
			result.package.missing.push_back(name);
			continue;
		}
		const auto size = fs::file_size(path, ec);
		if (ec || !fs::is_regular_file(path, ec) || size > MaxPackage) {
			result.error = Msg("Missing or oversized asset: %s", {name});
			return result;
		}
		if (ModContains(sources, name)) {
			scriptBytes += size;
			if (size > FormulaModuleBytes || scriptBytes > FormulaBundleBytes) {
				result.error = "Formula sources exceed their size limit.";
				return result;
			}
		}
		total += size;
		if (total > packageLimit(api)) {
			result.error = "Installed mod exceeds its package limit.";
			return result;
		}
		const std::string hash = ModAssetHash(path, size, cancel);
		if (hash.empty()) {
			result.error = ModCancelled(cancel) ? Msg("Download cancelled.") : Msg("Missing or oversized asset: %s", {name});
			return result;
		}
		hashes.object[name] = Json::makeString(hash);
		result.package.assetHashes[name] = hash;
	}
	Json whole = Json::makeObject();
	whole.object["manifest"] = manifest;
	whole.object["files"] = std::move(hashes);
	result.package.manifest = manifest;
	result.package.id = manifest.get("id")->string;
	result.package.version = manifest.get("version")->string;
	result.package.key = result.package.id + "@" + result.package.version;
	result.package.digest = digest(whole);
	result.package.root = base;
	return result;
}

Msg packInstalled(const fs::path& folder, Bytes& out) {
	out.clear();
	std::error_code ec;
	if (!fs::is_directory(folder, ec)) return "The package is not installed.";
	std::string text;
	Json manifest;
	if (!ModReadFile(folder / "mod.json", MaxManifest, text) || !modjson::parse(text, manifest) || manifestError(manifest))
		return "The package cannot be sent.";
	std::vector<std::pair<std::string, Bytes>> files;
	files.emplace_back("mod.json", Bytes(text.begin(), text.end()));
	uint64_t total = text.size();
	// PAR-d00fb05: mod.json and the declared files the folder holds, what stagePackage reads back. A readme or a
	// .git there is not sent (the guest refused it as undeclared), nor an override's absent file (CL-208).
	for (const std::string& name : assetFiles(manifest)) {
		const fs::path path = folder / archives::fromUtf8(name);
		if (!fs::exists(path, ec)) continue;
		if (fs::is_symlink(path, ec) || !fs::is_regular_file(path, ec)) return "The package cannot be sent.";
		total += uint64_t(fs::file_size(path, ec));
		if (ec || files.size() >= 4096 || total > MaxPackage) return "The package is too large to send.";
		Bytes data;
		std::ifstream file(path, std::ios::binary);
		data.assign(std::istreambuf_iterator<char>(file), {});
		if (!file.good() && !file.eof()) return "The package cannot be sent.";
		files.emplace_back(name, std::move(data));
	}
	std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
	out = archives::zipStore(files);
	return {};
}

Staged stagePackage(const fs::path& zip, const fs::path& staging, const fs::path& installed, const std::atomic<bool>* cancel,
	bool tolerateMissingOverrides) {
	Staged result;
	const archives::ZipIndex index = archives::zipInspect(zip, MaxExtendedPackage, MaxPackage);
	if (!index.error.empty()) {
		result.error = index.error;
		return result;
	}
	if (index.files.size() > 4096) {
		result.error = "Missing mod.json or too many package files.";
		return result;
	}
	archives::FileSource source(zip);
	if (!source.ok()) {
		result.error = "Choose a ZIP or .eimod package containing mod.json.";
		return result;
	}
	Bytes bytes;
	if (!archives::zipRead(source, index.files.at("mod.json"), bytes).empty()) {
		result.error = "Damaged manifest.";
		return result;
	}
	Json m;
	if (!modjson::parse(std::string(bytes.begin(), bytes.end()), m)) {
		result.error = "The manifest must be an object.";
		return result;
	}
	if (Msg error = manifestError(m)) {
		result.error = error;
		return result;
	}
	const uint64_t limit = packageLimit(int(m.get("api")->number));
	if (index.total > limit || index.length > limit) {
		result.error = "Package exceeds the limit for its API version.";
		return result;
	}
	std::set<std::string> allowed = {"mod.json"};
	for (const std::string& name : assetFiles(m)) allowed.insert(name);
	std::set<std::string> emptyAllowed;
	if (const Json* attachments = m.get("attachments")) {
		for (const Json& path : attachments->array) emptyAllowed.insert(path.string);
	}
	for (const auto& [name, member] : index.files) {
		if (!allowed.count(name)) {
			result.error = Msg("Undeclared file: %s", {name});
			return result;
		}
	}
	// A host's package sent to a guest (PAR-d00fb05) may lack a file only an override names, as its installed
	// folder may (inspectPackage skips that override, CL-208); the host's digest is checked after.
	std::set<std::string> required = {"mod.json"};
	required.insert(emptyAllowed.begin(), emptyAllowed.end());
	const auto sources = FormulaFiles(m);
	required.insert(sources.begin(), sources.end());
	for (auto it = allowed.begin(); it != allowed.end();) {
		if (index.files.count(*it)) {
			++it;
			continue;
		}
		if (tolerateMissingOverrides && !required.count(*it)) {
			it = allowed.erase(it);
			continue;
		}
		result.error = Msg("Missing asset: %s", {*it});
		return result;
	}
	uint64_t scriptBytes = 0;
	for (const std::string& name : sources) {
		scriptBytes += index.files.at(name).unpacked;
		if (index.files.at(name).unpacked > FormulaModuleBytes || scriptBytes > FormulaBundleBytes) {
			result.error = "Formula sources exceed their size limit.";
			return result;
		}
	}
	std::error_code ec;
	const std::string key = m.get("id")->string + "@" + m.get("version")->string;
	if (fs::exists(installed / archives::fromUtf8(key), ec)) {
		result.error = "This version is already installed. Use a new version to preserve existing saves.";
		return result;
	}
	// One member at a time: an HD pack's total must not become the importer's heap size.
	for (const std::string& name : allowed) {
		if (ModCancelled(cancel)) {
			removeTree(staging);
			result.error = "Download cancelled.";
			return result;
		}
		Bytes data;
		const std::string problem = archives::zipRead(source, index.files.at(name), data);
		if (!problem.empty() || (data.empty() && !emptyAllowed.count(name))) {
			removeTree(staging);
			result.error = Msg("Damaged or empty package member: %s", {name});
			return result;
		}
		if (ModContains(sources, name) && !scriptText(std::string(data.begin(), data.end()))) {
			removeTree(staging);
			result.error = "Formula modules must contain UTF-8 Lua source.";
			return result;
		}
		if (!archives::writeFile(staging / archives::fromUtf8(name), data.data(), data.size())) {
			removeTree(staging);
			result.error = "Could not write mod settings.";
			return result;
		}
	}
	result.manifest = std::move(m);
	return result;
}

uint64_t assetHashReads() {
	return ModHashReads.load();
}

void removeTree(const fs::path& path) {
	std::error_code ec;
	fs::remove_all(path, ec);
}

void Store::rescan() {
	catalog_.clear();
	errors_.clear();
	std::error_code ec;
	if (!fs::is_directory(root_, ec)) return;
	for (const auto& item : fs::directory_iterator(root_, ec)) {
		if (!item.is_directory(ec)) continue;
		const std::string folder = archives::toUtf8(item.path().filename());
		if (folder.empty() || folder.front() == '.') continue;
		std::string text;
		if (!ModReadFile(item.path() / "mod.json", MaxManifest, text)) continue;
		Json m;
		const bool parsed = modjson::parse(text, m);
		Msg error = parsed ? manifestError(m) : Msg("The manifest must be an object.");
		if (error) {
			errors_.push_back(Msg("%s: %s", {folder, error.english()}));
			continue;
		}
		const std::string key = m.get("id")->string + "@" + m.get("version")->string;
		if (folder != key || catalog_.count(key)) {
			errors_.push_back(Msg("Invalid installed package folder: %s", {folder}));
			continue;
		}
		Inspection inspection = inspectPackage(item.path(), m);
		if (inspection.error) {
			errors_.push_back(Msg("%s: %s", {key, inspection.error.english()}));
			continue;
		}
		catalog_[key] = std::move(inspection.package);
	}
}

Msg Store::publish(const fs::path& staging, const Json& manifest, const Inspection* inspected) {
	if (Msg error = manifestError(manifest)) return error;
	const std::string key = manifest.get("id")->string + "@" + manifest.get("version")->string;
	const fs::path destination = root_ / archives::fromUtf8(key);
	std::error_code ec;
	if (fs::exists(destination, ec)) return "This version is already installed. Use a new version to preserve existing saves.";
	Inspection own;
	if (!inspected) {
		own = inspectPackage(staging, manifest);
		inspected = &own;
	}
	if (inspected->error) return inspected->error;
	if (inspected->package.root != staging || inspected->package.key != key) return "The staged manifest does not match the package.";
	fs::create_directories(root_, ec);
	fs::rename(staging, destination, ec);
	if (ec) return "Could not install the package.";
	Package entry = inspected->package;
	entry.root = destination;
	catalog_[key] = std::move(entry);
	return {};
}

Msg Store::importPackage(const fs::path& zip, const std::string& nonce, const std::atomic<bool>* cancel) {
	const fs::path staging = root_ / (".import-" + nonce);
	Staged staged = stagePackage(zip, staging, root_, cancel);
	Msg error = staged.error;
	if (!error) error = publish(staging, staged.manifest);
	if (error) removeTree(staging);
	return error;
}

Msg Store::remove(const std::string& key) {
	const auto it = catalog_.find(key);
	if (it == catalog_.end()) return Msg("Missing package: %s", {key});
	std::error_code ec;
	// The folder is the package's own key directly under this store.
	if (it->second.root.parent_path() != root_ || archives::toUtf8(it->second.root.filename()) != key) return "Could not remove the package.";
	fs::remove_all(it->second.root, ec);
	if (ec) return "Could not remove the package.";
	catalog_.erase(it);
	return {};
}

// ----------------------------------------------------------------- Settings ---
std::string encodeSettings(const Settings& settings) {
	Json root = Json::makeObject();
	root.object["version"] = Json::makeNumber(1);
	Json profiles = Json::makeObject();
	for (const auto& [id, mods] : settings.profiles) {
		Json p = Json::makeObject();
		Json packages = Json::makeArray();
		for (const auto& key : mods.packages) packages.array.push_back(Json::makeString(key));
		p.object["packages"] = std::move(packages);
		Json values = Json::makeObject();
		for (const auto& [name, value] : mods.values) values.object[name] = Json::makeNumber(value);
		p.object["values"] = std::move(values);
		profiles.object[id] = std::move(p);
	}
	root.object["profiles"] = std::move(profiles);
	return modjson::canonical(root);
}

bool decodeSettings(const std::string& text, Settings& out) {
	Json root;
	if (text.size() > MaxManifest || !modjson::parse(text, root) || !root.isObject()) return false;
	const Json* version = root.get("version");
	const Json* profiles = root.get("profiles");
	if (!version || !version->isNumber() || version->number != 1 || !profiles || !profiles->isObject()) return false;
	Settings next;
	for (const auto& [id, p] : profiles->object) {
		const Json* packages = p.get("packages");
		const Json* values = p.get("values");
		if (!identifier(id) || !p.isObject() || !packages || !packages->isArray() || !values || !values->isObject()) return false;
		ProfileMods mods;
		for (const Json& key : packages->array) {
			if (!key.isString()) return false;
			mods.packages.push_back(key.string);
		}
		for (const auto& [name, value] : values->object) {
			if (!value.isNumber()) return false;
			mods.values[name] = value.number;
		}
		next.profiles[id] = std::move(mods);
	}
	out = std::move(next);
	return true;
}

SettingsFile::SettingsFile(fs::path path) : path_(std::move(path)) {
	std::error_code ec;
	if (!fs::exists(path_, ec)) return;
	std::string text;
	if (!ModReadFile(path_, MaxManifest, text) || !decodeSettings(text, data_)) bad_ = true;
}

Msg SettingsFile::commit(Settings next, uint64_t stamp) {
	const std::string bytes = encodeSettings(next);
	if (bytes.size() > MaxManifest) return "The mod profile file is too large.";
	std::error_code ec;
	if (bad_) {
		auto recovery = path_;
		recovery += ".recovery-" + std::to_string(stamp);
		fs::copy_file(path_, recovery, ec);
		if (ec) return "Could not preserve the unreadable profile file.";
		bad_ = false;
	}
	if (!archives::writeFile(path_, reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size())) return "Could not write mod settings.";
	data_ = std::move(next);
	return {};
}

const ProfileMods& SettingsFile::none() {
	static const ProfileMods empty;
	return empty;
}

const ProfileMods& SettingsFile::of(const std::string& profile) const {
	const auto it = data_.profiles.find(profile);
	return it == data_.profiles.end() ? none() : it->second;
}

// ------------------------------------------------------------ Resolve, mount ---
Resolved resolve(const Catalog& catalog, const std::vector<std::string>& packages, const std::string& campaign) {
	Resolved result;
	const auto fail = [&result](Msg error) { result.error = std::move(error); result.order.clear(); return result; };
	std::map<std::string, std::string> nodes;
	size_t formulas = 0;
	for (const std::string& key : packages) {
		const auto it = catalog.find(key);
		if (it == catalog.end()) return fail(Msg("Missing package: %s", {key}));
		const Package& p = it->second;
		if (p.manifest.has("script") && ++formulas > FormulaPackages) return fail("A profile can enable at most eight formula mods.");
		if (nodes.count(p.id)) return fail(Msg("Choose one version of %s", {p.id}));
		bool supported = false;
		if (const Json* campaigns = p.manifest.get("campaigns")) {
			for (const Json& c : campaigns->array) supported = supported || c.string == campaign;
		}
		if (!supported) return fail(Msg("%s does not support this campaign.", {p.title()}));
		nodes[p.id] = key;
	}
	for (const std::string& key : packages) {
		const Package& p = catalog.at(key);
		if (const Json* needs = p.manifest.get("requires")) {
			for (const Json& id : needs->array) {
				if (!nodes.count(id.string)) return fail(Msg("%s requires %s", {p.title(), id.string}));
			}
		}
		if (const Json* conflicts = p.manifest.get("conflicts")) {
			for (const Json& id : conflicts->array) {
				if (nodes.count(id.string)) return fail(Msg("%s conflicts with %s", {p.title(), id.string}));
			}
		}
	}
	std::vector<std::string> ready = packages;
	while (!ready.empty()) {
		bool advanced = false;
		for (const std::string& key : std::vector<std::string>(ready)) {
			bool waits = false;
			const Package& p = catalog.at(key);
			for (const char* relation : {"requires", "after"}) {
				if (const Json* list = p.manifest.get(relation)) {
					for (const Json& id : list->array) {
						const auto node = nodes.find(id.string);
						if (node != nodes.end() && !ModContains(result.order, node->second)) waits = true;
					}
				}
			}
			if (!waits) {
				result.order.push_back(key);
				ready.erase(std::find(ready.begin(), ready.end(), key));
				advanced = true;
			}
		}
		if (!advanced) return fail("The mod dependency order contains a cycle.");
	}
	std::map<std::string, std::string> targets;
	for (const std::string& key : result.order) {
		const Package& p = catalog.at(key);
		std::vector<std::string> writes;
		if (const Json* overrides = p.manifest.get("overrides")) {
			for (const Json& a : overrides->array) {
				if (!ModContains(p.missing, a.get("file")->string))
					writes.push_back("asset:" + a.get("archive")->string + "/" + ModLower(a.get("entry")->string));
			}
		}
		if (const Json* patches = p.manifest.get("patches")) {
			for (const Json& patch : patches->array) {
				const Json* database = patch.get("database");
				writes.push_back("db:" + (database ? database->string : std::string("campaign")) + "/" + patch.get("table")->string + "/" + ModLower(patch.get("record")->string) + "/" + patch.get("field")->string);
			}
		}
		if (const Json* options = p.manifest.get("options")) {
			// A formula's own option has no binding: it only reaches that package's script.
			for (const Json& o : options->array) {
				if (const Json* binding = o.get("binding"); binding && binding->isString() && !binding->string.empty()) writes.push_back("binding:" + binding->string);
			}
		}
		for (const std::string& target : writes) {
			const auto it = targets.find(target);
			if (it != targets.end()) return fail(Msg("Conflict on %s between %s and %s", {target, it->second, p.title()}));
			targets[target] = p.title();
		}
	}
	return result;
}

std::vector<OptionDef> optionDefinitions(const Catalog& catalog, const std::vector<std::string>& order, const std::string& language) {
	std::vector<OptionDef> out;
	for (const std::string& key : order) {
		const auto it = catalog.find(key);
		if (it == catalog.end()) continue;
		const Json& m = it->second.manifest;
		const Json* options = m.get("options");
		if (!options) continue;
		for (const Json& o : options->array) {
			OptionDef def;
			def.modId = it->second.id;
			def.id = o.get("id")->string;
			def.key = def.modId + ":" + def.id;
			def.title = text(m, "title", language);
			const Json* translated = nullptr;
			if (const Json* translations = m.get("translations")) {
				if (const Json* tr = translations->get(language)) {
					if (const Json* trOptions = tr->get("options")) translated = trOptions->get(def.id);
				}
			}
			const auto field = [&](const char* name) {
				if (translated) {
					if (const Json* value = translated->get(name); value && value->isString()) return value->string;
				}
				const Json* value = o.get(name);
				return value && value->isString() ? value->string : std::string();
			};
			def.label = field("label");
			def.help = field("help");
			def.type = o.get("type")->string;
			// Never from a translation: only the option itself binds a capability.
			if (const Json* binding = o.get("binding"); binding && binding->isString()) def.binding = binding->string;
			def.min = o.get("min")->number;
			def.max = o.get("max")->number;
			const Json* step = o.get("step");
			def.step = step ? step->number : 1.0;
			def.def = o.get("default")->number;
			out.push_back(std::move(def));
		}
	}
	return out;
}

Msg valueError(const OptionDef& d, double value) {
	if (!std::isfinite(value)) return "Expected a finite number.";
	if (d.type == "integer" && value != std::floor(value)) return "Expected a whole number.";
	if (value < d.min || value > d.max) return "Value is outside the allowed range.";
	const double ticks = (value - d.min) / d.step;
	if (std::fabs(ticks - std::round(ticks)) > 0.00001) return "Value does not match the allowed step.";
	return {};
}

Msg valuesError(const std::vector<OptionDef>& definitions, const std::map<std::string, double>& values) {
	for (const auto& [key, value] : values) {
		const auto it = std::find_if(definitions.begin(), definitions.end(), [&key = key](const OptionDef& d) { return d.key == key; });
		if (it == definitions.end()) return Msg("Unknown mod option: %s", {key});
		if (Msg error = valueError(*it, value)) return Msg("%s: %s", {key, error.key});
	}
	return {};
}

double capabilityDefault(const std::string& binding) {
	const auto it = ModCapabilities.find(binding);
	return it == ModCapabilities.end() ? 0.0 : it->second.def;
}

bool patchFieldWhole(const std::string& table, const std::string& field) {
	return (table == "perks" && field == "cost") || (table == "spell_prototypes" && field == "duration");
}

namespace {
const char* CastingBase(const std::string& name) {
#include "particle_casting.inl"
	return nullptr;
}

using EffectTrees = std::map<std::string, effectdata::RawNode>;

// Resolve after all required packages are mounted. A parent or a hook can
// come from a dependency. Existing duplicate asset conflict rules still apply.
Msg CompileEffects(const EffectTrees& trees, Mounted& out) {
	std::set<int32_t> ids;
	std::vector<std::string> errors;
	const auto layer = [&](std::string_view key, effectdata::RawNode* dest) {
		const auto name = ModLower(std::string(key));
		const auto found = trees.find(name);
		const char* stock = CastingBase(name);
		if (!stock && found == trees.end()) return false;
		if (stock && (found == trees.end() || !found->second["replace"].flag)) {
			if (!effectdata::Decode(stock, name, *dest, errors)) return false;
			if (found != trees.end()) effectdata::MergeOver(*dest, found->second);
		} else *dest = found->second;
		return true;
	};
	for (const auto& entry : trees) {
		const auto& name = entry.first;
		effectdata::RawNode tree;
		if (!layer(name, &tree) || !effectdata::ResolveLike(tree, name, layer, &errors))
			return Msg("Damaged or empty package member: %s", {name + ".effect.json"});
		auto record = effectdata::Read(tree, name, &errors);
		if (!record || !ids.insert(record->id).second)
			return Msg("Damaged or empty package member: %s", {name + ".effect.json"});
		if (!record->script.empty() && !out.effectScripts.count(ModLower(record->script)))
			return Msg("Missing asset: %s", {record->script});
		out.effects[name] = std::move(record);
	}
	return {};
}
} // namespace

bool hasModFile(const Mounted& mounted, const std::string& path) {
	// Keep the same bounded relative names as package entries. Never resolve a
	// physical path, including the paths stored as values in overrides.
	if (path.size() > 4 * 240 || mounted.error) return false;
	std::string name = ModLower(path);
	std::replace(name.begin(), name.end(), '\\', '/');
	if (!archives::safePath(name)) return false;
	const size_t slash = name.find('/');
	if (slash == std::string::npos) return false;
	std::string folder = name.substr(0, slash);
	std::string entry = name.substr(slash + 1);
	if (folder == "maps" && ModEndsWith(entry, ".lua"))
		return mounted.missions.count(entry.substr(0, entry.size()-4)) != 0;
	if (folder == "res") {
		const size_t nested = entry.find('/');
		if (nested != std::string::npos) {
			folder = entry.substr(0, nested);
			entry.erase(0, nested + 1);
			if (folder == "spells") return mounted.spellScripts.count(entry) != 0;
			if (folder == "effects") {
				// EI-Rebuild's TOML and the converted JSON identify the same record.
				if (ModEndsWith(entry, ".effect.toml") || ModEndsWith(entry, ".effect.json"))
					return mounted.effects.count(entry.substr(0, entry.size()-12)) != 0;
				return mounted.effectScripts.count(entry) != 0;
			}
			folder += ".res";
		}
	} else if (!looseFolder(folder) && folder != "movies") return false;
	const auto found = mounted.overrides.find(folder);
	return found != mounted.overrides.end() && found->second.count(entry) != 0;
}

Mounted mount(const Catalog& catalog, const ProfileMods& profile, const std::string& campaign) {
	Mounted out;
	Resolved checked = resolve(catalog, profile.packages, campaign);
	if (checked.error) {
		out.error = checked.error;
		return out;
	}
	const auto definitions = optionDefinitions(catalog, checked.order, "en");
	if (Msg error = valuesError(definitions, profile.values)) {
		out.error = error;
		return out;
	}
	out.order = checked.order;
	EffectTrees trees;
	uint64_t effectBytes = 0;
	for (const std::string& key : out.order) {
		const Package& p = catalog.at(key);
		if (p.manifest.has("shop_rules")) out.fourMixedShops = true;
		std::map<std::string, std::string> scripts;
		if (const Json* overrides = p.manifest.get("overrides")) {
			const Json* packageFlip = p.manifest.get("flip_vertical");
			for (const Json& a : overrides->array) {
				const std::string& archive = a.get("archive")->string;
				const std::string entry = ModLower(a.get("entry")->string);
				if (ModContains(p.missing, a.get("file")->string)) {
					out.skipped.push_back(p.title() + ": " + a.get("file")->string);  // the original entry stays (CL-208)
					continue;
				}
				if (archive == "effects") {
					std::string source;
					if (!ModReadFile(p.root / archives::fromUtf8(a.get("file")->string), FormulaModuleBytes, source)
						|| !scriptText(source) || trees.size() + out.effectScripts.size() >= 256
						|| (effectBytes += source.size()) > FormulaBundleBytes) {
						out.error = Msg("Damaged or empty package member: %s", {entry});
						return out;
					}
					if (ModEndsWith(entry, ".lua")) out.effectScripts[entry] = std::move(source);
					else {
						std::vector<std::string> errors;
						if (!effectdata::Decode(source, entry, trees[entry.substr(0, entry.size()-12)], errors)) {
							out.error = Msg("Damaged or empty package member: %s", {entry});
							return out;
						}
					}
					continue;
				}
				if ((archive == "maps" || archive == "spells") && ModEndsWith(entry, ".lua")) {
					std::ifstream f(p.root / archives::fromUtf8(a.get("file")->string), std::ios::binary);
					std::string source(FormulaModuleBytes + 1, '\0');
					f.read(source.data(), std::streamsize(source.size()));
					source.resize(size_t(f.gcount()));
					if (!f.eof() || source.size() > FormulaModuleBytes || !scriptText(source)) {
						out.error = "Formula modules must contain UTF-8 Lua source.";
						return out;
					}
					if (archive == "spells") out.spellScripts[entry] = std::move(source);
					else scripts[entry.substr(0, entry.size()-4)] = std::move(source);
					continue;
				}
				if (archive == "maps" && ModEndsWith(entry, ".mob")) out.missions.erase(entry.substr(0, entry.size()-4));
				out.overrides[archive][entry] = archives::toUtf8(p.root / archives::fromUtf8(a.get("file")->string));
				if (ModContains(ModResourceArchives, archive)) {
					const auto hash = p.assetHashes.find(a.get("file")->string);
					if (hash != p.assetHashes.end()) out.artHashes[out.overrides[archive][entry]] = hash->second;
				}
				// A later package's override replaces the file and its orientation together.
				const Json* flip = a.get("flip_vertical") ? a.get("flip_vertical") : packageFlip;
				if (ModContains(ModResourceArchives, archive) && flip && flip->boolean) out.flipped[archive].insert(entry);
				else out.flipped[archive].erase(entry);
			}
		}
		for (auto& [stem, source] : scripts) {
			// A later sidecar cannot attach itself to a MOB supplied by a different mod.
			const auto maps = out.overrides.find("maps");
			const std::string mob = stem + ".mob";
			if (maps != out.overrides.end() && maps->second.count(mob)) {
				const auto& entries = p.manifest.get("overrides")->array;
				if (std::none_of(entries.begin(), entries.end(), [&](const Json& a) {
					return a.get("archive")->string == "maps" && ModLower(a.get("entry")->string) == mob
						&& !ModContains(p.missing, a.get("file")->string);
				})) continue;
			}
			out.missions[stem] = std::move(source);
		}
		if (const Json* patches = p.manifest.get("patches")) {
			for (const Json& q : patches->array) {
				Patch patch;
				const Json* database = q.get("database");
				patch.multiplayer = database && database->string == "multiplayer";
				patch.package = key;
				patch.table = q.get("table")->string;
				patch.record = q.get("record")->string;
				patch.field = q.get("field")->string;
				patch.value = q.get("value")->number;
				out.patches.push_back(std::move(patch));
			}
		}
	}
	// ModFormula.mount: each formula package's declared modules as UTF-8 source.
	for (const std::string& key : out.order) {
		const Package& p = catalog.at(key);
		const Json* script = p.manifest.get("script");
		if (!script) continue;
		modlua::Bundle b;
		b.id = p.id;
		b.entry = script->get("entry")->string;
		for (const Json& hook : script->get("hooks")->array) b.hooks.push_back(hook.string);
		for (const auto& [name, path] : script->get("modules")->object) {
			std::ifstream f(p.root / archives::fromUtf8(path.string), std::ios::binary);
			std::string source((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
			if (!f.good() && !f.eof()) {
				out.error = "The formula package changed. Reinstall the matching version.";
				return out;
			}
			if (!modlua::validUtf8(source)) {
				out.error = "Formula modules must contain UTF-8 Lua source.";
				return out;
			}
			b.sources[name] = std::move(source);
		}
		out.formulas.push_back(std::move(b));
	}
	if (Msg error = CompileEffects(trees, out)) {
		out.error = error;
		return out;
	}
	bindValues(out, catalog, profile.values);  // validated above
	return out;
}

Msg campEditError(bool host, bool originalMultiplayer, bool busy, bool camp) {
	if (!host) return "Only the host can change this rule.";
	if (originalMultiplayer) return "This rule applies to campaign play.";
	if (busy) return "Wait for loading or the scene to finish.";
	if (!camp) return "Change this rule at camp.";
	return {};
}

std::map<std::string, double> runValues(const std::vector<OptionDef>& definitions, const std::map<std::string, double>& base,
	const std::map<std::string, double>& edit) {
	std::map<std::string, double> out;
	for (const OptionDef& d : definitions) {
		const auto changed = edit.find(d.key);
		const auto kept = base.find(d.key);
		out[d.key] = changed != edit.end() ? changed->second : kept != base.end() ? kept->second : d.def;
	}
	return out;
}

Msg bindValues(Mounted& mounted, const Catalog& catalog, const std::map<std::string, double>& values) {
	const auto definitions = optionDefinitions(catalog, mounted.order, "en");
	if (Msg error = valuesError(definitions, values)) return error;
	mounted.capabilities.clear();
	for (const OptionDef& d : definitions) {
		const auto value = values.find(d.key);
		const double bound = value == values.end() ? d.def : value->second;
		if (!d.binding.empty()) {
			mounted.capabilities[d.binding] = bound;
			continue;
		}
		for (modlua::Bundle& b : mounted.formulas)
			if (b.id == d.modId) b.options[d.id] = bound;
	}
	return {};
}

Json snapshot(const Catalog& catalog, const std::vector<std::string>& order, const std::map<std::string, double>& values, const std::string& campaign, const std::string& profile) {
	Json config = Json::makeObject();
	config.object["api"] = Json::makeNumber(Api);
	config.object["campaign"] = Json::makeString(campaign);
	config.object["profile"] = Json::makeString(profile);
	// GH-307: what a gameplay package requires, directly or through another, is needed to play together, cosmetic or
	// not ("needed"; the saves' content signature still reads only the gameplay flag).
	std::map<std::string, const Package*> byId;
	for (const std::string& key : order) byId[catalog.at(key).id] = &catalog.at(key);
	std::set<std::string> needed;
	std::vector<const Package*> todo;
	for (const auto& [id, p] : byId) if (gameplay(p->manifest)) todo.push_back(p);
	while (!todo.empty()) {
		const Package* p = todo.back();
		todo.pop_back();
		if (const Json* needs = p->manifest.get("requires"); needs && needs->isArray()) {
			for (const Json& id : needs->array) {
				const auto found = id.isString() ? byId.find(id.string) : byId.end();
				if (found != byId.end() && needed.insert(found->first).second) todo.push_back(found->second);
			}
		}
	}
	Json packages = Json::makeArray();
	for (const std::string& key : order) {
		const Package& p = catalog.at(key);
		Json row = Json::makeObject();
		row.object["id"] = Json::makeString(p.id);
		row.object["version"] = Json::makeString(p.version);
		row.object["digest"] = Json::makeString(p.digest);
		const bool rules = gameplay(p.manifest);
		row.object["gameplay"] = Json::makeBool(rules);
		if (!rules && needed.count(p.id)) row.object["needed"] = Json::makeBool(true);
		packages.array.push_back(std::move(row));
	}
	config.object["packages"] = std::move(packages);
	Json all = Json::makeObject();
	for (const OptionDef& d : optionDefinitions(catalog, order, "en")) {
		const auto value = values.find(d.key);
		all.object[d.key] = Json::makeNumber(value == values.end() ? d.def : value->second);
	}
	config.object["values"] = std::move(all);
	return config;
}

std::string contentSignature(const Json& config) {
	Json required = Json::makeArray();
	if (const Json* packages = config.get("packages")) {
		for (const Json& p : packages->array) {
			const Json* flag = p.get("gameplay");
			if (!flag || !flag->isBool() || flag->boolean) required.array.push_back(p);
		}
	}
	Json whole = Json::makeObject();
	const Json* campaign = config.get("campaign");
	whole.object["campaign"] = campaign ? *campaign : Json();
	whole.object["packages"] = std::move(required);
	return digest(whole);
}

std::string progressSignature(const Json& config) {
	Json whole = Json::makeObject();
	whole.object["content"] = Json::makeString(contentSignature(config));
	const Json* values = config.get("values");
	whole.object["values"] = values ? *values : Json::makeObject();
	return digest(whole);
}

namespace {
// A cosmetic package a gameplay package needs (snapshot's "needed").
bool neededRow(const Json& p) {
	const Json* needed = p.get("needed");
	return needed && needed->isBool() && needed->boolean;
}

// GH-307: what multiplayer matches: the gameplay packages, the packages they need, and the gameplay packages' own
// options. Any other cosmetic package and every cosmetic option are each seat's own choice (owner, Q-123).
Json gameplayPart(const Json& config) {
	Json out = config;
	std::set<std::string> ids;
	Json packages = Json::makeArray();
	if (const Json* list = config.get("packages"); list && list->isArray()) {
		for (const Json& p : list->array) {
			const Json* flag = p.get("gameplay");
			if (flag && flag->isBool() && !flag->boolean) {
				// Needed by a gameplay package: its version and content must match too (as a required row); its options
				// stay each seat's own.
				if (!neededRow(p)) continue;
				Json row = p;
				row.object.erase("needed");
				row.object["gameplay"] = Json::makeBool(true);
				packages.array.push_back(std::move(row));
				continue;
			}
			if (const Json* id = p.get("id"); id && id->isString()) ids.insert(id->string);
			packages.array.push_back(p);
		}
	}
	out.object["packages"] = std::move(packages);
	Json values = Json::makeObject();
	if (const Json* all = config.get("values"); all && all->isObject()) {
		for (const auto& [key, value] : all->object) {
			if (ids.count(key.substr(0, key.find(':')))) values.object[key] = value;
		}
	}
	out.object["values"] = std::move(values);
	return out;
}
}

// Add transfer availability only to the refusal sent to a joining client.
// The compatibility signature and stored gameplay setup stay unchanged.
std::string joinOffer(const std::string& host, bool share) {
	if (share) return host;
	Json config;
	if (!modjson::parse(host, config) || !config.isObject()) return {};
	config.object["allowModDownload"] = Json::makeBool(false);
	return modjson::canonical(config);
}

JoinPlan planJoin(const std::string& host, const Catalog& installed, const std::vector<CatalogEntry>& entries) {
	JoinPlan plan;
	Json config;
	const Json* packages = nullptr;
	if (host.empty() || host.size() > MaxManifest || !modjson::parse(host, config) || !(packages = config.get("packages")) || !packages->isArray()) {
		plan.error = "Invalid mod configuration.";
		return plan;
	}
	if (const auto* share = config.get("allowModDownload")) plan.hostShares = share->isBool() && share->boolean;
	std::set<std::string> ids;
	for (const Json& p : packages->array) {
		const Json* flag = p.get("gameplay");
		const bool cosmetic = flag && flag->isBool() && !flag->boolean;
		if (cosmetic && !neededRow(p)) continue;
		const Json* id = p.get("id");
		const Json* version = p.get("version");
		const Json* hash = p.get("digest");
		if (!identifier(id) || !identifier(version) || !hash || !hash->isString()) {
			plan = {};
			plan.error = "Invalid required package.";
			return plan;
		}
		const std::string key = id->string + "@" + version->string;
		if (!cosmetic) ids.insert(id->string);  // a needed cosmetic package's options stay this seat's own
		plan.keys.push_back(key);
		plan.digests[key] = hash->string;
		if (const auto it = installed.find(key); it != installed.end()) {
			(it->second.digest == hash->string ? plan.installed : plan.differ).push_back(key);
		} else if (const CatalogEntry* entry = findCatalogEntry(entries, id->string); entry && entry->version == version->string) {
			plan.catalog.push_back(key);
		} else {
			plan.missing.push_back(key);
		}
	}
	if (const Json* values = config.get("values"); values && values->isObject()) {
		for (const auto& [key, value] : values->object) {
			if (value.isNumber() && ids.count(key.substr(0, key.find(':')))) plan.values[key] = value.number;
		}
	}
	return plan;
}

bool joinRequired(const Json& config, const std::string& key) {
	const Json part = gameplayPart(config);
	for (const Json& p : part.get("packages")->array) {
		const Json* id = p.get("id");
		const Json* version = p.get("version");
		if (id && version && id->isString() && version->isString() && id->string + "@" + version->string == key) return true;
	}
	return false;
}

std::vector<std::string> adoptedPackages(const JoinPlan& plan, const Catalog& installed, const std::vector<std::string>& current) {
	std::vector<std::string> out = plan.keys;
	for (const std::string& key : current) {
		const auto it = installed.find(key);
		if (it == installed.end() || gameplay(it->second.manifest)) continue;
		if (std::find(out.begin(), out.end(), key) == out.end()) out.push_back(key);
	}
	return out;
}

std::string multiplayerSignature(const Json& config) {
	return progressSignature(gameplayPart(config));
}

Msg joinError(const std::string& host, const std::string& guest, const std::vector<OptionDef>& definitions) {
	Json mine, theirs;
	if (guest.empty() || guest.size() > MaxManifest || !modjson::parse(guest, mine) || !mine.isObject()) return "Invalid mod configuration.";
	if (host.empty() || host.size() > MaxManifest || !modjson::parse(host, theirs) || !theirs.isObject()) return "Invalid mod configuration.";
	const Json hostPart = gameplayPart(theirs), guestPart = gameplayPart(mine);
	// The gameplay packages' options; a cosmetic package they need keeps its own (gameplayPart left its values out).
	std::set<std::string> ids;
	if (const Json* packages = mine.get("packages"); packages && packages->isArray()) {
		for (const Json& p : packages->array) {
			const Json* flag = p.get("gameplay");
			if (flag && flag->isBool() && !flag->boolean) continue;
			if (const Json* id = p.get("id"); id && id->isString()) ids.insert(id->string);
		}
	}
	std::vector<OptionDef> gameplayOptions;
	for (const OptionDef& d : definitions) {
		if (ids.count(d.modId)) gameplayOptions.push_back(d);
	}
	// The host's record read as a save's against this setup: its fingerprints, its campaign, its required packages.
	if (Msg error = savedError(modjson::canonical(hostPart), guestPart, gameplayOptions)) return error;
	if (progressSignature(hostPart) != progressSignature(guestPart)) return "Mod option values differ. Match the host's mod options before joining.";
	return {};
}

std::string requiredSummary(const Json& config) {
	std::string out;
	if (const Json* packages = config.get("packages")) {
		for (const Json& p : packages->array) {
			const Json* flag = p.get("gameplay");
			if (!flag || !flag->boolean) continue;
			if (!out.empty()) out += ", ";
			const Json* id = p.get("id");
			const Json* version = p.get("version");
			const Json* hash = p.get("digest");
			out += (id ? id->string : std::string()) + " " + (version ? version->string : std::string()) + " [" + (hash ? hash->string.substr(0, 8) : std::string()) + "]";
		}
	}
	return out.empty() ? "Current defaults (no gameplay mods)" : out;
}

Msg savedError(const std::string& saved, const Json& current, const std::vector<OptionDef>& definitions, std::map<std::string, double>* values) {
	Json config;
	if (saved.empty()) {
		// A save from before mods: only a profile with no gameplay package reads it.
		config = current;
		config.object["packages"] = Json::makeArray();
		config.object["values"] = Json::makeObject();
	} else {
		if (saved.size() > MaxManifest || !modjson::parse(saved, config) || !config.isObject()) return "Unsupported saved mod configuration.";
		const Json* api = config.get("api");
		if (!api || !api->isNumber() || api->number != Api) return "Unsupported saved mod configuration.";
		const Json* campaign = config.get("campaign");
		const Json* mine = current.get("campaign");
		if (!campaign || !mine || !campaign->isString() || campaign->string != mine->string) return "The mod configuration belongs to another campaign.";
		const Json* savedValues = config.get("values");
		const Json* packages = config.get("packages");
		if (!savedValues || !savedValues->isObject() || !packages || !packages->isArray()) return "Invalid mod configuration.";
		std::set<std::string> ids;
		for (const Json& p : packages->array) {
			const Json* hash = p.get("digest");
			const Json* flag = p.get("gameplay");
			if (!p.isObject() || !identifier(p.get("id")) || !identifier(p.get("version")) || !hash || !hash->isString() || !flag || !flag->isBool()) return "Invalid required package.";
			if (hash->string.size() != 64 || hash->string.find_first_not_of("0123456789abcdef") != std::string::npos || !ids.insert(p.get("id")->string).second) return "Invalid package fingerprint.";
		}
	}
	if (contentSignature(config) != contentSignature(current)) return Msg("Required setup: %s. Select a matching mod profile first.", {requiredSummary(config)});
	const Json* savedValues = config.get("values");
	std::map<std::string, double> read;
	if (savedValues) {
		for (const auto& [key, value] : savedValues->object) {
			if (!value.isNumber()) return "Invalid mod configuration.";
			read[key] = value.number;
		}
	}
	if (!saved.empty() && read.size() != definitions.size()) return "The shared mod options are incomplete.";
	if (Msg error = valuesError(definitions, read)) return error;
	if (values) *values = std::move(read);
	return {};
}

Msg modeError(const Catalog& catalog, const std::vector<std::string>& order, const std::string& mode) {
	for (const std::string& key : order) {
		const auto it = catalog.find(key);
		if (it == catalog.end()) continue;
		const Json* modes = it->second.manifest.get("modes");
		if (!modes) continue;
		const bool ok = std::any_of(modes->array.begin(), modes->array.end(), [&mode](const Json& m) { return m.string == mode; });
		if (!ok) return Msg("%s does not support this game mode.", {it->second.title()});
	}
	return {};
}

bool cosmeticOnly(const Catalog& catalog, const std::vector<std::string>& order) {
	return std::all_of(order.begin(), order.end(), [&catalog](const std::string& key) {
		const auto it = catalog.find(key);
		return it != catalog.end() && !gameplay(it->second.manifest);
	});
}

bool allowsCosmeticMultiplayer(const Catalog& catalog, const std::vector<std::string>& order, const std::string& mode) {
	return !order.empty() && cosmeticOnly(catalog, order) && !modeError(catalog, order, mode);
}

bool chooseDefaultPackages(Settings& next, const Catalog& catalog, const std::vector<std::string>& packages,
	const std::vector<std::string>& order) {
	if (!cosmeticOnly(catalog, order)) return false;
	ProfileMods mods;
	mods.packages = packages;
	next.profiles["default"] = std::move(mods);
	return true;
}

bool unmoddedRecord(const Json& config) {
	const Json* packages = config.get("packages");
	if (!packages || !packages->isArray()) return false;
	return std::all_of(packages->array.begin(), packages->array.end(), [](const Json& p) {
		const Json* flag = p.get("gameplay");
		return flag && flag->isBool() && !flag->boolean;
	});
}

// ------------------------------------------------------------------ Catalog ---
const std::vector<CatalogEntry>& catalogEntries() {
	static const std::vector<CatalogEntry> entries = [] {
		CatalogEntry e;
		e.id = "community.hd-lands-textures";
		e.version = "1.5.0";
		e.title = "HD Lands textures";
		e.author = "Atom";
		e.description = "Sharper terrain, buildings and character textures from HD Lands 1.5.0.";
		e.notes = "Texture-only installation. Original readme and development notes are included.";
		e.source = "https://allods.gipat.ru/index.php?p=eimodshdlands";
		e.primary.url = "https://allods.gipat.ru/files/ei/mods/hdlands/hdlands-1-5-0.7z";
		e.primary.hosts = {"allods.gipat.ru"};
		e.bytes = 285931035;
		e.fallback.url = "https://cloud-api.yandex.net/v1/disk/public/resources/download?public_key=https%3A%2F%2Fdisk.yandex.ru%2Fd%2Fc8hPzBwUtYr50w&path=%2FHD_Lands_1.5.7z";
		e.fallback.resolver = "yandex-disk";
		e.fallback.hosts = {"cloud-api.yandex.net", "downloader.disk.yandex.ru", "*.storage.yandex.net"};
		e.sha256 = "574f9a2dd91e530054c07cc27c868d5db8e04f047254b89669460c621b43a955";
		e.campaigns = {"cursed_lands"};
		e.format = "resource-7z";
		e.folder = "HD_Lands_1.5";
		// Texture providers follow config.ini order; the HD Pack contributes only
		// entries not supplied by the preceding HD Lands archives. No models load.
		e.resources.push_back({"HDRes/share.res", "textures.res", {"gipatmap.mmp", "gipatmapg.mmp", "suslangermap.mmp", "suslangermapg.mmp"}});
		for (const char* name : {"nature", "objects", "units", "world", "interface", "zoneMain", "basegipat", "bz2g", "bz3g", "bz4g", "bz5g", "bz6g", "bz7g", "bz8k", "bz9k", "bz10k", "bz11k", "bz13h", "bz14h", "bz15h", "bz16h", "bz18h"}) {
			e.resources.push_back({std::string("HDTexRes/t_") + name + ".res", "textures.res", {}});
		}
		for (int zone = 1; zone <= 20; ++zone) e.resources.push_back({"HDTexRes/t_zone" + std::to_string(zone) + ".res", "textures.res", {}});
		e.resources.push_back({"HDRes/hdpack.res", "textures.res", {"beholder03.mmp", "bloodprints.mmp", "campfire00.mmp", "curse01.mmp", "fakedocument00.mmp", "hadoganshipyard00.mmp", "moneysack00.mmp", "rainsnow.mmp", "tree04.mmp"}});
		e.attachments = {"readme.txt", "changelog.txt", "dev.txt", "zones_completion_stage.md"};
		e.conflicts = {"legacy.hd-lands"};
		e.space = 2147483648ull;
		return std::vector<CatalogEntry>{e};
	}();
	return entries;
}

const CatalogEntry* findCatalogEntry(const std::vector<CatalogEntry>& entries, const std::string& id) {
	for (const auto& item : entries) if (item.id == id) return &item;
	return nullptr;
}

bool allowedUrl(const std::string& url, const std::vector<std::string>& hosts) {
	const std::string prefix = "https://";
	if (url.compare(0, prefix.size(), prefix) != 0 || url.find('#') != std::string::npos || url.find('\\') != std::string::npos) return false;
	std::string host = url.substr(prefix.size());
	host = host.substr(0, host.find('/'));
	host = ModLower(host.substr(0, host.find('?')));
	if (host.empty() || host.find('@') != std::string::npos || host.find(':') != std::string::npos || host.find('%') != std::string::npos) return false;
	for (const std::string& approved : hosts) {
		if (host == approved) return true;
		// Yandex Disk redirects to rotating nodes beneath this reviewed domain.
		if (approved.compare(0, 2, "*.") == 0 && host.size() > approved.size() - 1 && ModEndsWith(host, approved.substr(1))) return true;
	}
	return false;
}

bool standInUrl(const std::string& url) {
	const std::string prefix = "http://127.0.0.1:";
	if (url.compare(0, prefix.size(), prefix) != 0 || url.find('#') != std::string::npos || url.find('\\') != std::string::npos || url.find('@') != std::string::npos) return false;
	const size_t slash = url.find('/', prefix.size());
	if (slash == std::string::npos || slash == prefix.size()) return false;
	return std::all_of(url.begin() + prefix.size(), url.begin() + slash, [](unsigned char c) { return c >= '0' && c <= '9'; });
}

bool urlAllowed(const CatalogEntry& item, const std::string& url, const std::vector<std::string>& hosts) {
	return item.standIn ? standInUrl(url) : allowedUrl(url, hosts);
}

Msg unavailable(const CatalogEntry& item, const std::string& campaign, bool platformSupported) {
	if (!platformSupported) return "This build does not include the archive installer.";
	if (!ModContains(item.campaigns, campaign)) return "This download is for Cursed Lands.";
	return {};
}

bool parseStandInCatalog(const std::string& text, std::vector<CatalogEntry>& out) {
	Json root;
	if (!modjson::parse(text, root) || !root.isObject()) return false;
	const Json* list = root.get("entries");
	if (!list || !list->isArray()) return false;
	const auto str = [](const Json& o, const char* key) {
		const Json* v = o.get(key);
		return v && v->isString() ? v->string : std::string();
	};
	const auto strings = [](const Json& o, const char* key) {
		std::vector<std::string> values;
		if (const Json* v = o.get(key); v && v->isArray()) {
			for (const Json& item : v->array) values.push_back(item.string);
		}
		return values;
	};
	for (const Json& item : list->array) {
		CatalogEntry e;
		e.standIn = true;
		e.id = str(item, "id");
		e.version = str(item, "version");
		e.title = str(item, "title");
		e.author = str(item, "author");
		e.description = str(item, "description");
		e.source = str(item, "source");
		e.primary.url = str(item, "url");
		e.sha256 = str(item, "sha256");
		e.format = str(item, "format");
		e.folder = str(item, "folder");
		e.campaigns = strings(item, "campaigns");
		e.attachments = strings(item, "attachments");
		e.conflicts = strings(item, "conflicts");
		if (const Json* bytes = item.get("bytes"); bytes && bytes->isWhole()) e.bytes = uint64_t(bytes->number);
		if (const Json* space = item.get("space_bytes"); space && space->isWhole()) e.space = uint64_t(space->number);
		if (const Json* fallback = item.get("fallback")) {
			e.fallback.url = str(*fallback, "url");
			e.fallback.resolver = str(*fallback, "resolver");
		}
		if (const Json* resources = item.get("resources"); resources && resources->isArray()) {
			for (const Json& r : resources->array) e.resources.push_back({str(r, "source"), str(r, "archive"), strings(r, "entries")});
		}
		if (!identifier(e.id) || !identifier(e.version) || !standInUrl(e.primary.url) || (!e.fallback.url.empty() && !standInUrl(e.fallback.url))) return false;
		out.push_back(std::move(e));
	}
	return true;
}

// ----------------------------------------------------------------- Download ---
std::string yandexLink(const Bytes& body) {
	Json link;
	if (body.size() > MaxLinkResponse || !modjson::parse(std::string(body.begin(), body.end()), link) || !link.isObject()) return {};
	const Json* href = link.get("href");
	const Json* method = link.get("method");
	const Json* templated = link.get("templated");
	if (!href || !href->isString() || !method || !method->isString() || method->string != "GET") return {};
	if (!templated || !templated->isBool() || templated->boolean) return {};
	return href->string;
}

Staged installResources(const CatalogEntry& item, const fs::path& source, const fs::path& stage, DownloadStatus& status) {
	Staged result;
	Json manifest = Json::makeObject();
	manifest.object["api"] = Json::makeNumber(2);
	manifest.object["id"] = Json::makeString(item.id);
	manifest.object["version"] = Json::makeString(item.version);
	manifest.object["title"] = Json::makeString(item.title);
	manifest.object["description"] = Json::makeString(item.description);
	Json campaigns = Json::makeArray();
	for (const auto& c : item.campaigns) campaigns.array.push_back(Json::makeString(c));
	manifest.object["campaigns"] = std::move(campaigns);
	Json conflicts = Json::makeArray();
	for (const auto& c : item.conflicts) conflicts.array.push_back(Json::makeString(c));
	manifest.object["conflicts"] = std::move(conflicts);
	Json overrides = Json::makeArray();
	std::set<std::string> written;
	uint64_t total = 0;
	for (const ResourceRecipe& definition : item.resources) {
		if (!archives::safePath(definition.source) || !ModContains(ModResourceArchives, definition.archive)) {
			result.error = "Invalid resource recipe.";
			return result;
		}
		// Raw source bytes: an archive of its own, never one with mounted overrides.
		const auto archive = ResArchive::open(archives::toUtf8(source / archives::fromUtf8(definition.source)));
		if (!archive) {
			result.error = "Could not read the downloaded resources.";
			return result;
		}
		std::vector<std::string> names = definition.entries;
		if (names.empty()) for (const auto& [name, range] : archive->entries()) names.push_back(name);
		std::sort(names.begin(), names.end());
		for (const std::string& name : names) {
			if (status.cancel.load()) {
				result.error = "Download cancelled.";
				return result;
			}
			if (!archive->has(name)) {
				result.error = "Missing entry in the resource download.";
				return result;
			}
			const std::string target = definition.archive + "/" + name;
			if (!archives::safePath(name) || !resourceEntry(definition.archive, name)) {
				result.error = "Unsupported entry in the resource download.";
				return result;
			}
			if (!written.insert(target).second) {
				result.error = "Conflicting entries in the resource download.";
				return result;
			}
			const uint64_t size = archive->entries().at(ModLower(name)).second;
			if (size == 0 || size > MaxPackage) {
				result.error = "Missing or oversized downloaded asset.";
				return result;
			}
			total += size;
			if (total > MaxExtendedPackage) {
				result.error = "The installed download exceeds its size limit.";
				return result;
			}
			const Bytes data = archive->read(name);
			if (data.size() != size) {
				result.error = "Incomplete downloaded resource.";
				return result;
			}
			const std::string file = "assets/" + target;
			if (!archives::writeFile(stage / archives::fromUtf8(file), data.data(), data.size())) {
				result.error = "Could not write mod settings.";
				return result;
			}
			Json row = Json::makeObject();
			row.object["archive"] = Json::makeString(definition.archive);
			row.object["entry"] = Json::makeString(name);
			row.object["file"] = Json::makeString(file);
			overrides.array.push_back(std::move(row));
			status.set("Installing…", float(double(total) / double(MaxExtendedPackage)));
		}
	}
	manifest.object["overrides"] = std::move(overrides);
	Json attachments = Json::makeArray();
	for (const std::string& name : item.attachments) {
		if (!archives::safePath(name)) {
			result.error = "Invalid documentation path.";
			return result;
		}
		std::string text;
		if (!ModReadFile(source / archives::fromUtf8(name), MaxManifest, text)) {
			result.error = "Missing or oversized download documentation.";
			return result;
		}
		const std::string file = "documentation/" + name;
		if (!archives::writeFile(stage / archives::fromUtf8(file), reinterpret_cast<const uint8_t*>(text.data()), text.size())) {
			result.error = "Could not write mod settings.";
			return result;
		}
		attachments.array.push_back(Json::makeString(file));
	}
	manifest.object["attachments"] = std::move(attachments);
	if (Msg error = manifestError(manifest)) {
		result.error = error;
		return result;
	}
	const std::string written_manifest = modjson::write(manifest);
	if (!archives::writeFile(stage / "mod.json", reinterpret_cast<const uint8_t*>(written_manifest.data()), written_manifest.size())) {
		result.error = "Could not write mod settings.";
		return result;
	}
	result.manifest = std::move(manifest);
	return result;
}

namespace {
struct ModAttempt {
	Msg error;
	bool retry = false;
};

// Requests `url`, following up to three redirects, each one checked before it is requested.
FetchResult ModFollow(const CatalogEntry& item, const DownloadSource& source, const std::string& first, const fs::path& toFile, uint64_t limit,
	const Fetcher& fetch, DownloadStatus& status, Msg& error) {
	std::string url = first;
	for (int redirects = 0;; ++redirects) {
		status.received = 0;
		FetchResult answer = fetch(url, toFile, limit, status.received, status.cancel);
		if (answer.code == 301 || answer.code == 302 || answer.code == 303 || answer.code == 307 || answer.code == 308) {
			if (redirects >= 3 || !urlAllowed(item, answer.location, source.hosts)) {
				error = "The download redirected to an unapproved source.";
				return answer;
			}
			url = answer.location;
			continue;
		}
		if (answer.cancelled || status.cancel.load()) error = "Download cancelled.";
		else if (answer.stalled) error = "The download stalled. Please try again.";
		else if (!answer.transportOk || answer.code != 200) error = "Download failed. Please try again or visit the source page.";
		return answer;
	}
}

ModAttempt ModFetchSource(const CatalogEntry& item, const DownloadSource& source, const fs::path& file, const Fetcher& fetch, DownloadStatus& status) {
	std::string url = source.url;
	Msg error;
	if (source.resolver == "yandex-disk") {
		// Yandex returns an expiring link, so resolve it afresh for every attempt.
		status.set("Connecting to backup…", 0.0f);
		const FetchResult answer = ModFollow(item, source, url, {}, MaxLinkResponse, fetch, status, error);
		if (error) return {error, true};
		url = yandexLink(answer.body);
		if (url.empty()) return {"The backup did not provide a download link.", true};
		if (!urlAllowed(item, url, source.hosts)) return {"The download redirected to an unapproved source.", true};
		status.set("Downloading from backup…", 0.0f);
	} else {
		status.set("Downloading…", 0.0f);
	}
	ModFollow(item, source, url, file, item.bytes, fetch, status, error);
	return {error, bool(error)};
}

Msg ModVerify(const fs::path& path, const CatalogEntry& item, DownloadStatus& status) {
	std::error_code ec;
	const auto size = fs::file_size(path, ec);
	if (ec || size != item.bytes) return "The download is incomplete. Please try again.";
	status.hashed = 0;
	const std::string hash = codec::sha256File(path, &status.cancel, &status.hashed);
	if (status.cancel.load()) return "Download cancelled.";
	if (hash != item.sha256) return "The download does not match the verified version. Nothing was installed.";
	return {};
}
}  // namespace

DownloadResult downloadAndPrepare(const CatalogEntry& item, const fs::path& work, const fs::path& installed, const Fetcher& fetch, DownloadStatus& status) {
	DownloadResult result;
	if (!urlAllowed(item, item.primary.url, item.primary.hosts)) {
		result.error = "The download source is not allowed.";
		return result;
	}
	const fs::path file = work / "source.download";
	const fs::path stage = work / "package";
	std::vector<const DownloadSource*> sources = {&item.primary};
	if (!item.fallback.url.empty()) sources.push_back(&item.fallback);
	Msg lastError;
	for (size_t i = 0; i < sources.size(); ++i) {
		const DownloadSource& source = *sources[i];
		if (i > 0 && !urlAllowed(item, source.url, source.hosts)) {
			result.error = "The download source is not allowed.";
			return result;
		}
		std::error_code ec;
		fs::remove(file, ec);
		ModAttempt attempt = ModFetchSource(item, source, file, fetch, status);
		if (!attempt.error) {
			status.set("Verifying download…", 0.0f);
			attempt.error = ModVerify(file, item, status);
			attempt.retry = bool(attempt.error);
		}
		if (attempt.error) {
			lastError = attempt.error;
			// A reviewed backup, once; it must still match the same size and hash.
			if (status.cancel.load()) {
				result.error = "Download cancelled.";
				return result;
			}
			continue;
		}
		lastError = {};
		break;
	}
	if (lastError) {
		result.error = lastError;
		return result;
	}
	if (item.format == "eimod") {
		status.set("Installing…", 0.0f);
		Staged staged = stagePackage(file, stage, installed, &status.cancel);
		if (staged.error) {
			result.error = staged.error;
			return result;
		}
		result.manifest = std::move(staged.manifest);
	} else if (item.format == "resource-7z") {
		status.set("Unpacking…", 0.0f);
		const fs::path unpacked = work / "unpacked";
		const auto archive = archives::sevenZipOpen(file);
		if (!archive.error.empty()) {
			result.error = archive.error;
			return result;
		}
		std::set<std::string> wanted;
		for (const auto& r : item.resources) wanted.insert(item.folder + "/" + r.source);
		for (const auto& a : item.attachments) wanted.insert(item.folder + "/" + a);
		const std::string error = archives::sevenZipExtract(archive, unpacked,
			[&wanted](const std::string& name) { return wanted.count(name) != 0; }, codec::Watch{&status.cancel, nullptr});
		if (!error.empty()) {
			result.error = error;
			return result;
		}
		std::error_code ec;
		fs::remove(file, ec);
		if (status.cancel.load()) {
			result.error = "Download cancelled.";
			return result;
		}
		Staged staged = installResources(item, unpacked / archives::fromUtf8(item.folder), stage, status);
		if (staged.error) {
			result.error = staged.error;
			return result;
		}
		result.manifest = std::move(staged.manifest);
	} else {
		result.error = "Unsupported download format.";
		return result;
	}
	status.set(item.format == "eimod" ? "Verifying the package…" : "Verifying installed textures…", 1.0f);
	result.inspected = inspectPackage(stage, result.manifest, &status.cancel);
	result.error = result.inspected.error;
	result.staged = stage;
	return result;
}
}  // namespace ei::modstore
