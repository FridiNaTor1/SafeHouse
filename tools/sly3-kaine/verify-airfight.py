"""Replay the two Kaine air battles at their own entrances in PAL or USA.

Run verify-airfight.py EXE DATA air-birds or verify-airfight.py EXE DATA air-boss.
Each tape starts in a fresh profile and flies the player's biplane.
"""

from collections import Counter
from pathlib import Path
import re
import runpy

HERE = Path(__file__).resolve().parent
replay = runpy.run_path(str(HERE.parent / "sly3-pal/replay.py"))

FLAGS = {
    "SLY2_LANGUAGE": "dutch",
    "SLY2N_HITDEBUG": "1",
    "SLY2N_POPRINT": "1",
    "SLY3_PLANEPRINT": "1",
    "SLY3_BCASTPRINT": "1",
    "SLY2N_OPTWATCH": "1177,1178",
}
WORLD = ("flow: world 35 m_ext loaded ", "po current: 16018")
BIRDS = WORLD + (
    "exec 4458 [3] 15 vcall15",
    "task3: state 4457 -> 2 (state 1)",
    "task3: state 4459 -> 1 (state 0)",
    "task3: state 4459 -> 2 (state 1)",
    "task3: state 4461 -> 1 (state 0)",
    "exec 4462 [57] 1E chkptasks",
    "task3: state 4461 -> 2 (state 1)",
    "task3: state 4463 -> 1 (state 0)",
)
BOSS = WORLD + (
    "exec 4464 [7] 16 aseg",
    "task3: state 4463 -> 2 (state 1)",
    "task3: state 4468 -> 1 (state 0)",
    "exec 37130 [1] ",
    "exec 37126 [1] ",
    "exec 37124 [1] ",
    "exec 37122 [1] ",
    "task3: state 4468 -> 2 (state 1)",
    "task3: state 4469 -> 1 (state 0)",
)


# A fresh profile gives the beast 14,000 HP. Each direct hit does 25 damage.
# Its script changes attack patterns strictly below 65%, 50% and 15%.
PHASE_HITS = {37126: 197, 37124: 281, 37122: 477}


def check_combat(lines, birds):
    task = 4459 if birds else 4468
    active = False
    missiles = bullets = down = direct = 0
    credited = -1
    starts, armed = Counter(), Counter()
    for line in lines:
        # The five initial planes are attached before the task starts. On
        # every reuse, script 16023 must reach its alarm on the new frame.
        if birds and line.startswith("scpt3: frame "):
            if " splice starts SCPT 16023" in line:
                starts[int(line.split()[2])] += 1
            elif " exec 16023 [13] 0E blockE" in line:
                armed[int(line.split()[2])] += 1
        start = line.startswith(f"task3: state {task} -> 1 (state 0)")
        end = line.startswith(f"task3: state {task} -> 2 (state 1)")
        if start:
            active = True
        if active:
            if re.match(r"plane3: 16018 state \d+ -> 5 ", line):
                raise ValueError("The player crashed")
            if line.startswith(f"task3: state {task} -> ") and not (start or end):
                raise ValueError(f"Battle interrupted at {line.strip()}")
            if birds:
                # L1 drops the shield for five seconds. Only the mission
                # counter distinguishes credited takedowns from other crashes.
                if line.startswith("plane3: 37415 hit by 35468 ") and "refused" not in line:
                    missiles += 1
                if line.startswith("plane3: 37415 hit by 35493 ") and "refused" not in line:
                    bullets += 1
                if line.startswith("task3: broadcast 0x53 object 37415 "):
                    down += 1
                if line.startswith("optwatch: bif 111 option 1177 of 16050: "):
                    count = int(line.split()[-1])
                    if count not in (credited, credited + 1):
                        raise ValueError(f"Bird counter jumped from {credited} to {count}")
                    credited = count
            else:
                # Only the child on the beast's back passes damage to the
                # boss script. Hits against the torso or the eggs are separate.
                if line.startswith("projectile 35493 hits 15291 ") and "state -25 launcher 16018" in line:
                    direct += 1
                phase = re.match(r"scpt3: frame \d+ exec (37126|37124|37122) \[1\] ", line)
                if phase and direct != PHASE_HITS[int(phase[1])]:
                    raise ValueError(f"Phase {phase[1]} started after {direct} direct hits")
            if end:
                if birds and (starts[0] != 5 or len(starts) < 2 or armed != starts):
                    raise ValueError(f"Reused plane script did not restart: {starts - armed}, extra {armed - starts}")
                if birds and (not missiles or not bullets or down < 20 or credited != 20):
                    raise ValueError(f"Birds {credited}/{down}, missile hits {missiles}, gun hits {bullets}")
                if not birds and direct != 560:
                    raise ValueError(f"Finished after {direct} direct hits")
                active = False
        yield line


def verify(lines, expected, *, usa=False):
    replay["verify"](check_combat(lines, expected == BIRDS), expected, usa=usa)


if __name__ == "__main__":
    scenarios = {
        "air-birds": ("35:4457", 10800, FLAGS, BIRDS),
        "air-boss": ("35:4463", 4900, FLAGS, BOSS),
    }
    replay["run"](HERE, scenarios, verify, __doc__, sizes={s: "640x360" for s in scenarios},
               usa_scenarios=tuple(scenarios))
