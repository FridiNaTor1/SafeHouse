"""Run a Kaine finale controller replay with PAL or a supported USA checkpoint."""

import math
from pathlib import Path
import re
import runpy


HERE = Path(__file__).resolve().parent
replay = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))
check_inputs = replay["check_inputs"]


def survive_revisit(lines):
    # A fatal reaction can begin after the last input, before the death
    # animation finishes and the mission script notices the loss.
    for line in lines:
        if line.startswith("damage state:") and re.match(r"damage state: t \S+ 25 -> (?:8|9|10|11|12) ", line):
            raise ValueError(f"Bentley died during the vault replay: {line.strip()}")
        yield line


def check_rescue_shots(lines):
    # Check the pose and lens actually sent to the renderer during each reply.
    # The upper and lower 48 pixels at 640x360 are covered by the dialogue matte.
    speaker, root, visible = None, None, False
    seen = set()
    for line in lines:
        if match := re.match(r"scpt3: frame \d+ exec 4368 \[(\d+)\] 52 dialog", line):
            speaker = int(match[1])
        elif line.startswith("sceneoid 28 ") and re.search(r" in 1 .* fade 1\.0+ .* [1-9]\d* shown,", line):
            visible = True
        elif line.startswith("drawmat ") and " oid 28: " in line:
            root = tuple(map(float, line.split()[4:7]))
        elif line.startswith("drawcam ") and speaker in (41, 47, 53, 59):
            if not root or not visible:
                raise ValueError(f"Missing Carmelita during 4368 [{speaker}] at {line.strip()}")
            words = line.split()
            x, y, z = (r - float(c) for r, c in zip(root, words[2:5]))
            # Top of her hair relative to the drawn root, in world units.
            z += 120
            dx, dy, dz = map(float, words[6:9])
            forward = math.hypot(dx, dy)
            if not forward:
                raise ValueError(f"Vertical dialogue camera at {line.strip()}")
            depth = x * dx + y * dy + z * dz
            half = depth * math.tan(math.radians(float(words[10])) / 2)
            up = z * forward - (x * dx + y * dy) * dz / forward
            left = (y * dx - x * dy) / forward
            if not (abs(up) < half * 0.73 and abs(left) < half * 16 / 9):
                raise ValueError(f"Carmelita cropped in 4368 [{speaker}] at {line.strip()}")
            seen.add(speaker)
        if line.startswith("drawcam "):
            root, visible = None, False
        yield line
    if len(seen) != 4:
        raise ValueError(f"Missing Carmelita reverse shots, saw {sorted(seen)}")


def check_beast_motion(lines):
    # 4368 places the beast on the landing marker again. Merely seeing its
    # final pose would also pass if the preceding jump never moved the body.
    ready = jumped = landed = False
    for line in lines:
        if line.startswith("task3: state 4354 -> 1 "):
            ready = jumped = landed = False
        elif match := re.match(r"pos t \S+ 15151 cid 0x2F at (-?\d+) (-?\d+) .* inworld 1", line):
            x, y = map(int, match.groups())
            ready |= math.hypot(x + 7124, y - 7043) < 20
            jumped |= ready and -9600 < x < -7400 and 7100 < y < 8500
            landed |= jumped and math.hypot(x + 9795, y - 8592) < 20
        if line.startswith("task3: state 4354 -> 2 ") and not landed:
            raise ValueError("The land beast did not jump to the last platform during the fight")
        yield line


