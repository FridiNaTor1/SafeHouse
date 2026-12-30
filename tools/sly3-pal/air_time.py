"""Replay Venice's Air Time with the PAL mission script and ordinary controls."""

import math
from pathlib import Path

import replay


# Give the fresh chooser only the prerequisites for the Air Time row, and
# equip Murray's normal Be the Ball on L1. No task, clock or position overrides.
FLAGS = {
    "SLY3_EPMDONE": "m0_jbintro,m0_navigate,m0_climb,m1_ball",
    "SLY3_EPMPROGRESS": "murray.apukCur.0=17",
    "SLY2_LANGUAGE": "english", "SLY3_CHALPRINT": "2", "SLY3_BCASTPRINT": "1",
}
START = (
    "flow: world 0 dvd_menu loaded ",
    "challenge3: start 2030 (mode 0 job 2168 world 3 task 2171, end key 2184 value 2,",
    "flow: transition to world 3 requested ",
    "flow: world 3 v_ext loaded ",
    "challenge3: command 1 (-0.022, line -1)",
    "task3: state 2171 -> 2 ",
)
BREAKS = (2181, 2178, 2182, 2183, 2179, 2180)
READ = "optwatch: bif 111 option 1345 of -1: "
RESET = "challenge3: command 4 (270.000, line -1)"
TIMEOUT = "task3: broadcast 0x2D object 2030 "
FINISH = (
    "task3: activate 2184 ",
    "challenge3: command 4 (",
    "challenge3: command 12 (0.000, line -1)",
    "jobend3: job 2168 state 1 ",
    "challenge3: state 1 -> 6 ",
)
EXPIRED = (
    "task3: state 2181 -> 2 ", RESET,
    TIMEOUT,
    "challenge3: command 10 (0.000, line 5698)",
    "jobend3: job 2168 state 9 ",
    "jobend3: job 2168 state 5 ",
    "challenge3: state 1 -> 3 (value 0.0000)",
)


def events(lines):
    remaining = []
    combined = None
    paused_samples = 0
    for line in lines:
        # The challenge prints a sample every 60 fixed steps. Its counter
        # stops while the players are locked, even as the world keeps ticking.
        if (combined is None and line.startswith("challenge3: frame value ") and
                " state 1 paused 1 pending 0 " in line):
            paused_samples += 1
        if line.startswith(READ):
            reading = line[len(READ):].strip()
            try:
                value = float(reading)
            except ValueError:
                raise ValueError(f"Missing challenge timer fraction at reservoir {len(remaining) + 1}: {reading}") from None
            if not 0 < value < 1:
                raise ValueError(f"Expected a live timer fraction, got {value}")
            remaining.append(value)
        if line.startswith("challenge3: command 4 (") and not line.startswith(RESET):
            # The script restores the sum of unused time before issuing command 12.
            combined = float(line.split("(", 1)[1].split(",")[0])
            if len(remaining) != 6 or not math.isclose(combined, 45 * sum(remaining), abs_tol=0.001):
                raise ValueError(f"Bad final time {combined} from {remaining}")
        if combined is not None and line.startswith("route: completed at frame "):
            # This route crosses a two-second scripted pause on the way to
            # the first tank. Exclude only the observed pause from world time.
            elapsed = float(line.split("(t ")[1].split(")")[0])
            active = elapsed - paused_samples * 60 * (1001 / 60000)
            if paused_samples != 2 or not math.isclose(combined + active, 270, abs_tol=0.25):
                raise ValueError(f"Bad remaining time {combined} at {elapsed} with {paused_samples} paused samples")
        yield line


def check(lines, expected):
    replay.verify(events(lines), expected, strict_events=(
        READ, TIMEOUT, "challenge3: command ", "task3: broadcast 0xC object ",
    ))


if __name__ == "__main__":
    tanks = tuple(event for tank in BREAKS for event in (f"task3: state {tank} -> 2 ", READ, RESET))
    # OPTWATCH logs the canonical option ID for both editions (PAL 1347).
    watch = dict(FLAGS, SLY2N_OPTWATCH="1345")
    scenarios = {
        "air-time": ("0", 10600, watch, START + tanks + FINISH),
        "air-time-expiry": ("0", 5120, FLAGS, START + EXPIRED),
    }
    replay.run(Path(__file__).resolve().parent, scenarios, check, __doc__)
