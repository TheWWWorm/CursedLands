// GitHub #372: saves and settings kept with the game (EIFormats_portable.h, option "portable_saves").
#include "../EIFormats_portable.h"
#include "../EIFormats_options.h"
#include "ei_test.h"

#include <chrono>
#include <random>

using namespace ei;
namespace fs = std::filesystem;

namespace {
struct Folders {
	fs::path root, home, user;
	Folders() {
		std::random_device random;
		root = fs::temp_directory_path() / ("ei portable " + std::to_string(random()) + std::to_string(random()));
		home = root / fs::path(u8"Cursed Lands \u0438\u0433\u0440\u0430") / "CursedLandsUE";
		user = root / "AppData" / "CursedLandsUE" / "Saved";
		fs::create_directories(home);
	}
	~Folders() {
		std::error_code ec;
		fs::remove_all(root, ec);
	}
	fs::path here() const { return portable::savedDir(home); }
};
void put(const fs::path& file, const std::string& text, int age = 0) {
	fs::create_directories(file.parent_path());
	std::ofstream(file, std::ios::binary) << text;
	if (age) fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::hours(age));
}
std::string get(const fs::path& file) {
	std::string text;
	return portable::readText(file, text) ? text : "(none)";
}
}  // namespace

EI_TEST_CASE(testPortableSavesOption, "the portable saves row is off by default") {
	const options::Option* o = options::find("portable_saves");
	CHECK(o && o->group == options::RemakeGroup && o->row == 4 && o->def == 0);
	CHECK(options::applied("portable_saves") && !options::live("portable_saves"));
	CHECK(options::choices("portable_saves") == (std::vector<std::string>{"Off", "On"}));
	// The marker beside the Saved folder holds it: an options file copied elsewhere must not claim either state.
	options::Values v = options::defaults();
	v["portable_saves"] = 1;
	CHECK(options::persisted(v, {"portable_saves"}).count("portable_saves") == 0);
}

EI_TEST_CASE(testPortableSavesRoundTrip, "saves and settings follow the portable setting at the next start") {
	const Folders f;
	put(f.user / "SaveGames" / "slot1.sav", "first");
	put(f.user / "EIOptions.cfg", "show_fps=1\n");
	put(f.user / "Logs" / "game.log", "log");
	// Off is the default: nothing is written beside the game.
	portable::Start s = portable::start(f.home, f.user);
	CHECK(!s.portable && !s.failed && !portable::wanted(f.home) && fs::is_empty(f.home));

	// Turned on: this session keeps its files, the next start moves over with everything but the logs.
	CHECK(portable::request(f.home, true) && portable::wanted(f.home) && !fs::exists(f.here()));
	put(f.user / "SaveGames" / "slot2.sav", "saved after the switch");
	s = portable::start(f.home, f.user);
	CHECK(s.portable && !s.failed && portable::readMarker(f.home).state == portable::State::On);
	CHECK(get(f.here() / "SaveGames" / "slot1.sav") == "first" && get(f.here() / "SaveGames" / "slot2.sav") == "saved after the switch");
	CHECK(get(f.here() / "EIOptions.cfg") == "show_fps=1\n" && !fs::exists(f.here() / "Logs"));
	CHECK(get(f.user / "SaveGames" / "slot1.sav") == "first");  // copied, not taken

	// Windows reinstalled: the user profile is gone, the game's folder has it all.
	fs::remove_all(f.user);
	s = portable::start(f.home, f.user);
	CHECK(s.portable && !s.failed && !fs::exists(f.user) && get(f.here() / "SaveGames" / "slot2.sav") == "saved after the switch");

	// Turned off: back to the user profile with the newest files.
	put(f.here() / "SaveGames" / "slot1.sav", "played on");
	CHECK(portable::request(f.home, false) && !portable::wanted(f.home));
	s = portable::start(f.home, f.user);
	CHECK(!s.portable && !s.failed && !fs::exists(f.home / portable::MarkerName));
	CHECK(get(f.user / "SaveGames" / "slot1.sav") == "played on" && get(f.user / "EIOptions.cfg") == "show_fps=1\n");
}

