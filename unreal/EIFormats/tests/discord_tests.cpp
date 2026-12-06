#include "../EIFormats_discord.h"
#include <cstring>
#include "ei_test.h"

// AUD-b10ecb0: the Discord activity option says no setup is needed, so a launch without EI_DISCORD_APP_ID must use
// the packaged application ID (Godot discord_presence.gd); the variable stays a developer override.
EI_TEST_CASE(testDiscordApplicationId, "discord activity uses the packaged application id without setup") {
	using namespace ei::discord;
	CHECK(applicationId("") == PackagedApplicationId);
	CHECK(applicationId("  \t") == PackagedApplicationId);
	CHECK(validId(applicationId("")));
	CHECK(applicationId(" 123456789012345678 ") == "123456789012345678");
	CHECK(validId("12345678901234567") && validId("12345678901234567890"));
	CHECK(!validId("1234567890123456") && !validId("123456789012345678901") && !validId("12345678901234567a"));
	CHECK(!validId(applicationId("not-a-snowflake")));
}

namespace {
// A Discord desktop client in memory: what the game wrote, and what it answers.
struct FakeEndpoint : ei::discord::Transport {
	std::string accept;  // the one path that exists
	bool open_ = false;
	std::vector<uint8_t> written, answer;
	bool open(const std::string& path) override { open_ = path == accept; return open_; }
	bool isOpen() const override { return open_; }
	long write(const uint8_t* data, size_t size) override { written.insert(written.end(), data, data + size); return long(size); }
	long read(std::vector<uint8_t>& into, size_t limit) override {
		const size_t n = answer.size() < limit ? answer.size() : limit;
		into.insert(into.end(), answer.begin(), answer.begin() + n);
		answer.erase(answer.begin(), answer.begin() + n);
		return long(n);
	}
	void close() override { open_ = false; }
	void reply(uint32_t op, const std::string& json) {
		const uint32_t h[2] = {op, uint32_t(json.size())};
		answer.insert(answer.end(), reinterpret_cast<const uint8_t*>(h), reinterpret_cast<const uint8_t*>(h) + 8);
		answer.insert(answer.end(), json.begin(), json.end());
	}
	// The frames written so far, as op and text.
	std::vector<std::pair<uint32_t, std::string>> frames() const {
		std::vector<std::pair<uint32_t, std::string>> out;
		for (size_t at = 0; at + 8 <= written.size();) {
			uint32_t h[2];
			std::memcpy(h, written.data() + at, 8);
			out.push_back({h[0], std::string(written.begin() + at + 8, written.begin() + at + 8 + h[1])});
			at += 8 + h[1];
		}
		return out;
	}
};
}

// CL-534: the IPC client is shared by every platform (the Linux package had none); Godot's ipc_paths order.
EI_TEST_CASE(testDiscordIpcPaths, "discord activity: the IPC endpoints per platform") {
	using namespace ei::discord;
	const auto windows = ipcPaths(true, nullptr);
	CHECK(windows.size() == 10 && windows[0] == R"(\\.\pipe\discord-ipc-0)" && windows[9] == R"(\\.\pipe\discord-ipc-9)");
	const auto env = [](const char* key) -> std::string {
		const std::string k = key;
		return k == "XDG_RUNTIME_DIR" ? "/run/user/1000/" : k == "TMPDIR" ? "relative/tmp" : k == "TMP" ? "/run/user/1000" : "";
	};
	const auto unix = ipcPaths(false, env);
	// /run/user/1000 once (TMP repeats it, TMPDIR is not absolute), then /tmp; each also the Flatpak folder.
	CHECK(unix.size() == 40);
	CHECK(unix[0] == "/run/user/1000/discord-ipc-0" && unix[10] == "/run/user/1000/app/com.discordapp.Discord/discord-ipc-0");
	CHECK(unix[20] == "/tmp/discord-ipc-0" && unix[39] == "/tmp/app/com.discordapp.Discord/discord-ipc-9");
}

