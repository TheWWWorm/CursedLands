#pragma once
// platform/discord_presence.gd: optional local Discord Rich Presence over the desktop client's IPC endpoint (a named
// pipe on Windows, a Unix socket elsewhere). The protocol client is one piece of code for every platform; a platform
// supplies only its Transport (CL-534: the Linux package had no client at all). Header only.
#include "EIFormats_modjson.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <cerrno>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace ei::discord {
// The public application ID packaged with the game (game/project.godot discord/application_id).
inline constexpr const char* PackagedApplicationId = "1561645781533069393";
// DiscordPresence._ready: EI_DISCORD_APP_ID (trimmed) is a developer override; empty means the packaged ID, so a stock
// launch needs no setup (AUD-b10ecb0).
inline std::string applicationId(std::string environment) {
	const auto first = environment.find_first_not_of(" \t\r\n");
	if (first == std::string::npos) return PackagedApplicationId;
	environment.erase(0, first);
	environment.erase(environment.find_last_not_of(" \t\r\n") + 1);
	return environment;
}
// DiscordPresence.valid_id: a snowflake of 17 to 20 digits.
inline bool validId(const std::string& id) {
	if (id.size() < 17 || id.size() > 20) return false;
	for (const char c : id)
		if (c < '0' || c > '9') return false;
	return true;
}

// DiscordPresence.ipc_paths: discord-ipc-0..9 under the pipe namespace on Windows; elsewhere under XDG_RUNTIME_DIR,
// TMPDIR, TMP, TEMP (absolute ones, once each), then /tmp, each also in the Flatpak client's app/com.discordapp.Discord.
inline std::vector<std::string> ipcPaths(bool windows, const std::function<std::string(const char*)>& environment) {
	std::vector<std::string> paths;
	if (windows) {
		for (int i = 0; i < 10; ++i) paths.push_back("\\\\.\\pipe\\discord-ipc-" + std::to_string(i));
		return paths;
	}
	std::vector<std::string> roots;
	const auto add = [&roots](std::string root) {
		while (root.size() > 1 && root.back() == '/') root.pop_back();
		for (const std::string& r : roots)
			if (r == root) return;
		roots.push_back(root);
	};
	for (const char* key : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"}) {
		const std::string value = environment ? environment(key) : std::string();
		if (!value.empty() && value[0] == '/') add(value);
	}
	add("/tmp");
	for (const std::string& root : roots)
		for (const std::string& folder : {root, root + "/app/com.discordapp.Discord"})
			for (int i = 0; i < 10; ++i) paths.push_back(folder + "/discord-ipc-" + std::to_string(i));
	return paths;
}

// A JSON string literal.
inline std::string jsonString(const std::string& text) {
	std::string out = "\"";
	for (const unsigned char c : text) {
		if (c == '"' || c == '\\') { out += '\\'; out += char(c); }
		else if (c == '\n') out += "\\n";
		else if (c == '\r') out += "\\r";
		else if (c == '\t') out += "\\t";
		else if (c < 0x20) { char hex[8]; std::snprintf(hex, sizeof hex, "\\u%04x", c); out += hex; }
		else out += char(c);
	}
	return out + "\"";
}

// What a platform supplies: its endpoint, non-blocking.
struct Transport {
	virtual ~Transport() = default;
	virtual bool open(const std::string& path) = 0;
	virtual bool isOpen() const = 0;
	// The bytes taken, 0 when it would block, -1 on a failure.
	virtual long write(const uint8_t* data, size_t size) = 0;
	// Appends up to `limit` waiting bytes: their count, 0 when none wait, -1 when closed or failed.
	virtual long read(std::vector<uint8_t>& into, size_t limit) = 0;
	virtual void close() = 0;
};

