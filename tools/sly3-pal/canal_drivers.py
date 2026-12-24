"""Verify that a direct hit leaves the three canal drivers aboard their intact boats."""

from pathlib import Path
import re

import replay


EXPECTED = (
    "flow: world 4 v_canal loaded ",
    "task3: activate 1804 ",
    "hit: guard 56253 from 150060 filter 0x100 amount -1 ",
    "driver aboard", "driver aboard", "driver aboard",
)


def events(lines):
    for line in lines:
        if line.startswith("guards 750 ") and ": 56253 " in line:
            if " stack 9C A9 9D " not in line or " hp 40/40 " not in line:
                raise ValueError(f"Driver left the boat or took damage: {line.strip()}")
            yield "driver aboard"
        else:
            yield re.sub(r"^hit: t [0-9.]+ ", "hit: ", line)


def check(lines, expected):
    replay.verify(events(lines), expected, strict_events=("hit3: guard 56253 ", "driver aboard"))


if __name__ == "__main__":
    flags = {"SLY2N_HITDEBUG": "1", "SLY2N_GUARDLIST": "*750"}
    replay.run(Path(__file__).resolve().parent, {"canal-drivers": ("4:1804", 850, flags, EXPECTED)},
               check, __doc__)
