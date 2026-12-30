"""Verify the timed red grenade and the flying guards' effects during Carmelita's Turf War fight."""

from pathlib import Path
import re

import replay


EXPECTED = (
    "flow: world 3 v_ext loaded ",
    "po current: 28",
    "PROJECTILE_ATTACH ",
    "petrigger 9271 ",
    "aseg4: aseg 144901 object 144890 -> 144890 cid 0x5A ",
    "projend t ",
    "projectile 144890 hits 28 ",
    "petrigger 144891 ",
)


def check(lines, expected):
    def events():
        attached = None
        for line in lines:
            if line.startswith("PROJECTILE_ATTACH "):
                match = re.match(r"PROJECTILE_ATTACH t=([\d.]+) projectile=144890 ", line)
                if not match:
                    continue
                attached = float(match[1])
            if line.startswith("projend t "):
                match = re.match(r"projend t ([\d.]+) 144890 ", line)
                if not match:
                    continue
                if attached is None or abs(float(match[1]) - attached - 2) > 0.02:
                    raise ValueError(f"Expected two seconds from attachment at {attached} to {line.strip()}")
            yield line

    replay.verify(events(), expected, strict_events=("projend t ", "petrigger 144891 "))


if __name__ == "__main__":
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_POPRINT": "1", "SLY2N_PROJECTILEAUDIT": "1",
             "SLY2N_PROJEND": "1", "SLY2N_HITDEBUG": "1", "SLY3_ASEG4PRINT": "1", "SLY3_PESND": "1"}
    replay.run(Path(__file__).resolve().parent, {"turf-war-timer": ("3:2163", 380, flags, EXPECTED)},
               check, __doc__, sizes={"turf-war-timer": "640x480"})