def verify(lines, expected, *, save_loaded=False, usa=False):
    # Returning the item to its outer stand must never complete the delivery.
    reject = ("task3: state 4526 -> 2 ", "task3: state 4527 -> 1 ") if expected is OUTER_RETURN else ()
    if expected is VAULT_REVISIT or expected is VAULT_KEYS:
        reject = ("booty: 25 uses stand 24740 (id 4): carried -1, on it 10069 ",)
        if expected is VAULT_REVISIT:
            reject += ("task3: state 4536 -> 2 ", "task3: state 4538 -> 1 ")
            lines = survive_revisit(lines)
    if expected is TUNNEL:
        reject = tuple(f"dive3: 27666 hit by {oid} " for oid in (28009, 28012, 28013))
        if usa:
            # The US exit dialogue outlasts the final idle input. Require the
            # same victory, route completion, transition and return to land.
            order = list(expected)
            order.remove("route: completed at frame ")
            order.insert(order.index("jobend3: job 4396 state 1 ") + 1, "route: completed at frame ")
            expected = tuple(order)
    if expected is EIGHTH:
        lines = check_eighth_contacts(lines)
    if expected is RESCUE_TALK:
        lines = check_rescue_shots(lines)
    if expected is RESCUE:
        reject = ("hit3: guard 28 hp 0/40 ",)
        lines = check_beast_motion(lines)
    if expected is BOSS or expected is CREDITS:
        # The USA movie table has different indices for the ending and credits.
        movies = (333, 303) if usa else (373, 343)
        status = "played (frame " if expected is CREDITS else "skipped (headless,"
        expected = (*BOSS, *(f"flow: movie {movie} {status}" for movie in movies),
                    "flow: world 0 dvd_menu loaded ")
        reject = ("flow: movie ", "exec 4553 [11] ", "hit3: guard 9137 hp ")
    replay["verify"](lines, expected, reject, save_loaded=save_loaded, usa=usa)


RESCUE_TALK = (
    "flow: world 35 m_ext loaded ",
    "task3: state 4367 -> 1 (state 0)",
    "exec 4368 [31] 62 guardcmd",
    *(f"exec 4368 [{i}] 52 dialog" for i in range(38, 60, 3)),
    "exec 4368 [124] 70 clue70",
    "scpt3: release proxy 9137 instance 9137",
    "exec 4368 [125] 22 interact",
    "exec 4368 [177] 1E chkptasks",
    "task3: state 4367 -> 2 (state 1)",
    "task3: state 1842 -> 1 (state 0)",
)


RESCUE = (
    "flow: world 35 m_ext loaded ",
    "task3: state 1841 -> 2 (state 1)",
    "task3: state 4354 -> 1 (state 0)",
    # Both recordings take the first real hit before the crossing.
    "hit3: guard 28 hp 30/40 flags 0x8 -> hit",
    "exec 4355 [9] 19 dock",
    "exec 4340 [1] 52 dialog",
    "exec 4358 [12] 45 block45",
    "trigger3: 15613 fires ",
    "exec 4341 [1] 52 dialog",
    "exec 4359 [5] 19 dock",
    "exec 4359 [6] 18 x18",
    "projectile 8464 hits 15151 (cid 0x2F): filter 0x800 state -25 launcher 28",
    "task3: state 4354 -> 2 (state 1)",
    *RESCUE_TALK[1:],
    "jobend3: job 4327 state 1 ",
)


TUNNEL = (
    "flow: world 35 m_ext loaded ",
    "task3: state 4398 -> 1 (state 0)",
    "flow: transition to world 36 requested (point 15835,",
    "flow: world 36 m_underwater loaded ",
    "task3: state 4398 -> 1 (state -1)",
    "task3: state 4398 -> 2 (state 1)",
    "task3: state 4403 -> 1 (state 0)",
    "dive3: 27666 hit by 28012 (50): hp 150 ",
    "dive3: 27666 hit by 28013 (50): hp 100 ",
    "dive3: 27666 hit by 28013 (50): hp 50 ",
    "task3: state 4403 -> 2 (state 1)",
    "task3: state 4405 -> 1 (state 0)",
    "task3: state 4405 -> 2 (state 1)",
    "task3: state 4408 -> 1 (state 0)",
    "dive3: 27666 hit by 15850 (25): hp 25 ",
    "jobend3: job 4396 state 9 ",
    "flow: transition to world 36 requested (point 424,",
    "jobend3: job 4396 state 8 ",
    "dive3: 27666 hit by 15850 (25): hp 0 ",
    "flow: world 36 m_underwater reset in place ",
    "jobend3: job 4396 state 0 ",
    "task3: state 4408 -> 1 (state -1)",
    "task3: state 4408 -> 1 (state 0)",
    "task3: state 4408 -> 2 (state 1)",
    "task3: state 4411 -> 1 (state 0)",
    "task3: state 4411 -> 2 (state 1)",
    "jobend3: job 4396 state 1 ",
    "jobend3: job 4396 state 8 ",
    "flow: transition to world 35 requested (point 15964,",
    "route: completed at frame ",
    "flow: world 35 m_ext loaded ",
    "task3: state 4408 -> 3 (state -1)",
    "task3: state 4411 -> 3 (state -1)",
)

