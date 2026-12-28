# Windows launcher

The Cursed Lands launcher retains Demiurges' window layout, graphics panel,
update panel, progress display, tray behavior and recovery entry point. Its
approved transparent dragon wordmark and character artwork are in
`launcher/assets`. The launcher is available in English, Russian and German.

## Play and settings

Extract the complete distribution into a writable folder and run
`Cursed Lands Launcher.exe`. Keep `current.json`, `game/` and `launcher/`
together. The launcher starts and monitors the real Unreal game executable.
It requires 64-bit Windows 10/11 and .NET Framework 4.8.

When the game gets a taskbar button, the launcher leaves the taskbar and waits
in the notification area. Its tray icon, the icon's **Show launcher** menu item
or starting the launcher again shows it. It follows the game through restarts
the game makes itself to apply mods, a rules profile or imported game files,
and returns when the game has closed or failed to start. Play and Recovery
behave alike; graphics checks never hide the launcher. Closing the launcher
while the game runs leaves the game running.

The graphics panel writes the game's `EIOptions.cfg`, preserving unrelated
settings, bindings, comments and unchanged automatic choices. It exposes
DirectX 12, TSR, supported DLSS/FSR versions, quality, path-traced lighting,
independent frame-generation providers and ray reconstruction. Availability
comes from the game's actual SDK capability queries after rendering an
isolated viewport. This check is not a performance benchmark or a guarantee
that every scene will run at a particular frame rate.

Normal installations retain `%LOCALAPPDATA%/CursedLandsUE/Saved` and the game's
save migration behavior. Existing portable profiles remain attached to their
original folder across updates and rollback. With the game's own Keep saves in
the game folder setting on, the launcher reads the options beside the game and
leaves the choice of folder to the game. Recovery uses a temporary raster
configuration with vendor upscaling, frame generation and path tracing off;
normal preferences and saves remain in place. Recovery still requires the
packaged DirectX 12 renderer. Logs are available through the launcher's Logs
link. Original Evil Islands / Lost in Astral data is selected in the game and
is never bundled with this launcher.

## Build and validate

Install Node.js/npm and .NET Framework 4.8, then from the repository root:

```powershell
powershell -NoProfile -File tools/build_launcher.ps1 -Test
```

Build output is `.dev/launcher`. Native tests cover signatures, checksums,
interrupted downloads, traversal protection, first installation, transactional
activation, rollback, profile migration and probe process-tree cancellation.
Electron checks render the real interface at 700×560 through 3840×2160,
including 200% DPI, in all three languages. `node
launcher/electron/check-tray.cjs` packages the launcher in a temporary folder
and runs it around a stand-in game with Unreal's window classes, recording the
taskbar buttons and tray icon of both; `--trace` prints the record. It needs
the interactive desktop, but neither Unreal nor `ue_turn`.

In the private development checkout, `EI_LAUNCHER_UI=1 python tools/run_tests.py
test_windows_launcher` registers the native, packaging, UI and tray cases with the
normal tool suite. `tools/tests/test_unreal_launcher.py` is the actual game regression. Set
`EI_UE_LAUNCHER_OUT` to an evidence directory for the editor case. For a
packaged build, use the registered runner:

```powershell
$env:EI_UE_GPU='0' # select the GPU reserved for this run
python unreal/tools/packaged_checks.py --package C:/QA/Windows --source COMMIT C:/QA/launcher-check tests tools/tests/test_unreal_launcher.py
```

The packaged case opens the launcher, verifies the rendered graphics report,
starts and closes the actual game through Play and Recovery, and checks that
saves and normal recovery preferences remain unchanged. The test records the
real game child processes for packaged acceptance. All runs take `ue_turn`.
`CURSED_LANDS_USER_DIR` is a QA override; it creates an isolated `Saved` folder
under the supplied directory, rather than modifying a player profile.

## Local packaging and updates

Build and validate the game from the intended source commit first. Package a
clean staged game folder without `Saved`, original data, credentials or
development files:

```powershell
powershell -NoProfile -File tools/package_launcher.ps1 -Game C:/QA/Windows -Output C:/QA/launcher-release -SourceCommit EXACT_TESTED_COMMIT
```

The script creates a full runnable distribution, a standalone launcher ZIP,
a game update ZIP and signed `launcher-update.json`. It verifies signatures,
sizes, SHA-256 values and the withdrawn-asset policy, and writes a local build
receipt. It does not publish or upload anything.

The update feed is pinned to `TheWWWorm/CursedLands` on GitHub and to
`launcher/windows/update-public-key.xml`. A dedicated private signing key must
stay outside all source, game, build and distribution trees. Its default local
location is `%LOCALAPPDATA%/CursedLands/release-signing/update-private-key.xml`;
override it with `-PrivateKey`. Do not replace an existing key during a build.
The packager rejects a key inside its inputs even under an arbitrary filename.

Fresh online installation needs a separately published signed feed and assets.
Until publication, use the full local distribution. An unavailable update feed
does not prevent playing an installed game. The update transaction verifies
both components before changing `current.json`; an interrupted or invalid
download keeps the active installation. Rollback selects the previous game
without rolling back saves or the launcher runtime.

`node launcher/electron/check-install.cjs RELEASE_DIRECTORY --output QA_DIRECTORY`
tests first installation using a local transport mirror in a disposable copy.
Only that QA copy's transport changes; signatures and the production updater
still run. Start it inside `ue_turn` and select the intended test adapter through
`EI_LAUNCHER_GPU_ID`.
