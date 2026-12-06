// The developer console's words, catalog and script allowlist (EIFormats_console.h).
#include "../EIFormats_console.h"
#include "ei_test.h"

using namespace ei::console;

EI_TEST_CASE(testConsoleWords, "console words") {
	CHECK(words("teleport 1 2").size() == 3);
	CHECK(words("zones \"North Forest\"")[1] == "North Forest");
	CHECK(words("zones \"a\\\"b\"")[1] == "a\"b");
	CHECK(words("zones \"open").empty());
	CHECK(words("   ").empty());
}

EI_TEST_CASE(testConsoleCatalog, "console catalog") {
	CHECK(rows().size() == 28);  // reload_textures (CL-204)
	// The commands and every script call (ConsoleCatalog.help_rows).
	CHECK(helpRows("").size() == rows().size() + reads().size() + writes().size());
	CHECK(helpRows("teleport").size() >= 1);
	CHECK(helpRows("no such thing").empty());
	const auto t = candidates("te", 2);
	CHECK(t.size() == 1 && t[0].text == "teleport");
	// An empty line offers the commands (at most 16), never a script call.
	const auto root = candidates("", 0);
	CHECK(root.size() == 16);
	for (const Candidate& c : root) CHECK(!reads().count(c.text) && !writes().count(c.text));
	// The script calls are in the help, with their arguments in the player's words.
	const auto heal = helpRows("@BlockUnit");
	CHECK(heal.size() == 1 && heal[0].syntax == "@BlockUnit(unit, number)");
	const auto gsget = helpRows("#GSGetVar", [](const std::string& s) { return s == "number" ? std::string("Zahl") : s; });
	CHECK(gsget.size() == 1 && gsget[0].syntax == "#GSGetVar(Zahl, text)");
	CHECK(hint("teleport 1 2").find("teleport x y [target]") == 0);
	CHECK(hint("@GiveMoney(0,").find("@GiveMoney(number, number)") == 0);
	CHECK(hint("nonsense").find("Tab: complete") == 0);
}

EI_TEST_CASE(testConsoleCandidates, "console suggestions at the caret, as ConsoleCatalog.candidates") {
	LiveData live;
	live.variables = {{"console_probe", "42.0"}, {"gtime", "6.0"}};
	live.unitIds = {{"1007", "Zak"}, {"1008", "Wolf"}};
	live.unitNames = {{"hero", "Zak"}, {"wolf one", "Wolf"}};
	live.zones = {{"gz1g", "Ingos"}, {"gz2g", "Ingos 2"}, {"bz1g", "Village"}};
	live.files = {"commands.txt", "note.log"};
	const auto find = [&](const std::string& text, size_t caret, const std::string& name) {
		for (const Candidate& c : candidates(text, caret, live)) if (c.text == name) return c;
		return Candidate();
	};
	// The command with its argument space; a command without arguments has none.
	CHECK(find("he", 2, "heal").insert == "heal ");
	CHECK(find("sta", 3, "status").insert == "status");
	// The text after the caret stays.
	const std::string give = "give 0 mo 7";
	Candidate row = find(give, 9, "money");
	CHECK(row.insert == "money" && give.substr(row.end) == " 7" && row.start == 7);
	// Live values and quotes.
	CHECK(find("getvar 0 console_", 17, "console_probe").help.find("42.0") != std::string::npos);
	row = find("@GSSetVar(0,\"console_\")", 20, "console_probe");
	CHECK(row.start == 13 && row.insert == "console_probe");
	// A nested read with the caret between its brackets; no writes below the root or in a read.
	row = find("#HP(GetObj)", 10, "GetObjectByName");
	CHECK(row.insert == "GetObjectByName()" && row.offset == std::string("GetObjectByName(").size());
	row = find("#HP(GetObj(1))", 10, "GetObjectByName");
	CHECK(row.insert == "GetObjectByName");
	CHECK(find("#GSSet", 6, "GSSetVar").text.empty());
	CHECK(find("@HP(GSSet", 9, "GSSetVar").text.empty());
	CHECK(find("@God", 4, "GodMode").insert == "GodMode()");
	CHECK(find("$Get", 4, "GetMoney").insert == "GetMoney()");
	CHECK(candidates("#GetMoney(0)", 12, live).empty());
	// Each command's arguments.
	const auto god = candidates("god o", 5, live);
	CHECK(god.size() == 2 && god[0].text == "off" && god[1].text == "on");
	CHECK(find("travel gz1", 10, "gz1g").help == "Ingos");
	CHECK(find("travel gz1", 10, "bz1g").text.empty());
	CHECK(find("give ", 5, "0").text == "0");
	CHECK(find("give 0 ", 7, "exp").text == "exp");
	CHECK(find("time 12 ", 8, "freeze").text == "freeze");
	CHECK(find("console ", 8, "f").text == "f");
	CHECK(find("cursor ", 7, "on").text == "on");
	CHECK(find("exec ", 5, "commands.txt").text == "commands.txt");
	CHECK(find("exec ", 5, "note.log").text.empty());
	// The party words first, then the units; teleport has no party.
	const auto heal = candidates("heal ", 5, live);
	CHECK(heal[0].text == "hero" && heal[1].text == "party" && heal[2].text == "selected" && heal[3].text == "1007");
	CHECK(find("teleport 1 2 ", 13, "party").text.empty());
	CHECK(find("teleport 1 2 ", 13, "1007").help == "Zak");
	CHECK(find("teleport 1 ", 11, "hero").text.empty());
	// A name with a space in a quoted script argument, as typed.
	CHECK(find("#HP(GetObjectByName(\"wo", 23, "wolf one").insert == "wolf one");
	// A name with a space among plain words is quoted.
	LiveData spaced;
	spaced.variables = {{"a b", "1"}};
	const auto quoted = candidates("getvar 0 a", 10, spaced);
	CHECK(quoted.size() == 1 && quoted[0].insert == "\"a b\"");
	CHECK(naturalLess("gz2g", "gz10g") && !naturalLess("gz10g", "gz2g") && naturalLess("Abc", "abd"));
}