EI_TEST_CASE(testDiscordActivityForEveryScene, "AUD-5aa164d: the activity names the menu, a campaign on either seat and Trials") {
	using namespace ei::discord;
	const auto t = [](const char* k) { return std::string("T:") + k; };
	const auto a = [](const char* k) { return std::string("A:") + k; };
	Scene menu;
	Activity x = activityFor(menu, t, a);
	CHECK(x.details == "T:Main menu" && x.state.empty());
	Scene camp;
	camp.kind = Scene::Kind::Campaign;
	camp.zone = "Gipat: Swamps";
	x = activityFor(camp, t, a);
	CHECK(x.details == "T:Campaign" && x.state == "Gipat: Swamps");
	camp.coop = true;  // a guest's campaign too (before: Main menu)
	CHECK(activityFor(camp, t, a).details == "T:Co-op campaign");
	camp.lmp = true;
	camp.paused = true;
	x = activityFor(camp, t, a);
	CHECK(x.details == "T:Multiplayer" && x.state == "Gipat: Swamps \xC2\xB7 T:Paused");
	Scene trials;  // before: Main menu
	trials.kind = Scene::Kind::Trials;
	trials.round = 7;
	trials.stage = "fight";
	x = activityFor(trials, t, [](const char* k) { return std::string(k) == "Round %d" ? std::string("Runde %d") : std::string("A:") + k; });
	CHECK(x.details == "A:Trials of the Allods" && x.state == "Runde 7 \xC2\xB7 A:Battle");
	trials.stage = "prepare";
	trials.online = true;
	x = activityFor(trials, t, a);
	CHECK(x.details == "A:Trials of the Allods \xC2\xB7 T:Multiplayer" && x.state.find("A:Preparation") != std::string::npos);
	trials.stage = "won"; CHECK(activityFor(trials, t, a).state.find("A:Victory") != std::string::npos);
	trials.stage = "lost"; CHECK(activityFor(trials, t, a).state.find("A:Defeat") != std::string::npos);
	// 128 bytes at most, on a character boundary.
	std::string longZone;
	for (int i = 0; i < 70; ++i) longZone += "\xD0\x96";  // 140 bytes of Cyrillic
	camp.zone = longZone;
	camp.paused = false;
	CHECK(activityFor(camp, t, a).state.size() == 128);
	// The state reaches the client and a change of state alone is sent.
	FakeEndpoint end;
	end.accept = "/tmp/discord-ipc-0";
	Client c;
	const auto paths = ipcPaths(false, nullptr);
	c.tick(end, paths, 1.0, true, PackagedApplicationId, Activity{"Campaign", "Ruins"}, 100, 42);
	end.reply(1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{}}");
	c.tick(end, paths, 2.0, true, PackagedApplicationId, Activity{"Campaign", "Ruins"}, 100, 42);
	auto f = end.frames();
	CHECK(f.size() == 2 && f[1].second.find("\"details\":\"Campaign\",\"state\":\"Ruins\"") != std::string::npos);
	c.tick(end, paths, 20.0, true, PackagedApplicationId, Activity{"Campaign", "Village"}, 100, 42);
	CHECK(end.frames().size() == 3 && end.frames()[2].second.find("\"state\":\"Village\"") != std::string::npos);
}

// AUD-c1532cc (Godot's fake peer sequence; the client was made one protocol for every platform by CL-534): READY split
// across two reads and late, then an ERROR and a reconnect, after which the same activity is sent again.
EI_TEST_CASE(testDiscordReadySplitAndReconnect, "AUD-c1532cc: a READY split across reads, an ERROR and a reconnect") {
	using namespace ei::discord;
	FakeEndpoint end;
	end.accept = "/tmp/discord-ipc-0";
	Client c;
	const auto paths = ipcPaths(false, nullptr);
	const std::string id = PackagedApplicationId;
	c.tick(end, paths, 0.0, true, id, "Ruins", 100, 42);
	end.reply(1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{}}");
	std::vector<uint8_t> rest(end.answer.begin() + 13, end.answer.end());
	end.answer.resize(13);  // the header and five bytes of the payload
	c.tick(end, paths, 4.0, true, id, "Ruins", 100, 42);
	CHECK(end.isOpen() && !c.ready && end.frames().size() == 1);  // half a frame: no activity yet
	end.answer = rest;
	c.tick(end, paths, 8.0, true, id, "Ruins", 100, 42);
	auto f = end.frames();
	CHECK(c.ready && f.size() == 2 && f[1].second.find("\"details\":\"Ruins\"") != std::string::npos);
	end.reply(1, "{\"evt\":\"ERROR\",\"data\":{\"code\":1000}}");
	c.tick(end, paths, 9.0, true, id, "Ruins", 100, 42);
	CHECK(!end.isOpen() && !c.ready);
	c.tick(end, paths, 39.0, true, id, "Ruins", 100, 42);  // the retry, 30 s after the first connect
	CHECK(end.isOpen() && c.connects == 2 && end.frames().size() == 3 && end.frames()[2].first == 0);
	end.reply(1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{}}");
	c.tick(end, paths, 40.0, true, id, "Ruins", 100, 42);
	f = end.frames();
	CHECK(f.size() == 4 && f[3].first == 1 && f[3].second.find("\"details\":\"Ruins\"") != std::string::npos);
}