RIDE = "ride3: guard 15763 ridden by 29 (mode 3,"
SHARK_JUMP = "ride3: guard 15763 jumps: kind 2 oid 25190 "

SHARK_SECOND = (
    "flow: world 35 m_ext loaded ",
    "task3: state 4381 -> 1 (state 0)",
    "task3: state 4381 -> 2 (state 1)",
    "task3: state 4383 -> 1 (state 0)",
    RIDE, *((SHARK_JUMP,) * 3),
    "task3: broadcast 0x1D object 16483 ",
    SHARK_JUMP, RIDE,
    "task3: state 4383 -> 2 (state 1)",
    "task3: state 4384 -> 1 (state 0)",
    RIDE,
    "task3: broadcast 0x1E object 16483 ",
    *((SHARK_JUMP,) * 4),
    "exec 36945 [5] 29 interact5",
    "task3: state 4384 -> 2 (state 1)",
    "task3: state 4385 -> 1 (state 0)",
    "task3: state 4385 -> 2 (state 1)",
    "task3: state 4387 -> 1 (state 0)",
)

SHARK_THIRD = (
    "flow: world 35 m_ext loaded ",
    "task3: state 4385 -> 1 (state 0)",
    "task3: state 4385 -> 2 (state 1)",
    "task3: state 4387 -> 1 (state 0)",
    RIDE, *((SHARK_JUMP,) * 3),
    "task3: broadcast 0x1D object 16484 ",
    "route: step 10's script 36564 command 5 ran ",
    *((SHARK_JUMP,) * 3), RIDE, RIDE,
    "task3: state 4387 -> 2 (state 1)",
    "task3: state 4388 -> 1 (state 0)",
    RIDE,
    "task3: broadcast 0x1E object 16484 ",
    *((SHARK_JUMP,) * 4),
    "exec 36945 [5] 29 interact5",
    "task3: state 4388 -> 2 (state 1)",
    "task3: state 4389 -> 1 (state 0)",
    "task3: state 4389 -> 2 (state 1)",
    "task3: state 4391 -> 1 (state 0)",
    "exec 4390 [14] 17 startscpt",
)

SHARK_FOURTH = (
    "flow: world 35 m_ext loaded ",
    "task3: state 4389 -> 1 (state 0)",
    "task3: state 4389 -> 2 (state 1)",
    "task3: state 4391 -> 1 (state 0)",
    RIDE, *((SHARK_JUMP,) * 7),
    "route: step 7's script 36564 command 5 ran ",
    "task3: broadcast 0x1D object 16485 ",
    SHARK_JUMP, SHARK_JUMP,
    "task3: broadcast 0x1E object 16485 ",
    "task3: broadcast 0x1D object 16485 ",
    *((SHARK_JUMP,) * 4), RIDE, RIDE, RIDE,
    "task3: state 4391 -> 2 (state 1)",
    "task3: state 4392 -> 1 (state 0)",
    RIDE,
    "task3: broadcast 0x1E object 16485 ",
    *(event for step, count in ((15, 4), (18, 4), (21, 3)) for event in (
        f"route: step {step}'s script 36564 command 5 ran ",
        *((SHARK_JUMP,) * count),
    )),
    "exec 36945 [5] 29 interact5",
    "task3: state 4392 -> 2 (state 1)",
    "task3: state 4393 -> 1 (state 0)",
    "exec 4394 [22] 52 dialog",
    "task3: state 4393 -> 2 (state 1)",
    "task3: state 1843 -> 1 (state 0)",
    "jobend3: job 4369 state 1 ",
    "jobend3: job 4369 state 2 ",
    "jobend3: job 4369 state 0 ",
    "exec 4105 [33] 1E chkptasks",
    "task3: state 1843 -> 2 (state 1)",
    "task3: state 4398 -> 1 (state 0)",
    "exec 4105 [34] 68 exit",
    *TUNNEL[2:5],
)