EI_TEST_CASE(testConsoleScriptAllowlist, "console script allowlist") {
	CHECK(validScript("GetMoney(0)", false));
	CHECK(validScript("Add(HP(GetLeader(0)),2)", false));
	CHECK(validScript("GSSetVar(0,\"x\",1)", true));
	// A write only at the root of an @ line, and never in a # read.
	CHECK(!validScript("GSSetVar(0,\"x\",1)", false));
	CHECK(!validScript("Add(GSSetVar(0,\"x\",1),1)", true));
	// CL-210: a builtin the console lists no signature for goes to the script machine, as in the original.
	CHECK(validScript("LeaveToZone(\"gz2g\",1)", true));
	CHECK(validScript("Add(Random(5),1)", false));
	CHECK(validScript("AddMob(\"quests/a.mob\")", true) && validScript("GetWorldTime()", false));
	CHECK(!validScript("LeaveToZone(\"gz2g\",)", true));
	// Unbalanced text, a bare name.
	CHECK(!validScript("GetMoney(0", false));
	CHECK(!validScript("GetMoney(0))", false));
	CHECK(!validScript("GSSetVar(0,\"x", true));
	CHECK(!validScript("GetMoney", false));
	std::string deep;
	for (int i = 0; i < 17; ++i) deep += "Not(";
	deep += "1";
	for (int i = 0; i < 17; ++i) deep += ")";
	CHECK(!validScript(deep, false));
	// $ reads and the number of arguments (ConsoleCommands.READS, WRITES, _valid).
	CHECK(validScript("\"console probe\"", false));
	CHECK(validScript("IsEqualString(\"a\",\"b\")", false));
	CHECK(validScript("GetWorldTime()", false));
	CHECK(validScript("BlockUnit(GetObjectByName(\"hero\"),1)", true));
	CHECK(!validScript("GSSetVar(0,\"x\")", true));
	CHECK(!validScript("Add(1)", false));
	CHECK(!validScript("Add(1,2,3)", false));
	CHECK(!validScript("GetWorldTime(1)", false));
	CHECK(!validScript("Add(1,2) garbage", false));
	CHECK(!validScript("Add(1,2)Add(3,4)", false));
	CHECK(!validScript("1 2", false));
	CHECK(!validScript("1e100", false));
	CHECK(!validScript("\"unterminated", false));
	CHECK(validScript("AddPartyMember(0)", true));  // unknown to the console: the machine decides (CL-210)
	CHECK(validFileName("variables.txt"));
	CHECK(!validFileName("../x"));
	CHECK(!validFileName("a/b"));
	CHECK(!validFileName("c:x"));
}

EI_TEST_CASE(testConsoleCursorMapPoint, "console cursor: map metres truncated inside the map, as game_console.gd") {
	double x = -1, y = -1;
	CHECK(cursorMapPoint(12.34567, 0.0009, 256, 256, x, y) && x == std::floor(12345.67) / 1000.0 && y == 0.0);
	// Truncated, not rounded: a point just inside the far edge prints inside it (before: %.3f printed 256.000).
	CHECK(cursorMapPoint(255.9996, 255.9999, 256, 256, x, y) && x == 255.999 && y == 255.999);
	CHECK(!cursorMapPoint(256.0, 10, 256, 256, x, y));
	CHECK(!cursorMapPoint(10, 256.0, 256, 256, x, y));
	CHECK(!cursorMapPoint(-0.0001, 10, 256, 256, x, y));
	CHECK(!cursorMapPoint(10, std::nan(""), 256, 256, x, y));
}
