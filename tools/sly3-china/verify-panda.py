"""Check retail PAL or USA replay traces without running the game.

Use the isolated fixed-step setup from verify-china.py with FASTDIALOG and seed
100. Capture both stdout and stderr, without sampling. For seat, use 24:3384
for 150 frames with SLY3_SCPTPRINT and SLY3_GURUPRINT. For crypt, use 23:3667
and crypt.route for 3900 frames with SLY3_PKPRINT, SLY3_ACQPRINT, SLY3_TASKPRINT,
SLY3_JOBENDPRINT and SLY2N_TRANSLOG.

Turret needs 23:3528 (SCPT 3529 adds the gun), 3100 frames, SLY3_GADGETS=1,
SLY2N_TURRETPRINT=2 and SLY2N_HITDEBUG=1. Use 68813 on USA, 68819 on PAL:
    input 180 CROSS@18+5,CROSS@45+5,CROSS@121+3
    waitpo 68819 2350
    input 400 R1@100+230,LX=255@100+30,LY=255@135+20
"""

import argparse
import math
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


def turret(lines):
    angles = {}
    turned = raised = False
    for line in lines:
        angle = re.match(r"turret 6881[39] t ([\d.]+): pan ([-\d.]+) tilt ([-\d.]+) "
                         r"\(rates ([-\d.]+) ([-\d.]+)\)", line)
        if angle:
            angles[angle[1]] = tuple(map(float, angle.groups()[1:]))
        shot = re.match(r"launch: t ([\d.]+) 8867[28] \(cid 0x5B\) from (.*?) to (.*?) "
                        r"speed [\d.]+ target 886(?:86|92) ", line)
        if not shot or shot[1] not in angles:
            continue
        pan, tilt, dx, dy = angles[shot[1]]
        turned |= abs(dx) > 0.2
        raised |= abs(dy) > 0.2
        # c_ext_van gun base heading. Both editions use a muzzle at
        # (145, 0, -38) and aim LOX at (4030, 7.5, -23) in the gun frame.
        heading = math.atan2(0.86732256, -0.49774653) + pan
        forward = 3885 * math.cos(tilt) - 15 * math.sin(tilt)
        actual = [float(b) - float(a) for a, b in zip(shot[2].split(), shot[3].split())]
        expected = (forward * math.cos(heading) - 7.5 * math.sin(heading),
                    forward * math.sin(heading) + 7.5 * math.cos(heading),
                    3885 * math.sin(tilt) + 15 * math.cos(tilt))
        error = math.dist(actual, expected)
        if error > 1.0:  # Printed coordinates have 0.1 unit precision.
            raise ValueError(f"Turret shot at {shot[1]} deviated by {error:.1f} units from the current aim")
    if not turned or not raised:
        raise ValueError("Missing simultaneous fire with horizontal and vertical aiming")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    checks = {"seat": seat, "crypt": crypt, "turret": turret}
    parser.add_argument("scenario", choices=checks)
    parser.add_argument("logs", nargs="+", type=Path)
    args = parser.parse_args()
    for log in args.logs:
        with log.open(encoding="utf-8", errors="replace") as stream:
            checks[args.scenario](stream)
        print(f"Passed {args.scenario} in {log}")
