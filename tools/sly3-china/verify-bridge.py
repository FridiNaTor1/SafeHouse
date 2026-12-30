"""Escort Murray across the bridge from 23:3528 using the mounted gun.

Run verify-bridge.py EXE DATA bridge with PAL or USA data. Starting at 3530
skips script 3529, which puts the gun in the world. The regional routes use
only controller input and waits for the gun and the four trap pairs.
"""

from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
import replay

FLAGS = {
    "SLY2_LANGUAGE": "dutch",  # replay.run selects English for USA.
    "SLY3_GADGETS": "1",
    "SLY2N_HITDEBUG": "1",
    "SLY2N_POPRINT": "1",
    "SLY2N_BRKDEBUG": "2",
    "SLY2N_GUARDHP": "24947,88144,88138",
    "SLY2N_OPTWATCH": "939,940,941,942",
}
EXPECTED = (
    "flow: world 23 c_ext loaded ",
    "optwatch: bif 111 option 939 of 26: 60",
    "optwatch: bif 111 option 940 of 26: 60",
    "task3: state 3530 -> 1 (state 0)",
    "exec 3531 [46] 33 job33",
    "exec 3531 [49] 1E chkptasks",
    "task3: state 3530 -> 2 (state 1)",
    "task3: state 3532 -> 1 (state 0)",
)

# All eight traps have the same object ID. Use their distinct centres from
# the van set, allowing either order and one blast finishing both traps.
PAIRS = (
    (14, 16, {(-7877, 2, 2347), (-7501, -149, 2326)}),
    (27, 28, {(-8306, -1935, 2052), (-7950, -1935, 2051)}),
    (32, 33, {(-8253, -2974, 1908), (-7990, -2972, 1909)}),
    (44, 45, {(-7975, -3724, 1646), (-8261, -3724, 1647)}),
)


def check_pairs(lines, *, usa=False):
    gun, trap, shot = (68813, 88623, 88672) if usa else (68819, 88629, 88678)
    destroyed = re.compile(rf"breakable {trap} hit by {shot} .*?, event 1 at \((-?\d+) (-?\d+) (-?\d+)\)")
    guard_hit = re.compile(rf"guard hp: t \S+ guard (?:24947|{88138 if usa else 88144}) from {shot} ")
    pair = 0
    pending = None
    hit_guard = False
    mounted = False
    crossed = False
    for line in lines:
        if line.strip() == f"po current: {gun}":
            if mounted:
                raise ValueError("Turret mounted a second time")
            mounted = True
        if line.startswith("task3: state 3532 -> 1 (state 0)"):
            crossed = True
        if mounted and not crossed:
            if line.startswith(("task3: state 3530 -> -1 ", "task3: state 3530 -> 0 ",
                                "optwatch: bif 111 option 940 of 26: 0")):
                raise ValueError(f"Escort interrupted: {line.strip()}")
            # The mission owns the meter. Only a lethal hit should reach
            # Murray's ordinary damage handler, which would end this run.
            if re.match(r"damage: t \S+ 26 from ", line):
                raise ValueError(f"Unexpected actor damage during the escort: {line.strip()}")
            if guard_hit.match(line):
                hit_guard = True
        command = re.match(r"scpt3: frame \d+ exec 3531 \[(\d+)\]", line)
        if command and pair < len(PAIRS):
            start, end, traps = PAIRS[pair]
            if int(command[1]) == start:
                if not mounted or pending is not None:
                    raise ValueError(f"Unexpected start of trap pair {pair + 1}")
                pending = traps.copy()
            elif int(command[1]) == end:
                if pending is None:
                    raise ValueError(f"Missing start of trap pair {pair + 1}")
                if pending:
                    raise ValueError(f"Incomplete trap pair {pair + 1}, missing {pending}")
                pair += 1
                pending = None
        hit = destroyed.match(line)
        if hit:
            position = tuple(map(int, hit.groups()))
            if pending is None or position not in pending:
                raise ValueError(f"Unexpected trap at {position}")
            pending.remove(position)
        yield line
    if pair != len(PAIRS) or not hit_guard:
        raise ValueError(f"Cleared {pair} of four pairs, guard hit by turret: {hit_guard}")


def verify(lines, expected=EXPECTED, *, usa=False):
    replay.verify(check_pairs(lines, usa=usa), expected, usa=usa)


if __name__ == "__main__":
    replay.run(HERE, {"bridge": ("23:3528", 5750, FLAGS, EXPECTED)}, verify, __doc__,
               sizes={"bridge": "640x360"}, usa_scenarios=("bridge",), usa_routes=("bridge",))
