"""Verify the Big Truck tire drain across the first forced scorpion briefing.

Request the two intermediate objective transitions to isolate the dialogue
without having to steer through eight moving targets. Drive out of the
cooling area first. The truck's own Splice script owns the tire reservoir.
"""

from pathlib import Path
import re

import replay


EXPECTED = (
    "flow: world 9 o_quarry loaded ",
    "task3: state 2712 -> 2 (state 1)",
    "task3: state 2713 -> 2 (state 1)",
    "exec 2716 [1] 1F ",
    "exec 2716 [12] 52 dialog",
)


def check(lines, expected):
    lines = list(lines)
    replay.verify(lines, expected)
    intro = next(i for i, line in enumerate(lines) if "exec 2716 [1] 1F " in line)
    end = next(i for i, line in enumerate(lines) if "exec 2716 [14] 15 " in line)
    if end <= intro:
        raise ValueError("Incomplete briefing")
    values = []
    for i, line in enumerate(lines):
        if line.startswith("option 942 (bif 110) of 120539 "):
            if intro < i < end:
                raise ValueError("Tire health changed while the controls were locked")
            if i < intro:
                match = re.match(r"\s*<- ([\d.]+)", lines[i+1])
                if match:
                    values.append(float(match[1]))
    if not values or not 0 < values[-1] < values[0]:
        raise ValueError("Tires did not heat up during ordinary driving")
    print(f"Tire health before the briefing: {values[-1]:g}, no drain during the dialogue")


if __name__ == "__main__":
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_FASTDIALOG": None, "SLY2N_OPTPRINT": "2",
             "SLY3_TASKREQ": "90:2712=2;550:2713=2"}
    replay.run(Path(__file__).resolve().parent, {"quarry-tires": ("9:2710", 1150, flags, EXPECTED)},
               check, __doc__, sizes={"quarry-tires": "640x480"})
