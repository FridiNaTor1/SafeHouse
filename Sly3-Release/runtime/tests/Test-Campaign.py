"""Verify the Campaign Studio sample in a private Windows Test World.

Run after SlySdk --smoke-campaign OUT. Arguments are GAME CLI DATA ROUTE_ROOT
SCRATCH [opengl|vulkan]. ROUTE_ROOT is the Route-* directory in OUT. Uses real
gameplay for the button chord, zone landing, checkpoints, timed tasks and exits.
SLY3_SETPOS supplies positions between objectives, so this is not a traversal test.
No existing player library, settings, profile or save is read or written.
"""
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


game, cli, data, route, scratch = (Path(arg).resolve(strict=True) for arg in sys.argv[1:6])
renderer = sys.argv[6] if len(sys.argv) > 6 else "opengl"
check(renderer in ("opengl", "vulkan"), "Unsupported backend")
region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
check(region in ("Europe", "USA"), "Unsupported edition")
root = Path(tempfile.mkdtemp(prefix="campaign-" + region + "-", dir=scratch))
print(root, flush=True)
rights = ["runtime.basic", "hud.write", "player.read", "entity.read", "ui.draw", "input.read",
          "save.read", "save.write", "player.write", "physics.write", "level.write", "terrain.write", "mission.write"]
chord = "R1@75+65,DOWN@75+65"
evidence = {"region": region, "renderer": renderer, "game": hashlib.sha256(game.read_bytes()).hexdigest(),
            "steps": [], "positions": "SLY3_SETPOS between objectives, native entry and exit", "packages": {}}


def run(folder, label, args, extra=None):
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "CANE"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy")
    env.update(extra or {})
    result = subprocess.run(args, cwd=folder, env=env, timeout=240, capture_output=True,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    log = (result.stdout + result.stderr).decode("utf-8", "replace")
    (folder / (label + ".log")).write_text(log, encoding="utf-8")
    check(result.returncode == 0, f"{label} exited with {result.returncode} in {folder}")
    return log


def install(build):
    folder = root / build
    mods = folder / "Mods"
    mods.mkdir(parents=True)
    package, = (route / build / "Source" / "dist").glob("campaign-*.sly3mod")
    info = json.loads(run(folder, "review", [cli, "package.validate", mods, package]))
    check(info["Permissions"] == rights and info["Regions"] == ["Europe", "USA"]
          and not info.get("Dependencies") and not info.get("Diagnostics"), "Unexpected campaign rights/dependencies")
    run(folder, "install", [cli, "package.install", mods, package, info["Digest"]])
    run(folder, "enable", [cli, "package.enable", mods, info["Id"], info["Digest"]])
    evidence["packages"][build] = hashlib.sha256(package.read_bytes()).hexdigest()
    return folder, mods, info["Id"]


def trial(installed, label, frames, expected, steps=(), buttons=chord):
    parent, mods, module = installed
    out = parent / label
    out.mkdir()
    args = [game, "--data-dir", data, "--user-dir", parent, "--mods", mods,
            "--mod-test-world", "--no-mod-packages", "--guest-library", mods, "--guest-required", module,
            "--headless", "--fixed-dt", "--frames", str(frames), "--renderer", renderer, "--size", "800x600"]
    if buttons:
        args += ["--press", buttons]
    env = {"SLY3_PLAYERTRACE": "trace.csv"}
    if steps:
        env["SLY3_SETPOS"] = ";".join(f"{frame}:{x} {y} {z}" for frame,x,y,z in steps)
    log = run(out, "game", args, env)
    check(f"sly-runtime: active {module} " in log and f"sly-runtime: released {module}" in log, "Module lifecycle missing")
    check(not any(bad in log for bad in ["guest rejected", "quarantined", "grant mismatch", "Campaign checkpoint failed"]),
          f"Guest failed in {label}")
    if expected is not None:
        files = list(parent.rglob("level-v1.json"))
        check(len(files) == 1, f"Missing or ambiguous checkpoint in {label}")
        state = json.loads(files[0].read_bytes())
        check((state["index"], state["value"]) == expected, f"{label} wrong checkpoint {state}, expected {expected}")
    with (out / "trace.csv").open(encoding="ascii") as stream:
        samples = {int(row["f"]): tuple(float(row[k]) for k in ("x", "y", "z")) for row in csv.DictReader(stream)}
    evidence["steps"].append({"name": label, "checkpoint": expected, "frames": frames, "buttons": buttons})
    return samples, log


def position(samples, frame, x, y, z):
    p = samples[frame]
    check(math.dist(p[:2], (x,y)) < 45 and z - 10 <= p[2] <= z + 195, f"Unexpected landing {frame}: {p}")


release = install("Release")
idle, _ = trial(release, "no-auto-start", 160, None, buttons="")
check(not list(release[0].rglob("level-v1.json")), "Release must not enter the campaign automatically")
position(idle, 145, 0, 0, 0)
start, _ = trial(release, "entry", 200, (0, 0))
position(start, 178, 2950, -750, 440)
short, _ = trial(release, "early-leave", 348, (0, 1),
                 [(172,2950,-250,550), (233,4450,250,550), (267,2950,-250,550)])
position(short, 322, 2950, -250, 452)
portal, _ = trial(release, "resume-and-portal", 740, (2,8),
                  [(189,4450,250,550), (435,4450,750,564), (529,7450,-750,674)])
position(portal, 495, 6950, 750, 562)
finish, _ = trial(release, "ending", 615, (2,0xffffffff), [(220,7950,750,686), (510,8450,-750,686)])
position(finish, 177, 6950, 750, 562)
position(finish, 591, 0, 0, 0)
restart, _ = trial(release, "replay-and-manual-exit", 355, (0,0), buttons=chord+",R1@209+65,DOWN@209+65")
position(restart, 175, 2950, -750, 440)
position(restart, 321, 0, 0, 0)
target = install("ChapterTest")
selected, log = trial(target, "selected-chapter", 175, (2,0), buttons="")
check("Campaign objective active" in log, "No native objective acknowledgement")
position(selected, 151, 6950, 750, 562)
check(evidence["packages"]["Release"] != evidence["packages"]["ChapterTest"], "Test entry leaked to release")
(root / "passed.json").write_text(json.dumps(evidence, indent=2), encoding="utf-8")
print("PASS", region, renderer, root)
