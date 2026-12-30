"""Verify Carmelita's pursuit on the way to Muggshot, before the fight intro."""

import math
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay


START = "task3: state 3238 -> 1 (state 0)"
END = "task3: state 3238 -> 2 (state 1)"
EXPECTED = (
    "flow: world 15 h_ext loaded ",
    "task3: state 3233 -> 2 (state 1)",
    "task3: state 3235 -> 1 (state 0)",
    "task3: broadcast 0x12 object 28 ",
    "task3: broadcast 0x1C object 28 ",
    "task3: state 3235 -> 2 (state 1)",
    START,
)
POSITION = re.compile(r"oidpos 28 f \d+ \(oid 28 cid 0x3C, removed 0, in world 1\): ([-.\d]+) ([-.\d]+) ([-.\d]+) ")
LINK = re.compile(r"joblink: t [\d.]+ guard 28 link (\d+) kind 1 rec \d+ state (-?\d+) ")
PHASE = re.compile(r"k2: t [\d.]+ 28 state -?\d+ -> (\d+) ")


def verify(lines, expected, *, usa=False):
    log = list(lines)
    goal = 94575 if usa else 94581
    replay.verify(log, (*expected, f"task3: broadcast 0x1D object {goal} ", END,
                        "task3: state 1808 -> 1 (state 0)"), (START, END), usa=usa)
    first = next(i for i, line in enumerate(log) if line.startswith(START))
    last = next(i for i, line in enumerate(log) if line.startswith(END))
    watched = []
    running = []
    selected, complete = [], []
    link = None
    for line in log[first:last]:
        if line.startswith("guardwatch: 28 ") and " splice 24 " in line:
            watched.append(tuple(map(float, line.split(" at ", 1)[1].split()[:3])))
        step = LINK.match(line)
        if step:
            oid, state = map(int, step.groups())
            if state == 0:
                selected.append(oid)
                link, motion, phases, leap = oid, [], [], []
            elif state == -1 and link == oid:
                if (phases == [0, 1, 2, 3, 4] and len(motion) >= 3 and len(leap) >= 3
                        and max(leap) > min(leap)
                        and max(p[2] for p in motion) > max(motion[0][2], motion[-1][2]) + 50
                        and math.dist(motion[0][:2], motion[-1][:2]) > 100):
                    complete.append(oid)
                link = None
        if line.startswith("ASEGATRACE,update,"):
            a = line.split(",")
            if len(a) != 12 or a[5] != "28":
                continue
            if a[4] == "8901":
                running.append((float(a[2]), float(a[6])))
            elif link is not None and a[4] in ("696", "8876"):
                leap.append(float(a[6]))
        if link is not None:
            if match := POSITION.match(line):
                motion.append(tuple(map(float, match.groups())))
            if match := PHASE.match(line):
                phases.append(int(match[1]))
    # ASEGATRACE can contain a static bind transform. Check actual travel using
    # the pursued actor and world-space positions, not the clip's first node.
    advances = sum(0 < t1 - t0 < 0.04 and a1 > a0 for (t0, a0), (t1, a1) in zip(running, running[1:]))
    if advances < 100 or not watched or math.dist(watched[0][:2], watched[-1][:2]) < 2000:
        raise ValueError(f"No sustained run after Sly: {advances} clip advances, {len(watched)} target samples")
    # Both recordings cross the first gap. Only the PAL route changes
    # navigation regions again at the north bank, requiring the second leap.
    required = [114679] if usa else [114685, 114566]
    if selected != required or complete != selected:
        raise ValueError(f"Expected links {required}, selected {selected}, jumped and landed {complete}")


if __name__ == "__main__":
    flags = dict(SLY2N_GUARDWATCH="28", SLY2N_K2DEBUG="1", SLY2N_ASEGATRACE="8901,696,8876",
                 SLY2N_GOTODEBUG="1", SLY3_OIDPOS="28@1+5", SLY3_BCASTPRINT="1")
    replay.run(HERE, {"hunt-intro": ("15:3233", 5200, flags, EXPECTED)}, verify, __doc__,
               sizes={"hunt-intro": "640x360"}, usa_scenarios=("hunt-intro",))
