# Contributing to Cursed Lands

Thank you for helping. Cursed Lands is an Unreal Engine 5.8 C++ project in [`unreal/`](unreal/); its [README](unreal/README.md) maps the code. You need your own installed copy of Evil Islands (and Lost in Astral, for the expansion) to run the game. Never commit original game files or anything made from them.

## What you need

- **Windows 10/11 x64** (the main development platform) with **Unreal Engine 5.8** from the Epic Games Launcher and **Visual Studio 2022** with the "Game development with C++" workload. Linux works with a source-built UE 5.8 and its clang toolchain. **macOS on Apple silicon** works with the same launcher install (it ships the Mac binaries) and Xcode's command line tools.
- **Python 3.11+** for the tools and tests, with Pillow and numpy (`python -m pip install pillow numpy`, as CI does); many image checks need them.
- An Evil Islands installation, for example the GOG version (the folder with `res`, `maps` and `config`).

## Build and run

From the repository root, in PowerShell:

```powershell
$ue = "C:\Program Files\Epic Games\UE_5.8\Engine"
$project = (Resolve-Path unreal/CursedLandsUE/CursedLandsUE.uproject).Path
$assets = (Resolve-Path unreal/CursedLandsUE/Scripts/create_assets.py).Path
& "$ue\Build\BatchFiles\Build.bat" CursedLandsUEEditor Win64 Development "-Project=$project" -WaitMutex
& "$ue\Binaries\Win64\UnrealEditor-Cmd.exe" $project -run=pythonscript "-script=$assets" -unattended -nosound
& "$ue\Binaries\Win64\UnrealEditor-Cmd.exe" $project -run=EIImport -EIArenaMeshes -unattended -nosound
& "$ue\Binaries\Win64\UnrealEditor.exe" $project -game -windowed -ResX=1600 -ResY=900 "-EIRoot=C:\Games\Evil Islands"
```

The second command generates the project's materials and startup map (`Content/` is not tracked); run it again whenever `create_assets.py` changes. The third makes the snow around the Autochess courtyard, once. `-EIRoot` points at your game; without it the game asks for the folder at start. You can also open the `.uproject` in the editor and press Play.

On macOS the same steps, with `Mac` instead of `Win64` (add `nohup … &` and poll the log for the editor build, it takes about 20 minutes cold):

```sh
ue="/Users/Shared/Epic Games/UE_5.8/Engine"
project="$PWD/unreal/CursedLandsUE/CursedLandsUE.uproject"
"$ue/Build/BatchFiles/Mac/Build.sh" CursedLandsUEEditor Mac Development -Project="$project" -WaitMutex
"$ue/Binaries/Mac/UnrealEditor-Cmd" "$project" -run=pythonscript -script="$PWD/unreal/CursedLandsUE/Scripts/create_assets.py" -unattended -nosound -log
"$ue/Binaries/Mac/UnrealEditor-Cmd" "$project" -run=EIImport -EIArenaMeshes -unattended -nosound -log
"$ue/Binaries/Mac/UnrealEditor" "$project" -game -windowed -ResX=1600 -ResY=900 -EIRoot="$HOME/Games/Evil Islands"
```

The Mac app is packaged without the App Sandbox (`Build/Mac/Entitlements.plist`, which UBT picks up for Mac game targets); with the engine's default entitlements a packaged game cannot read the player's game folder.

Optional pieces:

- **AMD FSR:** download AMD's FSR 3 Unreal plugin and run `python unreal/tools/install_fsr_plugin.py --plugin <FSR folder> --project unreal/CursedLandsUE`. Without it the FSR options report unavailable.
- **NVIDIA DLSS and Reflex:** the release builds use NVIDIA's RTX branch of Unreal Engine with the DLSS plugins. The stock engine builds and runs without them; the DLSS options then report unavailable.

## Packaging

Before packaging, stage the Autochess pictures and fonts: `python unreal/tools/install_arena_ui_assets.py`. Then:

```powershell
& "$ue\Build\BatchFiles\RunUAT.bat" BuildCookRun "-project=$project" -noP4 -platform=Win64 -clientconfig=Development -build -cook -stage -pak -iostore -nocompileeditor -unattended "-stagingdirectory=$env:TEMP\CursedLandsStage"
```

Use `-platform=Linux` (with the UE Linux cross-compile toolchain) or `-platform=Android -cookflavor=ASTC -package` (with the Android SDK, NDK and JDK that UE 5.8 asks for) for the other platforms.

On macOS:

```sh
& "$ue/Build/BatchFiles/RunUAT.sh" BuildCookRun "-project=$project" -noP4 -platform=Mac -clientconfig=Development -build -cook -stage -pak -iostore -nocompileeditor -unattended "-stagingdirectory=$HOME/Games/CursedLands-stage" -utf8output
```

Packaging always cooks everything, so it costs 12–15 minutes even when only C++ changed. Do not run the build's own `Binaries/Mac/CursedLandsUE.app`: its rpaths point at engine folders and it dies in `dyld`. Only the staged app runs.

## Tests

- **Native library tests** (no engine, no game data): `python unreal/tools/harness/native_tests.py` builds and runs every case in `unreal/EIFormats/tests/` with MSVC, g++ or clang++. Add a name to run only matching cases. These run in CI (Windows and Linux). On macOS one case fails, `nav_tests` "nav crowd stamps keep the per-cell painter's routes": it hashes 236 routes, the count agrees, the hash does not. It fails on Apple silicon and on x86-64 through Rosetta alike, so it is the toolchain, not the architecture; nudging `pow`/`atan2`/`cos`/`sin` by one ulp changes nothing, so it is not the math library either. Everything else is green (1398 of 1399).
- A **cooked** build cannot run `-nullrhi` (`FApp::CanEverRender() || !FPlatformProperties::RequiresCookedData`), so test the packaged game in a window.
- **Automation tests** run inside the game: `UnrealEditor.exe <project> -game -nullrhi -unattended -EINoStartMovies "-ExecCmds=Automation RunTests CursedLands" -TestExit="Automation Test Queue Empty"`. Many of them need your game data (`-EIRoot=...`).

Every bug fix and feature comes with a test that fails without the change: a native case for rules and formats, an automation test for behaviour in the engine.

## Rules of the code

- **The original game is the reference.** Rules, numbers and timings follow Evil Islands. Where the remake changes something on purpose (an option, a fix of an original bug), say so in a comment.
- **Co-op has one implementation.** Host and guests run the same function for every rule and everything a seat shows: field log lines, notices, HUD text, sounds and effects. The host decides and puts the facts in the event; every seat presents them through one shared function. A seat supplies only its primitives (how it reads, selects, orders and shows its own units) and its transport. Never add a guest-only copy of a host rule.
- **Every player-visible string** is translated into English, Russian and German in the same change, labels, options, help and errors included. Texts from the original game come from its archives.
- **Readable at every size:** text and icons stay crisp at 2560×1440 and 3840×2160; check English, Russian and German layouts.
- Keep changes focused, one fix or feature per pull request, with a short description of what changed and how you tested it.

## Pull requests

1. Fork the repository and create a branch from `main`.
2. Make the change with its test; run the native tests and the automation tests that cover it.
3. Open a pull request describing the change, the test and, for visible changes, a screenshot.

By contributing you agree that your contribution is licensed under the [Apache License 2.0](LICENSE.md).
