"""Verify Bentley's five sleep darts and the move to the quarry on PAL and USA."""

from pathlib import Path
import re

import replay


# A second hit during sleep is valid but must not advance another objective.
# Keep the time of each hit so an earlier dart cannot justify a later sleep.
def events(lines):
    last_hit = None
    for line in lines:
        hit = re.match(r"hit: t (\S+) guard 28 from 684 filter 0x80000 amount (-?\d+) flags (0x[0-9A-Fa-f]+)", line)
        if hit:
            last_hit = hit[1] if int(hit[2]) > 0 and int(hit[3], 16) & 2 else None
        sleep = re.match(r"sleep: t (\S+) guard 28 state 0 ", line)
        if sleep:
            if sleep[1] != last_hit:
                raise ValueError(f"No matching dart impact for {line.strip()}")
            last_hit = None
            yield "Carmelita fell asleep from a dart"
        else:
            yield line


def check(lines, expected, *, usa=False):
    objectives = tuple(event for event in expected if event.startswith("task3: state "))
    replay.verify(events(lines), expected, usa=usa,
                  strict_events=("Carmelita fell asleep", "task3: broadcast 0xF object 28 ", *objectives))


if __name__ == "__main__":
    expected = ["flow: world 8 o_ext loaded "]
    for objective in range(2890, 2895):
        expected.extend((f"task3: state {objective} -> 1 (state 0)",
                         "Carmelita fell asleep from a dart",
                         "task3: broadcast 0xF object 28 ",
                         f"task3: state {objective} -> 2 (state 1)"))
    expected.extend(("task3: state 2895 -> 1 (state 0)", "route: completed at frame ",
                     "task3: state 2895 -> 2 (state 1)", "flow: transition to world 9 requested ",
                     "flow: world 9 o_quarry loaded "))
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_HITDEBUG": "1", "SLY3_BCASTPRINT": "1"}
    name = "outback-darts"
    replay.run(Path(__file__).resolve().parent, {name: ("8:2867", 5580, flags, expected)},
               check, __doc__, sizes={name: "960x540"}, usa_scenarios=(name,))
