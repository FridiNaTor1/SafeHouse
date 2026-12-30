"""Jump directly from an Outback guard into water and recover to dry ground."""

from pathlib import Path
import re

import replay


EXPECTED = (
    "flow: world 8 o_ext loaded ",
    "ride3: link 24818 rider 29",
    "ride3: guard 119113 ridden by 29 (mode 0,",
    "ride3: guard 119113 released by 29",
)


def check(lines, expected):
    lines = list(lines)
    replay.verify(lines, expected)
    # Earlier splashes in the approach are not evidence of recovery after the ride.
    release = next(i for i, line in enumerate(lines) if line.startswith(expected[-1]))
    states = []
    for line in lines[release:]:
        match = re.match(r"guru3: t (\S+) oid 29 state (\d+) pos \S+ \S+ (\S+)", line)
        if match:
            states.append((float(match[1]), int(match[2]), float(match[3])))
    if not any(state == 5 and z < 0 for _, state, z in states):
        raise ValueError("The dismount missed the river")
    if len(states) < 121 or not all(state == 0 and z > 500 for _, state, z in states[-120:]):
        raise ValueError("The Guru did not stay on dry ground")
    landed = states[-120][0]
    recovery = re.compile(r"SAFEPLACE event=choose t=(\S+) hero=29 count=[1-9]")
    if not any(states[0][0] <= float(m[1]) <= landed for line in lines if (m := recovery.match(line))):
        raise ValueError("The return did not use a recorded safe place")


if __name__ == "__main__":
    flags = {"SLY2_LANGUAGE": "dutch", "SLY3_RIDEPRINT": "1",
             "SLY3_GURUPRINT": "1", "SLY2N_SAFEDEBUG": "1"}
    replay.run(Path(__file__).resolve().parent, {"outback-river": ("8:2677", 4130, flags, EXPECTED)},
               check, __doc__, sizes={"outback-river": "640x480"})
