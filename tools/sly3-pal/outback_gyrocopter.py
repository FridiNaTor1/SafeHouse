"""Verify that the Outback gyrocopter waits for the Guru's call, then drops repeatedly."""

from pathlib import Path

import replay


DROP = (
    "exec 133382 [21] 15 ",
    "optwatch: bif 111 option 866 of 29: #f",
    "optwatch: bif 111 option 826 of 133384: ",
    "track 133386 f ",
    "pad3 133386: touched by 1 t ",
    "petrigger 28242 frame 28242 f ",
)
EXPECTED = (
    "flow: world 8 o_ext loaded ",
    "binocucom open (actor 29, speaker 25)",
    "exec 133382 [21] 15 ",
    "optwatch: bif 111 option 866 of 29: #t",
    "binocucom close",
    *DROP,
    *DROP,
)


def check(lines, expected):
    replay.verify(lines, expected, strict_events=("optwatch: bif 111 option 826 of 133384:",))


if __name__ == "__main__":
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_OPTWATCH": "866,826", "SLY2N_TRACKOID": "133386:20",
             "SLY2N_PADDEBUG": "1", "SLY3_PESND": "1"}
    replay.run(Path(__file__).resolve().parent, {"outback-gyrocopter": ("8:2677", 2250, flags, EXPECTED)},
               check, __doc__, sizes={"outback-gyrocopter": "640x480"})
