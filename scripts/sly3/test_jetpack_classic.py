#!/usr/bin/env python3
"""Verify the bundled classic Jetpack. Optional game replay requires Pillow and PAL or USA data."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile

from jetpack_classic import build


PACKAGE = "astra-jetpack-pro"
ITEM = PACKAGE + ":ability"
BASE = "files/Gadgets/Definitions/" + PACKAGE + "/"


def require(condition, detail):
    if not condition:
        raise ValueError(detail)


def verify_package(source, output):
    build(source, output)
    original = output.read_bytes()
    build(source, output)
    require(original == output.read_bytes(), "Non-reproducible package")
    for rejected, target in ((output, output), (output, output.with_suffix(".bad"))):
        try:
            build(rejected, target)
        except ValueError:
            pass
        else:
            raise ValueError("Accepted in-place conversion or a different package")
    require(not output.with_suffix(".bad").exists() and original == output.read_bytes(), "Unexpected output")
    with zipfile.ZipFile(source) as src, zipfile.ZipFile(output) as dst:
        definition = BASE + "ability.json"
        media = {
            "cover.png": "cover.png",
            BASE + "Audio/ability-start.wav": BASE + "Audio/start.wav",
            BASE + "Audio/ability-stop.wav": BASE + "Audio/stop.wav",
            BASE + "Audio/ability-overheat.wav": BASE + "Audio/limit.wav",
        }
        model = BASE + "Models/ability.glb"
        require(sorted(dst.namelist()) == sorted(["mod.json", definition, model, *media]), "Unexpected archive entries")
        require(hashlib.sha256(dst.read(model)).hexdigest() ==
                "32ae053656f0889aa9a43ad1488542f115f7c701b400fb60ae114ee40d968662",
                "The data-only model must preserve the chassis and omit the scripted flames")
        for path, old in media.items():
            require(dst.read(path) == src.read(old), path)
        manifest = json.loads(dst.read("mod.json"))
        require(manifest["id"] == PACKAGE and manifest["game"] == "sly3" and manifest["format"] == "safehouse-mod"
                and manifest["format_version"] == 1 and "permissions" not in manifest and "runtime" not in manifest
                and sorted(manifest["regions"]) == ["Europe", "Europe v1.00", "USA"], "Invalid classic manifest")
        guest = json.loads(src.read("mod.json"))
        require(guest["runtime"]["key"] == ITEM and guest["runtime"]["abi"] == "behavior.2"
                and sorted(guest["regions"]) == ["Europe", "USA"]
                and sorted(guest["permissions"]) == ["behavior.ability", "hud.panel", "runtime.basic"],
                "Unexpected region, runtime identity or permissions")
        expected = json.loads(src.read(definition))
        expected.update(behavior="jetpack", startSoundFile="ability-start.wav", stopSoundFile="ability-stop.wav",
                        overheatSoundFile="ability-overheat.wav")
        expected["attachment"]["file"] = "ability.glb"
        require(json.loads(dst.read(definition)) == expected, "Flight, attachment or translation mismatch")
    print("PASS classic data and reproducibility", hashlib.sha256(original).hexdigest(), flush=True)


def verify_game(game, data, package, root, renderer):
    from PIL import Image

    pal = (data / "SCES_534.09").is_file()
    require(pal != (data / "SCUS_974.64").is_file(), "Expected an extracted PAL or USA installation")
    mods = root / "profile/Mods"
    with zipfile.ZipFile(package) as archive:
        archive.extractall(mods / "Packages" / PACKAGE)  # Only the seven entries checked above.
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    for key in ("HOME", "TEMP", "TMP", "APPDATA", "LOCALAPPDATA", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME"):
        env[key] = str(root)
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_HIDDENWINDOW="1", SLY2N_RANDSEED="100", SLY2N_GADGETPRINT="1",
               SLY2_LANGUAGE="dutch" if pal else "english", SLY2N_SHOTAT="154,267,485,743",
               SLY2N_AUTOSAVEDIR=str(root / "autosaves"), SAFEHOUSE_CRASH_DIR=str(root / "crash"))
    # Assign, remove, reassign twice, then take off, release, overheat, cool and restart.
    buttons = ("SELECT@76+3,LEFT@90+2,RIGHT@100+2,L1@110+2,L1@135+2,L2@160+2,R2@185+2,"
               "TRIANGLE@210+3,R2@240+38,R2@363+180,R2@720+25")
    command = [game, "--data-dir", data, "--user-dir", mods.parent, "--mods", mods,
               "--languages-dir", root / "languages", "--headless", "--fixed-dt", "--renderer", renderer,
               "--size", "1280x720", "--frames", "790", "--press", buttons, "--mod-test-world"]
    path = root / "game.txt"
    with path.open("wb") as stream:
        subprocess.run(command, cwd=root, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=300, check=True)
    log = path.read_text(encoding="utf-8", errors="replace")
    require("native test floor ready" in log and "790 frames:" in log and "sly-runtime: active " not in log, path)
    require(("Renderer: Vulkan (chosen)" in log) == (renderer == "vulkan"), path)
    require(log.count("mods: gadget " + ITEM) == 1 and log.count("gadget: key 16384 ") == 1, path)
    require(re.findall(r"jetpack: assigned (\S+) slot=(\d+)", log) == [(ITEM, s) for s in "123"]
            and f"gadget: unbound {ITEM} slot=1 restored=" in log, path)
    events = re.findall(rf"jetpack: (start|stop) {ITEM} fuel=([\d.]+) heat=([\d.]+) z=(-?[\d.]+)", log)
    require([e[0] for e in events] == ["start", "stop"] * 3 and log.count("reason=overheat") == 1, path)
    rise = float(events[1][3]) - float(events[0][3])
    require(rise > 300 and float(events[1][1]) < 65 and float(events[3][2]) == 100
            and events[4][1:3] == ("80.00", "0.00"), path)
    require(re.findall(r"jetpack-audio: ability-(\w+)\.wav ", log) ==
            ["start", "stop", "start", "overheat", "start", "stop"], path)
    with Image.open(next(root.glob("frame_000154_*.png"))) as image:
        bounds = image.convert("RGB").crop((0, 562, 1280, 720)).getbbox()
        require(bounds and bounds[0] > 160 and bounds[2] < 1120 and bounds[3] <= 156, "Clipped gadget caption")
    for frame in (267, 485, 743):
        with Image.open(next(root.glob(f"frame_{frame:06d}_*.png"))) as image:
            colors = image.convert("RGB").crop((905, 652, 1034, 678)).getcolors(4096)
            hot = sum(n for n, (r, g, b) in colors if r > 2 * g and r > 100)
            require((hot > 240) == (frame == 485), "Unexpected heat meter")
    print(f"PASS {renderer} menu, audio, ascent {rise:.1f} cm, heat limit and recovery")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, metavar="SOURCE.sly3mod")
    parser.add_argument("--game", type=Path)
    parser.add_argument("--data", type=Path)
    parser.add_argument("--renderer", choices=("opengl", "vulkan"), default="opengl")
    parser.add_argument("--out", type=Path, help="Parent for the new private replay directory")
    args = parser.parse_args()
    if (args.game or args.data or args.out) and not (args.game and args.data and args.out):
        parser.error("Use --game, --data and --out together")
    with tempfile.TemporaryDirectory() as temp:
        output = Path(temp) / (PACKAGE + ".sly3mod")
        verify_package(args.source, output)
        if args.game:
            args.out.mkdir(parents=True, exist_ok=True)
            folder = Path(tempfile.mkdtemp(prefix="classic-jetpack-", dir=args.out.resolve()))
            print(folder, flush=True)
            verify_game(args.game.resolve(), args.data.resolve(), output, folder, args.renderer)
