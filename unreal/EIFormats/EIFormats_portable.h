#pragma once
// GitHub #372, option "portable_saves": saves, settings and imported game files are kept in the game's folder
// instead of the user profile, so they stay with the game when Windows is reinstalled or the folder is moved.
//
// The choice cannot be stored in the options file: that file is one of the files that move. A small marker beside
// the game's Saved folder holds it. Files move only at the next start, before the game opens any of them
// (CursedLandsEarly): the marker says Entering or Leaving until every file has been copied, so an interrupted copy
// runs again and a failed one leaves the player on the files they had.
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace ei::portable {
namespace fs = std::filesystem;

constexpr const char* MarkerName = "portable-saves.txt";
enum class State { Off, Entering, On, Leaving };
struct Marker {
	State state = State::Off;
	std::string saved;  // On: where the Saved folder was at the last start, UTF-8
};

inline std::string utf8(const fs::path& p) {
	const auto text = p.generic_u8string();
	return std::string(text.begin(), text.end());
}
inline fs::path savedDir(const fs::path& home) { return home / "Saved"; }

inline bool readText(const fs::path& file, std::string& out) {
	std::ifstream in(file, std::ios::binary);
	if (!in) return false;
	out.assign(std::istreambuf_iterator<char>(in), {});
	return !in.bad();
}
// Written beside the file and renamed over it: a full disk or a crash leaves the old text whole.
inline bool writeText(const fs::path& file, const std::string& text) {
	std::error_code ec;
	fs::create_directories(file.parent_path(), ec);
	fs::path temp = file;
	temp += ".part";
	{
		std::ofstream out(temp, std::ios::binary | std::ios::trunc);
		out << text;
		out.close();
		if (!out) {
			fs::remove(temp, ec);
			return false;
		}
	}
	fs::rename(temp, file, ec);
	if (!ec) return true;
	std::error_code ignored;
	fs::remove(temp, ignored);
	return false;
}

inline Marker readMarker(const fs::path& home) {
	Marker m;
	std::string text;
	if (!readText(home / MarkerName, text)) return m;
	const size_t end = text.find('\n');
	std::string word = text.substr(0, end);
	if (!word.empty() && word.back() == '\r') word.pop_back();
	// An empty or hand-made marker is a player asking for the folder to be portable.
	m.state = word == "on" ? State::On : word == "leaving" ? State::Leaving : State::Entering;
	if (end != std::string::npos) m.saved = text.substr(end + 1);
	while (!m.saved.empty() && (m.saved.back() == '\n' || m.saved.back() == '\r')) m.saved.pop_back();
	return m;
}
inline bool writeMarker(const fs::path& home, const Marker& m) {
	if (m.state == State::Off) {
		std::error_code ec;
		fs::remove(home / MarkerName, ec);
		return !ec;
	}
	const char* word = m.state == State::On ? "on" : m.state == State::Leaving ? "leaving" : "entering";
	return writeText(home / MarkerName, std::string(word) + "\n" + m.saved + "\n");
}

// What the Options row shows: the choice that holds from the next start.
inline bool wanted(const fs::path& home) {
	const State s = readMarker(home).state;
	return s == State::Entering || s == State::On;
}
// The row was changed. False: the game's folder cannot be written, and nothing changed.
inline bool request(const fs::path& home, bool on) {
	Marker m = readMarker(home);
	if (on == (m.state == State::Entering || m.state == State::On)) return true;
	// Back to the state in force: no file has moved yet.
	m.state = on ? (m.state == State::Leaving ? State::On : State::Entering) : (m.state == State::On ? State::Leaving : State::Off);
	return writeMarker(home, m);
}

// Text with every path under `from` pointing under `to`. Either slash matches, and case does not count on Windows.
inline std::string rebase(const std::string& text, std::string from, std::string to) {
	const auto trim = [](std::string& s) { while (!s.empty() && (s.back() == '/' || s.back() == '\\')) s.pop_back(); };
	trim(from);
	trim(to);
	const auto fold = [](char c) {
#ifdef _WIN32
		if (c >= 'A' && c <= 'Z') return char(c - 'A' + 'a');
#endif
		return c == '\\' ? '/' : c;
	};
	std::string out;
	for (size_t i = 0; i < text.size();) {
		bool match = !from.empty() && text.size() - i >= from.size();
		for (size_t k = 0; match && k < from.size(); ++k) match = fold(text[i + k]) == fold(from[k]);
		// A whole folder name, at the start of a value: not "Saved2", nor the tail of a longer path.
		if (match && i + from.size() < text.size()) match = std::string("/\\\r\n").find(text[i + from.size()]) != std::string::npos;
		if (match && i > 0) match = text[i - 1] == '=' || text[i - 1] == '\n';
		if (match) {
			out += to;
			i += from.size();
		} else {
			out += text[i++];
		}
	}
	return out;
}
// The files that name folders absolutely: game files imported into the Saved folder are found through them.
inline bool rebaseRoots(const fs::path& saved, const std::string& from) {
	bool ok = true;
	for (const char* name : {"EICampaignRoots.cfg", "EIOptions-GameFolder.txt", "Config/EIWikiRoots.txt"}) {
		std::string text;
		if (!readText(saved / name, text)) continue;
		const std::string next = rebase(text, from, utf8(saved));
		if (next != text) ok &= writeText(saved / name, next);
	}
	return ok;
}

// Every file of `from` in `to`, `from` being the profile the player last used. A different save already there is
// moved to Replaced, never lost; files only `to` has stay. False at the first file that could not be copied.
inline bool copyProfile(const fs::path& from, const fs::path& to) {
	std::error_code ec;
	if (!fs::exists(from, ec)) {
		if (ec) return false;
		fs::create_directories(to, ec);
		return !ec;
	}
	fs::create_directories(to, ec);
	if (ec) return false;
	fs::recursive_directory_iterator it(from, ec), end;
	for (; !ec && it != end; it.increment(ec)) {
		const fs::path relative = it->path().lexically_relative(from);
		const std::string top = utf8(*relative.begin());
		std::error_code fileError;
		if (it->is_directory(fileError)) {
			// What this start or the next writes anew, and the engine's test output.
			if (top == "Logs" || top == "Crashes" || top == "Automation") it.disable_recursion_pending();
			continue;
		}
		if (!it->is_regular_file(fileError)) continue;
		const fs::path target = to / relative;
		const auto size = fs::file_size(it->path(), fileError);
		const auto time = fs::last_write_time(it->path(), fileError);
		if (fileError) return false;
		if (fs::exists(target, fileError)) {
			std::error_code same;
			if (fs::file_size(target, same) == size && fs::last_write_time(target, same) == time && !same) continue;
			if (top == "SaveGames") {
				fs::path kept = to / "Replaced" / relative;
				for (int n = 2; fs::exists(kept, same); ++n) kept = to / ("Replaced " + std::to_string(n)) / relative;
				fs::create_directories(kept.parent_path(), fileError);
				fs::rename(target, kept, fileError);
				if (fileError) return false;
			}
		}
		fs::create_directories(target.parent_path(), fileError);
		fs::path temp = target;
		temp += ".part";
		fs::copy_file(it->path(), temp, fs::copy_options::overwrite_existing, fileError);
		if (!fileError) fs::last_write_time(temp, time, fileError);
		if (!fileError) fs::rename(temp, target, fileError);
		if (fileError) {
			std::error_code ignored;
			fs::remove(temp, ignored);
			return false;
		}
	}
	return !ec && rebaseRoots(to, utf8(from));
}

struct Start {
	bool portable = false;  // use home / "Saved"
	bool failed = false;    // the files could not be copied; the player stays where they were
};
// At startup, before any file of the profile is opened. userSaved: the user profile's Saved folder.
inline Start start(const fs::path& home, const fs::path& userSaved) {
	const Marker m = readMarker(home);
	const fs::path here = savedDir(home);
	const Marker on{State::On, utf8(here)};
	Start s;
	switch (m.state) {
	case State::Off:
		return s;
	case State::Entering:
		s.portable = copyProfile(userSaved, here) && writeMarker(home, on);
		s.failed = !s.portable;
		if (s.failed) writeMarker(home, {});
		return s;
	case State::Leaving:
		s.failed = !copyProfile(here, userSaved);
		if (!s.failed) return writeMarker(home, {}), s;
		s.portable = true;
		writeMarker(home, on);
		return s;
	case State::On:
		s.portable = true;
		// The folder was moved, or its drive has another letter.
		if (!m.saved.empty() && m.saved != on.saved && !rebaseRoots(here, m.saved)) return s;
		if (m.saved != on.saved) writeMarker(home, on);
		return s;
	}
	return s;
}
}  // namespace ei::portable
