"""Checks the generated content a package is cooked from, and the cook's log, before a package ships.

    python unreal/tools/content_check.py                       # Content/ against create_assets.py
    python unreal/tools/content_check.py --cook-log UAT.log    # and a BuildCookRun log

GitHub #341: Android 2.3.0 was cooked from a Content/ older than create_assets.py. Its M_EIOutline predated the
CL-929 fix, the Vulkan cook failed it and the game drew the default material over the whole view; its M_EIWater
predated CL-997 and bloomed the sun's highlight into black blocks. UAT reported success both times.

Content/ is not tracked. A material that create_assets.py names and whose asset is older than the script's last
commit may not match it: run the whole script (no targeted flag) before packaging. A cook log with any
"Failed to compile Material" line means a material ships as the engine's default.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

PROJECT = Path(__file__).resolve().parents[1] / "CursedLandsUE"
SCRIPT = PROJECT / "Scripts" / "create_assets.py"


def generated_names(script_text: str) -> set[str]:
    """The /Game/EI assets the script rewrites: every quoted M_/MI_ name in it. It keeps an existing parameter
    collection (MPC_), whose parameters' GUIDs the saved materials read, so their age says nothing."""
    return set(re.findall(r"[\"'/]((?:M|MI)_EI[A-Za-z0-9_]+)[\"'.]", script_text))


def script_commit_time(script: Path) -> int | None:
    out = subprocess.run(["git", "log", "-1", "--format=%ct", "--", script.name], cwd=script.parent,
                         capture_output=True, text=True, check=False).stdout.strip()
    return int(out) if out else None


def stale_assets(content: Path, names: set[str], since: float) -> list[str]:
    """Generated assets in content/EI older than `since` (seconds since the epoch), and those missing."""
    found = []
    for name in sorted(names):
        asset = content / "EI" / f"{name}.uasset"
        if not asset.exists():
            continue  # a name the script only reads, or a variant not made on this machine
        if asset.stat().st_mtime < since:
            found.append(name)
    return found


def failed_materials(log_text: str) -> list[str]:
    return sorted({m.group(1) for m in re.finditer(r"Failed to compile Material (\S+)", log_text)})


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--content", type=Path, default=PROJECT / "Content")
    parser.add_argument("--script", type=Path, default=SCRIPT)
    parser.add_argument("--since", type=float, help="seconds since the epoch; default: the script's last commit")
    parser.add_argument("--cook-log", type=Path, help="a BuildCookRun log to check for materials the cook failed")
    args = parser.parse_args(argv)

    problems = 0
    since = args.since if args.since is not None else script_commit_time(args.script)
    if since is None:
        print(f"content_check: no commit time for {args.script}", file=sys.stderr)
        return 2
    stale = stale_assets(args.content, generated_names(args.script.read_text(encoding="utf-8")), since)
    if stale:
        problems += 1
        print(f"content_check: {len(stale)} generated assets are older than {args.script.name}'s last commit: "
              + ", ".join(stale))
        print("  run the whole create_assets.py (no targeted flag) before packaging")
    if args.cook_log:
        failed = failed_materials(args.cook_log.read_text(encoding="utf-8-sig", errors="replace"))
        if failed:
            problems += 1
            print("content_check: the cook failed these materials (they ship as the default material): "
                  + ", ".join(failed))
    if not problems:
        print("content_check: ok")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
