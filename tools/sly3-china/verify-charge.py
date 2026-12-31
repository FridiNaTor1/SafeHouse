"""Replay the first rooftop of Battery with Carmelita's pad on PAL or USA."""

import math
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay


# Splice translates PAL option IDs to their USA equivalents before tracing.
HIT = ("task3: broadcast 0xA object 24 ", "optwatch: bif 111 option 952 of 24: ",
       "optwatch: bif 111 option 1152 of 3691: ")
METER = "screenrt: 3691 part 970 ratio "
LANDED = "exec 3694 [2] 0F alarmF"
NEXT = "exec 3695 [1] "
EXPECTED = (
    "flow: world 23 c_ext loaded ",
    "task3: state 3688 -> 1 ",
    "exec 3694 [1] 36 drop36",
    "exec 3692 [4] 0E blockE",
    LANDED,
    "exec 3693 [1] 34 job34",
    "exec 3693 [2] 0F alarmF",
    "carm3: 28 shot ",
    # The HUD method lookup alone cannot prove that the counter went down.
    *HIT, METER + "15/16 ",
    *HIT, METER + "14/16 ",
    *HIT, METER + "13/16 ",
    NEXT,
)


def verify(lines, expected, *, usa=False):
    log = list(lines)
    replay.verify(log, expected, (LANDED, NEXT, HIT[2], METER), usa=usa)
    # The first run covers about 660 units. Reject a motionless actor or
    # immediate placement even if the script happened to advance.
    points = []
    running = False
    for line in log:
        if "exec 3693 [1] 34 job34" in line:
            running = True
        if line.startswith("carm3: 28 shot "):
            break
        match = re.match(r"oidpos 24 f \d+ \(oid 24 cid 0x34, removed 0, in world 1\): ([-.\d]+) ([-.\d]+) ", line)
        if running and match:
            points.append(tuple(map(float, match.groups())))
    distances = [math.dist(points[0], p) for p in points]
    if not any(d > 450 for d in distances) or not any(100 < d < 400 for d in distances):
        raise ValueError(f"No continuous rooftop run before the first shot: {distances}")


if __name__ == "__main__":
    flags = dict(SLY3_OIDPOS="24@1+5", SLY3_CARMPRINT="1", SLY3_BCASTPRINT="1",
                 SLY3_SCREENHOOKPRINT="1", SLY2N_OPTWATCH="952,1152")
    replay.run(HERE, {"charge": ("23:3688", 1780, flags, EXPECTED)}, verify, __doc__, usa_scenarios=("charge",))
