"""Reproduce the rotating hook and two pit recovery failures in PAL Dark Caves."""

import argparse
import csv
import math
import os
from pathlib import Path
import subprocess
import tempfile


def check(exe, data, scenario, hz=59.94):
    with tempfile.TemporaryDirectory(prefix="sly3-cave-") as tmp:
        root = Path(tmp)
        trace = root / "player.csv"
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100",
                   SLY3_PLAYERTRACE=str(trace), SLY2N_SAFEDEBUG="1", SLY2N_HITDEBUG="1",
                   SLY2N_AUTOSAVEDIR=str(root / "Saves"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SDL_AUDIODRIVER="dummy")
        if hz == 50:
            env["SLY2N_FIXEDDT"] = "0.02"
        if scenario == "hook":
            # Place once above the rotating arm. Only press Circle for the
            # initial grab. After Cross the engine must bring Sly back unaided.
            route = root / "hook.route"
            route.write_text("after-warp 0\nwait 310\nonlo 9607 0 11\n"
                             "input 680 CIRCLE@8+6,L1@60+3,CROSS@84+5\n", encoding="ascii")
            env.update(SLY2N_ROUTE=f"{route}@0", SLY3_GADGETSLOTS="25", SLY2N_GADGETPRINT="1")
            frames = 820
        else:
            # Enter the hazard while a script pauses damage, or miss the sensor entirely.
            env["SLY2N_TELEPORT"] = "-5600 -3100 " + ("-800@45" if scenario == "paused" else "-5000@310")
            frames = 620
        command = [exe, "--data-dir", data, "--user-dir", root, "--frames", str(frames),
                   "--headless", "--fixed-dt", "--no-mod-packages", "--world", "12:2831"]
        log = subprocess.run(command, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True, errors="replace", timeout=150, check=True).stdout
        with trace.open(newline="") as stream:
            rows = [r for r in csv.DictReader(stream) if r["oid"] == "24"]
        if len(rows) < frames - 1 or log.count("SAFEPLACE event=choose ") != 1:
            raise ValueError(f"{scenario} at {hz} Hz, {len(rows)} samples and "
                             f"{log.count('SAFEPLACE event=choose ')} recoveries, expected one recovery")
        if scenario == "hook":
            # Sly 3's item 25 maps to action 23. Press it while hanging from a blue hook.
            if (rows[370]["state"] != "4" or "gadget: sly can't use 23 now" not in log
                    or "gadget: sly starts 23 " in log):
                raise ValueError("Smoke Bomb was not rejected while hanging from the hook")
            if log.count("JUMP_ATTACH hero=24 owner=5929 state=14 ") != 2:
                raise ValueError("Expected an initial grip and automatic reattachment to the moving hook")
            if not any(r["state"] == "5" for r in rows[395:]) or any(r["state"] != "4" for r in rows[-120:]):
                raise ValueError("Expected fall damage followed by a sustained grip")
            if math.dist(xyz(rows[-120]), xyz(rows[-1])) < 50:
                raise ValueError("The recovered actor did not follow the rotating hook")
        else:
            if scenario == "paused" and "damage: rejected (the pads paused)" not in log:
                raise ValueError("Did not exercise temporary immunity")
            if scenario == "void" and log.count("24 from -1 (filter 0x4000 state 10)") != 1:
                raise ValueError("Expected exactly one fall hit below the pit")
            if any(math.dist(xyz(rows[35]), xyz(r)) > 8 for r in rows[-120:]):
                raise ValueError("Did not return to solid ground after the fall")
        print(f"PASS Dark Caves {scenario} at {hz} Hz, one recovery and 120 stable frames")


def xyz(row):
    return tuple(float(row[key]) for key in ("x", "y", "z"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    for scenario, hz in (("hook", 59.94), ("hook", 50), ("paused", 59.94), ("void", 59.94)):
        check(args.exe.resolve(strict=True), args.data.resolve(strict=True), scenario, hz)
