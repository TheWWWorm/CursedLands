// Crash markers, the frame histogram, save backups' names, release versions.
#include "../EIFormats_diagnostics.h"
#include "ei_test.h"

using namespace ei::diagnostics;

EI_TEST_CASE(testDiagnosticsMarker, "crash marker names") {
	CHECK(markerPid("running_1234.cfg") == 1234);
	CHECK(markerPid("running_.cfg") == -1);
	CHECK(markerPid("running_12a.cfg") == -1);
	CHECK(markerPid("other_12.cfg") == -1);
	CHECK(markerPid("running_12.txt") == -1);
}

EI_TEST_CASE(testDiagnosticsLeftMarker, "a session the system ended in the background is not a crash") {
	// Before the marker had a state every left marker was offered as a crash, a phone's background close too.
	CHECK(leftMarkerVerdict({"version=1.38.0", "last=zone1 loaded"}, true) == "crash");
	CHECK(leftMarkerVerdict({"state=foreground", "focus=in"}, true) == "crash");
	CHECK(leftMarkerVerdict({"state=background\r", "focus=out"}, true) == "background");
	CHECK(leftMarkerVerdict({"state=background", "focus=in"}, false) == "background");
	CHECK(leftMarkerVerdict({"state=foreground", "focus=out"}, true) == "recent_apps");
	CHECK(leftMarkerVerdict({"state=foreground", "focus=out"}, false) == "crash");  // a PC: an unfocused window can crash
	CHECK(leftMarkerVerdict({"state=standby"}, true) == "standby");
}

EI_TEST_CASE(testDiagnosticsLogSession, "the closed session's log is found by its marker line") {
	// The line as a packaged build writes it (report of 2026-11-14): the verbosity sits between category and message.
	const std::string log = "[2026.11.14-10.07.20:427][  0]LogEIDiagnostics: Display: session 54C9890A4D4627E473B5999BFDD7B12B\r\n"
		"[2026.11.14-10.07.21:491][  0]LogInit: Display: Engine is initialized.\r\n";
	CHECK(logHasSession(log, "54C9890A4D4627E473B5999BFDD7B12B"));
	CHECK(logHasSession("LogEIDiagnostics: session ABC\n", "ABC"));
	CHECK(!logHasSession(log, "7E61D2B64F03332FE5FFB0BD64A8069E"));
	CHECK(!logHasSession(log, "54C9890A4D4627E473B5999BFDD7B12"));
	CHECK(!logHasSession("LogTemp: Display: session 54C9890A4D4627E473B5999BFDD7B12B\n", "54C9890A4D4627E473B5999BFDD7B12B"));
	CHECK(logHasSession(log, ""));
}

EI_TEST_CASE(testDiagnosticsFrames,"performance log histogram") {
	CHECK(bucketOf(1.0) == 0);
	CHECK(bucketOf(16.0) == 2);
	CHECK(bucketOf(5000.0) == 12);
	std::vector<int> counts(13, 0);
	counts[2] = 95;
	counts[8] = 5;
	CHECK(p95(counts, 100, 90.0) == 16.667);
	std::fill(counts.begin(), counts.end(), 0);
	counts[12] = 10;
	CHECK(p95(counts, 10, 1500.0) == 1500.0);
}

EI_TEST_CASE(testSaveTransferNames, "save backup members") {
	CHECK(validSaveMember("save1.sav"));
	CHECK(validSaveMember("save1.info.sav"));
	CHECK(validSaveMember("save1.png"));
	CHECK(!validSaveMember("save1.txt"));
	CHECK(!validSaveMember("../save1.sav"));
	CHECK(!validSaveMember("a/save1.sav"));
	CHECK(!validSaveMember(""));
	const unsigned char good[] = {'G', 'V', 'A', 'S', 1};
	const unsigned char bad[] = {'X', 'V', 'A', 'S', 1};
	CHECK(engineSave(good, 5));
	CHECK(!engineSave(bad, 5));
	CHECK(!engineSave(good, 4));
}

EI_TEST_CASE(testReleaseVersions, "release check versions") {
	CHECK(newerStable("v1.10.0", "1.9.9"));
	CHECK(!newerStable("v1.9.0", "1.10.0"));
	CHECK(!newerStable("1.38.0", "1.38.0"));
	CHECK(newerStable("1.38.0", "1.38.0-rc1"));
	CHECK(!newerStable("2.0.0-beta", "1.0.0"));
	CHECK(!newerStable("nonsense", "1.0.0"));
	CHECK(!versionParts("1.02.3").valid);
	CHECK(versionParts("v1.2.3-rc.1").valid);
}

