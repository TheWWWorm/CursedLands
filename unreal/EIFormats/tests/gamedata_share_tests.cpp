// Load audit 2026-11-23 (handoff/records/load-performance-audit-2026-11-23.md): a map load borrows the open game's
// data (GameData::share) instead of opening every archive and the database again, and GameData::open takes
// databaselmp.res's quest_items from its items.idb alone (Database::loadItems).
#include "../EIFormats.h"
#include "ei_test.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace ei;

namespace gamedata_share_tests {
struct Out {
	Bytes b;
	Out& u8(uint8_t v) { b.push_back(v); return *this; }
	Out& u16(uint16_t v) { u8(uint8_t(v & 0xFF)); return u8(uint8_t(v >> 8)); }
	Out& u32(uint32_t v) { for (int i = 0; i < 4; ++i) u8(uint8_t(v >> (i * 8))); return *this; }
	Out& str(const std::string& s) { b.insert(b.end(), s.begin(), s.end()); return *this; }
	Out& bytes(const Bytes& o) { b.insert(b.end(), o.begin(), o.end()); return *this; }
};

Bytes res(const std::vector<std::pair<std::string, Bytes>>& files) {
	Out w;
	w.u32(ResArchive::MAGIC).u32(uint32_t(files.size())).u32(0).u32(0);
	std::vector<uint32_t> offsets;
	for (const auto& f : files) { offsets.push_back(uint32_t(w.b.size())); w.bytes(f.second); }
	const uint32_t table = uint32_t(w.b.size());
	std::string names;
	for (size_t i = 0; i < files.size(); ++i) {
		w.u32(0).u32(uint32_t(files[i].second.size())).u32(offsets[i]).u32(0).u16(uint16_t(files[i].first.size())).u32(uint32_t(names.size()));
		names += files[i].first;
	}
	w.str(names);
	const uint32_t namesLen = uint32_t(names.size());
	std::memcpy(&w.b[8], &table, 4);
	std::memcpy(&w.b[12], &namesLen, 4);
	return w.b;
}

// database.gd _id_len: id byte, then length*2 in one byte (short bodies only here).
Bytes field(uint8_t id, const Bytes& body) {
	Out w;
	w.u8(id).u8(uint8_t(body.size() * 2));
	return w.bytes(body).b;
}

Bytes tableOf(const std::vector<Bytes>& rows) {
	Out body;
	for (const Bytes& r : rows) body.bytes(field(0, r));
	return field(0, body.b);
}

Bytes named(const std::string& name) { return field(0, Out().str(name).b); }

// A 2x1-sector map like eiformats_tests' makeMpr; the second sector is cut short when `damaged`.
Bytes terrainArchive(bool damaged, bool header = true) {
	Out mp;
	auto f32 = [&mp](float f) { uint32_t v; std::memcpy(&v, &f, 4); mp.u32(v); };
	mp.u32(Terrain::MP_MAGIC);
	f32(65535.0f);
	mp.u32(2).u32(1).u32(2).u32(256).u32(16).u32(64).u16(1).u16(0).u16(0);
	mp.u32(4);
	for (float v : {0.1f, 0.2f, 0.3f, 0.5f, 0.0f, 2.0f, 0.0f}) f32(v);
	while (mp.b.size() < 38 + 44) mp.u8(0);
	Out sec;
	sec.u32(Terrain::SEC_MAGIC).u8(0);
	for (int i = 0; i < 33 * 33; ++i) sec.u8(0).u8(0).u16(uint16_t(i % 33)).u32((1000u << 22) | (1000u << 11) | 1000u);
	for (int t = 0; t < 256; ++t) sec.u16(0);
	Bytes second = sec.b;
	if (damaged) second.resize(100);
	std::vector<std::pair<std::string, Bytes>> files{{"test000000.sec", sec.b}, {"test001000.sec", second}};
	if (header) files.insert(files.begin(), {"test.mp", mp.b});
	return res(files);
}
}  // namespace gamedata_share_tests

EI_TEST_CASE(testTerrainReadableMatchesLoad, "the travel and menu terrain checks match the terrain load") {
	using namespace gamedata_share_tests;
	for (const bool damaged : {false, true}) {
		const auto archive = ResArchive::fromBytes(terrainArchive(damaged));
		CHECK(archive != nullptr);
		if (!archive) continue;
		const auto loaded = Terrain::load(*archive, "test", false);
		int missing = -1;
		CHECK(loaded != nullptr && Terrain::readable(*archive, "test") && Terrain::readable(*archive, "test", &missing));
		CHECK(loaded && missing == loaded->missingSectors && missing == (damaged ? 1 : 0));
	}
	const auto headless = ResArchive::fromBytes(terrainArchive(false, false));
	CHECK(headless && !Terrain::load(*headless, "test", false) && !Terrain::readable(*headless, "test"));
}

