#!/usr/bin/env python3
"""Build and run the native EIFormats tests incrementally.

    python unreal/tools/harness/native_tests.py [NAME ...] [--jobs N] [--clean]

Every EIFormats/*.cpp and tests/*.cpp is compiled on its own, in parallel, into
an object cache under .dev/eiformats-native/. A file is compiled again only
when it, one of the project headers it includes, or the compiler and its flags
changed, so a run after a one-file edit compiles that file and relinks. NAME
arguments run only the cases whose names contain one of them.

The build used to be one serial cl call over all ~280 files (about six
minutes on every run, 2026-11-23); MSVC (found with vswhere) is used on
Windows, g++ or clang++ elsewhere.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import contextlib
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / "unreal" / "EIFormats"
CACHE = ROOT / ".dev" / "eiformats-native"
MSVC_FLAGS = ["/nologo", "/std:c++20", "/EHsc", "/O1", "/W4", "/permissive-", "/utf-8"]
GCC_FLAGS = ["-std=c++20", "-O1", "-Wall", "-Wextra", "-ffp-contract=off"]
SCHEMA = 3  # Dependencies are kept relative to the source tree, so a copied cache checks its own checkout's files.


class BuildError(RuntimeError):
    """A source failed to compile or the link failed; the message holds the compiler output."""


def sources(root: Path = SOURCE) -> list[Path]:
    return sorted(root.glob("*.cpp")) + sorted((root / "tests").glob("*.cpp"))


def default_jobs() -> int:
    wanted = os.environ.get("EI_NATIVE_JOBS")
    if wanted and wanted.isdigit() and int(wanted) > 0:
        return int(wanted)
    return max(1, (os.cpu_count() or 2) - 1)


# -- compilers ---------------------------------------------------------------------------------------------------------

class Msvc:
    kind = "msvc"

    def __init__(self, vcvars: Path):
        found = subprocess.run(f'"{vcvars}" >nul && set', shell=True, capture_output=True, text=True,
                               encoding="utf-8", errors="replace")
        if found.returncode != 0:
            raise BuildError(f"vcvars64.bat failed: {found.stdout}{found.stderr}")
        self.env = dict(line.split("=", 1) for line in found.stdout.splitlines() if "=" in line)
        self.cl = shutil.which("cl", path=self.env.get("Path") or self.env.get("PATH"))
        if not self.cl:
            raise BuildError("cl.exe is not on the Visual Studio environment's PATH")
        banner = subprocess.run([self.cl], capture_output=True, env=self.env)
        self.identity = banner.stderr.decode("utf-8", "replace").splitlines()[:1]

    @staticmethod
    def find() -> "Msvc | None":
        if not sys.platform.startswith("win"):
            return None
        vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / \
            "Microsoft Visual Studio/Installer/vswhere.exe"
        if not vswhere.exists():
            return None
        found = subprocess.run([str(vswhere), "-latest", "-products", "*", "-requires",
                                "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
                               capture_output=True, text=True)
        vcvars = Path(found.stdout.strip()) / "VC/Auxiliary/Build/vcvars64.bat" if found.stdout.strip() else None
        return Msvc(vcvars) if vcvars and vcvars.exists() else None

    def key(self) -> str:
        return json.dumps([self.kind, self.identity, MSVC_FLAGS])

    def compile(self, source: Path, obj: Path) -> tuple[bool, str, list[Path]]:
        deps = obj.with_suffix(".deps.json")
        result = subprocess.run([self.cl, "/c", *MSVC_FLAGS, f"/Fo{obj}", f"/sourceDependencies{deps}", str(source)],
                                capture_output=True, env=self.env, cwd=obj.parent)
        output = (result.stdout + result.stderr).decode("utf-8", "replace")
        included = []
        if result.returncode == 0:
            data = json.loads(deps.read_text(encoding="utf-8-sig"))
            included = [Path(p) for p in data.get("Data", {}).get("Includes", [])]
        with contextlib.suppress(OSError):
            deps.unlink()
        return result.returncode == 0, output, included

    def link(self, objects: list[Path], exe: Path) -> tuple[bool, str]:
        response = exe.with_suffix(".rsp")
        response.write_text("\n".join(subprocess.list2cmdline([str(o)]) for o in objects) + "\n" +
                            subprocess.list2cmdline(["/Fe" + str(exe)]) + "\n", encoding="utf-8-sig")
        result = subprocess.run([self.cl, "/nologo", f"@{response}"], capture_output=True, env=self.env,
                                cwd=exe.parent)
        return result.returncode == 0, (result.stdout + result.stderr).decode("utf-8", "replace")


class Gcc:
    kind = "gcc"

    def __init__(self, compiler: str):
        self.compiler = compiler
        version = subprocess.run([compiler, "--version"], capture_output=True, text=True)
        self.identity = version.stdout.splitlines()[:1]
        self.env = None

    @staticmethod
    def find() -> "Gcc | None":
        compiler = shutil.which("g++") or shutil.which("clang++")
        return Gcc(compiler) if compiler else None

    def key(self) -> str:
        return json.dumps([self.kind, self.compiler, self.identity, GCC_FLAGS, "make-dependencies-v2"])

    def compile(self, source: Path, obj: Path) -> tuple[bool, str, list[Path]]:
        deps = obj.with_suffix(".d")
        result = subprocess.run([self.compiler, "-c", *GCC_FLAGS, "-MMD", "-MF", str(deps), "-MT", "object",
                                 str(source), "-o", str(obj)],
                                capture_output=True, text=True)
        included = []
        if result.returncode == 0:
            text = deps.read_text(encoding="utf-8").replace("\\\n", " ")
            # GCC quotes whitespace and hashes with a backslash and doubles dollar signs.
            # Keep backslashes in ordinary path components, including Windows drive paths.
            prerequisites = text.removeprefix("object:")
            for word in re.findall(r"(?:\\[ \t#]|[^\s])+", prerequisites):
                name = re.sub(r"\\([ \t#])", r"\1", word).replace("$$", "$")
                included.append(Path(name))
        with contextlib.suppress(OSError):
            deps.unlink()
        return result.returncode == 0, result.stdout + result.stderr, included

    def link(self, objects: list[Path], exe: Path) -> tuple[bool, str]:
        result = subprocess.run([self.compiler, *map(str, objects), "-o", str(exe)], capture_output=True, text=True)
        return result.returncode == 0, result.stdout + result.stderr


def find_compiler():
    return Msvc.find() or Gcc.find()


# -- the cache ---------------------------------------------------------------------------------------------------------

@contextlib.contextmanager
def cache_lock(folder: Path, wait: float = 1800.0):
    """One build per cache at a time (released by the OS if the holder dies)."""
    folder.mkdir(parents=True, exist_ok=True)
    handle = open(folder / "build.lock", "a+b")
    deadline = time.time() + wait
    try:
        while True:
            try:
                if os.name == "nt":
                    import msvcrt
                    handle.seek(0)
                    msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
                else:
                    import fcntl
                    fcntl.flock(handle.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except OSError:
                if time.time() > deadline:
                    raise BuildError(f"another native test build holds {folder / 'build.lock'}")
                time.sleep(0.2)
        yield
    finally:
        with contextlib.suppress(OSError):
            if os.name == "nt":
                import msvcrt
                handle.seek(0)
                msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)
        handle.close()


class Hashes:
    def __init__(self):
        self.known: dict[str, str | None] = {}

    def __call__(self, path: str) -> str | None:
        if path not in self.known:
            try:
                self.known[path] = hashlib.sha256(Path(path).read_bytes()).hexdigest()
            except OSError:
                self.known[path] = None
        return self.known[path]


def object_name(source: Path, root: Path) -> str:
    relative = source.resolve().relative_to(root.resolve()).as_posix()
    return re.sub(r"[^\w.-]", "_", relative[:-len(source.suffix)]) + ".obj"


def build(compiler=None, cache: Path = CACHE, root: Path = SOURCE, jobs: int | None = None, log=print) -> dict:
    """Compile what changed and link. Returns {"exe", "compiled", "reused", "linked", "seconds"}."""
    started = time.time()
    compiler = compiler or find_compiler()
    if compiler is None:
        raise BuildError("no C++ compiler found (MSVC through vswhere, g++ or clang++)")
    folder = cache / compiler.kind
    objects_dir = folder / "obj"
    exe = folder / ("eiformats_tests.exe" if os.name == "nt" else "eiformats_tests")
    with cache_lock(folder):
        objects_dir.mkdir(parents=True, exist_ok=True)
        manifest_path = folder / "manifest.json"
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            manifest = {}
        if manifest.get("schema") != SCHEMA or manifest.get("compiler") != compiler.key():
            manifest = {"schema": SCHEMA, "compiler": compiler.key(), "objects": {}}
        known = manifest["objects"]
        digest = Hashes()
        project = root.resolve()
        vendor = (project.parent / "ThirdParty").resolve()
        wanted, stale = [], []
        for source in sources(root):
            name = object_name(source, root)
            obj = objects_dir / name
            wanted.append(obj)
            entry = known.get(name)
            fresh = entry is not None and obj.exists() and all(digest(str(project.parent / path)) == sha
                                                                        for path, sha in entry["deps"].items())
            if not fresh:
                stale.append((source, obj, name))
        for name in set(known) - {o.name for o in wanted}:
            known.pop(name)
            with contextlib.suppress(OSError):
                (objects_dir / name).unlink()
        failures = []

        def compile_one(item):
            source, obj, name = item
            ok, output, included = compiler.compile(source, obj)
            return source, obj, name, ok, output, included

        if stale:
            log(f"compiling {len(stale)} of {len(wanted)} EIFormats files on {jobs or default_jobs()} jobs")
            with concurrent.futures.ThreadPoolExecutor(max_workers=jobs or default_jobs()) as pool:
                for source, obj, name, ok, output, included in pool.map(compile_one, stale):
                    if not ok:
                        known.pop(name, None)
                        with contextlib.suppress(OSError):
                            obj.unlink()
                        failures.append(f"{source.name}:\n{output.strip()}")
                        continue
                    # Only the project's own files decide freshness; the compiler key covers the standard library.
                    deps = [source] + [p for p in map(Path.resolve, included)
                                       if p.is_relative_to(project) or p.is_relative_to(vendor)]
                    known[name] = {"deps": {p.resolve().relative_to(project.parent).as_posix(): digest(str(p.resolve()))
                                            for p in deps}}
        manifest_path.write_text(json.dumps(manifest, indent=0, sort_keys=True), encoding="utf-8")
        if failures:
            with contextlib.suppress(OSError):
                exe.unlink()  # never leave an older runner that could still print "All EIFormats tests passed"
            raise BuildError("\n\n".join(failures))
        linked = False
        # The runner is linked again whenever its objects differ from the ones it was linked from: a source removed
        # with nothing else changed left the old runner running the deleted test file's cases (2026-12-07).
        names = sorted(o.name for o in wanted)
        if stale or not exe.exists() or manifest.get("linked") != names:
            ok, output = compiler.link(wanted, exe)
            if not ok:
                with contextlib.suppress(OSError):
                    exe.unlink()
                raise BuildError(f"link failed:\n{output.strip()}")
            linked = True
            manifest["linked"] = names
            manifest_path.write_text(json.dumps(manifest, indent=0, sort_keys=True), encoding="utf-8")
    return {"exe": exe, "compiled": len(stale), "reused": len(wanted) - len(stale), "linked": linked,
            "seconds": round(time.time() - started, 1)}


def run(exe: Path, names=(), timeout: float = 300.0) -> subprocess.CompletedProcess:
    with contextlib.ExitStack() as context:
        env = os.environ.copy()
        if showcase := env.get("EI_REBUILD_SHOWCASE"):
            import tomllib

            root = Path(showcase).resolve()
            effects = root / "Res" / "effects"
            stock = root.parents[1] / "assets" / "effects"
            if (effects / "ChainSparkCast.effect.toml").is_file() and stock.is_dir():
                # Preserve author order, including expression evaluation order.
                folder = Path(context.enter_context(tempfile.TemporaryDirectory()))
                for name in ("CastingFire", "CastingElectricity", "ChainSpark", "ChainSparkCast",
                             "ChainSparkHit", "ChainSparkShock", "showcase_aura", "showcase_hooks"):
                    base = stock if name.startswith("Casting") else effects
                    record = tomllib.loads((base / (name + ".effect.toml")).read_text(encoding="utf-8-sig"))
                    (folder / (name + ".json")).write_text(json.dumps(record, allow_nan=False), encoding="utf-8")
                env["EI_REBUILD_EFFECT_RECORDS"] = str(folder)
        return subprocess.run([str(exe), *names], capture_output=True, text=True, timeout=timeout, env=env)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("names", nargs="*", help="run only cases whose names contain one of these")
    parser.add_argument("--jobs", type=int, default=None, help="parallel compiles (default: cores - 1)")
    parser.add_argument("--clean", action="store_true", help="drop the object cache first")
    args = parser.parse_args(argv)
    if args.clean:
        shutil.rmtree(CACHE, ignore_errors=True)
    try:
        built = build(jobs=args.jobs)
    except BuildError as error:
        print(error, file=sys.stderr)
        return 2
    print(f"built in {built['seconds']} s: {built['compiled']} compiled, {built['reused']} reused")
    result = run(built["exe"], args.names)
    sys.stdout.write(result.stdout)
    sys.stderr.write(result.stderr)
    return result.returncode


if __name__ == "__main__":
    sys.exit(main())