EI_TEST_CASE(testPlatformRelease, "GH-347 the Android patch carries the old desktop builds") {
	using namespace ei::diagnostics;
	using Platform = ReleasePlatform;
	const std::vector<std::string> files = {
		"CursedLands-2.3.0-game-windows-x86_64.zip", "CursedLands-2.3.0-linux-x86_64.tar.gz",
		"CursedLands-2.3.0-macos-arm64.zip", "CursedLands-2.3.0-windows-x86_64.zip",
		"CursedLands-2.3.1-android-arm64.apk", "CursedLands-Launcher-9.0.0-windows-x86_64.zip",
		"launcher-update.json", "SHA256SUMS.txt"};
	const auto windows = platformVersion(files, Platform::Windows);
	CHECK(windows == "2.3.0" && !newerStable(windows, "2.3.0") && newerStable(windows, "2.2.9"));
	CHECK(platformVersion(files, Platform::Linux) == "2.3.0");
	CHECK(platformVersion(files, Platform::Mac) == "2.3.0");
	CHECK(platformVersion(files, Platform::Android) == "2.3.1");
	CHECK(platformVersion(files, Platform::Unknown).empty());
	CHECK(platformVersion({"CursedLands-2.3.1-android-arm64.apk", "CursedLands-3.0.0-rc-windows-x86_64.zip",
		"CursedLands-4.0.0-windows-x86_64.zip.sha256"}, Platform::Windows).empty());
	CHECK(platformVersion({"CursedLands-2.10.0-game-windows-x86_64.zip", "CursedLands-2.9.4-windows-x86_64.zip"},
		Platform::Windows) == "2.10.0");
	for (const auto& old : {"", packageSuffix(Platform::Android)}) {
		ReleaseCache cache{"v2.3.1", 100, true, 600};
		restorePlatformRelease(cache, old, Platform::Windows, 120);
		CHECK(cache.tag.empty() && !cache.ok && cache.retryAt == 600 && cache.attempt == 100);
	}
	ReleaseCache current{windows, 100, true, 0};
	restorePlatformRelease(current, packageSuffix(Platform::Windows), Platform::Windows, 120);
	CHECK(current.tag == windows && current.ok);
}

EI_TEST_CASE(testReleaseCheckTiming, "release_check.gd: daily checks, 15-minute retries, clicks and rate limits") {
	using namespace ei::diagnostics;
	ReleaseCache c;
	CHECK(releaseDue(c, false, false, 1000));                       // never checked
	c.attempt = 1000;
	c.ok = true;
	CHECK(!releaseDue(c, false, false, 1000 + 86399) && releaseDue(c, false, false, 1000 + 86400));
	CHECK(!releaseDue(c, true, false, 1059) && releaseDue(c, true, false, 1060));
	c.ok = false;
	CHECK(!releaseDue(c, false, false, 1899) && releaseDue(c, false, false, 1900));
	CHECK(!releaseDue(c, false, true, 99999));                       // one at a time
	c.retryAt = 5000;
	CHECK(!releaseDue(c, true, false, 4999) && releaseDue(c, true, false, 5000));
	CHECK(releaseRetry(100, -1, -1) == 1000 && releaseRetry(100, 3600, -1) == 3700 && releaseRetry(100, -1, 200000) == 100 + 86400);
	ReleaseCache bad{"v1.2.0-beta", 999999, true, 999999999};
	sanitizeRelease(bad, 1000);
	CHECK(bad.tag.empty() && bad.attempt == 0 && bad.retryAt == 1000 + 86400);
}

EI_TEST_CASE(testDiagnosticsBackupFitsItsImport, "save_transfer: an export never exceeds what its import reads") {
    using namespace ei::diagnostics;
    // Audit 2026-11-10 P2: 48 MiB of saves need 64 MiB of base64 before the JSON envelope; the import
    // refuses more than BackupLimit, so the export must refuse it too.
    CHECK(base64Chars(3) == 4 && base64Chars(4) == 8 && base64Chars(0) == 0);
    CHECK(base64Chars(48LL * 1024 * 1024) == BackupLimit);
    CHECK(backupFits(BackupLimit) && !backupFits(BackupLimit + 1LL) && !backupFits(-1));
    CHECK(backupFits(base64Chars(47LL * 1024 * 1024)));
}
