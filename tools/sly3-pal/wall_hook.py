"""Exercise two Outback wall hooks with Circle, a neutral hold and a jump.

The fixture places Sly once above the upper grip. Neither target selection
nor the hold, sparkles or release are forced. Use an unpacked PAL install.
"""

import argparse
import csv
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile


def check(log, trace):
    if not re.search(r"18695 cid 0x26 at -3156 -8192 1455: height 300 ", log):
        raise ValueError("Missing height limit from the translated hook description")
    sparks = re.findall(r"sparkles t [^:]+: \d+ at (-?\d+) (-?\d+) (-?\d+) on 18695 \(pe 420 of 24\)", log)
    for anchor in ((3480, 6578, 3562), (3613, 6882, 2985)):
        if not any(math.dist(tuple(map(int, point)), anchor) < 38 for point in sparks):
            raise ValueError(f"No native sparkle near hook {anchor}")
    if "hangfollow: grip blend 1 offset 60.0 0.0 50.0" not in log:
        raise ValueError("Missing native grip animation blend or hand offset")
    with trace.open(newline="") as stream:
        rows = {int(r["f"]): r for r in csv.DictReader(stream) if r["oid"] == "24"}
    for frame in range(310, 426):
        r = rows[frame]
        pos = tuple(float(r[k]) for k in ("x", "y", "z"))
        if r["state"] != "17" or not math.dist(pos, (3421.5, 6602.9, 3516.7)) < 3:
            raise ValueError(f"Lost the upper grip at frame {frame}")
    if not any(r["state"] == "3" and float(r["z"]) > 3800 for f, r in rows.items() if f > 430):
        raise ValueError("Cross did not launch Sly from the upper hook")


def run(exe, data):
    with tempfile.TemporaryDirectory(prefix="sly3-wall-hook-") as tmp:
        root = Path(tmp)
        route = root / "hook.route"
        trace = root / "player.csv"
        route.write_text("after-warp 0\ninput 300 CROSS@16+5,CIRCLE@246+6,CIRCLE@269+5\n"
                         "wait 130\ninput 60 CROSS@1+5\n", encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100",
                   SLY2N_ROUTE=f"{route}@0", SLY3_PLAYERTRACE=str(trace), SLY2N_JTPRINT="1",
                   SLY2N_TELEPORT="3385 6590 3650@240", SLY2N_HANGPRINT="1", SLY2N_SPARKLEPRINT="1",
                   SLY2N_AUTOSAVEDIR=str(root / "Saves"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SDL_AUDIODRIVER="dummy")
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "495", "--headless",
               "--fixed-dt", "--no-mod-packages", "--world", "8:2576"]
        log = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=env, cwd=root, text=True, errors="replace", timeout=120).stdout
        check(log, trace)
        print("PASS Outback hook heights, both sparkle emitters, grip blend, hold and jump")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    run(args.exe.resolve(strict=True), args.data.resolve(strict=True))
