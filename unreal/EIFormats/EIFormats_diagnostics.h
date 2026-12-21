#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

// platform/crash_report.gd, performance_log.gd, ui/save_transfer.gd,
// platform/release_check.gd: their pure parts.
namespace ei::diagnostics {

constexpr int ClipLines = 200, FileLines = 5000;
constexpr const char* BackupFormat = "cursed-lands-saves-unreal";
constexpr int BackupLimit = 67108864;
constexpr int BackupMemberLimit = 1000;
// Base64 characters for `bytes` bytes, and whether a backup of `chars` characters can be imported again
// (Restore refuses more than BackupLimit): an export never reports success for a backup it cannot read.
inline long long base64Chars(long long bytes) { return 4 * ((bytes + 2) / 3); }
inline bool backupFits(long long chars) { return chars >= 0 && chars <= BackupLimit; }

// A marker's process number ("running_<pid>.cfg"), -1 when it is not one.
inline int markerPid(const std::string& file) {
	const std::string head = "running_", tail = ".cfg";
	if (file.size() <= head.size() + tail.size() || file.compare(0, head.size(), head) != 0 || file.compare(file.size() - tail.size(), tail.size(), tail) != 0) return -1;
	const std::string digits = file.substr(head.size(), file.size() - head.size() - tail.size());
	for (char c : digits)
		if (c < '0' || c > '9') return -1;
	return digits.size() > 9 ? -1 : std::atoi(digits.c_str());
}

// CrashReport.scan's verdict on a marker an earlier session left ("key=value" lines). "crash" offers the report; a
// session the system ended while it was paused in the background ("background"), or on a phone or handheld one closed
// from the recent-apps screen without the focus ("recent_apps", a swipe there can close the app before it is paused),
// is not a crash and is only noted in the log; "standby" is an unused simulation worker. A marker without a state
// (written before it had one) is a crash, as before.
inline std::string leftMarkerVerdict(const std::vector<std::string>& lines, bool handheld) {
	std::string state = "foreground", focus = "in";
	for (const std::string& l : lines) {
		if (l.compare(0, 6, "state=") == 0) state = l.substr(6);
		else if (l.compare(0, 6, "focus=") == 0) focus = l.substr(6);
	}
	while (!state.empty() && (state.back() == '\r' || state.back() == ' ')) state.pop_back();
	while (!focus.empty() && (focus.back() == '\r' || focus.back() == ' ')) focus.pop_back();
	if (state == "standby") return "standby";
	if (state != "foreground") return "background";
	if (handheld && focus == "out") return "recent_apps";
	return "crash";
}

// Whether a log is the session's: it holds the session's marker line. Unreal writes the category's verbosity
// between the category and the message ("LogEIDiagnostics: Display: session <id>"); a log without the
// verbosity (a Log-level category) still counts. Matching only the bare form left every crash report
// without the closed session's log (2026-11-14).
inline bool logHasSession(const std::string& text, const std::string& session) {
	if (session.empty()) return true;
	for (const char* head : {"LogEIDiagnostics: Display: session ", "LogEIDiagnostics: session "}) {
		const std::string marker = std::string(head) + session;
		for (size_t at = text.find(marker); at != std::string::npos; at = text.find(marker, at + 1)) {
			const size_t end = at + marker.size();
			// The whole identifier: a longer one that starts with it is another session.
			if (end == text.size() || text[end] == '\r' || text[end] == '\n' || text[end] == ' ') return true;
		}
	}
	return false;
}

// PerformanceLog.FRAME_BUCKET_US, in milliseconds.
inline const std::array<double, 12>& buckets() {
	static const std::array<double, 12> b = {8.334, 11.112, 16.667, 20.0, 25.0, 33.334, 50.0, 66.667, 100.0, 200.0, 500.0, 1000.0};
	return b;
}
inline int bucketOf(double ms) {
	int i = 0;
	while (i < int(buckets().size()) && ms > buckets()[size_t(i)]) ++i;
	return i;
}
// The bucket's top where 95 % of the frames are counted; the longest frame past the last.
inline double p95(const std::vector<int>& counts, int frames, double maximum) {
	int seen = 0;
	const int want = frames * 95 / 100;
	for (size_t i = 0; i < counts.size(); ++i) {
		seen += counts[i];
		if (seen >= want && want > 0) return i < buckets().size() ? buckets()[i] : maximum;
	}
	return maximum;
}

// SaveTransfer._valid_name: a plain file name of a save or its picture.
inline bool validSaveMember(const std::string& name) {
	if (name.empty() || name.size() > 96 || name.find_first_of("/\\:") != std::string::npos || name.find("..") != std::string::npos) return false;
	const auto ends = [&](const std::string& t) { return name.size() >= t.size() && name.compare(name.size() - t.size(), t.size(), t) == 0; };
	return ends(".sav") || ends(".png");
}
// An engine save game's first bytes.
inline bool engineSave(const unsigned char* bytes, size_t size) {
	return size > 4 && bytes[0] == 'G' && bytes[1] == 'V' && bytes[2] == 'A' && bytes[3] == 'S';
}

// ReleaseCheck.version_parts and newer_stable: v?MAJOR.MINOR.PATCH[-preview].
struct VersionParts {
	std::array<std::string, 3> numbers;
	std::string preview;
	bool valid = false;
};
inline VersionParts versionParts(std::string v) {
	VersionParts out;
	if (v.size() > 128) return out;
	if (!v.empty() && v[0] == 'v') v.erase(0, 1);
	const size_t dash = v.find('-');
	if (dash != std::string::npos) {
		out.preview = v.substr(dash + 1);
		v.erase(dash);
		if (out.preview.empty()) return out;
	}
	size_t at = 0;
	for (int i = 0; i < 3; ++i) {
		const size_t dot = i < 2 ? v.find('.', at) : v.size();
		if (dot == std::string::npos) return out;
		const std::string part = v.substr(at, dot - at);
		if (part.empty() || (part.size() > 1 && part[0] == '0')) return out;
		for (char c : part)
			if (c < '0' || c > '9') return out;
		out.numbers[size_t(i)] = part;
		at = dot + 1;
	}
	out.valid = true;
	return out;
}
inline bool newerStable(const std::string& candidate, const std::string& current) {
	const VersionParts target = versionParts(candidate), installed = versionParts(current);
	if (!target.valid || !installed.valid || !target.preview.empty()) return false;
	for (size_t i = 0; i < 3; ++i) {
		const std::string& a = target.numbers[i];
		const std::string& b = installed.numbers[i];
		// Decimal strings: no overflow, no lexical 1.9 > 1.10.
		if (a.size() != b.size()) return a.size() > b.size();
		if (a != b) return a > b;
	}
	return !installed.preview.empty();
}

// GH-347. A release can carry unchanged builds for the other platforms.
// The version belongs to the game archive, independently of the release and launcher versions.
enum class ReleasePlatform { Windows, Linux, Mac, Android, Unknown };
inline const char* packageSuffix(ReleasePlatform platform) {
	switch (platform) {
		case ReleasePlatform::Windows: return "-windows-x86_64.zip";
		case ReleasePlatform::Linux: return "-linux-x86_64.tar.gz";
		case ReleasePlatform::Mac: return "-macos-arm64.zip";
		case ReleasePlatform::Android: return "-android-arm64.apk";
		default: return "";
	}
}
inline std::string platformVersion(const std::vector<std::string>& names, ReleasePlatform platform) {
	const std::string prefix = "CursedLands-", suffix = packageSuffix(platform);
	std::string latest;
	if (suffix.empty()) return latest;
	for (const auto& name : names) {
		if (name.size() <= prefix.size() + suffix.size() || name.compare(0, prefix.size(), prefix) != 0
			|| name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
		std::string v = name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
		// The Windows launcher also has a game-only archive.
		if (platform == ReleasePlatform::Windows && v.size() > 5 && v.compare(v.size() - 5, 5, "-game") == 0)
			v.resize(v.size() - 5);
		const VersionParts parts = versionParts(v);
		if (parts.valid && parts.preview.empty() && (latest.empty() || newerStable(v, latest))) latest = v;
	}
	return latest;
}

// ReleaseCheck's timing (platform/release_check.gd): a check succeeded is
// repeated after a day, a failed one after 15 minutes, a click after a minute;
// GitHub's 403 / 429 answers push the next try to Retry-After or the rate
// limit's reset (at least 15 minutes, at most a day). Unix seconds.
struct ReleaseCache {
	std::string tag;      // the newest stable game package for this platform
	int64_t attempt = 0;  // the last attempt (0 none)
	bool ok = false;      // it succeeded
	int64_t retryAt = 0;
};
constexpr int64_t CheckInterval = 86400, FailureInterval = 900, ManualInterval = 60;
inline bool releaseDue(const ReleaseCache& c, bool manual, bool checking, int64_t now) {
	if (checking || now < c.retryAt) return false;
	const int64_t interval = manual ? ManualInterval : (c.ok ? CheckInterval : FailureInterval);
	return c.attempt == 0 || now - c.attempt >= interval;
}
// load_cache: a clock set back or a retry beyond a day is not trusted.
inline void sanitizeRelease(ReleaseCache& c, int64_t now) {
	if (!versionParts(c.tag).valid || !versionParts(c.tag).preview.empty()) c.tag.clear();
	if (c.attempt > now + 300 || c.attempt < 0) c.attempt = 0;
	c.retryAt = std::clamp<int64_t>(c.retryAt, 0, now + CheckInterval);
}
inline void restorePlatformRelease(ReleaseCache& c, const std::string& cachedSuffix, ReleasePlatform platform, int64_t now) {
	// Older caches stored a release-wide tag. Keep the retry and rate-limit clocks.
	if (cachedSuffix.empty() || cachedSuffix != packageSuffix(platform)) {
		c.tag.clear();
		c.ok = false;
	}
	sanitizeRelease(c, now);
}
// _completed for 403 / 429: Retry-After seconds and X-RateLimit-Reset (a time), -1 when absent.
inline int64_t releaseRetry(int64_t now, int64_t retryAfter, int64_t rateReset) {
	int64_t at = now + FailureInterval;
	if (retryAfter >= 0) at = std::max(at, now + retryAfter);
	if (rateReset >= 0) at = std::max(at, rateReset);
	return std::min(at, now + CheckInterval);
}

}  // namespace ei::diagnostics
