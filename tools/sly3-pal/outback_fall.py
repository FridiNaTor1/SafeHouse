"""Verify Outback's off-map recovery after taking a rail with Circle.

The fixture places Sly above the rail and, after jumping off, beneath the
water sensors. The game records the safe place, handles damage and recovers.
"""

import argparse
import csv
import math
import os
from pathlib import Path
import subprocess
import tempfile


def check(log, trace):
    with trace.open(newline="") as stream:
        rows = [r for r in csv.DictReader(stream) if r["oid"] == "24"]
    rail = next((r for r in rows if r["f"] == "359" and r["state"] == "8"), None)
    if not rail or "24 starts kind 3 on 34243" not in log:
        raise ValueError("Sly did not take Outback rail 34243 with Circle")
    if not any(float(r["z"]) < -2000 for r in rows):
        raise ValueError("The test did not reach the void")
    if log.count("24 from -1 (filter 0x4000 state 10)") != 1:
        raise ValueError("Expected one fall hit with base damage 10")
    if log.count("SAFEPLACE event=choose ") != 1:
        raise ValueError("Expected exactly one safe-place recovery")
    anchor = tuple(float(rail[k]) for k in ("x", "y", "z"))
    if len(rows) < 700:
        raise ValueError("Incomplete Outback trace")
    for row in rows[-120:]:
        pos = tuple(float(row[k]) for k in ("x", "y", "z"))
        if row["state"] != "8" or not math.dist(anchor, pos) < 5:
            raise ValueError(f"Sly did not stay on the recovered rail at frame {row['f']}")


def run(exe, data):
    with tempfile.TemporaryDirectory(prefix="sly3-outback-") as tmp:
        root = Path(tmp)
        route = root / "input.route"
        route.write_text("after-warp 0\ninput 225 CROSS@16+5\n"
                         "aim 110 -324 -2550 walk CIRCLE@24+6,CIRCLE@42+4\n"
                         "input 365 CROSS@26+5\n", encoding="ascii")
        trace = root / "player.csv"
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100",
                   SLY2N_ROUTE=f"{route}@0", SLY3_PLAYERTRACE=str(trace), SLY2N_INTERPRINT="1",
                   SLY2N_TELEPORT="-324 -4004 1820@240;1000 1000 -1600@390",
                   SLY2N_SAFEDEBUG="1", SLY2N_HITDEBUG="1", SLY2N_AUTOSAVEDIR=str(root / "Saves"),
                   SAFEHOUSE_CRASH_DIR=str(root / "crash"), SDL_AUDIODRIVER="dummy")
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "710",
               "--headless", "--fixed-dt", "--no-mod-packages", "--size", "640x480",
               "--world", "8:2576"]
        log = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=env, cwd=root, text=True, errors="replace", timeout=150).stdout
        check(log, trace)
        print("Outback rail 34243, one fall hit and stable recovery passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    run(args.exe.resolve(strict=True), args.data.resolve(strict=True))
