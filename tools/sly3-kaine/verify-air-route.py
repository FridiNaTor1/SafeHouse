"""Replay the Kaine turret attack in a fresh temporary profile."""
from pathlib import Path
import re
import sys


HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay


TOWERS = (
    "flow: world 35 m_ext loaded ",
    "task3: state 1845 -> 1 ",
    "exec 4437 [52] 22 interact",
    "exec 4437 [53] 1E chkptasks",
    "task3: state 1845 -> 2 (state 1)",
    "task3: state 4438 -> 1 (state 0)",
    "exec 4439 [5] 1E chkptasks",
    "task3: state 4438 -> 2 (state 1)",
    "route: step 2's player 16018 current ",
    "task3: state 4455 -> 1 (state 0)",
    "exec 4456 [16] 1E chkptasks",
    "task3: state 4455 -> 2 (state 1)",
    "task3: state 4457 -> 1 (state 0)",
    "route: completed at frame ",
    "task3: state 4457 -> 2 (state 1)",
    "task3: state 4459 -> 1 (state 0)",
)
TURRETS = set(range(4441, 4455))


def check_towers(lines):
    # A hit on the moving cover or the barrel does not prove damage. Each
    # plate has 120 HP. Match five accepted 25-damage hits and the plate's
    # own task lookup before crediting its 1 -> 2 transition.
    opened, closed = set(), set()
    shots = accepted = 0
    target = None
    pilot = plate = False
    for line in lines:
        if line.startswith("route: step 2's player 16018 current "):
            pilot = True
        if line.startswith("task3: state 4455 -> 1 "):
            if closed != TURRETS:
                raise ValueError(f"Missing tower kills {sorted(TURRETS - closed)}")
            pilot = False
        if pilot:
            if re.match(r"plane3: 16018 state \d+ -> [245] ", line):
                raise ValueError(f"Pilot lost control during the attack: {line.strip()}")
            if line.startswith("plane3: 16018 shot 35493 "):
                shots += 1
            if line.startswith("projectile "):
                plate = line.startswith("projectile 35493 hits 16520 ") and line.rstrip().endswith(" launcher 16018")
            if plate and line.rstrip() == "optwatch: bif 111 option 124 of -1: 25":
                accepted += 1
                plate = False
            if line.startswith("optwatch: bif 111 option 2020 of 16520: "):
                target = int(line.split()[-1])
        if event := re.match(r"task3: state (44\d\d) -> ([12]) \(state (-?\d+)\)", line):
            task, state, old = map(int, event.groups())
            if task in TURRETS:
                if (state, old) == (1, 0):
                    opened.add(task)
                elif (state, old) == (2, 1):
                    if not pilot or task != target or task not in opened or task in closed or min(shots, accepted) < 5:
                        raise ValueError(f"Missing pilot fire or task mapping for tower {task}")
                    closed.add(task)
                    shots = accepted = 0
                    target = None
        yield line


def verify(lines, expected, *, usa=False):
    replay.verify(check_towers(lines), expected, usa=usa)


SCENARIOS = {
    "air-towers": ("35:1845", 6040, dict(SLY2_LANGUAGE="dutch", SLY2N_HITDEBUG="1",
                                         SLY3_PLANEPRINT="2", SLY2N_OPTWATCH="124,2020"), TOWERS),
}


if __name__ == "__main__":
    replay.run(HERE, SCENARIOS, verify, __doc__, sizes={"air-towers": "640x360"},
               usa_scenarios={"air-towers"}, usa_routes={"air-towers"})
