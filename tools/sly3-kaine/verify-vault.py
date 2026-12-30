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
KNOCKOUT = re.compile(r"hit3: guard (?:24747|24947|25249) hp 0/\d+ .*-> knocked out")
WAVES = (
    WORLD,
    "task3: state 1847 -> 1 (state 0)",
    "exec 4512 [",
    "task3: state 1847 -> 2 (state 1)",
    "task3: state 4515 -> 1 (state 0)",
    "route: step 2's player 26 current ",
    "vault guard down",
    "task3: state 4515 -> 2 (state 1)",
    "task3: state 4516 -> 1 (state 0)",
    "exec 4517 [",
    "task3: state 4516 -> 2 (state 1)",
    "task3: state 4518 -> 1 (state 0)",
    "vault guard down",
    "task3: state 4518 -> 2 (state 1)",
    "task3: state 4519 -> 1 (state 0)",
    "exec 4520 [",
)
SCENARIOS = {
    "vault-opening": ("37:1846", 6500, dict(SLY2_LANGUAGE="dutch"), OPENING),
    "vault-waves": ("37:1847", 15000, dict(SLY2_LANGUAGE="dutch", SLY2N_HITDEBUG="1"), WAVES),
}


def events(lines):
    for line in lines:
        if line.startswith("flow: world 38 m_gauntlet loaded ") and "point 16184," not in line:
            raise ValueError(f"Wrong Gauntlet entrance: {line.strip()}")
        # The spawners recycle guard instances. The two task completions
        # attest to the full waves, with a guard KO required in each one.
        if KNOCKOUT.match(line):
            yield "vault guard down"
        yield line


def verify(lines, expected, *, usa=False):
    replay.verify(events(lines), expected, usa=usa)


if __name__ == "__main__":
    replay.run(HERE, SCENARIOS, verify, __doc__, sizes={name: "640x360" for name in SCENARIOS},
               usa_scenarios=SCENARIOS)
