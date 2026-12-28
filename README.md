# Cursed Lands

<img src="docs/branding/icon.png" alt="Cursed Lands" width="160">

**[Download](https://github.com/TheWWWorm/CursedLands/releases/latest) · [Wiki](https://cursedlands.wwworm.com/wiki/en/) · [Trailer](https://www.youtube.com/watch?v=3zZLq5H10ic) · [Changelog](CHANGELOG.md)**

Play **Evil Islands: Curse of the Lost Soul** («Проклятые земли», Nival, 2000) and **Lost in Astral** («Затерянные в Астрале») on a modern engine for **Windows, Linux and Android**, with **online co-op** for the campaigns.

Cursed Lands is a separate game engine in the spirit of OpenMW and fheroes2. It reads the Evil Islands files you already own (maps, models, textures, animations, sounds, music, texts, scripts and game tables) and plays them with its own rendering, combat, AI, scripting and interface, following the original game's rules. Since version 2.0 it is built on **Unreal Engine 5.8**.

> **You need your own copy of the game.** No game data ships with Cursed Lands: no models, textures, music, sounds, videos, texts or maps, and nothing is downloaded for you. The **GOG version** is the main tested edition.

The browser version ended with 1.38. The old Godot edition stays available on the [`legacy-godot`](https://github.com/TheWWWorm/CursedLands/tree/legacy-godot) branch and in [release 1.38.0](https://github.com/TheWWWorm/CursedLands/releases/tag/v1.38.0).

## Screenshots

Some scenes use **HD Lands textures by Atom**.

![Ingos castle and lake reflections](docs/screenshots/ingos-lake.jpg)
![Third-person melee combat against an ogre in Suslanger](docs/screenshots/suslanger-ogre.jpg)
![First-person campaign co-op against skeletons in the Dead City](docs/screenshots/first-person-coop.jpg)
![First-person combat against a banshee in Lost in Astral](docs/screenshots/lost-in-astral-banshee.jpg)
![Trials of the Allods battle in the snowy arena](docs/screenshots/trials-of-the-allods.jpg)

## Download and install

Download the package for your system from the [latest release](https://github.com/TheWWWorm/CursedLands/releases/latest).

- **Windows 10/11 (x86-64):** extract the whole `CursedLands-VERSION-windows-x86_64.zip` into a writable folder and run `Cursed Lands Launcher.exe` (it needs .NET Framework 4.8). The launcher starts the game, sets its graphics options to what your computer supports, installs later releases and can return to the previous version. To play without it, extract `CursedLands-VERSION-game-windows-x86_64.zip` and run `CursedLandsUE.exe`. The game needs a Direct3D 12 GPU with Shader Model 6. NVIDIA DLSS is offered on supported cards; AMD FSR and Unreal's own upscaler work everywhere. The executables are unsigned, so SmartScreen may ask: choose **More info → Run anyway**.

  <a href="docs/screenshots/launcher.jpg"><img src="docs/screenshots/launcher.jpg" alt="The Windows launcher: Play button, versions, detected graphics card and graphics options" width="560"></a>

- **Linux (x86-64):** extract the archive and run `./CursedLandsUE.sh`. It needs a Vulkan 1.3 driver (Mesa 23 or newer, or the NVIDIA proprietary driver).
- **Android 10+ (ARM64, Vulkan):** install the APK and allow your browser or file manager to install apps when it asks. The package `org.cursedlands.unreal` updates earlier 2.x versions in place and installs beside the old Godot edition.

## Getting started

1. Start the game.
2. Point the startup folder selector at an installed copy of Evil Islands or Lost in Astral. On Android, choose the GOG installer (`setup_evil_islands_*.exe`, unpacked without being run) or the disc images.
3. The choice is remembered. The original intro plays, then the main menu opens.

The main menu switches between **Evil Islands** and **Lost in Astral**; each keeps its own saves. Graphics options are under **Options → Screen**, including Lumen, ray tracing and path tracing on capable hardware.

## What is in the game

- Both campaigns, with **online co-op**: friends join your campaign and play their own heroes. All players need the same version.
- **Tactical, third-person and first-person views**, switchable at any time, with mouse, keyboard and gamepad controls.
- **Trials of the Allods / Autochess:** an autobattler built from the game's creatures, alone or online against a friend.
- **Game wiki:** an offline encyclopedia of items, materials, spells, runes and creatures built from your installed game, in the Esc menu and the main menu. The [public wiki](https://cursedlands.wwworm.com/wiki/en/) needs no game files.
- **Mods and rules:** named profiles with their own saves, data mods and rule changes; shared rules follow the host.
- English, Russian and German throughout, following your game's language.

## Updating

On Windows, the launcher offers each new release and installs it. Otherwise install the new package over the old one (Windows and Linux: extract into a fresh folder or replace the old files; Android: install the new APK). Saves and settings live in your user profile and are kept. With **Options → System → Keep saves in the game folder** on (Windows and Linux) they are in the game folder instead: the launcher keeps them; without it, replace the old files, or copy `CursedLandsUE/Saved` and `CursedLandsUE/portable-saves.txt` into the fresh folder. All co-op players need the same version.

## Reporting problems

Open an [issue](https://github.com/TheWWWorm/CursedLands/issues) with your platform, the game version (shown in the main menu), what you did and what happened. A screenshot or a save from just before the problem helps a lot. Please do not attach original game files.

## Building from source and contributing

The Unreal project lives in [`unreal/`](unreal/). [CONTRIBUTING.md](CONTRIBUTING.md) explains how to set up Unreal Engine 5.8, build the game, run the tests and send a pull request.

## Credits

Special thanks to [EID3D](https://github.com/Ilufus/eid3d-public), the EID3D renderer by Ilufus: several of its features inspired ones in Cursed Lands.

## License

Cursed Lands is released under the terms in [LICENSE.md](LICENSE.md). Third-party components and their licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Evil Islands and Lost in Astral are trademarks of their respective owners; this project is not affiliated with them.
