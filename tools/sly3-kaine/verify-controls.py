"""Replay Kaine vehicle and controller regressions in a clean PAL or USA profile."""

from pathlib import Path
import re
import runpy


HERE = Path(__file__).resolve().parent
replay = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))
WORLD = "flow: world 35 m_ext loaded "
BUMP = (WORLD, "task3: state 4418 -> 1 ")
SCENARIOS = {
    "bump-charge": ("35:4418", 900, dict(SLY3_RCPRINT="1", SLY2N_ASEGATRACE="38566,38555"), BUMP),
}


def verify_bump(lines):
    # A mode switch or a valid steering angle alone did not get the drones moving.
    # Check actual rolling speed, the course and both animated sides of the player's car.
    moving = 0
    path = False
    sides = set()
    for line in lines:
        if line.startswith("rccar3: path 15956 "):
            path = True
        match = re.match(r"rccar3: 15881 mode 2 drive 900 .* vel (\d+) wheels [1-4] ", line)
        if match and int(match[1]) > 50:
            moving += 1
        clip = re.match(r"ASEGATRACE,update,[^,]*,[^,]*,(38566|38555),38546,", line)
        if clip:
            sides.add(clip[1])
        yield line
    if not path or moving < 2:
        raise ValueError(f"Expected moving patrols on 15956, got path={path}, moving={moving}")
    if len(sides) != 2:
        raise ValueError(f"Missing L2/R2 collision animations, observed {sorted(sides)}")


def verify(lines, expected, *, usa=False):
    if expected is BUMP:
        lines = verify_bump(lines)
    replay["verify"](lines, expected, usa=usa)


if __name__ == "__main__":
    replay["run"](HERE, SCENARIOS, verify, __doc__, usa_scenarios=SCENARIOS)
