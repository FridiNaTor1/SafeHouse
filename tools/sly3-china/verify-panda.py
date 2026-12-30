"""Check retail PAL or USA replay traces without running the game.

Use the isolated fixed-step setup from verify-china.py with FASTDIALOG and seed
100. Capture both stdout and stderr, without sampling. For seat, use 24:3384
for 150 frames with SLY3_SCPTPRINT and SLY3_GURUPRINT. For crypt, use 23:3667
and crypt.route for 3900 frames with SLY3_PKPRINT, SLY3_ACQPRINT, SLY3_TASKPRINT,
SLY3_JOBENDPRINT and SLY2N_TRANSLOG.
"""

import argparse
from pathlib import Path
import re


def seat(lines):
    ground = None
    first = last = None
    for line in lines:
        drop = re.search(r"drop 506 -50523 1846 -> 1 (-?\d+)", line)
        if drop:
            ground = float(drop[1])
        pose = re.search(r"pk: t ([\d.]+) oid 30 state 8 fw -1 pos 505\.6 -50522\.8 ([\d.]+) .* anim 35364\b", line)
        if not pose:
            continue
        # The loaded POS and OBJ records place the origin 120.896 above
        # the feet. Ground is printed rounded to a whole game unit.
        if ground is None or abs(float(pose[2]) - ground - 120.896) > 0.6:
            raise ValueError(f"Seated Panda King off the floor ({ground}): {line.strip()}")
        last = float(pose[1])
        if first is None:
            first = last
    if first is None or last - first < 1:
        raise ValueError("Missing one second of the constrained seated animation")


def crypt(lines):
    events = iter(("flow: world 23 c_ext loaded ",
                   "task3: state 3667 -> 1 ", "task3: state 3667 -> 2 ",
                   "task3: state 3669 -> 1 ", "task3: state 3669 -> 2 ",
                   "task3: state 3670 -> 1 ", "task3: state 3670 -> 2 ",
                   "jobend3: job 3629 state 8 ", "flow: world 23 c_ext reset in place ",
                   "jobend3: job 3629 state 0 ", "route: completed at frame "))
    goal = next(events)
    markers = set()
    targets = 0
    for line in lines:
        if goal and line.startswith(goal):
            goal = next(events, None)
        if "route: failed" in line or "route: timeout" in line:
            raise ValueError(line.strip())
        marker = re.search(r"acquire proxy 1795 \(0\) -> 35242 (?:0x)?([\da-fA-F]+) ", line)
        if marker and int(marker[1], 16):
            markers.add(int(marker[1], 16))
        shot = re.search(r"fireworks 2 \(charges 8 / 8, targets ([1-4])\)", line)
        if shot:
            targets = max(targets, int(shot[1]))
    if goal:
        raise ValueError(f"Missing event: {goal}")
    if not targets or len(markers) < targets:
        raise ValueError(f"Expected marked targets and a full salvo, got {targets} targets and {len(markers)} marker objects")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    checks = {"seat": seat, "crypt": crypt}
    parser.add_argument("scenario", choices=checks)
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    for log in args.logs:
        with log.open(encoding="utf-8", errors="replace") as stream:
            checks[args.scenario](stream)
        print(f"Passed {args.scenario} in {log}")
