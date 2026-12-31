"""Verify the Guru riding on Sly's back in China from a clean PAL or USA checkpoint."""

import math
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay

SCENARIOS = {
    "guru-back": (
        "23:3596", 4200,
        dict(SLY3_GURUPRINT="1", SLY3_RIDEPRINT="1", SLY2N_POPRINT="1"),
        (
            "flow: world 23 c_ext loaded ",
            "0x36 actor 29 to 7832 ",
            "ride3: link 7832 rider 29",
            "guru3: ride guard -1 link 7832 parent 7832",
            "exec 3597 [116] ",
            "route: step 2 at frame ",
            "route: completed at frame ",
        ),
    ),
}


def verify(lines, expected, *, usa=False):
    # A jump to the right coordinates is insufficient. While the tape moves
    # Sly, his passenger must follow him without acquiring a second live pad.
    positions = []

    def observe():
        moving = False
        for line in lines:
            if line.startswith("route: step 2 at frame "):
                moving = True
            elif line.startswith("route: completed at frame "):
                moving = False
            if line.startswith(("po enable: 29 1 ", "po enable: 25 1 ")):
                raise ValueError(f"Companion received the player's input: {line.strip()}")
            if moving:
                match = re.match(r"guru3: t \S+ oid 29 state (-?\d+) pos (\S+) (\S+) ", line)
                if match:
                    if match[1] != "6":
                        raise ValueError(f"Guru left Sly during movement: {line.strip()}")
                    positions.append((float(match[2]), float(match[3])))
            yield line

    replay.verify(observe(), expected, usa=usa)
    if len(positions) < 2 or not any(math.dist(positions[0], p) > 25 for p in positions):
        raise ValueError("Guru stayed behind while the tape moved Sly")


if __name__ == "__main__":
    replay.run(HERE, SCENARIOS, verify, __doc__, usa_scenarios=SCENARIOS)
