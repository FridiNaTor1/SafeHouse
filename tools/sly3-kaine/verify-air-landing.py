"""Replay the Kaine landing with a PAL save containing the purchased Paraglider."""
from pathlib import Path
import re
import sys


HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay


LANDING = (
    "flow: world 35 m_ext loaded ",
    "task3: state 4471 -> 1 ",
    "exec 4472 [17] 13 x13",
    "player 0's character -> 24",
    "exec 4472 [18] 6B x6B",
    "contact 4472 -> 16018 filter 0x100 amount 10 kill 1",
    "plane3: 16018 hit by 4472 ",
    "plane3: 16018 state 1 -> 5 ",
    "exec 4472 [24] 37 launch",
    "exec 4472 [25] 1E chkptasks",
    "task3: state 4471 -> 2 (state 1)",
    "task3: state 4474 -> 1 (state 0)",
    "route: step 2's player 24 current ",
    "route: step 3 at frame ",
    "trigger3: 16524 fires (1 task pairs)",
    "task3: state 4474 -> 2 (state 1)",
    "task3: state 4475 -> 1 (state 0)",
    "exec 4478 [1] ",
    "route: completed at frame ",
    "exec 4478 [282] 1E chkptasks",
    "task3: state 4475 -> 2 (state 1)",
    "task3: state 1846 -> 1 (state 0)",
    "jobend3: job 4436 state 1 ",
    "exec 4478 [283] 1E chkptasks",
    "task3: state 4475 -> 3 (state 2)",
    "jobend3: job 4436 state 8 ",
    "flow: transition to world 37 requested (point 16367,",
    "flow: world 37 m_vault loaded ",
    "task3: state 1846 -> 1 (state -1)",
)


def check_handoff(lines):
    # 4472 has already given control to Sly. Its fatal contact must remove
    # the abandoned plane before it can crash and fail the job mid-scene.
    removed = False
    gliding = 0
    released = False
    for line in lines:
        if line.startswith("plane3: 16018 hit by 4472 ") and " kill 1 -> hp 0 " not in line:
            raise ValueError(f"Missed scripted kill: {line.strip()}")
        if line.startswith("task3: broadcast 0xC object 16018 "):
            raise ValueError(f"Abandoned plane caused a player death: {line.strip()}")
        if removed and re.match(r"plane3: 16018 (state |hit by |shot )", line):
            raise ValueError(f"Plane active after disposal: {line.strip()}")
        if line.startswith("plane3: 16018 state 1 -> 5 "):
            removed = True
        if removed and line.startswith("hz "):
            if " jump 20 " in line:
                gliding += 1
            elif " jump 4 " in line and gliding >= 2:
                released = True
        if line.startswith("trigger3: 16524 fires ") and not released:
            raise ValueError("Missing sustained paraglide and release over the deck")
        yield line


def verify(lines, expected, *, save_loaded=False):
    replay.verify(check_handoff(lines), expected, save_loaded=save_loaded)


if __name__ == "__main__":
    flags = dict(SLY2_LANGUAGE="dutch", SLY3_TRIGPRINT="1", SLY3_PLANEPRINT="1",
                 SLY3_BCASTPRINT="1", SLY2N_HZPRINT="100")
    scenarios = {"air-landing": ("35:4471", 9300, flags, LANDING)}
    replay.run(HERE, scenarios, verify, __doc__, sizes={"air-landing": "800x450"},
               save_scenarios={"air-landing"})
