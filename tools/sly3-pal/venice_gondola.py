"""Controlled PAL Venice landing, idle turn, walk and jump on a moving gondola."""

import argparse
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile


# Place Sly once, off-centre above the first gondola. Only pad input follows.
ROUTE = """after-warp 0
wait 52
onlo 153456 100 0 75 -80
wait 285
aim 14 12400 8000 walk -
wait 24
input 64 CROSS@1+5
"""


def check(log):
    if ("disc: Europe v1.00 (SCES-53409)" not in log or "save: none" not in log
            or "flow: world 3 v_ext loaded" not in log or "route: completed at frame 441" not in log):
        raise ValueError("Expected the complete Venice route in a fresh PAL profile")
    # 140130 drives the first 153456 instance. Take the first pose pair per tick,
    # before the next physics update, and rotate the offset into the boat's frame.
    poses = {}
    pattern = (r"^pos t (\S+) 140130 cid \S+ at (\S+) (\S+) \S+ ang (\S+) inworld 1\s+"
               r"pos t \1 24 cid \S+ at (\S+) (\S+) \S+ ang (\S+) inworld 1")
    for t, *values in re.findall(pattern, log, re.M):
        x, y, angle, px, py, heading = map(float, values)
        c, s = math.cos(math.radians(angle)), math.sin(math.radians(angle))
        local = ((px - x) * c + (py - y) * s, (py - y) * c - (px - x) * s)
        poses.setdefault(t, (local, heading - angle, angle))
    frames = re.findall(r"^floor t (\S+) st (\d+) sly \(\S+ \S+ (\S+)\) root (\S+)", log, re.M)
    if len(frames) != 455 or any(t not in poses for t, *_ in frames[130:377]):
        raise ValueError("Incomplete floor or pose trace")
    idle = frames[130:339]
    if any(state != "0" or root != "153456" for _, state, _, root in idle):
        raise ValueError("Sly did not stay standing on the gondola")
    start, yaw, angle = poses[idle[0][0]]
    drift = max(math.dist(start, poses[t][0]) for t, *_ in idle)
    turn = abs(poses[idle[-1][0]][2] - angle)
    yaw_error = max(abs(poses[t][1] - yaw) for t, *_ in idle)
    # The trace rounds both world positions to integer coordinates.
    if turn < 30 or math.hypot(*start) < 90 or drift > 3 or yaw_error > 2:
        raise ValueError(f"Turn {turn:.1f} degrees, drift {drift:.2f} units, yaw error {yaw_error:.1f} degrees")
    if (not any(state == "1" and root == "153456" for _, state, _, root in frames[339:377])
            or math.dist(start, poses[frames[375][0]][0]) < 15):
        raise ValueError("Walk did not move Sly across the deck")
    if (not any(state == "3" and root == "-1" and float(z) > 200 for _, state, z, root in frames[377:])
            or frames[-1][1] != "0" or frames[-1][3] != "153456"):
        raise ValueError("Jump did not leave the deck and land back on the gondola")
    return f"turn {turn:.1f} degrees, peak drift {drift:.2f} units, yaw error {yaw_error:.1f} degrees, walked and jumped"


def run(exe, data, dt):
    with tempfile.TemporaryDirectory(prefix="venice-gondola-") as directory:
        root = Path(directory)
        route = root / "test.route"
        route.write_text(ROUTE, encoding="utf-8")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1", SLY2N_TRANSLOG="1", SLY2N_ROUTE=f"{route}@0",
                   SLY3_START="493,-1141,721,0", SLY2N_FLOORPRINT="1", SLY2N_POSPRINT="140130,24:1")
        if dt:
            env["SLY2N_FIXEDDT"] = str(dt)
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "455",
               "--headless", "--fixed-dt", "--no-mod-packages", "--world", "3"]
        log = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=env, cwd=root, text=True, errors="replace", timeout=120).stdout
        print(f"{'50' if dt else '59.94'} Hz: {check(log)}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    for step in (0.02, None):
        run(args.exe.resolve(strict=True), args.data.resolve(strict=True), step)
