"""Run the 73 Windows command and developer operations against real Sly 3 data.

python -B run_extensions.py GAME CLI DATA SCRATCH [--renderer opengl|vulkan]
Requires Python 3.10+, Pillow, NumPy, Windows x64, matching Guest Kit and game.
All game runs use new temporary profiles. No user mods or saves are loaded.
"""
import argparse
import collections
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
CATALOG = HERE.parents[2] / "downloads/slyforge-sdk/guide/API-CATALOG.json"
TESTS = {
    "Test-Levels.py": 8,
    "Test-SceneApi.py": 8,
    "Test-AnimationWorld.py": 7,
    "Test-Materials.py": 9,
    "Test-Environment.py": 10,
    "Test-Gameplay.py": 9,
    "Test-StoryLive.py": 11,
    "Test-ShaderPass.py": 3,
    "Test-DevDebug.py": 8,
}


def coverage():
    catalog = json.loads(CATALOG.read_bytes())
    grouped = collections.defaultdict(list)
    for row in catalog:
        if row.get("proof") in TESTS:
            if row["status"] != "test" or not all(row.get(field) for field in
                    ("abi", "signature", "permission", "description", "limit", "source", "example")):
                raise ValueError(f"Incomplete catalog row for {row['name']}")
            grouped[row["proof"]].append(row["name"])
    counts = {name: len(names) for name, names in grouped.items()}
    if counts != TESTS or len({name for names in grouped.values() for name in names}) != sum(TESTS.values()):
        raise ValueError(f"Unexpected extension test coverage {counts}")
    for test in TESTS:
        if not (HERE / test).is_file() and not (HERE.parent / test).is_file():
            raise FileNotFoundError(test)
    return grouped


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="*", type=Path, metavar="PATH")
    parser.add_argument("--renderer", choices=["opengl", "vulkan"], default="opengl",
                        help="Renderer for tests that support a choice")
    parser.add_argument("--catalog-only", action="store_true")
    args = parser.parse_args()
    groups = coverage()
    if args.catalog_only:
        print(f"PASS {sum(TESTS.values())} documented operations mapped to {len(groups)} test programs")
        return
    if len(args.paths) != 4:
        parser.error("Pass GAME CLI DATA SCRATCH")
    if not __debug__:
        parser.error("The game probes need Python assertions enabled")
    game, cli, data, scratch = (path.resolve(strict=True) for path in args.paths)
    region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
    folder = Path(tempfile.mkdtemp(prefix="sdk-extensions-", dir=scratch))
    print(folder, flush=True)
    results = {"region": region, "rendererOption": args.renderer, "tests": {}}
    for path in (game, cli, cli.with_suffix(".dll")):
        results[path.name] = hashlib.sha256(path.read_bytes()).hexdigest()
    for test in TESTS:
        script = HERE / test
        if not script.is_file():
            script = HERE.parent / test
        cmd = [game, cli, data, folder]
        if test == "Test-DevDebug.py":
            cmd.append(region)
        elif test == "Test-ShaderPass.py":
            cmd = [game, data, folder, args.renderer]
        elif test == "Test-AnimationWorld.py":
            cmd = [cli, data, folder, game, args.renderer]
        elif test not in ("Test-Gameplay.py", "Test-StoryLive.py"):
            cmd.append(args.renderer)
            if test == "Test-SceneApi.py":
                cmd.append("--stress")
        with (folder / (script.stem + ".log")).open("wb") as stream:
            status = subprocess.run([sys.executable, "-E", "-B", script, *cmd], cwd=folder,
                                    stdout=stream, stderr=subprocess.STDOUT).returncode
        print("FAIL" if status else "PASS", test, flush=True)
        results["tests"][test] = {"exit": status, "operations": groups[test]}
        (folder / "report.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
    if any(entry["exit"] for entry in results["tests"].values()):
        raise SystemExit(f"Failed probes. See {folder}")


if __name__ == "__main__":
    main()
