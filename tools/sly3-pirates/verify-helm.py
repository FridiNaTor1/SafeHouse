"""Verify left-stick steering at the pirate helm, without any triggers or auto-pilot."""

import math
from pathlib import Path
import re
import runpy

HERE = Path(__file__).resolve().parent
REPLAY = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))
EVENTS = ("flow: world 32 p_at_sea loaded ", "task3: state 4014 -> 1 ")
SAMPLE = re.compile(r"ship3: 44092 t [\d.]+ mode 2 phase 0 .* yaw ([-\d.]+) "
                    r"wind [-\d.]+ speed [-\d.]+ rate ([-\d.]+) rudder ([-\d.]+)")


def verify(lines, expected, *, usa=False):
    turns = []

    def observe():
        last = None
        sailing = False
        for line in lines:
            if line.startswith(EVENTS[1]):
                sailing = True
            match = SAMPLE.match(line) if sailing else None
            if match:
                yaw, rate, rudder = map(float, match.groups())
                if last is not None:
                    # Heading is wrapped at +/- pi. A rudder animation alone
                    # must not pass if the boat itself continues straight.
                    delta = math.remainder(yaw - last, math.tau)
                    sign = -1 if turns else 1
                    if min(sign * delta, sign * rate, sign * rudder) > .005:
                        turns.append(sign)
                last = yaw
            yield line

    REPLAY["verify"](observe(), expected, usa=usa)
    if turns[:2] != [1, -1]:
        raise ValueError(f"Expected a port and a starboard turn from the stick, got {turns}")


if __name__ == "__main__":
    REPLAY["run"](HERE, {"sea-helm": ("32:4012", 1960, {"SLY3_SHIPPRINT": "2"}, EVENTS)},
                  verify, __doc__, usa_scenarios={"sea-helm"})