OUTER_RETURN = (
    "flow: world 37 m_vault loaded ",
    "task3: state 4523 -> 1 (state 0)",
    "booty: 25 uses stand 16255 (id 0): carried -1, on it 10069 ",
    "task3: state 4526 -> 1 (state 0)",
    "booty: 25 uses stand 16255 (id 0): carried 10069, on it -1 ",
    "booty: 25 uses stand 16255 (id 0): carried -1, on it 10069 ",
)

VAULT_EXIT = (
    "flow: world 37 m_vault loaded ",
    "task3: state 4538 -> 1 (state 0)",
    "exec 4542 [113] 1E chkptasks",
    "task3: state 4538 -> 2 (state 1)",
    "task3: state 1848 -> 1 (state 0)",
    "jobend3: job 4505 state 1 ",
    "task3: state 4538 -> 3 (state 2)",
    "jobend3: job 4505 state 8 ",
    "flow: transition to world 39 requested (point 9836,",
    "flow: world 39 m_boss loaded ",
    "task3: state 1848 -> 1 (state -1)",
)

FIRST_DELIVERY = (
    "task3: state 4523 -> 1 (state 0)",
    "booty: 25 uses stand 16255 (id 0): carried -1, on it 10069 ",
    "task3: state 4523 -> 2 (state 1)",
    "task3: state 4526 -> 1 (state 0)",
    "booty: 25 uses stand 24740 (id 4): carried 10069, on it -1 ",
    "task3: state 4526 -> 2 (state 1)",
)

VAULT_FIRST = (
    "flow: world 37 m_vault loaded ",
    *FIRST_DELIVERY,
    "task3: state 4527 -> 1 (state 0)",
    "exec 4528 [2] 15 vcall15",
)

VAULT_DELIVERY = (
    "flow: world 37 m_vault loaded ",
    "task3: state 4519 -> 1 (state 0)",
    "task3: state 4519 -> 2 (state 1)",
    "task3: state 4521 -> 1 (state 0)",
    "exec 4522 [3] 52 dialog",
    "exec 4522 [7] 52 dialog",
    "exec 4522 [11] 52 dialog",
    "task3: state 4521 -> 2 (state 1)",
    *VAULT_FIRST[1:],
)

def grip(oid, code="1D"):
    return f"task3: broadcast 0x{code} object {oid} "


def check_eighth_contacts(lines):
    # 19444 spans the entire alternating section. Its boundary overlaps the
    # first grab and the last transfer, so neither of those pairs is ordered.
    prior_releases = 0
    transfers = 0
    inside = exited = False
    for line in lines:
        if line.startswith(grip(19525, "1E")):
            prior_releases += 1
        elif line.startswith(grip(19444)):
            if prior_releases != 3 or inside or exited or transfers:
                raise ValueError("Unexpected entry at 19444")
            inside = True
        elif line.startswith(grip(19437, "1E")):
            if not inside:
                raise ValueError("Missing contact with 19444 during the crossing")
        elif line.startswith(grip(19441)):
            if not inside:
                raise ValueError("Lost contact with 19444 during the crossing")
            transfers += 1
        elif line.startswith(grip(19444, "1E")):
            if not inside or transfers != 4:
                raise ValueError("Premature exit at 19444")
            inside, exited = False, True
        elif line.startswith(grip(16942, "1E")) and not exited:
            raise ValueError("Missing exit at 19444")
        yield line
    if not exited:
        raise ValueError("Incomplete crossing at 19444")


SIXTH = (
    "flow: world 38 m_gauntlet loaded ",
    "task3: state 4480 -> 1 (state 0)",
    "task3: state 4480 -> 1 (state -1)",
    "exec 4481 [3] 52 dialog",
    "exec 4481 [4] 56 releasefx",
    "task3: state 4480 -> 2 (state 1)",
    "task3: state 4482 -> 1 (state 0)",
    *(event for prev, task, oid in zip(
        (4482, 4483, 4485, 4487, 4489, 4491),
        range(4483, 4494, 2),
        (16529, 16531, 16536, 16539, 16542, 16558),
    ) for event in (
        grip(oid, "4E"),
        f"task3: state {prev} -> 2 (state 1)",
        f"task3: state {task} -> 1 (state 0)",
        f"exec {task+1} [5] 52 dialog",
        grip(oid),
        f"exec {task+1} [7] 56 releasefx",
    )),
)

