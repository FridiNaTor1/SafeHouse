"""Compile both editable projects. Pass --game GAME --data DIR for a region-specific Test World replay."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
from zipfile import ZipFile

GUEST = Path(__file__).resolve().parents[1]
SAMPLES = GUEST.parents[2] / "downloads/slyforge-sdk/samples"


def run(root, label, *args, **variables):
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "TEMP", "TMP"), str(root)))
    env.update(variables)
    result = subprocess.run(args, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    (root / f"{label}.log").write_bytes(result.stdout)
    if result.returncode:
        raise RuntimeError(f"Check {root / (label + '.log')}")
    return result.stdout.decode("utf-8", errors="replace")


def build(root, cli, region):
    path = SAMPLES / "npc-arena" / region / "NPC Arena.slyn"
    with ZipFile(path) as archive:
        for name in set(archive.namelist()) - {"mod.json"}:
            assert archive.read(name) == (path.parent / name).read_bytes(), name
        for header in ("npc.h", "boss.h"):
            sdk = (GUEST / "include/sly" / header).read_text()
            assert sdk == (SAMPLES / "sdk/include/sly" / header).read_text()
            assert sdk == archive.read("include/" + header).decode()
        assert (GUEST / "samples/npc-arena/main.cpp").read_text() == archive.read("src/main.cpp").decode()
    project = root / region / path.name
    run(root, region + "-unpack", cli, "unpack", path, project)
    run(root, region + "-build", cli, "build", project)
    package = project.parent / "dist/npc-arena.sly3mod"
    info = json.loads(run(root, region + "-inspect", cli, "library", "inspect", package))
    assert info["Regions"] == ["Europe" if region == "PAL" else "USA"]
    assert info["UsesCommands"] and info["UiDraw"] and len(info["Assets"]) == 2
    print("PASS", region, info["Name"], "WASM + models", flush=True)
    return package, info


def replay(root, cli, game, data, package, info, recall):
    folder = root / ("recall" if recall else "assist")
    mods = folder / "Mods"
    mods.mkdir(parents=True)
    run(folder, "install", cli, "package.install", mods, package, info["Digest"])
    run(folder, "enable", cli, "package.enable", mods, info["Id"], info["Digest"])
    args = [game, "--data-dir", data, "--user-dir", folder, "--mods", mods, "--headless", "--fixed-dt",
            "--renderer", "opengl", "--size", "1280x720", "--mod-test-world", "--no-mod-packages",
            "--guest-library", mods, "--guest-required", info["Id"], "--frames", "1100" if recall else "530"]
    if recall:
        args += ["--press", "L1@53+3"]
    log = run(folder, "game", *args, SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(folder / "writes"),
              SAFEHOUSE_CRASH_DIR=str(folder / "crash"), SLY2N_SHOTAT="34,78,180,295,430,700")
    assert "quarantined" not in log and "Arena command failed" not in log, folder
    markers = ["Arena recall", "Arena Cinder wins"] if recall else ["Arena phase II", "Arena phase III", "Arena Pip wins"]
    for marker in ["sly-runtime: active npc-arena", "Arena ready", *markers, "sly-runtime: released npc-arena"]:
        assert marker in log, (folder, marker)
    print("PASS", folder.name, *markers, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("scratch", type=Path)
    parser.add_argument("--game", type=Path)
    parser.add_argument("--data", type=Path, nargs="+")
    args = parser.parse_args()
    if bool(args.game) != bool(args.data):
        parser.error("--game and --data need to be supplied together")
    root = Path(tempfile.mkdtemp(prefix="arena-", dir=args.scratch.resolve(strict=True)))
    cli = args.cli.resolve(strict=True)
    print(root, flush=True)
    packages = {region: build(root, cli, region) for region in ("PAL", "USA")}
    for data in args.data or []:
        data = data.resolve(strict=True)
        region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
        package, info = packages[{"Europe": "PAL", "USA": "USA"}[region]]
        for recall in (False, True):
            replay(root / "profiles" / region, cli, args.game.resolve(strict=True), data, package, info, recall)


if __name__ == "__main__":
    main()