// DiscordPresence.activity_text: at most 128 bytes of UTF-8, cut on a character boundary.
inline std::string activityText(std::string s) {
	if (s.size() <= 128) return s;
	size_t n = 128;
	while (n > 0 && (uint8_t(s[n]) & 0xC0) == 0x80) --n;
	s.resize(n);
	return s;
}
// What the game is doing, as each seat reads it (DiscordPresence.current_activity).
struct Scene {
	enum class Kind { Menu, Campaign, Trials } kind = Kind::Menu;
	bool coop = false, lmp = false, paused = false, online = false;
	std::string zone;   // the zone's title (campaign)
	int round = 0;      // Trials: the run's wave
	std::string stage;  // Trials: fight, won, lost or another (preparation)
};
struct Activity { std::string details, state; };
// current_activity: Main menu; Campaign, Co-op campaign or Multiplayer with the zone (and Paused); Trials of the Allods
// with the round and its phase. AUD-5aa164d: the port said the zone only for a host's campaign and Main menu for
// everything else (Trials, a guest's campaign). `t` translates a remake text, `arena` a Trials one (English keys).
inline Activity activityFor(const Scene& s, const std::function<std::string(const char*)>& t,
	const std::function<std::string(const char*)>& arena) {
	Activity a;
	if (s.kind == Scene::Kind::Campaign) {
		a.details = t(s.lmp ? "Multiplayer" : s.coop ? "Co-op campaign" : "Campaign");
		a.state = s.zone;
		if (s.paused) a.state = (a.state.empty() ? std::string() : a.state + " \xC2\xB7 ") + t("Paused");
	} else if (s.kind == Scene::Kind::Trials) {
		a.details = arena("Trials of the Allods");
		if (s.online) a.details += " \xC2\xB7 " + t("Multiplayer");
		std::string round = arena("Round %d");
		const size_t at = round.find("%d");
		if (at != std::string::npos) round.replace(at, 2, std::to_string(s.round));
		const char* phase = s.stage == "fight" ? "Battle" : s.stage == "won" ? "Victory" : s.stage == "lost" ? "Defeat" : "Preparation";
		a.state = round + " \xC2\xB7 " + arena(phase);
	} else {
		a.details = t("Main menu");
	}
	a.details = activityText(a.details);
	a.state = activityText(a.state);
	return a;
}

// DiscordPresence._process: the handshake, READY, PING/PONG and SET_ACTIVITY, the same on every platform.
struct Client {
	static constexpr uint32_t MaxPayload = 65528;
	static constexpr double RetrySeconds = 30.0, ReadySeconds = 10.0, UpdateSeconds = 15.0;
	double nextConnect = 0.0, connectedAt = 0.0, lastSend = -1000.0;
	bool ready = false;
	int nonce = 0;
	std::string sent;  // the activity last sent (details, then state)
	std::vector<uint8_t> incoming, outgoing;
	int connects = 0, activities = 0;  // counters for checks

