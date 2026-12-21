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

## Hosting a dedicated server

The Windows game executable can host original Multiplayer or a co-op campaign with no window, sound, renderer or local player. The machine needs the original game data. Use a separate writable profile for each instance. For a first local run, put the following in `server.json` beside `CursedLandsUE.exe`.

```json
{
  "name": "Gipat hills",
  "mode": "multiplayer",
  "base": "gipath",
  "port": 27015,
  "maxPlayers": 5,
  "mods": [],
  "allowModDownload": false,
  "allowPause": true,
  "allowWarFog": true,
  "experience": "split"
}
```

```bat
CursedLandsUE.exe --start_server_only --config=server.json ^
  -EIRoot="D:\Games\Evil Islands" -UserDir="D:\Servers\Gipat" -MULTIHOME=127.0.0.1
```

In another game process choose **Multiplayer**, create or select a character, and join `127.0.0.1:27015`. The simulation pauses when the last player leaves. Rejoin with the same profile, name and character to return to a live quest. The client keeps its usual multiplayer character files. The server holds active quests in memory until the process exits.

For a persistent **co-op campaign**, use the same command with this configuration and join through co-op at `127.0.0.1:27017`.

```json
{
  "name": "Gipat campaign",
  "mode": "coop",
  "port": 27017,
  "maxPlayers": 3,
  "mods": [],
  "allowSaves": true,
  "experience": "full"
}
```

Each player joins with their own hero. The first player in the shared zone also commands the story party, chooses story topics for the protagonist and decides where the party travels. If they leave, the next player takes over, even on an open map.

With `allowSaves` enabled, a player can request a save. Zone autosaves and the save when the last player leaves use the same checkpoint at `Saved/SaveGames/server_<port>.sav` in the server profile. Wait for `saved on idle` in the server log before stopping the process. With no `save` setting, the server resumes its checkpoint on restart, or starts a new campaign if there is none. Saving is off by default.

To start from an existing campaign, copy its save into the server profile's `Saved/SaveGames` and add `"save": "save1.sav"` to the JSON. Use a slot name containing letters, digits, hyphens and underscores. A named save is loaded on **every** start. Remove that setting after the first checkpoint to resume from there. Keep the original in a separate slot. An unreadable save stops startup.

After defeat, any player can choose **Load** to restore the latest checkpoint. If everyone leaves while defeated, the server does this automatically. A defeated party cannot overwrite the checkpoint. With no checkpoint, the server returns to the named starting save or restarts the campaign.

The clients play cutscenes while the server waits for them. At the end of the campaign, each player can finish the credits in their own time. When the last viewer leaves, the server logs `campaign complete` and exits cleanly, keeping the previous checkpoint.

### Connection and rules

* The example binds to loopback. For a trusted LAN use the machine's LAN address instead. The game uses UDP. Each instance needs its own game port. LAN discovery defaults to UDP 27016. Use `-EILanPort=27018` on both ends to use a different discovery port or connect by address. The server does not publish to the internet directory or configure the router.
* To require a password, add a `"password"` string of up to 32 characters to the JSON. Restrict access to the file. The game login is intended for trusted networks. Keep server configurations and profiles out of source control.
* Paths to configuration files can be absolute or relative to the top-level executable. The operator log is `Saved/Logs/Server-<port>.log` under the profile. A startup refusal returns a nonzero exit code.
* Names follow the game's 24-character limit. The current network protocol reserves one of six slots for authority, leaving 1–5 players. Use an installed multiplayer base ID or `gipath` for `bz1mpg`. Set `experience` to `split` or `full`. Pause follows the usual village restrictions.
* List installed mod package keys in load order. An empty list selects none. Omit `mods` to use the profile's selection. The usual multiplayer compatibility checks still apply. Only enable `allowModDownload` for packages you intend to share.

## Building and testing

See [CONTRIBUTING.md](../CONTRIBUTING.md) at the repository root.
