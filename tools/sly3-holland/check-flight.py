"""Replay a damaging impact or an ammunition run in Holland from 21:1807 (PAL or USA)."""
import math
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay

CASES = {
    "flight-impact": ("21:1807", 515, dict(SLY3_PLANEPRINT="1", SLY2N_TRACKOID="95697,95691:10"), "impact"),
    "flight-bank": ("21:1807", 730, dict(SLY3_PLANEPRINT="2", SLY2N_TRACKOID="95697,95691:10"), "bank"),
    "flight-ammo": ("21:1807", 660, dict(SLY3_PLANEPRINT="2"), "ammo"),
}


def verify(lines, case, *, usa=False):
    plane = 95691 if usa else 95697
    prefix = f"plane3: {plane} "
    loaded = "flow: world 21 h_dogfight loaded "
    if case == "ammo":
        # Spend rounds, fly through the first crate and fire again. Reject a
        # second award or a crash/boundary reset anywhere along the route.
        shot = prefix + "shot "
        refill = prefix + "took pickup 37318: ammunition +1000 = 300"
        replay.verify(lines, [loaded, shot, refill, shot],
                      strict_events=(prefix + "took pickup ", prefix + "state 1 -> "), usa=usa)
        return
    events = [loaded, prefix + "state 1 -> 4 ", prefix + "state 4 -> 1 "]
    samples = []
    changes = []
    rounds = []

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
            if len(changes) == 2 and line.startswith(prefix + "mode 0 st 1 "):
                rounds.append(int(line.split(" ammo ")[1].split()[0]))
            yield line

    replay.verify(checked(), events, strict_events=tuple(events[1:]), usa=usa)
    if len(changes) != 2:
        raise ValueError(f"Expected one impact and one recovery, got {changes}")
    (hit, hp, maximum), (recovered, after, _) = changes
    if not (0 < hp < maximum and hp == after and 0.74 <= recovered - hit <= 0.78):
        raise ValueError(f"Lost damage or incorrect impact fade timing: {changes}")
    if case == "bank" and (not rounds or set(rounds) != {288}):
        raise ValueError(f"Expected twelve spent rounds to stay spent on recovery, got {rounds}")
    # The original path is at z=4000. The aircraft should then fly back toward
    # the centre under neutral input, without a second impact or a restart.
    if len(samples) < 10 or not (21000 < samples[0][0] < 25000 and abs(samples[0][1] - 4000) < 300
                                 and samples[-1][0] < samples[0][0] - 3000):
        raise ValueError(f"Expected an inward return from path 1931, got {samples}")


if __name__ == "__main__":
    replay.run(HERE, CASES, verify, __doc__, usa_scenarios=CASES)