EI_TEST_CASE(testPortableSavesChangedMind, "a portable setting put back before the restart moves nothing") {
	const Folders f;
	put(f.user / "EIOptions.cfg", "a=1\n");
	CHECK(portable::request(f.home, true) && portable::request(f.home, false) && !fs::exists(f.home / portable::MarkerName));
	CHECK(!portable::start(f.home, f.user).portable && !fs::exists(f.here()));
	CHECK(portable::request(f.home, true) && portable::start(f.home, f.user).portable);
	fs::remove_all(f.user);
	CHECK(portable::request(f.home, false) && portable::request(f.home, true) && portable::wanted(f.home));
	CHECK(portable::start(f.home, f.user).portable && !fs::exists(f.user));
}

EI_TEST_CASE(testPortableSavesConflicts, "a different save already in the target folder is kept aside") {
	const Folders f;
	put(f.user / "SaveGames" / "slot1.sav", "current", 5);
	put(f.user / "SaveGames" / "same.sav", "same", 5);
	put(f.here() / "SaveGames" / "slot1.sav", "older game", 1);
	put(f.here() / "SaveGames" / "extra.sav", "extra");
	CHECK(portable::request(f.home, true) && portable::start(f.home, f.user).portable);
	CHECK(get(f.here() / "SaveGames" / "slot1.sav") == "current" && get(f.here() / "SaveGames" / "extra.sav") == "extra");
	CHECK(get(f.here() / "Replaced" / "SaveGames" / "slot1.sav") == "older game");
	// Unchanged files are left alone the next time, whichever way they go.
	CHECK(portable::copyProfile(f.here(), f.user) && !fs::exists(f.user / "Replaced" / "SaveGames"  / "same.sav"));
	CHECK(!fs::exists(f.user / "Replaced 2") && get(f.user / "SaveGames" / "slot1.sav") == "current");
}

EI_TEST_CASE(testPortableSavesFailure, "a failed copy leaves the player on the files they had") {
	const Folders f;
	put(f.user / "SaveGames" / "slot1.sav", "mine");
	CHECK(portable::request(f.home, true));
	put(f.here(), "a file where the folder should be");
	portable::Start s = portable::start(f.home, f.user);
	CHECK(!s.portable && s.failed && !portable::wanted(f.home) && get(f.user / "SaveGames" / "slot1.sav") == "mine");
	// Nor does a failed way back lose the portable files.
	fs::remove(f.here());
	CHECK(portable::request(f.home, true) && portable::start(f.home, f.user).portable && portable::request(f.home, false));
	fs::remove_all(f.user);
	put(f.user, "a file where the folder should be");
	s = portable::start(f.home, f.user);
	CHECK(s.portable && s.failed && portable::wanted(f.home) && get(f.here() / "SaveGames" / "slot1.sav") == "mine");
	// A folder that cannot be written refuses the setting.
	CHECK(!portable::request(f.here() / "SaveGames" / "slot1.sav", true));
}

EI_TEST_CASE(testPortableSavesImportedGame, "game files imported into the saves folder are found after a move") {
	Folders f;
	const std::string user = portable::utf8(f.user);
	std::string backslashes = user;
	std::replace(backslashes.begin(), backslashes.end(), '/', '\\');
	put(f.user / "imports" / "a" / "Res" / "x.res", "data");
	put(f.user / "EICampaignRoots.cfg", "cursed_lands=" + backslashes + "\\imports\\a\nlost_in_astral=D:/Games/LiA\n");
	put(f.user / "EIOptions-GameFolder.txt", user + "/imports/a");
	CHECK(portable::request(f.home, true) && portable::start(f.home, f.user).portable);
	CHECK(get(f.here() / "EIOptions-GameFolder.txt") == portable::utf8(f.here()) + "/imports/a");
	CHECK(get(f.here() / "EICampaignRoots.cfg") == "cursed_lands=" + portable::utf8(f.here()) + "\\imports\\a\nlost_in_astral=D:/Games/LiA\n");
	// The whole game moved to another folder or drive letter.
	const fs::path moved = f.root / "moved";
	fs::rename(f.home, moved);
	CHECK(portable::start(moved, f.user).portable);
	const std::string root = get(portable::savedDir(moved) / "EIOptions-GameFolder.txt");
	CHECK(root == portable::utf8(portable::savedDir(moved)) + "/imports/a" && fs::exists(fs::path(root) / "Res" / "x.res"));
	// Only a whole folder name at the start of a value.
	CHECK(portable::rebase("a=C:/S/x\nb=C:/S2/x\nc=D:/C:/S/x\nC:/S", "C:/S/", "E:/T") == "a=E:/T/x\nb=C:/S2/x\nc=D:/C:/S/x\nE:/T");
}
