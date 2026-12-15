"""Replay a Canal Coupe garage spawn, drive and moving exit in Venice Free Roam.

Run with Python 3.10+ and an installed, approved mod library containing the
Canal Coupe as its only vehicle. The jetpack may stay enabled. Example:

    python Test-CoupeRollingExit.py GAME_EXE SLY3_DATA MODS NEW_EVIDENCE_DIRECTORY

Add --route forward or --route reverse to use the flat Test World at full
forward or reverse speed. The default Venice route is a shorter city drive.
Use --pose with vehicle_pose_test.py alongside this script to verify blending.

The game uses a private copy of Mods and a new local profile. No mod grants are
created. This uses ordinary controller inputs and works without save data or
character teleports. Inspect the captured frames for visual quality.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
from typing import NamedTuple

class Replay(NamedTuple):
    world: int
    ready: str
    exit_frame: int
    frames: int
    buttons: str
    shots: tuple[int, ...]


def route(name):
    # Allow the vehicle world to stream in before walking to the door.
    garage = "L3@280+3,R3@280+3,CROSS@290+2"
    if name == "venice":
        return Replay(3, "mod free roam: v_ext ready", 779, 1060,
                      f"LY=255@10+80,{garage},LY=0@513+39,LX=186@513+39,"
                      "TRIANGLE@575+3,CROSS@748+34,TRIANGLE@779+2",
                      (286, 505, 635, 697, 760, 779, 802, 818, 830, 840, 850, 862, 880, 910, 975))
    pedal = "CROSS" if name == "forward" else "SQUARE"
    return Replay(4, "native test floor ready", 860, 1300,
                  f"{garage},LX=255@515+39,LY=201@515+24,TRIANGLE@571+2,"
                  f"{pedal}@760+103,TRIANGLE@860+2",
                  (286, 505, 635, 697, 760, 860, 885, 910, 920, 930, 940, 950, 980, 1010, 1200))


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def read_frames(path, ids):
    frames = {}
    tick = -1
    with path.open(encoding="ascii") as stream:
        for line in stream:
            words = line.split()
            if not words:
                continue
            if words[0] == "F":
                tick = int(words[1])
                frames[tick] = {}
            elif len(words) >= 6 and words[0].isdigit() and int(words[1]) in ids:
                position = tuple(map(float, words[3:6]))
                require(all(map(math.isfinite, position)), f"Invalid position at frame {tick}")
                frames[tick][int(words[1])] = position
    return frames


def check(out, report):
    test = route(report["route"])
    pressed, end = test.exit_frame, test.frames
    log = (out / "game.log").read_text(encoding="utf-8", errors="replace")
    err = (out / "stderr.log").read_text(encoding="utf-8", errors="replace")
    live, done, _ = log.partition(f"{end} frames: update ")
    require(done and test.ready in live, "World did not run to completion")
    require(f"vehicle guest initialized, world {test.world}, key canal-coupe" in live
            and "sly-runtime: active canal-coupe " in live, "Missing active Coupe WASM")
    require(not re.search(r"quarantined|guest rejected|grant mismatch|guest shutdown failed|"
                          r"no safe exit|sly-runtime: revoked", log + err),
            "Runtime error, check game.log and stderr.log")
    menu = re.findall(r"guest menu: (opened|selected \w+|closed)", live)
    report["garage"] = menu
    require(menu == ["opened", "selected place", "closed"], "Garage input failed")
    parked = re.findall(r"vehicle spawn: canal-coupe parked oid=(\d+).*?walking=(\d+)", live)
    require(len(parked) == 1, "Expected exactly one Coupe from the garage")
    vehicle, actor = map(int, parked[0])
    require(live.count(f"entered oid={vehicle}, driver={actor}") == 1
            and live.count(f"exited oid={vehicle}, restored={actor}, parked=1") == 1,
            "The same character must board and exit the same vehicle")
    owners = {int(t): int(oid) for t, oid in re.findall(r"cmtick f (\d+) .*? po (\d+) pos ", live)}
    require(owners.get(pressed) == vehicle, "Missing vehicle control before exit")
    handoff = next((t for t in range(pressed + 1, end) if owners.get(t) == actor), None)
    require(handoff is not None and pressed + 30 < handoff < pressed + 120, "Missing exit animation or control handoff")
    require(all(owners.get(t) == actor for t in range(handoff, end)), "Lost character control after exit")
    frames = read_frames(out / "frames.txt", {actor, vehicle})
    span = range(pressed - 1, end)
    require(all(actor in frames.get(t, {}) and vehicle in frames[t] for t in span),
            "Actor or vehicle missing from frame dump")
    car = {t: frames[t][vehicle][:2] for t in span}
    player = {t: frames[t][actor] for t in span}
    # Project distances along the pre-exit heading so a rebound or a sideways
    # jump cannot look like the car continuing to roll down the road.
    before = math.dist(car[pressed], car[pressed-1])
    require(before > 5, "Not moving fast enough when Triangle was pressed")
    heading = [(a - b) / before for a, b in zip(car[pressed], car[pressed-1])]
    if test.world == 4:
        direction = 1 if report["route"] == "forward" else -1
        require(direction * heading[0] > .8, "Unexpected direction on the test floor")

    def forward(a, b):
        return sum(d * (y - x) for d, x, y in zip(heading, a, b))

    next_step = forward(car[pressed], car[pressed+1])
    coast = forward(car[pressed], car[handoff])
    after = forward(car[handoff], car[handoff+15])
    player_step = forward(player[handoff], player[handoff+1])
    drift = math.dist(car[end-30], car[end-1])
    offset = [tuple(x - y for x, y in zip(player[t], frames[t][vehicle]))
              for t in range(pressed, handoff + 1)]
    jump = max(map(math.dist, offset, offset[1:]))
    report.update(handoff=handoff, firstStepCm=round(next_step, 3), previousStepCm=round(before, 3),
                  beforeHandoffCm=round(coast, 2), afterHandoff15FramesCm=round(after, 2),
                  driverFirstStepCm=round(player_step, 2), maxDriverRelativeStepCm=round(jump, 2),
                  finalDriftCm=round(drift, 2))
    require(.8 * before < next_step < 1.15 * before, "Car lost momentum on exit input")
    require(coast > 150 and after > 20, "Car stopped before or immediately after handoff")
    require(player_step > .25, "Driver lost all forward motion on handoff")
    require(jump < 12 and math.dist(offset[0], offset[-1]) > 75,
            "Driver jumped relative to the vehicle or failed to move through the door")
    require(drift < 3, "Car failed to coast to rest")
    initial = re.findall(r"vehicle spawn: exit requested at ([\d.]+) cm/s", live)
    contact = re.findall(r"vehicle spawn: ground contact at ([\d.]+) cm/s, driver ([\d.]+) cm/s", live)
    require(len(initial) == len(contact) == 1, "Missing moving exit diagnostics")
    speed, ground, carry = map(float, (initial[0], *contact[0]))
    report["speedCmPerSec"] = dict(whenPressed=speed, atHandoff=ground, driver=carry)
    require(speed > ground > 100 and 0 < carry <= 450, "Unexpected wheel resistance or driver carry")
    require("guest garage: focus id=canal-coupe index=1 total=1" in live,
            "The Coupe card did not receive focus in the single-vehicle garage")
    if report["renderer"] != "none":
        for shot in test.shots:
            require(any(out.glob(f"frame_{shot:06d}_t*.png")), f"Capture {shot} missing")
    if report.get("checkPose"):
        from vehicle_pose_test import check_blends
        report["blends"] = check_blends(live)
    report["passed"] = True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "data", "mods", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--renderer", choices=("vulkan", "opengl", "none"), default="vulkan")
    parser.add_argument("--route", choices=("venice", "forward", "reverse"), default="venice")
    parser.add_argument("--pose", action="store_true", help="Check all five driver animation transitions")
    args = parser.parse_args()
    test = route(args.route)
    runtime, data, mods = (p.resolve(strict=True) for p in (args.runtime, args.data, args.mods))
    out = args.output.resolve()
    require(not any(out.is_relative_to(path) for path in (mods, data, runtime.parent)),
            "Use a new evidence folder outside the game and mod library")
    metadata = json.loads((data / "extraction_manifest.json").read_bytes())
    require(metadata.get("game") == "sly3", "Use extracted Sly 3 installation data")
    package = mods / "Packages/canal-coupe"
    wasm = package / "binaries/main.wasm"
    manifest = json.loads((package / "mod.json").read_bytes())
    require(manifest.get("format_version") == 3 and metadata["region"] in manifest["regions"],
            "Use the Canal Coupe format 3 package for the selected game region")
    report = dict(passed=False, route=args.route, checkPose=args.pose, renderer=args.renderer, runtimeSha256=digest(runtime),
                  region=metadata["region"], moduleSha256=digest(wasm), press=test.buttons)
    out.mkdir(parents=True, exist_ok=False)
    shutil.copytree(mods, out / "Mods", ignore=shutil.ignore_patterns("library.lock"))
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(LOCALAPPDATA=str(out), APPDATA=str(out), TMP=str(out), TEMP=str(out),
               SLY2N_AUTOSAVEDIR=str(out / "writes"), SAFEHOUSE_CRASH_DIR=str(out / "crash"),
               SDL_AUDIODRIVER="dummy", SLY3_CMTICK="1", SLY3_VEHICLE_SPAWN_TRACE="1",
               SLY3_DUMPOIDS=",24,38546,", SLY3_RCPRINT="1")
    if args.pose:
        env["SLY3_VEHICLE_POSE_TRACE"] = "1"
    cmd = [str(runtime), "--data-dir", str(data), "--user-dir", str(out), "--mods", str(out / "Mods"),
           "--headless", "--fixed-dt", "--frames", str(test.frames),
           "--press", test.buttons, "--frame-dump", "frames.txt"]
    cmd += ["--world", "3", "--mod-free-roam"] if test.world == 3 else ["--mod-test-world"]
    if args.renderer != "none":
        cmd += ["--renderer", args.renderer, "--size", "960x540", "--screenshot", str(out / "shot.png")]
        env["SLY2N_SHOTAT"] = ",".join(map(str, test.shots))
    (out / "command.json").write_text(json.dumps(cmd, indent=2), encoding="utf-8")
    try:
        with (out / "game.log").open("wb") as stdout, (out / "stderr.log").open("wb") as stderr:
            subprocess.run(cmd, env=env, cwd=out, stdout=stdout, stderr=stderr, check=True,
                           timeout=420, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        check(out, report)
    except Exception as error:
        report["error"] = str(error)
        raise
    finally:
        text = json.dumps(report, indent=2)
        (out / "results.json").write_text(text, encoding="utf-8")
        print(text)


if __name__ == "__main__":
    main()
