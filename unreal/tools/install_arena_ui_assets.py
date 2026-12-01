"""Copy the arena HUD's authored pictures and fonts beside the generated content.

Content/ is reproducible and ignored by Git. A packaged game stages Content/ArenaUI as loose
files (DefaultGame.ini); a development run falls back to CursedLandsUE/Assets/ArenaUI.
None of this is original game data. Run before packaging.
"""
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "unreal/CursedLandsUE/Content/ArenaUI"
ASSETS = ROOT / "unreal/CursedLandsUE/Assets/ArenaUI"
SOURCES = {"items": ("items", "*.png"), "portraits": ("portraits", "*.png"), "fonts": ("fonts", "Liberation*.ttf"),
           "pad_glyphs": ("pad_glyphs", "*.png")}


def install(target=TARGET):
    copied = 0
    for name, (folder, pattern) in SOURCES.items():
        out = Path(target) / name
        out.mkdir(parents=True, exist_ok=True)
        for source in sorted((ASSETS / folder).glob(pattern)):
            shutil.copyfile(source, out / source.name)
            copied += 1
    return copied


if __name__ == "__main__":
    print(install(), "files in", TARGET)
