"""Replay ordinary pad input in two PAL or USA Venice jobs using temporary profiles.

SLY2N_ROUTETRACE follows the controlled character. SLY3_PLAYERTRACE would
still report Sly after the job gives Carmelita his controller.
"""

import argparse
import csv
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile


def check(ok, message):
    if not ok:
        raise ValueError(message)


def play(args, job, frames, buttons, jumps=("5", "7", "5")):
    with tempfile.TemporaryDirectory(prefix="pal-carm-") as directory:
        root = Path(directory)
        route = root / "pad.route"
        route.write_text(f"after-warp 0\ninput {frames} {buttons}\n", encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1", SLY2N_ROUTE=f"{route}@0",
                   SLY2N_ROUTETRACE=str(root / "pad.csv"), SLY3_CARMPRINT="1", SLY2N_POPRINT="1",
                   SLY2N_K3DEBUG="1", SLY2N_STEERDEBUG="1")
        cmd = [args.exe, "--data-dir", args.data, "--user-dir", root, "--frames", str(frames + 8),
               "--headless", "--fixed-dt", "--no-mod-packages", "--world", f"3:{job}"]
        result = subprocess.run(cmd, cwd=root, env=env, capture_output=True, text=True, errors="replace",
                                timeout=120, check=True)
        log = result.stdout + result.stderr
        if (args.data / "SCUS_974.64").is_file():
            # The USA runtime normally omits the disc banner.
            check(not (args.data / "SCES_534.09").exists(), "Expected an isolated USA installation")
            check(all(line.startswith("disc: USA (SCUS-97464)") for line in log.splitlines()
                      if line.startswith("disc: ")), "Unexpected disc")
        else:
            check("disc: Europe v1.00 (SCES-53409)" in log, "Expected PAL SCES-53409")
        check("po current: 28" in log and "route: completed" in log, "Carmelita route incomplete")
        with (root / "pad.csv").open() as stream:
            pad = [tuple(float(r[k]) for k in ("x", "y", "z", "pan")) for r in csv.DictReader(stream)]
        pose = [(float(a), float(b)) for a, b in re.findall(r"^steer guard 28 head ([-.\d]+)/([-.\d]+)", log, re.M)]
        check(len(pad) == frames and len(pose) == frames + 8, "Unexpected input or pose trace length")
        check(tuple(re.findall(r"carm3: 28 state (5|7|18|19) ", log)) == jumps, "Wrong jump sequence")
        return pad, pose, log


def angle(a, b):
    return abs(math.remainder(a - b, math.tau))


def velocity(pad, frame):
    x, y, _, pan = pad[frame]
    dx, dy = (pad[frame + 1][0] - x) * 60, (pad[frame + 1][1] - y) * 60
    return dx * math.cos(pan) + dy * math.sin(pan), dx * math.sin(pan) - dy * math.cos(pan)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    args.exe, args.data = args.exe.resolve(), args.data.resolve()
    pad, pose, log = play(args, 2151, 422,
                          "LY=255@76+32,LY=0@111+27,LX=255@146+20,LX=0@168+28,CROSS@210+4,CROSS@230+4,"
                          "CROSS@243+5,CROSS@302+4,RX=255@306+37,TRIANGLE@369+4,LY=255@377+32")
    for clip in (8840, 8838, 8836):
        check(re.search(rf"kind3 select: .*guard 28 .*clip 8842 -> {clip} ", log), f"Missing gait {clip}")
    check(velocity(pad, 89)[0] < -600 and velocity(pad, 125)[0] > 200, "Forward/backward movement")
    check(velocity(pad, 155)[1] > 200 and velocity(pad, 183)[1] < -200, "Strafing direction")
    for first, last, height in ((209, 295, 315), (301, 367, 215)):
        rise = max(p[2] for p in pad[first:last]) - pad[first][2]
        check(abs(rise - height) < 5, f"Unexpected jump height {rise:.1f}")
        check(math.dist(pad[first][:3], pad[last][:3]) < 3, "Did not settle on the take-off surface")
    check(angle(pad[300][3], pad[364][3]) > 1, "Right stick did not turn the camera")
    check(max(angle(pose[i][0], pad[i - 1][3]) for i in range(75, 366)) < 0.02, "Aim lost camera yaw")
    check(max(angle(pose[i][1], pad[i][3]) for i in range(75, 366)) < 0.45, "Model turned away from camera")
    print("Passed Venice 2151 gait, camera, single and double jumps, landing", flush=True)

    pad, pose, log = play(args, 2163, 277,
                          "LY=255@76+27,CROSS@85+4,LY=0@103+71,CROSS@113+4,TRIANGLE@189+4,LX=255@199+62,CROSS@204+4")
    check(abs(velocity(pad, 96)[0] + 517.53) < 5, "First flight speed")
    check(abs(velocity(pad, 124)[0] - 515) < 5, "Failed to reverse in flight")
    check(max(angle(pose[i][1], pad[i][3]) for i in range(85, 145)) < 0.05, "Spin on aimed jump")
    check("carm3: aim 1 -> 0" in log and velocity(pad, 235)[1] > 500, "Free jump input")
    check(angle(pose[235][1], pad[235][3] - math.pi / 2) < 0.1, "Free jump did not face travel direction")
    print("Passed Venice 2163 in-air reversal and free jump", flush=True)

    pad, _, _ = play(args, 2151, 295, "CIRCLE@82+55", jumps=("18", "19"))
    floor = pad[81][2]
    check(max(p[2] for p in pad[82:136]) - floor < 25, "High jump launched while Circle was held")
    rise = max(p[2] for p in pad[137:]) - floor
    check(abs(rise - 900) < 10, f"Unexpected Circle jump height {rise:.1f}")
    check(abs(pad[-1][2] - floor) < 5, "Circle jump did not land")
    print("Passed Venice 2151 high jump on Circle release", flush=True)


if __name__ == "__main__":
    main()