SEVENTH = (
    "flow: world 38 m_gauntlet loaded ",
    "task3: state 4493 -> 1 (state 0)",
    "exec 4494 [7] 56 releasefx",
    *(grip(oid) for oid in (19748, 19750, 19748, 19750, 19748, 19574)),
    "task3: state 4493 -> 2 (state 1)",
    "task3: state 4495 -> 1 (state 0)",
    "exec 4496 [5] 52 dialog",
    grip(16577),
    "exec 4496 [7] 56 releasefx",
)

EIGHTH = (
    "flow: world 38 m_gauntlet loaded ",
    "task3: state 4495 -> 1 (state 0)",
    "exec 4496 [7] 56 releasefx",
    *((grip(19525), grip(19525, "1E")) * 3),
    grip(19437), grip(19437, "1E"),
    *((grip(19441), grip(19441, "1E"), grip(19437), grip(19437, "1E")) * 3),
    grip(19441), grip(16942), grip(19441, "1E"), grip(16942, "1E"),
    grip(16950), grip(18385), grip(18385, "1E"), grip(16950, "1E"),
    "task3: state 4495 -> 2 (state 1)",
    "task3: state 4497 -> 1 (state 0)",
    "exec 4498 [5] 52 dialog",
    grip(16579),
    "exec 4498 [7] 56 releasefx",
)

NINTH = (
    "flow: world 38 m_gauntlet loaded ",
    "task3: state 4497 -> 1 (state 0)",
    "exec 4498 [7] 56 releasefx",
    grip(18385), grip(16948), grip(18385, "1E"),
    grip(18022), grip(16948, "1E"), grip(18022, "1E"),
    *((grip(18022), grip(18022, "1E")) * 3),
    *((grip(18972), grip(18972, "1E"), grip(18967), grip(18967, "1E")) * 2),
    grip(18695), grip(18695, "1E"), grip(18586), grip(18385), grip(18586, "1E"), grip(18385, "1E"),
    "task3: state 4497 -> 2 (state 1)",
    "task3: state 4499 -> 1 (state 0)",
    "exec 4500 [5] 52 dialog",
    grip(16585),
    "exec 4500 [7] 56 releasefx",
)

RAIL_HOPS = ("task3: broadcast 0x1D object 16218 ", "task3: broadcast 0x1E object 16218 ") * 8
GAUNTLET_EXIT = (
    "flow: world 38 m_gauntlet loaded ",
    "task3: state 4501 -> 1 (state 0)",
    "exec 4502 [40] 17 startscpt",
    *RAIL_HOPS,
    "task3: broadcast 0x1D object 16606 ",
    "exec 4503 [17] 52 dialog",
    "task3: broadcast 0x1E object 16606 ",
    *RAIL_HOPS,
    "task3: broadcast 0x1D object 16605 ",
    "task3: state 4501 -> 2 (state 1)",
    "task3: state 4504 -> 1 (state 0)",
    "exec 2328 [5] 52 dialog",
    "exec 2328 [20] 1E chkptasks",
    "task3: state 4504 -> 2 (state 1)",
    "task3: state 1847 -> 1 (state 0)",
    "jobend3: job 4479 state 1 ",
    "jobend3: job 4479 state 8 ",
    "flow: transition to world 37 requested (point 16367,",
    "flow: world 37 m_vault loaded ",
    "task3: state 1847 -> 1 (state -1)",
)

def sly_hits(*health):
    return tuple(f"hit3: guard 9137 hp {hp}/200 flags 0x4 -> flinch" for hp in health)


