"""Replay the two Kaine vault visits separately in temporary profiles."""
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay


WORLD = "flow: world 37 m_vault loaded "
OPENING = (
    WORLD,
    "task3: state 1846 -> 1 (state 0)",
    "exec 2285 [110] 1E chkptasks",
    "task3: state 1846 -> 2 (state 1)",
    "task3: state 4480 -> 1 (state 0)",
    "exec 2285 [111] 68 exit",
    "flow: transition to world 38 requested (point 16184,",
    "flow: world 38 m_gauntlet loaded ",
    "task3: state 4480 -> 1 (state -1)",
    "exec 4481 [3] 52 dialog",
    "route: completed at frame ",
    "exec 4481 [5] 1E chkptasks",
    "task3: state 4480 -> 2 (state 1)",
    "task3: state 4482 -> 1 (state 0)",
)
# Each defeat must return to the correct checkpoint of the same job. The
# first retry branches past the briefing, the second keeps wave one cleared.
DEFEAT = (
    "Murray defeated",
    "jobend3: job 4505 state 9 ",
    "flow: transition to world 37 requested (point 424,",
    "jobend3: job 4505 state 8 ",
    "flow: world 37 m_vault reset in place ",
    "jobend3: job 4505 state 0 ",
    "po current: 26",
)
SECOND = (
    "exec 4517 [2] 1E chkptasks",
    "task3: state 4516 -> 2 (state 1)",
    "task3: state 4518 -> 1 (state 0)",
)
WAVES = (
    WORLD,
    "task3: state 1847 -> 1 (state 0)",
    "exec 4512 [",
    "task3: state 1847 -> 2 (state 1)",
    "task3: state 4515 -> 1 (state 0)",
    "route: step 2's player 26 current ",
    *DEFEAT,
    "exec 4512 [150] ",
    "task3: state 1847 -> 2 (state 1)",
    "task3: state 4515 -> 1 (state 0)",
    "17 guards defeated",
    "trigger3: 16240 inside list changed: 0",
    "task3: state 4515 -> 2 (state 1)",
    "task3: state 4516 -> 1 (state 0)",
    *SECOND,
    *DEFEAT,
    *SECOND,
    "17 guards defeated",
    "trigger3: 16240 inside list changed: 0",
    "task3: state 4518 -> 2 (state 1)",
    "task3: state 4519 -> 1 (state 0)",
    "exec 4520 [4] 1E chkptasks",
    "task3: state 4519 -> 2 (state 1)",
    "task3: state 4521 -> 1 (state 0)",
)
SCENARIOS = {
    "vault-opening": ("37:1846", 6500, dict(SLY2_LANGUAGE="dutch"), OPENING),
    "vault-waves": (
        "37:1847", 13820,
        dict(SLY2_LANGUAGE="dutch", SLY2N_HITDEBUG="1", SLY2N_POPRINT="1",
             SLY3_TRIGPRINT="1", SLY3_BCASTPRINT="1"),
        WAVES,
    ),
}


def events(lines):
    guards = 0
    for line in lines:
        if line.startswith("flow: world 38 m_gauntlet loaded ") and "point 16184," not in line:
            raise ValueError(f"Wrong Gauntlet entrance: {line.strip()}")
        if line.startswith("flow: world 37 m_vault reset in place ") and ", point 424," not in line:
            raise ValueError(f"Wrong vault checkpoint: {line.strip()}")
        if re.match(r"damage state: t \S+ 26 -> (?:8|9|11) ", line):
            yield "Murray defeated"
        # Spawners recycle guards. Count the game's knockout broadcasts,
        # not hit reports, and never carry a count over to a retry.
        if line.startswith(("task3: state 4515 -> 1 (state 0)", "task3: state 4518 -> 1 (state 0)")):
            guards = 0
        if re.match(r"task3: broadcast 0x10 object (?:24747|24947|25249) \S+ \(job 4505\)", line):
            guards += 1
        if guards == 17 and line.startswith("trigger3: 16240 inside list changed: 0"):
            yield "17 guards defeated"
        yield line


def verify(lines, expected, *, usa=False):
    replay.verify(events(lines), expected, usa=usa)


if __name__ == "__main__":
    replay.run(HERE, SCENARIOS, verify, __doc__, sizes={name: "640x360" for name in SCENARIOS},
               usa_scenarios=("vault-opening",))
