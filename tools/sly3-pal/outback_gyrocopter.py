"""Verify the Guru's call and the Outback gyrocopter's first reuse of its four objects."""

from pathlib import Path

import replay


DROP = (
    "exec 133382 [21] 15 ",
    "optwatch: bif 111 option 864 of 29: #f",
    "optwatch: bif 111 option 825 of 133384: ",
    "track 133386 f ",
    "pad3 133386: touched by 1 t ",
    "petrigger 28242 frame 28242 f ",
)
EXPECTED = (
    "flow: world 8 o_ext loaded ",
    "binocucom open (actor 29, speaker 25)",
    "exec 133382 [21] 15 ",
    "optwatch: bif 111 option 864 of 29: #t",
    "binocucom close",
    *(DROP * 5),
    # Check every instance after the fifth effect, before the next spawn.
    *(("cidlist 133386 cid 0x5D inworld 0 ",) * 4),
)


def check(lines, expected):
    replay.verify(lines, expected, strict_events=("optwatch: bif 111 option 825 of 133384:",
                                                  "petrigger 28242 ", "cidlist 133386 "))


if __name__ == "__main__":
    # With the fixed replay seed, drop five explodes at 3268 and drop six starts at 3530.
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_OPTWATCH": "864,825", "SLY2N_TRACKOID": "133386:20",
             "SLY2N_PADDEBUG": "1", "SLY3_PESND": "1",
             "SLY2N_CIDLIST": "0x5D@3400", "SLY2N_CIDLIST_OID": "133386"}
    replay.run(Path(__file__).resolve().parent, {"outback-gyrocopter": ("8:2677", 3420, flags, EXPECTED)},
               check, __doc__, sizes={"outback-gyrocopter": "640x480"})
