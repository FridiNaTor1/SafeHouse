"""Reproduce the third RC course's blocked car and back away using Square."""

import math
from pathlib import Path
import runpy


HERE = Path(__file__).resolve().parent
NAME = "bump-reverse"
EXPECTED = ("flow: world 35 m_ext loaded (frame 0, load 1,", "task3: state 4429 -> 1 (state 0)",
            "rccar3: 38546 returning to a safe trail point after repeated failed landings",
            "rc3: 38546 hit by -1 (kind 0x4000 amount 0): hp 75 / 100 ")
FLAGS = dict(SLY2_LANGUAGE="dutch", SLY3_RCPRINT="1", SLY2N_TRACKOID="38546:6")
SCENARIOS = {NAME: ("35:4429", 3210, FLAGS, EXPECTED)}


def escape(lines):
    """Require five seconds stopped at the curb and continuous movement off it."""
    positions = {}
    for line in lines:
        if line.startswith(("flow: save loaded", "jobend3:", "route: failed")):
            raise ValueError(line.strip())
        if line.startswith("track 38546 f "):
            fields = line.split()
            frame = int(fields[3])
            if 2790 <= frame <= 3186:
                positions[frame] = tuple(map(float, fields[9:12]))
        if 3090 in positions and line.startswith(("rccar3: 38546 mode ", "rc3: 38546 hit by ")):
            if " -> " in line or "hit by" in line:
                raise ValueError("Unexpected reset or hit during reversal")
        yield line
    if sorted(positions) != list(range(2790, 3187, 6)):
        raise ValueError("Missing position samples")
    curb = positions[2790]
    if math.dist(curb, (21416, 4733, -3884)) > 8:
        raise ValueError(f"Missed test location at frame 2790: {curb}")
    if any(math.dist(curb, positions[f]) > 5 for f in range(2796, 3091, 6)):
        raise ValueError("Car did not remain stopped until the reverse command")
    # The recorded input presses Square at 3091..3138 and then coasts.
    # Reject a jump, fall or scripted teleport in place of real driving.
    for f in range(3096, 3187, 6):
        if math.dist(positions[f-6], positions[f]) > 125 or abs(positions[f][2] - curb[2]) > 50:
            raise ValueError(f"Discontinuous reversal at {f}")
    if math.dist(positions[3138], (21697, 4409, -3897)) > 50 or math.dist(curb, positions[3186]) < 500:
        raise ValueError(f"Car could not back out: {curb} -> {positions[3186]}")


def main():
    replay = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))

    def verify(lines, expected, *, usa=False):
        replay["verify"](escape(lines), expected, usa=usa)

    replay["run"](HERE, SCENARIOS, verify, __doc__, sizes={NAME: "640x360"},
                  usa_scenarios=SCENARIOS, route_aliases={NAME: "passreverse"})


if __name__ == "__main__":
    main()
