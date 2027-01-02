"""Verify Triangle during Bentley's jump and Square combo in a clean PAL Outback start."""

import argparse
import json
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile


def play(exe, data, buttons):
    with tempfile.TemporaryDirectory(prefix="sly3-bentley-") as tmp:
        root = Path(tmp)
        route = root / "input.route"
        route.write_text(f"after-warp 0\ninput 180 {buttons}\n", encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100",
                   SLY3_START="6381,3861,1155,0", SLY3_STARTOID="25", SLY2N_ROUTE=f"{route}@0",
                   SLY2N_FIXEDDT="0.02", SLY2N_BOMBPRINT="1", SLY3_COMBODBG="1",
                   SLY2N_AUTOSAVEDIR=str(root / "Saves"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SDL_AUDIODRIVER="dummy")
        command = [exe, "--data-dir", data, "--user-dir", root, "--frames", "150",
                   "--headless", "--fixed-dt", "--no-mod-packages", "--world", "8"]
        run = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True,
                             errors="replace", timeout=150, check=True)
    frames = [json.loads(line[11:]) for line in run.stderr.splitlines() if line.startswith("BOMB_FRAME ")]
    for frame in frames:
        frame["active"] = [row for pool in frame["pools"] if pool["ability"] == 4
                           for row in pool["rows"] if row["active"]]
    return frames, run.stdout


def check(exe, data, kick, repeat=False):
    # Hold through landing on the ordinary jump. A fresh ground press must still use the hold clip.
    buttons = "CROSS@35+24," + ("SQUARE@41+5,TRIANGLE@49+3" if kick else "TRIANGLE@49+40,TRIANGLE@96+4")
    if repeat:
        buttons = "CROSS@35+24,TRIANGLE@49+3,TRIANGLE@55+3,TRIANGLE@61+3,TRIANGLE@96+4"
    frames, log = play(exe, data, buttons)
    before = [f for f in frames if 28 <= f["frame"] < 35 and f["state"] == 0]
    first = next((f for f in frames if f["active"]), None)
    if not before or not first or not 48 <= first["frame"] <= 51 or first["state"] != 2:
        raise ValueError(f"{buttons} did not drop while jumping, first active frame {first and first['frame']}")
    height = before[-1]["bpos"][2]
    bomb = first["active"][0]
    if bomb["state"] != 1 or bomb["pos"][2] <= height or math.dist(first["bpos"], bomb["pos"]) > 250:
        raise ValueError(f"Expected a falling bomb near airborne Bentley, got {bomb}")
    drop = [f for f in frames if first["frame"] <= f["frame"] < 95]
    if not any(f["state"] == 2 and f["airClip"] for f in drop):
        raise ValueError("Missing airborne bomb arm animation")
    if any(f["state"] == 0 and f["airClip"] for f in drop):
        raise ValueError("Airborne bomb clip survived landing")
    for f in drop:
        rows = f["active"]
        if len(rows) != 1 or rows[0]["row"] != bomb["row"] or rows[0]["held"] or rows[0]["locked"] or f["hold"] != -1:
            raise ValueError(f"Unexpected repeat or held bomb at frame {f['frame']}")
    if not any(f["state"] == 0 and f["active"][0]["state"] == 2 for f in drop):
        raise ValueError("Bentley and the bomb did not land")
    if kick:
        start = re.search(r"combo3: f ([\d.]+) state -1 -> 1 def 7138 clip 7344 ", log)
        end = re.search(r"combo3: f ([\d.]+) event 0x2A2", log)
        if not start or not end or not float(start[1]) < first["time"] < float(end[1]):
            raise ValueError("Square's airborne combo did not span the drop")
    else:
        ground = [f for f in frames if f["frame"] >= 96]
        held = any(f["state"] == 8 and any(r["held"] and r["locked"] for r in f["active"]) for f in ground)
        landed = any(len(f["active"]) == 2 and all(r["state"] == 2 for r in f["active"]) for f in ground)
        if not held or not landed:
            raise ValueError("The subsequent ground press did not hold and release a second bomb")
    print(f"PASS {buttons} dropped at frame {first['frame']}, Bentley and bomb landed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    for kick in (False, True):
        check(args.exe.resolve(strict=True), args.data.resolve(strict=True), kick)
    check(args.exe.resolve(strict=True), args.data.resolve(strict=True), False, repeat=True)
