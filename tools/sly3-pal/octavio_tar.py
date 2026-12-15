"""Replay Murray's first tar pit with controller inputs from the PAL Octavio checkpoint."""

from pathlib import Path
import re

import replay


REACTION = "trigreact3: guard 139542 "
EXPECTED = (
    "flow: world 3 v_ext loaded ",
    "task3: activate 2488 ",
    "task3: activate 2500 ",
    "route: step 2's player 26 current ",
    "trigger3: 140529 state 0 -> 1 ",
    REACTION + "record kind 0 mask 0x3FFFFFF weights 1.00/0.00 1.00/0.00",
    REACTION + "record kind 1 mask 0x3FFFFFF weights 1.00/0.00 1.00/0.00",
    REACTION + "entered trigger 6312 kind 0 ",
    REACTION + "draw 0",
    "hit: guard 139542 from 26 ",
    "hit3: guard 139542 hp 960/1000 ",
    "trigger3: 140529 state 1 -> 0 ",
    REACTION + "record kind 0 mask 0x3FFFFFF weights 0.00/1.00 0.00/1.00",
    REACTION + "record kind 1 mask 0x3FFFFFF weights 0.00/1.00 0.00/1.00",
    REACTION + "draw 1",
    "task3: activate 2503 ",
)


def events(lines):
    for line in lines:
        if line.startswith(REACTION + "entered trigger ") and " records 2 " not in line:
            raise ValueError(f"Expected just the two current reactions, got {line.strip()}")
        yield re.sub(r"^hit: t [0-9.]+ ", "hit: ", line)


def check(lines, expected):
    replay.verify(events(lines), expected, strict_events=(REACTION + "draw ",))


if __name__ == "__main__":
    flags = {"SLY3_TRIGREACTPRINT": "1", "SLY3_TRIGPRINT": "1", "SLY2N_HITDEBUG": "1"}
    replay.run(Path(__file__).resolve().parent, {"octavio-tar": ("3:2488", 7500, flags, EXPECTED)},
               check, __doc__)
