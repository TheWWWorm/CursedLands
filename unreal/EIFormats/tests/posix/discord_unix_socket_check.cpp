// CL-534: the Linux package's Discord activity. A stand-in Discord client listens on a real Unix socket at
// $XDG_RUNTIME_DIR/discord-ipc-0; the shared ei::discord::Client, through UnixSocketTransport (what the Linux
// game uses), connects, sends the handshake, takes READY and sends SET_ACTIVITY, then clears it when turned off.
// Built and run on Linux (natively or in WSL) by tools/tests/test_discord_unix_socket.py; exit 0 on success.
#include "../../EIFormats_discord.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
	std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok) ++failures;
}
// One frame from the socket (blocking, with a short wait).
bool readFrame(int fd, uint32_t& op, std::string& text) {
	uint32_t header[2];
	size_t got = 0;
	for (int tries = 0; got < 8 && tries < 200; ++tries) {
		const ssize_t n = ::recv(fd, reinterpret_cast<char*>(header) + got, 8 - got, MSG_DONTWAIT);
		if (n > 0) got += size_t(n);
		else if (n == 0) return false;
		else ::usleep(5000);
	}
	if (got < 8) return false;
	op = header[0];
	text.assign(header[1], '\0');
	got = 0;
	for (int tries = 0; got < header[1] && tries < 200; ++tries) {
		const ssize_t n = ::recv(fd, &text[got], header[1] - got, MSG_DONTWAIT);
		if (n > 0) got += size_t(n);
		else if (n == 0) return false;
		else ::usleep(5000);
	}
	return got == header[1];
}
void writeFrame(int fd, uint32_t op, const std::string& text) {
	const uint32_t header[2] = {op, uint32_t(text.size())};
	std::string bytes(reinterpret_cast<const char*>(header), 8);
	bytes += text;
	(void)::send(fd, bytes.data(), bytes.size(), 0);
}
}

int main() {
	char folder[] = "/tmp/ei-discord-XXXXXX";
	if (!::mkdtemp(folder)) return 2;
	const std::string root = folder;
	const std::string path = root + "/discord-ipc-0";
	const int server = ::socket(AF_UNIX, SOCK_STREAM, 0);
	sockaddr_un address{};
	address.sun_family = AF_UNIX;
	std::snprintf(address.sun_path, sizeof address.sun_path, "%s", path.c_str());
	if (server < 0 || ::bind(server, reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 || ::listen(server, 1) != 0) return 2;

	const auto paths = ei::discord::ipcPaths(false, [&root](const char* key) { return std::string(key) == "XDG_RUNTIME_DIR" ? root : std::string(); });
	check(!paths.empty() && paths[0] == path, "the first endpoint is $XDG_RUNTIME_DIR/discord-ipc-0");
	ei::discord::UnixSocketTransport transport;
	ei::discord::Client client;
	const std::string id = ei::discord::PackagedApplicationId;
	client.tick(transport, paths, 0.0, true, id, "Ruins", 100, 42);
	check(transport.isOpen(), "the game connects to the socket");
	const int peer = ::accept(server, nullptr, nullptr);
	uint32_t op = 99;
	std::string text;
	check(peer >= 0 && readFrame(peer, op, text) && op == 0 && text == "{\"v\":1,\"client_id\":\"" + id + "\"}", "the handshake arrives");
	writeFrame(peer, 1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{\"v\":1}}");
	::usleep(20000);
	client.tick(transport, paths, 1.0, true, id, "Ruins", 100, 42);
	check(client.ready, "READY is taken");
	check(readFrame(peer, op, text) && op == 1 && text.find("\"cmd\":\"SET_ACTIVITY\"") != std::string::npos &&
		text.find("\"details\":\"Ruins\"") != std::string::npos && text.find("\"pid\":42") != std::string::npos, "SET_ACTIVITY arrives");
	writeFrame(peer, 3, "{\"n\":7}");
	::usleep(20000);
	client.tick(transport, paths, 2.0, true, id, "Ruins", 100, 42);
	check(readFrame(peer, op, text) && op == 4 && text == "{\"n\":7}", "PING is answered with PONG");
	client.tick(transport, paths, 3.0, false, id, "Ruins", 100, 42);
	check(!transport.isOpen() && readFrame(peer, op, text) && op == 1 && text.find("\"activity\":null") != std::string::npos,
		"turning it off clears the activity and closes");
	// The stand-in going away closes the game's side on its next read.
	ei::discord::Client again;
	again.tick(transport, paths, 100.0, true, id, "Ruins", 100, 42);
	const int second = ::accept(server, nullptr, nullptr);
	::close(second);
	::usleep(20000);
	again.tick(transport, paths, 101.0, true, id, "Ruins", 100, 42);
	check(!transport.isOpen(), "a closed peer closes the client");
	::close(peer);
	::close(server);
	::unlink(path.c_str());
	::rmdir(folder);
	return failures == 0 ? 0 : 1;
}