EI_TEST_CASE(testGameDataShareBorrowsWithoutReopening, "a map's game data borrows the open game's archives") {
	using namespace gamedata_share_tests;
	GameData open;
	open.root = "game-root";
	open.textures = ResArchive::fromBytes(res({{"skin.mmp", Bytes(4, 0)}}));
	open.figures = ResArchive::fromBytes(res({{"unmoco2.mod", Bytes(2, 0)}}));
	open.texts = ResArchive::fromBytes(res({{"string hello", Out().str("Hello").b}}));
	open.db = std::make_shared<Database>();
	open.codePage = 1252;
	open.language = "de";
	open.officialAstral = true;
	open.ai["Logic"]["GuardStayTime"].numbers = {12.5};
	open.remakeText = [](const std::string&) { return std::string("translated"); };
	CHECK(open.textures && open.figures && open.texts);
	if (!open.textures || !open.figures || !open.texts) return;

	// share installs no tuning: only open does (AUD-8046d1d keeps the open game's).
	const play::Tuning kept = play::tuning();
	play::Tuning sentinel = kept;
	sentinel.followMinDist = 77.5f;
	play::setTuning(sentinel);
	GameData map;
	map.share(open);
	CHECK(play::tuning().followMinDist == 77.5f);
	play::setTuning(kept);

	CHECK(map.root == "game-root" && map.findFile("res/x.res") == open.findFile("res/x.res"));
	CHECK(map.textures.get() == open.textures.get() && map.figures.get() == open.figures.get());
	CHECK(map.texts.get() == open.texts.get() && map.textArchive() == open.textArchive());
	CHECK(map.db.get() == open.db.get());
	CHECK(map.codePage == 1252 && map.language == "de" && map.officialAstral);
	CHECK(near(map.aiValue("Logic", "GuardStayTime", 10), 12.5f));
	CHECK(map.text("string hello") == open.text("string hello"));
	CHECK(!map.remakeText);  // the map keeps its own remake texts, as a fresh open had none
	CHECK(open.textures.use_count() == 2);
}

EI_TEST_CASE(testDatabaseLoadItemsMatchesFullLoad, "databaselmp's quest items come from items.idb alone") {
	using namespace gamedata_share_tests;
	// items.idb: materials, weapons, armors, quick_items, quest_items; units.udb holds a race the items load skips.
	Out items;
	items.bytes(tableOf({named("Bronze")})).bytes(tableOf({})).bytes(tableOf({})).bytes(tableOf({named("Potion")}))
		.bytes(tableOf({named("Key"), named("Crystal")}));
	Out units;
	units.bytes(tableOf({})).bytes(tableOf({named("Goblin")}));
	const auto archive = ResArchive::fromBytes(res({{"units.udb", field(0, units.b)}, {"items.idb", field(0, items.b)}}));
	CHECK(archive != nullptr);
	if (!archive) return;
	const Database full = Database::load(*archive);
	const Database only = Database::loadItems(*archive);
	CHECK(full.table("quest_items").size() == 2 && only.table("quest_items").size() == 2);
	CHECK(only.find("quest_items", "crystal") && only.find("quick_items", "potion") && only.find("materials", "bronze"));
	CHECK(full.find("race_models", "goblin") && only.table("race_models").empty());
	for (size_t i = 0; i < full.table("quest_items").size(); ++i)
		CHECK(Database::text(full.table("quest_items")[i], "name") == Database::text(only.table("quest_items")[i], "name"));
}

EI_TEST_CASE(testDatabaseMultiplayerQuestItemsTakeTheModsCopy, "the campaign's multiplayer quest items follow a mod's databaselmp.res") {
	// GH-308: loadDatabase appends databaselmp.res's quest items the campaign's database lacks; a mounted mod's items.idb
	// for that archive replaces the original's there, and without the mod the original's are read again.
	using namespace gamedata_share_tests;
	namespace fs = std::filesystem;
	const fs::path root = fs::temp_directory_path() / "ei lmp quest items test";
	fs::create_directories(root / "res");
	const auto items = [](const std::vector<Bytes>& quest) {
		Out o;
		o.bytes(tableOf({})).bytes(tableOf({})).bytes(tableOf({})).bytes(tableOf({})).bytes(tableOf(quest));
		return field(0, o.b);
	};
	const auto write = [](const fs::path& path, const Bytes& bytes) {
		std::ofstream out(path, std::ios::binary);
		out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
	};
	const auto utf8 = [](const fs::path& path) { const auto u = path.u8string(); return std::string(u.begin(), u.end()); };
	write(root / "res/databaselmp.res", res({{"items.idb", items({named("Lmp Key")})}}));
	write(root / "mod items.idb", items({named("Mod Rune")}));
	GameData game;
	game.root = utf8(root);
	game.database = ResArchive::fromBytes(res({{"items.idb", items({named("Campaign Key")})}}));
	CHECK(game.database != nullptr);
	if (!game.database) return;
	game.loadDatabase();
	CHECK(game.db && game.db->find("quest_items", "campaign key") && game.db->find("quest_items", "lmp key") && !game.db->find("quest_items", "mod rune"));
	game.multiplayerDatabaseOverrides = std::make_shared<const std::map<std::string, std::string>>(
		std::map<std::string, std::string>{{"items.idb", utf8(root / "mod items.idb")}});
	game.loadDatabase();
	CHECK(game.db && game.db->find("quest_items", "campaign key") && game.db->find("quest_items", "mod rune") && !game.db->find("quest_items", "lmp key"));
	game.multiplayerDatabaseOverrides = nullptr;
	game.loadDatabase();
	CHECK(game.db && game.db->find("quest_items", "lmp key") && !game.db->find("quest_items", "mod rune"));
	std::error_code ignored;
	fs::remove_all(root, ignored);
}

