#include "../EIFormats_keymap.h"
#include "ei_test.h"

// AUD-3e488cb: the installed config/keyboard.ini is the Classic map when the player has none, and the WASD map
// derives from it (keymap.gd _load, _read_map, _remake_defaults, wasd_defaults). A synthetic file: no original data.
EI_TEST_CASE(testKeymapInstalledFile, "AUD-3e488cb: the installed keyboard.ini is the Classic map and the WASD base") {
	using namespace ei::keymap;
	const char* File =
		"1 spell1\r\nq WEAPON1\r\nW weapon2\r\nA swarm\r\nS use_science\r\nD follow\r\nUP camera_up\r\n"
		"Y w_minimap\r\nNOKEY pause\r\nSPACE no_such_action\r\nKP_PLUS accel\r\n";
	const Map Classic = layout(File, true);
	CHECK(keysFor(Classic, "w_minimap") == std::vector<std::string>{"Y"});  // the installation's own key (stock: M)
	CHECK(keysFor(Classic, "weapon1") == std::vector<std::string>{"Q"});    // case ignored
	CHECK(keysFor(Classic, "accel") == std::vector<std::string>{"KP_PLUS"});
	CHECK(keysFor(Classic, "pause").empty());  // unknown keys and actions are skipped
	CHECK(!binds(Classic, "no_such_action"));
	// The remake's actions on their keys when free.
	CHECK(keysFor(Classic, "camera_rotate_left") == std::vector<std::string>{"DEL"});
	CHECK(keysFor(Classic, "camera_rotate_right") == std::vector<std::string>{"END"});
	CHECK(keysFor(Classic, "wiki_context") == std::vector<std::string>{"F7"});
	Map Taken = read("DEL pause\nF8 camera_rotate_right\n");
	remakeDefaults(Taken);
	CHECK(keysFor(Taken, "camera_rotate_left").empty() && keysFor(Taken, "camera_rotate_right") == std::vector<std::string>{"F8"});

	const Map Wasd = layout(File, false);
	CHECK((keysFor(Wasd, "camera_up") == std::vector<std::string>{"W", "UP"}));
	CHECK(keysFor(Wasd, "weapon1") == std::vector<std::string>{"9"});
	CHECK(keysFor(Wasd, "weapon2") == std::vector<std::string>{"0"});
	CHECK(keysFor(Wasd, "swarm") == std::vector<std::string>{"R"});
	CHECK(keysFor(Wasd, "use_science") == std::vector<std::string>{"T"});
	CHECK((keysFor(Wasd, "camera_rotate_left") == std::vector<std::string>{"Q", "DEL"}));
	CHECK(keysFor(Wasd, "w_minimap") == std::vector<std::string>{"Y"});  // the installation's key carries over
	// D (follow) went to the preset's camera_right: follow takes the first spare key (2: CTRL, ALT, SHIFT, 1 taken or
	// skipped).
	CHECK(keysFor(Wasd, "camera_right") == std::vector<std::string>{"D"});
	CHECK(keysFor(Wasd, "follow") == std::vector<std::string>{"2"});
	CHECK(keyIndex("kp_plus") == keyIndex("KP_PLUS") && keyIndex("nope") == -1);
	for (const char* Name : KeyNames) CHECK(Name != nullptr);
}
