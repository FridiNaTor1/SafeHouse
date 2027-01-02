"""Verify a new-game-canal log with SLY3_SCPTPRINT=1 and SLY3_PATHPRINT=1.

Run separately on PAL and USA. The camera timeout can unblock progression
without restoring movement, so require a genuine arrival near the far dock.
"""
from pathlib import Path
import re
import sys


def verify(lines):
    start = end = None
    arrival = False
    for line in lines:
        step = re.search(r"scpt3: frame (\d+) exec 2332 \[(39|40)\]", line)
        if step and step[2] == "39":
            start = int(step[1])
            arrival = False
        elif step and start is not None:
            end = int(step[1])
            if end <= start or not arrival:
                raise ValueError("Sly skipped the run or did not reach the dock")
        elif start is not None and end is None:
            if "of 24 (not played): placed" in line:
                raise ValueError("Sly teleported to the path endpoint")
            goal = re.search(r"pathstep: actor 24 .* done 1 .* at ([-.\d]+) ([-.\d]+)", line)
            if goal:
                arrival = (float(goal[1]) + 9957)**2 + (float(goal[2]) - 3069)**2 < 180**2
        elif end is not None and "state 2331 -> 2" in line:
            return end - start
    raise ValueError("Missing Sly run, boarding or task completion")


if __name__ == "__main__":
    with Path(sys.argv[1]).open(encoding="utf-8", errors="replace") as log:
        print("Canal Chase arrival passed in", verify(log), "frames")