	void disconnect(Transport& t) {
		t.close();
		ready = false;
		incoming.clear();
		outgoing.clear();
		sent.clear();
		lastSend = -1000.0;
	}
	bool frame(Transport& t, uint32_t op, const uint8_t* payload, size_t size) {
		if (size > MaxPayload || outgoing.size() + size + 8 > MaxPayload + 8) { disconnect(t); return false; }
		const uint32_t header[2] = {op, uint32_t(size)};
		const uint8_t* h = reinterpret_cast<const uint8_t*>(header);
		outgoing.insert(outgoing.end(), h, h + sizeof header);
		outgoing.insert(outgoing.end(), payload, payload + size);
		return true;
	}
	bool frame(Transport& t, uint32_t op, const std::string& json) {
		return frame(t, op, reinterpret_cast<const uint8_t*>(json.data()), json.size());
	}
	void flush(Transport& t) {
		if (outgoing.empty() || !t.isOpen()) return;
		const long n = t.write(outgoing.data(), outgoing.size());
		if (n > 0) outgoing.erase(outgoing.begin(), outgoing.begin() + n);
		else if (n < 0) disconnect(t);
	}
	// _activity: SET_ACTIVITY with the details and state (no details: none, which clears it).
	void activity(Transport& t, const std::string& details, int64_t start, int64_t pid, const std::string& state = std::string()) {
		const std::string shown = details.empty() ? std::string("null")
			: "{\"details\":" + jsonString(details) + (state.empty() ? std::string() : ",\"state\":" + jsonString(state))
				+ ",\"timestamps\":{\"start\":" + std::to_string(start) + "}}";
		frame(t, 1, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(pid) + ",\"activity\":" + shown +
			"},\"nonce\":" + jsonString(std::to_string(++nonce)) + "}");
		++activities;
	}
	// The option turned off or the game closing: clear the activity, then close.
	void stop(Transport& t, int64_t pid) {
		if (!t.isOpen()) return;
		if (ready) activity(t, std::string(), 0, pid);
		flush(t);
		disconnect(t);
	}
	// One tick (about once a second): `details` is what the activity should say.
	void tick(Transport& t, const std::vector<std::string>& paths, double now, bool enabled, const std::string& appId,
		const std::string& details, int64_t start, int64_t pid) {
		tick(t, paths, now, enabled, appId, Activity{details, std::string()}, start, pid);
	}
	void tick(Transport& t, const std::vector<std::string>& paths, double now, bool enabled, const std::string& appId,
		const Activity& shown, int64_t start, int64_t pid) {
		const std::string& details = shown.details;
		const std::string wanted = shown.details + '\x1f' + shown.state;
		if (!enabled || !validId(appId)) { stop(t, pid); return; }
		if (!t.isOpen()) {
			if (now < nextConnect) return;
			nextConnect = now + RetrySeconds;
			for (const std::string& path : paths)
				if (t.open(path)) break;
			if (!t.isOpen()) return;
			++connects;
			connectedAt = now;
			ready = false;
			incoming.clear();
			outgoing.clear();
			sent.clear();
			frame(t, 0, "{\"v\":1,\"client_id\":" + jsonString(appId) + "}");
		}
		flush(t);
		if (!t.isOpen()) return;
		if (t.read(incoming, MaxPayload + 8 + 1 - incoming.size()) < 0 || incoming.size() > MaxPayload + 8) { disconnect(t); return; }
		while (incoming.size() >= 8) {
			uint32_t header[2];
			std::memcpy(header, incoming.data(), sizeof header);
			const uint32_t op = header[0], size = header[1];
			if (size > MaxPayload) { disconnect(t); return; }
			if (incoming.size() < size_t(size) + 8) break;
			const std::vector<uint8_t> payload(incoming.begin() + 8, incoming.begin() + 8 + size);
			incoming.erase(incoming.begin(), incoming.begin() + 8 + size);
			if (op == 3) { if (!frame(t, 4, payload.data(), payload.size())) return; }  // PING: PONG
			else if (op == 1) {
				modjson::Value message;
				if (!modjson::parse(std::string(payload.begin(), payload.end()), message) || !message.isObject()) { disconnect(t); return; }
				const modjson::Value* event = message.get("evt");
				if (event && event->isString() && event->string == "READY") ready = true;
				else if (event && event->isString() && event->string == "ERROR") { disconnect(t); return; }
			}
			else { disconnect(t); return; }  // CLOSE (2) or unknown
		}
		if (!ready && now - connectedAt > ReadySeconds) { disconnect(t); return; }
		if (ready && wanted != sent && now - lastSend >= UpdateSeconds) {
			activity(t, details, start, pid, shown.state);
			sent = wanted;
			lastSend = now;
		}
		flush(t);
	}
};

#if !defined(_WIN32)
// The Unix endpoint: a stream socket at the path, non-blocking.
struct UnixSocketTransport : Transport {
	int fd = -1;
	bool open(const std::string& path) override {
		close();
		sockaddr_un address{};
		if (path.size() >= sizeof address.sun_path) return false;
		const int s = ::socket(AF_UNIX, SOCK_STREAM, 0);
		if (s < 0) return false;
		address.sun_family = AF_UNIX;
		std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
		if (::connect(s, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) { ::close(s); return false; }
		const int flags = ::fcntl(s, F_GETFL, 0);
		if (flags < 0 || ::fcntl(s, F_SETFL, flags | O_NONBLOCK) != 0) { ::close(s); return false; }
		fd = s;
		return true;
	}
	bool isOpen() const override { return fd >= 0; }
	long write(const uint8_t* data, size_t size) override {
#if defined(MSG_NOSIGNAL)
		const long n = long(::send(fd, data, size, MSG_NOSIGNAL));
#else
		const long n = long(::send(fd, data, size, 0));
#endif
		if (n >= 0) return n;
		return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1;
	}
	long read(std::vector<uint8_t>& into, size_t limit) override {
		if (limit == 0) return 0;
		const size_t at = into.size();
		into.resize(at + limit);
		const long n = long(::recv(fd, into.data() + at, limit, 0));
		into.resize(at + (n > 0 ? size_t(n) : 0));
		if (n > 0) return n;
		if (n == 0) return -1;  // the client closed it
		return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1;
	}
	void close() override {
		if (fd >= 0) ::close(fd);
		fd = -1;
	}
	~UnixSocketTransport() override { close(); }
};
#endif
}  // namespace ei::discord
