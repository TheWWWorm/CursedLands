// What EIFormats' readers make of tools/tests/ei_media_fixtures.py's files, printed as JSON,
// for comparison with unreal/tools/godot_mods_oracle.gd on the same folder.
#include "../EIFormats_gameimport.h"
#include "../EIFormats_modstore.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;
using namespace ei;

static modjson::Value tree(const fs::path& root) {
	modjson::Value out = modjson::Value::makeObject();
	std::error_code ec;
	for (const auto& item : fs::recursive_directory_iterator(root, ec)) {
		if (!item.is_regular_file()) continue;
		std::string name = archives::toUtf8(fs::relative(item.path(), root));
		std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		out.object[name] = modjson::Value::makeString(codec::sha256File(item.path()));
	}
	return out;
}

static int run(int argc, char** argv);
int main(int argc, char** argv) {
	try {
		return run(argc, argv);
	} catch (const std::exception& e) {
		std::cerr << e.what() << std::endl;
		return 3;
	}
}

static int run(int argc, char** argv) {
	if (argc < 3) return 2;
	const fs::path dir = argv[1], work = argv[2];
	fs::remove_all(work);
	modjson::Value out = modjson::Value::makeObject();
	const auto set = [&out](const char* key, const std::string& value) { out.object[key] = modjson::Value::makeString(value); };
	{
		const gameimport::InnoSetup setup = gameimport::innoOpen(dir / "setup.exe");
		set("inno_error", setup.error.key);
		set("inno_version", setup.version);
		gameimport::Progress progress;
		set("inno_failure", gameimport::innoExtract(setup, work / "inno", progress).key);
		out.object["inno_tree"] = tree(work / "inno");
		const gameimport::InnoSetup damaged = gameimport::innoOpen(dir / "damaged.exe");
		gameimport::Progress second;
		const gameimport::Problem problem = damaged.error.empty() ? gameimport::innoExtract(damaged, work / "damaged", second) : damaged.error;
		set("inno_damaged", problem.key);
	}
	{
		const gameimport::DiscSet set2 = gameimport::discOpen({dir / "play.iso", dir / "install.iso"});
		set("disc_error", set2.error.key);
		gameimport::Progress progress;
		set("disc_failure", gameimport::discExtract(set2, work / "discs", progress).key);
		out.object["disc_tree"] = tree(work / "discs");
	}
	for (const char* name : {"traversal", "absolute", "backslash", "encrypted", "nomanifest"}) {
		set((std::string("zip_") + name).c_str(), archives::zipInspect(dir / (std::string(name) + ".zip"), modstore::MaxExtendedPackage, modstore::MaxPackage).error);
	}
	{
		const modstore::Staged staged = modstore::stagePackage(dir / "good.eimod", work / "staging", work / "installed");
		set("stage_error", staged.error.english());
		const modstore::Inspection inspected = modstore::inspectPackage(work / "staging", staged.manifest);
		set("inspect_error", inspected.error.english());
		set("digest", inspected.package.digest);
	}
	{
		const archives::SevenZipArchive archive = archives::sevenZipOpen(dir / "pack.7z");
		set("seven_error", archive.error);
		const std::string problem = archives::sevenZipExtract(archive, work / "seven", [](const std::string&) { return true; });
		set("seven_extract", problem);
		out.object["seven_tree"] = tree(work / "seven");
	}
	std::cout << modjson::canonical(out) << std::endl;
	return 0;
}