EI_TEST_CASE(testDiscordClientProtocol, "discord activity: handshake, READY, PING and SET_ACTIVITY through any transport") {
	using namespace ei::discord;
	FakeEndpoint end;
	end.accept = "/tmp/discord-ipc-3";
	Client c;
	const auto paths = ipcPaths(false, nullptr);
	const std::string id = PackagedApplicationId;
	c.tick(end, paths, 1.0, true, id, "Ruins", 100, 42);
	CHECK(end.isOpen() && c.connects == 1);
	auto f = end.frames();
	CHECK(f.size() == 1 && f[0].first == 0 && f[0].second == std::string("{\"v\":1,\"client_id\":\"") + id + "\"}");
	// No activity before READY.
	c.tick(end, paths, 2.0, true, id, "Ruins", 100, 42);
	CHECK(end.frames().size() == 1);
	end.reply(1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{}}");
	end.reply(3, "{\"ping\":1}");
	c.tick(end, paths, 3.0, true, id, "Ruins \"East\"", 100, 42);
	f = end.frames();
	CHECK(c.ready && f.size() == 3 && f[1].first == 4 && f[1].second == "{\"ping\":1}");
	CHECK(f[2].first == 1 && f[2].second == "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":42,\"activity\":{\"details\":\"Ruins \\\"East\\\"\","
		"\"timestamps\":{\"start\":100}}},\"nonce\":\"1\"}");
	// The same details are not sent again; new ones wait 15 s after the last.
	c.tick(end, paths, 4.0, true, id, "Ruins \"East\"", 100, 42);
	c.tick(end, paths, 10.0, true, id, "Village", 100, 42);
	CHECK(end.frames().size() == 3);
	c.tick(end, paths, 18.5, true, id, "Village", 100, 42);
	CHECK(end.frames().size() == 4 && end.frames()[3].second.find("\"Village\"") != std::string::npos);
	// Off clears the activity and closes.
	c.tick(end, paths, 19.0, false, id, "Village", 100, 42);
	f = end.frames();
	CHECK(!end.isOpen() && f.size() == 5 && f[4].second.find("\"activity\":null") != std::string::npos);
	// No READY within 10 s, or an ERROR, closes; the retry waits 30 s.
	FakeEndpoint quiet;
	quiet.accept = paths[0];
	Client q;
	q.tick(quiet, paths, 0.0, true, id, "x", 0, 1);
	q.tick(quiet, paths, 10.5, true, id, "x", 0, 1);
	CHECK(!quiet.isOpen());
	q.tick(quiet, paths, 20.0, true, id, "x", 0, 1);
	CHECK(!quiet.isOpen() && q.connects == 1);
	q.tick(quiet, paths, 30.0, true, id, "x", 0, 1);
	CHECK(quiet.isOpen() && q.connects == 2);
	quiet.reply(1, "{\"evt\":\"ERROR\",\"data\":{\"code\":4000}}");
	q.tick(quiet, paths, 31.0, true, id, "x", 0, 1);
	CHECK(!quiet.isOpen());
	// A malformed payload or an oversized frame closes too.
	FakeEndpoint bad;
	bad.accept = paths[0];
	Client b;
	b.tick(bad, paths, 0.0, true, id, "x", 0, 1);
	bad.reply(1, "{not json");
	b.tick(bad, paths, 1.0, true, id, "x", 0, 1);
	CHECK(!bad.isOpen());
	// An invalid application ID never connects.
	FakeEndpoint none;
	none.accept = paths[0];
	Client n;
	n.tick(none, paths, 0.0, true, "not-an-id", "x", 0, 1);
	CHECK(!none.isOpen() && n.connects == 0);
}
