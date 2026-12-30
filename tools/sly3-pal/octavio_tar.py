"""Replay Murray's two tar pits with controller inputs from the PAL Octavio checkpoint."""

from pathlib import Path
import re

import replay


REACTION = "trigreact3: guard 139542 "
PUNCH = "hit: guard 139542 from 26 filter 0x2 amount 20 "
EXPECTED = (
    "flow: world 3 v_ext loaded ",
    "task3: activate 2488 ",
    "task3: activate 2500 ",
    "route: step 2's player 26 current ",
    "trigger3: 140529 state 0 -> 1 ",
    REACTION + "record kind 0 mask 0x3FFFFFF weights 1.00/0.00 1.00/0.00",
    REACTION + "record kind 1 mask 0x3FFFFFF weights 1.00/0.00 1.00/0.00",
    # The first punch connects one tick before the trigger checks the dodge response.
    # Require the next punch after that check as well.
    PUNCH, "hit3: guard 139542 hp 960/1000 ",
    REACTION + "entered trigger 6312 kind 0 ",
    REACTION + "draw 0",
    PUNCH, "hit3: guard 139542 hp 940/1000 ",
    REACTION + "draw 0",
    "trigger3: 140529 state 1 -> 0 ",
    REACTION + "record kind 0 mask 0x3FFFFFF weights 0.00/1.00 0.00/1.00",
    REACTION + "record kind 1 mask 0x3FFFFFF weights 0.00/1.00 0.00/1.00",
    # Outside the tar the restored dodge reaction is used (check() tests every draw).
    REACTION + "draw 1",
    "task3: activate 2503 ",
)
# Script 2504 temporarily changes the contact response during the crossing.
# Octavio's own projectiles can also hurt him, so require hits from Murray.
SECOND_PIT = EXPECTED + (
    "exec 2504 [4] 15 vcall15",
    "exec 2504 [39] 61 hintclear",
    "trigger3: 140529 state 0 -> 1 ",
    "task3: activate 2505 ",
    PUNCH, "hit3: guard 139542 hp 459/1000 ",
    REACTION + "draw 0",
    PUNCH, "hit3: guard 139542 hp 439/1000 ",
    PUNCH, "hit3: guard 139542 hp 419/1000 ",
    REACTION + "draw 1",
    PUNCH + "flags 0x4 hp 19/1000",
    "hit3: guard 139542 hp 0/1000 flags 0x14 -> knocked out",
    "task3: state 2505 -> 2 ",
    "task3: activate 1819 ",
    "task3: state 1819 -> 2 ",
    "jobend3: job 2419 state 1 ",
    "route: completed at frame ",
    "jobend3: job 2419 state 8 ",
    "flow: transition to world 0 requested ",
    "flow: world 0 dvd_menu loaded ",
)


def events(lines):
    # The two records must agree, and every draw must be the reaction they allow: 0 in the tar, 1 outside.
    # Where Octavio dodges and how often he returns to the tar depends on the random seed.
    weights = {}
    for line in lines:
        if record := re.match(re.escape(REACTION) + r"record kind (\d) mask \w+ weights (\S+) (\S+)", line):
            weights[record[1]] = record[2]
        elif line.startswith(REACTION + "draw "):
            kinds = set(weights.values())
            allowed = {"1.00/0.00": "0", "0.00/1.00": "1"}.get(kinds.pop()) if len(kinds) == 1 else None
            if line.split()[-1] != allowed:
                raise ValueError(f"Wrong reaction for the weights {weights}: {line.strip()}")
        if line.startswith(REACTION + "entered trigger ") and " records 2 " not in line:
            raise ValueError(f"Expected just the two current reactions, got {line.strip()}")
        yield re.sub(r"^hit: t [0-9.]+ ", "hit: ", line)


def check(lines, expected):
    replay.verify(events(lines), expected)


if __name__ == "__main__":
    flags = {"SLY3_TRIGREACTPRINT": "1", "SLY3_TRIGPRINT": "1", "SLY2N_HITDEBUG": "1"}
    scenarios = {
        "octavio-tar": ("3:2488", 8300, flags, EXPECTED),
        "octavio-pit-two": ("3:2488", 15200, flags, SECOND_PIT),
    }
    replay.run(Path(__file__).resolve().parent, scenarios, check, __doc__)