EI_TEST_CASE(testGameDataReadFileWholeFile, "a game file is read whole in one read, and a missing one is empty") {
	using namespace ei;
	namespace fs = std::filesystem;
	const fs::path root = fs::temp_directory_path() / "ei gamedata readfile test";
	fs::create_directories(root / "maps");
	Bytes written(3 * 1024 * 1024 + 7);
	for (size_t i = 0; i < written.size(); ++i) written[i] = uint8_t((i * 131u + 7u) & 0xFF);
	{
		std::ofstream out(root / "maps" / "big.bin", std::ios::binary);
		out.write(reinterpret_cast<const char*>(written.data()), std::streamsize(written.size()));
	}
	{ std::ofstream empty(root / "maps" / "empty.bin", std::ios::binary); }
	GameData game;
	const auto utf8 = root.u8string();
	game.root = std::string(utf8.begin(), utf8.end());
	CHECK(game.readFile("maps/big.bin") == written);
	CHECK(game.readFile("maps/empty.bin").empty());
	CHECK(game.readFile("maps/missing.bin").empty());
	std::error_code ec;
	fs::remove_all(root, ec);
}

// Load audit 2026-11-23, third sweep (LDP-5b9a5b6): a map whose units are spawned elsewhere leaves the UNIT
// records out before any model is decoded; with placeUnits the unit template is looked up as before.
EI_TEST_CASE(testPlaceObjectsSkipsUnitsBeforeDecoding, "a map without units decodes no unit template") {
	using namespace gamedata_share_tests;
	GameData game;
	game.figures = ResArchive::fromBytes(res({{"other.mod", Bytes(2, 0)}}));
	const auto archive = ResArchive::fromBytes(terrainArchive(false));
	const auto terrain = archive ? Terrain::load(*archive, "test", false) : nullptr;
	CHECK(game.figures && terrain);
	if (!game.figures || !terrain) return;
	Mob mob;
	mob.objects.resize(2);
	mob.objects[0].kind = "UNIT";
	mob.objects[0].templ = "ghostunit";
	mob.objects[1].kind = "OBJECT";
	mob.objects[1].templ = "ghostrock";
	for (const bool placeUnits : {true, false}) {
		std::vector<std::shared_ptr<FigModel>> keep;
		std::vector<PlacedUnit> units;
		int missing = 0;
		const auto parts = placeObjects(game, *terrain, mob, keep, &missing, placeUnits ? &units : nullptr, placeUnits);
		CHECK(parts.empty() && units.empty());
		CHECK(missing == (placeUnits ? 2 : 1));
		CHECK(keep.size() == (placeUnits ? 2u : 1u));
	}
}

// Load audit #19: map.txt's parse is kept by its text. The same text gives the same campaign, another text (a mod,
// the other campaign) its own, and going back finds the first again; more texts than are kept still parse right.
EI_TEST_CASE(testParseCampaignKeepsByText, "map.txt parses are kept by their exact text") {
	const std::string base = "#zone gz1g gipat game\n#res\nzone1\n";
	const std::string other = "#zone gz2g gipat game\n#res\nzone2\n";
	const auto first = daylight::parseCampaign(base);
	CHECK(first.zones.size() == 1 && first.zones[0].id == "gz1g");
	const auto second = daylight::parseCampaign(other);
	CHECK(second.zones.size() == 1 && second.zones[0].id == "gz2g");
	const auto again = daylight::parseCampaign(base);
	CHECK(again.zones.size() == 1 && again.zones[0].id == "gz1g");
	for (int i = 0; i < 6; ++i) {
		const std::string id = "gz" + std::to_string(i + 3) + "g";
		const auto parsed = daylight::parseCampaign("#zone " + id + " gipat game\n#res\nzone1\n");
		CHECK(parsed.zones.size() == 1 && parsed.zones[0].id == id);
	}
	CHECK(daylight::parseCampaign(base).zones[0].id == "gz1g");
	CHECK(daylight::parseCampaign("").zones.empty());
}
