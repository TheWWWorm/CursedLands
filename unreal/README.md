# Cursed Lands: the Unreal Engine project

This folder holds the whole game: an Unreal Engine 5.8 C++ project that reads an installed copy of Evil Islands or Lost in Astral at runtime. No original game data is part of the source, the packages or the generated content.

## Layout

| Path | What it is |
| --- | --- |
| `CursedLandsUE/` | The Unreal project: `CursedLandsUE.uproject`, `Source/` (the game module `CursedLandsUE`, the early-start modules `CursedLandsEarly` and `CursedLandsStartup`, the shader module `CursedLandsShaders` and `EILua`), `Config/`, `Build/` (platform files and icons), `Resources/` (licenses and runtime files), `Shaders/` and `Assets/` (the remake's own pictures and fonts). |
| `CursedLandsUE/Scripts/create_assets.py` | Generates the project's materials and startup map in the editor. `Content/` is not tracked: run this after cloning and after changing it. Before packaging, run the whole script and `python unreal/tools/content_check.py --cook-log <UAT log>`: it refuses generated assets older than the script and a cook that failed a material (GitHub #341). |
| `EIFormats/` | Engine-independent C++20 library: the original file formats (RES archives, MMP textures, MPR terrain, MOB objects and scripts, FIG/MOD/BON figures, databases, saves) and most game rules, with their tests in `EIFormats/tests/`. The Unreal module compiles it in. |
| `ThirdParty/lua-5.1.5/` | Lua 5.1.5 for formula mods (with an execution meter in `lstrlib.c`). |
| `art_upscale/` | Source of the optional texture upscaler library (Real-ESRGAN through ncnn); the built DLL ships in `CursedLandsUE/Resources/ArtUpscale/`. |
| `tools/` | Development tools: the native test runner (`harness/native_tests.py`), the AMD FSR plugin installer and the Autochess UI asset installer. |

## Code map

- `AEIMapActor` builds a zone at runtime from the original files: terrain sectors, liquids, objects, lights and their materials.
- `AEIUnit`, `AEIUnitAI` and `UEIFigureComponent` are the units, their orders and their animated part hierarchies.
- `AEIPlayGameMode` runs the campaign field; `UEIScriptSubsystem` runs the zone scripts through `EIFormats/EIScript`.
- `AEICampaignViewController` holds the field controls shared by every co-op seat; each seat (`AEIPlayerController` for the host, `AEICoopSessionPlayerController` for a guest) supplies only how it reads, selects and shows its own units.
- `AEIArenaGameMode` and the `EIArena*` files are Trials of the Allods and Autochess.
- `EIWiki*` is the in-game encyclopedia.

Coordinates: original (x, y, z) metres, right-handed Z-up, become Unreal (x, −y, z) × 100.

## Building and testing

See [CONTRIBUTING.md](../CONTRIBUTING.md) at the repository root.
