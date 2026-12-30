"""Jump off an Outback guard on the bridge and verify it keeps running into the drill."""

import math
from pathlib import Path
import re

import replay


EXPECTED = (
    "flow: world 8 o_ext loaded ",
    "ride3: link 24818 rider 29",
    "ride3: guard 119113 ridden by 29 (mode 0,",
    "ride3: guard 119113 state 2 ",
    "ride3: guard 119113 released by 29",
    "ride3: link 24818 rider -1",
    "ride3: guard 119113 state -1 ",
    "task3: state 2682 -> 2 (state 1)",
    "route: step 19's player 29 current ",
)
TRACK = re.compile(r"track 119113 f (\d+) .*? pos (\S+) (\S+) .*? head (\S+) grf (\w+) ")


def check(lines, expected):
    lines = list(lines)
    replay.verify(lines, expected)
    released = False
    points = []
    for line in lines:
        if line.startswith("ride3: link 24818 rider -1"):
            released = True
        if released and (match := TRACK.match(line)):
            frame, x, y, heading, flags = match.groups()
            # Multiple instances share 119113. Guard state 65 maps to bit 58.
            if int(flags, 16) & (1 << 58):
                points.append((int(frame), float(x), float(y), float(heading)))
    if len(points) < 15 or points[14][0] - points[2][0] != 60:
        raise ValueError("Incomplete bridge trace after the Guru jumped off")
    # Skip the initial momentum and measure one second along the release heading.
    _, x, y, _ = points[2]
    _, end_x, end_y, _ = points[14]
    angle = points[0][3]
    forward = (end_x - x) * math.cos(angle) + (end_y - y) * math.sin(angle)
    if not forward > 500:
        raise ValueError(f"Guard advanced only {forward:.1f} units after dismount")
    print(f"Guard advanced {forward:.1f} units in 60 frames after dismount")


if __name__ == "__main__":
    flags = {"SLY2_LANGUAGE": "dutch", "SLY3_RIDEPRINT": "1", "SLY2N_TRACKOID": "119113:5"}
    replay.run(Path(__file__).resolve().parent, {"outback-dismount": ("8:2677", 3800, flags, EXPECTED)},
               check, __doc__, sizes={"outback-dismount": "640x480"})
