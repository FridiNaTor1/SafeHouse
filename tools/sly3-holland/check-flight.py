"""Replay a single impact and recovery in Holland from checkpoint 21:1807 (PAL or USA)."""
import math
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay

CASES = {
    "flight-impact": ("21:1807", 515, dict(SLY3_PLANEPRINT="1", SLY2N_TRACKOID="95697,95691:10"), None),
}


def verify(lines, case, *, usa=False):
    plane = 95691 if usa else 95697
    prefix = f"plane3: {plane} "
    events = ["flow: world 21 h_dogfight loaded ", prefix + "state 1 -> 4 ", prefix + "state 4 -> 1 "]
    samples = []
    changes = []

    def checked():
        for line in lines:
            if line.startswith(prefix + "state "):
                if match := re.search(r"state (1 -> 4|4 -> 1) \(t ([\d.]+) hp (\d+) of (\d+)", line):
                    changes.append((float(match[2]), int(match[3]), int(match[4])))
                if "-> 5 " in line or "-> 2 " in line:
                    raise ValueError(f"Unexpected death or boundary reset: {line.strip()}")
            if len(changes) == 2 and line.startswith(f"track {plane} f "):
                x, y, z = map(float, line.split(" pos ")[1].split()[:3])
                samples.append((math.hypot(x, y), z))
            yield line

    replay.verify(checked(), events, strict_events=tuple(events[1:]), usa=usa)
    if len(changes) != 2:
        raise ValueError(f"Expected one impact and one recovery, got {changes}")
    (hit, hp, maximum), (recovered, after, _) = changes
    if not (0 < hp < maximum and hp == after and 0.74 <= recovered - hit <= 0.78):
        raise ValueError(f"Lost damage or incorrect impact fade timing: {changes}")
    # The original path is at z=4000. The aircraft should then fly back toward
    # the centre under neutral input, without a second impact or a restart.
    if len(samples) < 10 or not (21000 < samples[0][0] < 25000 and abs(samples[0][1] - 4000) < 300
                                 and samples[-1][0] < samples[0][0] - 3000):
        raise ValueError(f"Expected an inward return from path 1931, got {samples}")


if __name__ == "__main__":
    replay.run(HERE, CASES, verify, __doc__, usa_scenarios=CASES)
