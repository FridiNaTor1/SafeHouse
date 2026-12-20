"""Replay the PAL Run 'n Bomb chase. Check trap contacts and dialogue starts, without measuring audio."""

from pathlib import Path
import re

import replay


ENTER = "trigger3: 158720 enter: SCPT 158722 alarm 163047"
ON = "exec 158722 [7] 3C geomon"
OFF = "exec 158722 [24] 3D geomoff"
EXPECTED = (
    "flow: world 3 v_ext loaded ",
    "task3: activate 2214 ",
    "task3: state 2220 -> 1 ",
    ENTER, ON, "damage: 24 from 158715 ", "hp: 40 -> 30 ", OFF,
    ENTER, ON, OFF,
    ENTER, ON,
    "exec 2217 [15] 52 dialog", "sound: dialog 1604", "talk: speaker class 0x36: 25",
    "damage: 24 from 158715 ", "hp: 30 -> 20 ", OFF,
    ENTER, ON,
    "exec 2217 [16] 52 dialog", "sound: dialog 1605", "talk: speaker class 0x3E: 139542",
    OFF,
)


def check(lines, expected):
    events = (re.sub(r"^(hp: |damage: )(?:frame \d+ )?t [0-9.]+ ", r"\1", line) for line in lines)
    replay.verify(events, expected, strict_events=(ON, OFF))


if __name__ == "__main__":
    flags = {"SLY3_TRIGPRINT": "1", "SLY2N_HITDEBUG": "1", "SLY2N_HPTRACE": "1",
             "SLY2N_TALKPRINT": "1", "SLY2N_SNDLOG": "1"}
    replay.run(Path(__file__).resolve().parent, {"octavio-chase": ("3:2214", 4120, flags, EXPECTED)},
               check, __doc__)