BOSS = (
    "flow: world 39 m_boss loaded ",
    "task3: state 1848 -> 2 (state 1)",
    "task3: state 4550 -> 1 (state 0)",
    "route: step 1's script 4553 command 10 ran ",
    "exec 4553 [11] 1F x1F",
    "exec 4551 [10] 15 vcall15",
    *sly_hits(190, 180, 170, 160, 150, 140, 130),
    "exec 4551 [22] 0B retire",
    "route: step 14's script 4553 command 10 ran ",
    "exec 4553 [11] 1F x1F",
    "exec 4551 [33] 62 guardcmd",
    *sly_hits(120, 110, 100, 90, 80, 70, 60),
    "exec 4551 [45] 0B retire",
    "route: step 28's script 4553 command 10 ran ",
    "exec 4553 [11] 1F x1F",
    "exec 4551 [56] 62 guardcmd",
    *sly_hits(50, 40, 30, 20, 10, 10),
    "exec 4551 [68] 0B retire",
    "task3: state 4550 -> 2 (state 1)",
    "task3: state 4560 -> 1 (state 0)",
    "route: step 41's player 28 current ",
    *(f"hit3: guard 9137 hp {hp}/200 flags 0x8 -> hit" for hp in (20, 16, 12, 8, 4)),
    "hit3: guard 9137 hp 0/200 flags 0x18 -> knocked out",
    "task3: state 4560 -> 2 (state 1)",
    "task3: state 4568 -> 1 (state 0)",
    "flow: transition to world 0 requested (point 424,",
)


# Reuse the fight inputs, but require playback through both movies before the menu.
CREDITS = object()


THREE_KEYS = (
    "flow: world 37 m_vault loaded ",
    *FIRST_DELIVERY,
    *(event for task, stand in ((4527, 2), (4534, 3)) for event in (
        f"task3: state {task} -> 1 (state 0)",
        f"booty: 25 uses stand 16255 (id {stand}): carried -1, on it 10069 ",
        "booty: 25 uses stand 24740 (id 4): carried 10069, on it -1 ",
        f"task3: state {task} -> 2 (state 1)",
    )),
    "task3: state 4536 -> 1 (state 0)",
)

VAULT_REVISIT = (
    *THREE_KEYS,
    "booty: vault key awaiting removal on stand 4 ",
    "interact 25 starts kind 7 on 24740",
    "booty: vault key awaiting removal on stand 4 ",
    "booty: stand 24740 set to -1 ",
    "route: completed at frame ",
)

VAULT_KEYS = (
    *THREE_KEYS,
    "booty: 25 uses stand 16255 (id 1): carried -1, on it 10069 ",
    "booty: 25 uses stand 24740 (id 4): carried 10069, on it -1 ",
    "task3: state 4536 -> 2 (state 1)",
    *VAULT_EXIT[1:],
)

TENTH = (
    "flow: world 38 m_gauntlet loaded ",
    "task3: state 4499 -> 1 (state 0)",
    "task3: state 4499 -> 1 (state -1)",
    "exec 4500 [5] 52 dialog",
    "exec 4500 [7] 56 releasefx",
    *(event for oid in (18022, 18022, 19835, 19837, 19846, 19848)
      for event in (grip(oid), grip(oid, "1E"))),
    grip(16600, "4E"),
    "task3: state 4499 -> 2 (state 1)",
    "task3: state 4501 -> 1 (state 0)",
    grip(16600),
    "exec 4502 [15] 52 dialog",
    "exec 4502 [19] 56 releasefx",
    "exec 4502 [25] 52 dialog",
    "exec 4502 [38] 56 releasefx",
    *GAUNTLET_EXIT[2:],
)

SHARK_FLAGS = dict(SLY2_LANGUAGE="dutch", SLY3_BCASTPRINT="1", SLY3_RIDEPRINT="1")

RESCUE_TESTS = {
    "rescue": ("35:1841", 17500, dict(SLY2_LANGUAGE="dutch", SLY2N_RANDSEED=None, SLY3_TRIGPRINT="1",
                                      SLY2N_HITDEBUG="1", SLY2N_POSPRINT="15151:15"), RESCUE),
    "rescue-talk": ("35:4367", 6400, dict(SLY2_LANGUAGE="dutch", SLY3_DRAWMATPRINT="28", SLY2N_SCENEOID="28",
                                          SLY2N_SHOTAT="460,930,1650,2140"), RESCUE_TALK),
}

# verify_parallel.py discovers the CPU-only regression suite from SCENARIOS.
SCENARIOS = {
    "shark-second": ("35:4381", 3100, SHARK_FLAGS, SHARK_SECOND),
    "shark-third": ("35:4385", 4580, SHARK_FLAGS, SHARK_THIRD),
    "shark-fourth": ("35:4389", 12440, SHARK_FLAGS, SHARK_FOURTH),
    "tunnel": ("35:1843", 12100, dict(SLY2_LANGUAGE="dutch", SLY2N_RANDSEED="5", SLY3_DIVEPRINT="1"), TUNNEL),
    "gauntlet-sixth": ("38:4480", 21200, dict(SLY3_BCASTPRINT="1"), SIXTH),
    "gauntlet-tenth": ("38:4499", 6200, dict(SLY2_LANGUAGE="dutch", SLY3_BCASTPRINT="1"), TENTH),
    "vault-keys": ("37:4523", 12700, dict(SLY2_LANGUAGE="dutch", SLY3_GADGETSLOTS="13", SLY2N_BOOTYPRINT="1"), VAULT_KEYS),
    "vault-revisit": ("37:4523", 9110, dict(SLY2_LANGUAGE="dutch", SLY3_GADGETSLOTS="13", SLY2N_BOOTYPRINT="1",
                                         SLY2N_INTERPRINT="1", SLY2N_HITDEBUG="1"), VAULT_REVISIT),
    "vault-return": ("37:4523", 5400, dict(SLY2_LANGUAGE="dutch", SLY2N_BOOTYPRINT="1"), OUTER_RETURN),
    "vault-first": ("37:4523", 5700, dict(SLY2_LANGUAGE="dutch", SLY2N_BOOTYPRINT="1"), VAULT_FIRST),
    "gauntlet-ninth": ("38:4497", 3960, dict(SLY3_BCASTPRINT="1"), NINTH),
    "gauntlet-seventh": ("38:4493", 4230, dict(SLY3_BCASTPRINT="1"), SEVENTH),
    "gauntlet-eighth": ("38:4495", 4730, dict(SLY3_BCASTPRINT="1"), EIGHTH),
    "boss": ("39:1848", 18600, dict(SLY2_LANGUAGE="dutch", SLY2N_RANDSEED=None, SLY2N_HITDEBUG="1"), BOSS),
    "credits": ("39:1848", 18600, dict(SLY2_LANGUAGE="dutch", SLY2N_RANDSEED=None, SLY2N_HITDEBUG="1",
                                      SLY2N_MOVIESHEADLESS="1"), CREDITS),
    "gauntlet-exit": ("38:4501", 3900, dict(SLY2_LANGUAGE="dutch", SLY3_BCASTPRINT="1"), GAUNTLET_EXIT),
    "vault-delivery": ("37:4519", 9300, dict(SLY2_LANGUAGE="dutch", SLY2N_BOOTYPRINT="1"), VAULT_DELIVERY),
    "vault-exit": ("37:4538", 3250, dict(SLY2_LANGUAGE="dutch"), VAULT_EXIT),
}


# Keep each original recording as a control. Only the waits before the cycling hooks differ.
for chapter in ("gauntlet-ninth", "gauntlet-tenth"):
    SCENARIOS[chapter + "-hooks"] = SCENARIOS[chapter]


if __name__ == "__main__":
    replay["run"](HERE, {**SCENARIOS, **RESCUE_TESTS}, verify, __doc__,
                  sizes={"rescue": "640x360", "rescue-talk": "640x360"},
                  save_scenarios={"gauntlet-sixth", "gauntlet-eighth"},
                  usa_scenarios={"rescue", "rescue-talk", "gauntlet-seventh", "gauntlet-ninth", "gauntlet-tenth", "gauntlet-exit",
                                 "gauntlet-ninth-hooks", "gauntlet-tenth-hooks",
                                 "vault-delivery", "vault-first", "vault-return", "vault-revisit", "vault-keys",
                                 "vault-exit", "boss", "credits"},
                  route_aliases={"credits": "boss"},
                  usa_routes={"rescue", "vault-delivery", "vault-revisit", "vault-keys"})
