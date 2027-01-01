"""Run a Pirates controller replay on PAL or a supported USA checkpoint."""

from collections import deque
import math
from pathlib import Path
import re
import runpy


HERE = Path(__file__).resolve().parent
replay = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))
check_inputs = replay["check_inputs"]
SEA = "flow: world 32 p_at_sea loaded "
PORT = "flow: world 31 p_ext loaded "

RECON_MEET = (
    PORT,
    "exec 3855 [28] 33 ",
    "exec 3855 [34] 36 ",
    "exec 3855 [70] 1E ",
    "task3: state 3854 -> 2 (state 1)",
    "task3: state 3858 -> 1 ",
)

DUO_KEEP = (
    PORT,
    "exec 3949 [135] 62 ",
    "exec 3949 [176] 62 ",
    "exec 3949 [177] 0E ",
    "scpt3: alarm 50506 set",
    "exec 3949 [179] 0E ",
    "scpt3: alarm 50508 set",
    "exec 3949 [180] 19 ",
    "exec 3949 [225] 1E ",
    "task3: state 3938 -> 2 (state 1)",
    "task3: state 3950 -> 1 ",
)

# Follow the four ships in sailing order. All rudders share a model ID,
# so a destroyed prop alone does not prove that the correct task advanced.
JOLLY_WHEELS = (
    PORT,
    "row3: jolly 50641 shot 62592 (cid 0x59)",
    *(event for task in (4044, 4046, 4047, 4045) for event in (
        "breakable 45199 hit by 62592 ",
        "event 5 of 45199 ",
        f"task3: state {task} -> 2 (state 1)",
    )),
    "task3: state 4049 -> 1 (state 0)",
    "task3: state 4049 -> 2 (state 1)",
    "task3: state 4051 -> 1 (state 0)",
)

# A cannon hit alone cannot clear an armoured skiff. Require the bow contact,
# armour break and follow-up shot on the same target before the task advances.
JOLLY_RAM = (
    PORT,
    "task3: state 4053 -> 1 (state 0)",
    "scpt3: method 130 contact {pad} -> {boat} filter 0x200 amount 10 kill 0",
    "breakable {boat} hit by {pad} (filter 0x200 bytes 0x2), event 0 ",
    "event 4 of {boat} ",
    "row3: jolly 50641 shot {shot} (cid 0x59)",
    "breakable {boat} hit by {shot} (filter 0x100 bytes 0x2), event 1 ",
    "event 5 of {boat} ",
    "task3: state 4053 -> 2 (state 1)",
)

JOLLY_BOARD = (
    PORT,
    "exec 4040 [27] 36 ",
    "exec 4040 [28] 39 ",
    "exec 4040 [43] 36 ",
    "task3: state 4039 -> 2 (state 1)",
    "task3: state 4044 -> 1 ",
)

SEA_CHART = (SEA, "task3: state 4014 -> 1 ", "ship3: 44092 mode 2 -> 3 ", "ship3: 44092 map ")


SEA_CHEST = (
    SEA,
    "task3: state 4014 -> 1 ",
    "pickup 44111 (cid 0x6C): first move at ",
    "ship3: 44092 took pickup 44111: ",
    "pickup 44111: given to 44092 (cid 0x58)",
    "pickup 44111: collected (cid 0x6C)",
    "pickup 44111 (cid 0x6C): state 0 -> 2 ",
)


def verify_sea_chest(lines):
    # The first crate appears ahead of the fully repaired ship. Require actual
    # proximity, a single cash payout and one HUD counter tick per earned coin.
    positions = {}
    reward = 0
    ticks = []
    for line in lines:
        if line.startswith(("track 44092 f ", "track 44111 f ")):
            words = line.split()
            positions[words[1]] = (int(words[3]), tuple(map(float, words[9:12])))
        elif line.startswith(SEA_CHEST[3]):
            match = re.fullmatch(r"ship3: 44092 took pickup 44111: (\d+) coins", line.strip())
            if not match or reward or not 5 <= int(match[1]) <= 10:
                raise ValueError(f"Unexpected sea chest reward: {line.strip()}")
            reward = int(match[1])
            if len(positions) != 2:
                raise ValueError("Missing ship or crate position")
            (frame, ship), (other, crate) = positions["44092"], positions["44111"]
            if frame != other or not math.dist(ship, crate) <= 3000:
                raise ValueError(f"No ship contact with the sea chest at frame {frame}")
        elif line.startswith("sound: sfx 150 ") and reward:
            # UpdateCoins3 (gauge3.cpp) reads the progress balance independently.
            ticks.append(int(line.split()[-1]))
        yield line
    if not reward or len(ticks) != reward or ticks != sorted(set(ticks)) or not 0 <= ticks[0] - frame <= 1:
        raise ValueError(f"Sea chest paid {reward} coins, observed HUD ticks at {ticks}")


def verify_boarding(lines):
    takeoff = None
    seated = False
    riding = False
    for line in lines:
        command = re.match(r"scpt3: frame (\d+) exec 4040 \[(27|28)\] ", line)
        if command:
            frame, step = map(int, command.groups())
            if step == 27:
                takeoff = frame
            elif takeoff is None or frame <= takeoff + 1:
                raise ValueError("Sly disappeared without a boarding arc")
        if line.startswith("row3: Murray seated in 50641 ") and "(seat tag 1)" in line:
            seated = True
        if seated and line.startswith("row3: rower 26 in world 1 parent 50641 "):
            riding = True
        yield line
    if not riding:
        raise ValueError("Murray did not remain on the jollyboat's seat")


def verify_chart(lines):
    for line in lines:
        if line.startswith("ship3: 44092 map ") and not re.search(r"with [1-3] markers \(visible 1\)", line):
            raise ValueError(f"No mission marker on the sea chart: {line.strip()}")
        yield line


DECK = (
    SEA,
    "task3: state 4121 -> 2 (state 1)",
    "task3: state 4123 -> 1 (state 0)",
    "route: step 1's script 4122 command 29 ran ",
    "interact 24 uses 44938 (cid 0x21)",
    "ship3: 44092/0 broadside 0 by its user 24's cannon 44908/",
    *("ship3: 44092/0 fires side 0 from 44908 at 19322 " for _ in range(6)),
)

RC_SENTRY = (
    PORT,
    "route: step 1's player 38546 current ",
    "rccar3: 38546 mode 1 drive 1050 ",
    "route: completed at frame ",
    "sentry: stationary RC car",
    "sentry: clear sight",
    "sentry: detected",
    *(event for hp in (95, 90, 85, 80) for event in (
        "sentry: attack", "sentry: targeted shot",
        f"rc3: 38546 hit by 24849 (kind 0x100 amount -5): hp {hp} / 100 ",
        "sentry: hit confirmed")),
)


def verify_sentry(lines):
    # A patrol can launch the same projectile without a target. Associate each
    # shot with its own gun and owner before counting damage on the RC car.
    targeted = False
    for line in lines:
        yield line
        if line.startswith("rccar3: 38546 mode 1 drive 0 ") and "vel 0 wheels 4" in line and "hp 100/100" in line:
            yield "sentry: stationary RC car"
        elif line.startswith("det 46739 k 0 ") and " in 1 in2 -1 hidden 0 blocked 0 grf 0 vol 8701" in line:
            yield "sentry: clear sight"
        elif re.match(r"detstate t \S+ det 648 owner 46739 target 38546 0 -> 1$", line):
            yield "sentry: detected"
        elif re.match(r"stack: t \S+ guard 46739 \S+ 9C A5 A4 9F\b", line):
            yield "sentry: attack"
        elif line.startswith("launch: "):
            targeted = bool(re.match(r"launch: t \S+ 24849 \(cid 0x5B\) .* target 38546 ", line))
        elif line.startswith("  target cid "):
            if targeted and line.rstrip() == "  target cid 0x55 parent -1 in 1; launcher 8439 parent 46739":
                yield "sentry: targeted shot"
            targeted = False
        elif re.match(r"act: t \S+ guard 46739: its hit on 38546 landed$", line):
            yield "sentry: hit confirmed"


RC_MARKER = (
    "flow: world 31 p_ext loaded ",
    "route: step 1's player 38546 current ",
    "route: step 3 at frame ",
    "RC waypoint selected",
    "active objective marker",
    "route: step 5 at frame ",
    "RC waypoint selected",
    "active objective marker",
)

ISLAND = (
    SEA,
    "exec 4013 [8] 1E chkptasks",
    "task3: state 4012 -> 2 (state 1)",
    "task3: state 4014 -> 1 (state 0)",
    "route: sail 57312 (found) from 44092: ok 1 ",
    "ship3: battle state 0 -> 1 ",
    "exec 4015 [6] 1E chkptasks",
    "task3: state 4014 -> 2 (state 1)",
    "task3: state 4016 -> 1 (state 0)",
    *(DECK[4:6] * 3),
    "ship3: 44989 mode 4 -> 5 ",
    *DECK[4:6],
    "ship3: 44989 mode 5 -> 7 ",
    "ship3: battle state 1 -> 8 ",
    "exec 4019 [4] 1E chkptasks",
    "task3: state 4016 -> 2 (state 1)",
    "task3: state 4020 -> 1 (state 0)",
    "ship3: battle state 8 -> 0 ",
    "route: sail 57316 (found) from 44092: ok 1 ",
    "exec 4021 [1] 1E chkptasks",
    "exec 4021 [2] 68 exit",
    "task3: state 4020 -> 2 (state 1)",
    "task3: state 4022 -> 1 (state 0)",
    "flow: transition to world 34 requested (point 46948,",
    "flow: world 34 p_island_map loaded ",
    "exec 4023 [40] 1E chkptasks",
    "task3: state 4022 -> 2 (state 1)",
    "task3: state 4024 -> 1 (state 0)",
)

BATTLE = (
    *DECK,
    *(f"ship3: 44989/3 hit by 24957 (44092/0) side 2 damage 10: {hp} / {hp} " for hp in (70, 40, 10)),
    "ship3: 44989/3 hit by 24957 (44092/0) side 1 damage 10: 10 / 0 ",
    "ship3: 44989 mode 4 -> 5 (phase 2, ",
    "exec 56585 [9] 0E blockE",
    "ship3: 44989 mode 5 -> 6 (phase 2, ",
    "exec 56585 [19] 0E blockE",
    "exec 4124 [7] 52 dialog",
    "exec 56585 [27] 2E prize",
    *(f"ship3: battle state {n} -> {n + 1} " for n in range(1, 8)),
    "task3: state 4123 -> 2 (state 1)",
    "task3: state 4125 -> 1 (state 0)",
    "exec 4126 [2] 1E chkptasks",
    "task3: state 4125 -> 2 (state 1)",
    "task3: state 4128 -> 1 (state 0)",
    "ship3: battle state 8 -> 0 ",
    "route: sail 51000 (found) from 44092: ok 1 ",
    "exec 4127 [4] 52 dialog",
    "task3: state 4128 -> 2 (state 1)",
    "task3: state 4129 -> 1 (state 0)",
    "ship3: battle state 0 -> 1 ",
    "exec 4130 [15] 1E chkptasks",
    "task3: state 4129 -> 2 (state 1)",
    "task3: state 4131 -> 1 (state 0)",
)

DIVE_RETURN = (
    "task3: state 4116 -> 2 (state 1)",
    "task3: state 4118 -> 1 (state 0)",
    "exec 4119 [5] 1E chkptasks",
    "task3: state 4118 -> 2 (state 1)",
    "jobend3: job 4101 state 1 ",
    "jobend3: job 4101 state 8 ",
    "flow: transition to world 32 requested (point 51411,",
    "flow: world 32 p_at_sea loaded ",
    "task3: state 4118 -> 3 (state -1)",
)

# Enter the shark area with the pad and wait without firing. A lunge
# alone isn't enough: check contact, recovery and a second damaging bite.
SHARK_BITES = (
    "flow: world 33 p_dive loaded ",
    "task3: state 4116 -> 1 ",
    *(event for hp in (30, 20) for event in (
        "dive3: creature {shark} state 0 -> 1 (hp 40,",
        "dive3: creature {shark} state 1 -> 2 (hp 40,",
        f"dive3: 27666 hit by {{shark}} (10): hp {hp} ",
        "dive3: creature {shark} state 2 -> 3 (hp 40,",
    )),
)

SHARK_KO = "shark defeated"
DIVE = (
    "flow: world 33 p_dive loaded ",
    "task3: state 4116 -> 1 (state 0)",
    *(SHARK_KO for _ in range(5)),
    *DIVE_RETURN,
)

EXT_SAIL = (
    "flow: world 31 p_ext loaded ",
    "task3: state 4005 -> 2 (state 1)",
    "task3: state 4010 -> 1 (state 0)",
    "route: sail 51544 (found) from 24: ok 1 ",
    "route: step 2's sail to 51544 arrived:",
    "exec 4011 [4] 1E chkptasks",
    "task3: state 4010 -> 2 (state 1)",
    "task3: state 4012 -> 1 (state 0)",
    "exec 4011 [5] 68 exit",
    "flow: transition to world 32 requested (point 50690,",
    SEA,
    "task3: state 4012 -> 2 (state 1)",
    "task3: state 4014 -> 1 (state 0)",
)

DIVE_INTRO = (
    SEA,
    "exec 4105 [76] 1E chkptasks",
    "task3: state 4102 -> 2 (state 1)",
    "task3: state 4107 -> 1 (state 0)",
    "exec 4105 [77] 68 exit",
    "flow: transition to world 33 requested (point 16487,",
    "flow: world 33 p_dive loaded ",
    "exec 4108 [7] 1E chkptasks",
    "task3: state 4107 -> 2 (state 1)",
    "task3: state 4109 -> 1 (state 0)",
)

# A failed attempt is required here only. The retry must unlock the next objective.
WATER_RECOVERY = (
    "flow: world 31 p_ext loaded ",
    "task3: state 4062 -> 1 (state 0)",
    *("damage state 26: -1 -> 3 " for _ in range(3)),
    "damage state 26: -1 -> 10 ",
    "death: actor 26 (cid 0x35) sub 10 count 0 current player 26 ",
    "jobend3: job 4038 state 9 ",
    "flow: transition to world 31 requested (point 424,",
    "jobend3: job 4038 state 8 ",
    "flow: world 31 p_ext reset in place ",
    "jobend3: job 4038 state 0 ",
    "task3: state 4062 -> 2 (state 1)",
    "task3: state 4064 -> 1 (state 0)",
)

ROWBOAT = (
    *WATER_RECOVERY,
    "row3: jolly 50641 cannon -1 -> 0 ",
    *(event for _ in range(20) for event in (
        "row3: jolly 50641 cannon 0 -> 1 ",
        "row3: jolly 50641 cannon 1 -> 2 ",
        "row3: jolly 50641 shot 62592 (cid 0x59)",
    )),
)

RINGS = (
    "flow: world 33 p_dive loaded ",
    "task3: state 4107 -> 2 (state 1)",
    "task3: state 4109 -> 1 (state 0)",
    *(f"event 5 of {oid} " for _ in range(6) for oid in (54398, 54732)),
    "task3: state 4109 -> 2 (state 1)",
    "task3: state 4112 -> 1 (state 0)",
    "task3: activate 4112 -> 4 ",
    "exec 4113 [1] 52 dialog",
    "event 5 of 54373 ",
    "event 5 of 54373 ",
    "task3: state 4112 -> 2 (state 1)",
    "task3: state 4116 -> 1 (state 0)",
    "task3: activate 4116 -> 4 ",
    "exec 4117 [14] 60 hint",
)

# Start at Search. Require exactly one natural retry at the shark fight,
# then check the restored objectives, all five sharks and the return to sea.
DIVE_RETRY = (
    *RINGS,
    "jobend3: job 4101 state 9 ",
    "flow: transition to world 33 requested (point 424,",
    "jobend3: job 4101 state 8 ",
    "dive3: 27666 hit by 54519 (10): hp 0 ",
    "flow: world 33 p_dive reset in place ",
    "jobend3: job 4101 state 0 ",
    *("dive3: creature 54519 state -2 -> 0 (hp 40," for _ in range(5)),
    *(f"task3: state {task} -> 2 (state -1)" for task in (4107, 4109, 4112)),
    "task3: state 4116 -> 1 (state -1)",
    "exec 4117 [14] 60 hint",
    *(f"dive3: creature 54519 state {state} -> 4 (hp -10," for state in (1, 3, 1, 2)),
    "dive3: 27666 hit by 54519 (10): hp 20 ",
    "dive3: creature 54519 state 3 -> 4 (hp -10,",
    *DIVE_RETURN,
)

# The final dialogue starts after the encounter. Do not count this as a combat replay.
SQUID_ENDING = (
    SEA,
    "task3: state 4096 -> 1 (state 0)",
    "exec 4097 [156] 52 dialog",
    "exec 4097 [167] 1E chkptasks",
    "task3: state 4096 -> 2 (state 1)",
    "jobend3: job 4071 state 1 ",
    "task3: state 4096 -> 3 (state 2)",
    "jobend3: job 4071 state 2 ",
    "jobend3: job 4071 state 0 ",
)

SQUID_INTRO = (
    SEA,
    "exec 4075 [1] 1E chkptasks",
    "task3: state 4074 -> 2 (state 1)",
    "task3: state 4076 -> 1 (state 0)",
    "exec 4077 [207] 1E chkptasks",
    "task3: state 4076 -> 2 (state 1)",
    "task3: state 4078 -> 1 (state 0)",
    "route: step 1's script 4077 command 207 ran ",
    *(("optwatch: bif 111 option 2119 of 4078: ",) * 6),
    "exec 4079 [5] 1E chkptasks",
    "task3: state 4078 -> 2 (state 1)",
    "task3: state 4080 -> 1 (state 0)",
    "exec 4081 [40] 1E chkptasks",
    "task3: state 4080 -> 2 (state 1)",
    "task3: state 4082 -> 1 (state 0)",
)

SQUID_TAR = (
    SEA,
    "exec 4081 [40] 1E chkptasks",
    "task3: state 4080 -> 2 (state 1)",
    "task3: state 4082 -> 1 (state 0)",
    "route: step 1's script 4081 command 40 ran ",
    *(("optwatch: bif 111 option 2114 of 4082: ", "optwatch: bif 111 option 2115 of 4082: ") * 54),
    "exec 4083 [11] 1E chkptasks",
    "task3: state 4082 -> 2 (state 1)",
    "task3: state 4084 -> 1 (state 0)",
    "route: completed at frame ",
    "exec 4085 [21] 1E chkptasks",
    "task3: state 4084 -> 2 (state 1)",
    "task3: state 4086 -> 1 (state 0)",
)

SQUID_CLEAR = (
    SEA,
    "exec 4085 [21] 1E chkptasks",
    "task3: state 4084 -> 2 (state 1)",
    "task3: state 4086 -> 1 (state 0)",
    "route: step 1's script 4085 command 21 ran ",
    *(("optwatch: bif 111 option 2119 of 4086: ",) * 40),
    "exec 4087 [6] 1E chkptasks",
    "task3: state 4086 -> 2 (state 1)",
    "task3: state 4088 -> 1 (state 0)",
    "exec 4089 [36] 1E chkptasks",
    "task3: state 4088 -> 2 (state 1)",
    "task3: state 4090 -> 1 (state 0)",
)

SQUID_REDUX = (
    SEA,
    "exec 4089 [36] 1E chkptasks",
    "task3: state 4088 -> 2 (state 1)",
    "task3: state 4090 -> 1 (state 0)",
    "route: step 1's script 4089 command 36 ran ",
    *(("optwatch: bif 111 option 2114 of 4090: ", "optwatch: bif 111 option 2115 of 4090: ") * 51),
    "exec 4091 [7] 1E chkptasks",
    "task3: state 4090 -> 2 (state 1)",
    "task3: state 4092 -> 1 (state 0)",
)

# The high-angle attack can land several fireworks in the same frame.
# Count both callbacks while the damage objective is active, even when
# two 2116 events arrive before either 2117.
def verify_tar_damage(lines, task, hits):
    damage = f"optwatch: bif 111 option 2114 of {task}: "
    reply = f"optwatch: bif 111 option 2115 of {task}: "
    active = False
    started = finished = 0
    for line in lines:
        if line.startswith(f"task3: state {task} -> 1 (state 0)"):
            active = True
        elif line.startswith((damage, reply)):
            if not active:
                raise ValueError(f"Damage outside task {task}")
            if line.startswith(damage):
                started += 1
            else:
                finished += 1
            if finished > started or started > hits:
                raise ValueError(f"Unexpected damage update on {task}: {started}/{finished}")
        elif line.startswith(f"task3: state {task} -> 2 (state 1)"):
            if not active or started != hits or finished != hits:
                raise ValueError(f"Expected {hits} damage updates on {task}, got {started}/{finished}")
            active = False
        yield line


# Same starts and checkpoint transitions as the low-angle recordings.
SQUID_TAR_HIGH = (
    *SQUID_TAR[:5],
    "exec 4083 [1] 19 dock",
    "exec 4083 [11] 1E chkptasks",
    "task3: state 4082 -> 2 (state 1)",
    "task3: state 4084 -> 1 (state 0)",
    "route: step 17's script 4083 command 11 ran ",
    "route: completed at frame ",
    "exec 4085 [21] 1E chkptasks",
    "task3: state 4084 -> 2 (state 1)",
    "task3: state 4086 -> 1 (state 0)",
)

SQUID_REDUX_HIGH = (
    *SQUID_REDUX[:5],
    "exec 4091 [1] 19 dock",
    "exec 4091 [7] 1E chkptasks",
    "task3: state 4090 -> 2 (state 1)",
    "task3: state 4092 -> 1 (state 0)",
    "route: step 21's script 4091 command 7 ran ",
)


ESCORT_CAMERA = (
    "exec 3965 [7] 74 x74",
    "route: step 1's player 6623 current ",
    "exec 3965 [9] 1F x1F",
)

ESCORT_FINISH = (
    "trigger3: 50342 enter: SCPT 3968 alarm 50604",
    "exec 3968 [23] 1E chkptasks",
    *(f"task3: state {task} -> 2 (state 1)" for task in range(3969, 3980, 2)),
    "task3: state 3981 -> 2 (state 1)",
    "task3: state 3983 -> 2 (state 1)",
    "jobend3: job 3907 state 1 ",
    "jobend3: job 3907 state 2 ",
    "jobend3: job 3907 state 0 ",
)

# The short USA route uses 51530, which belongs to a different gate on PAL.
# Keep the edition's trigger order explicit, including in the position checks.
def escort_triggers(usa):
    ids = (51525, 51526, 51527, 51530) if usa else (51528, 51529, 51530, 51533)
    return tuple(f"trigger3: {oid} fires " for oid in ids)


ESCORT_TRIGGERS = escort_triggers(False)
ESCORT = (
    "flow: world 31 p_ext loaded ",
    "task3: state 3979 -> 1 (state -1)",
    *ESCORT_CAMERA,
    ESCORT_TRIGGERS[-1],
    "exec 3967 [7] 30 anim30",
    "player3: 0x30 walk of 31 toward ",
    "walk30 frame ",
    "exec 3967 [4] 34 job34",
    *ESCORT_FINISH,
)


ESCORT_ROUTE = (
    "flow: world 31 p_ext loaded ",
    "task3: state 3963 -> 1 (state 0)",
    *ESCORT_CAMERA,
    "task3: state 3963 -> 2 (state 1)",
    *(f"task3: state {task} -> 1 (state 0)" for task in range(3969, 3980, 2)),
    *ESCORT_TRIGGERS[:3],
    *ESCORT_FINISH,
)


def verify_escort_positions(lines):
    # Both direct walks (0x30) and navigation jobs (0x34) use actor 31.
    # Measure her actual world position, including the frame after entry.
    recent = deque(maxlen=61)
    previous_frame = None
    walking = entering_exit = False
    for line in lines:
        if line.startswith("track 31 f "):
            fields = line.split()
            frame = int(fields[3])
            position = tuple(map(float, fields[9:12]))
            if len(position) != 3 or not all(map(math.isfinite, position)):
                raise ValueError(f"Invalid Penelope position at frame {frame}")
            if walking:
                if frame != previous_frame + 1:
                    raise ValueError(f"Missing Penelope tracking after frame {previous_frame}")
                step = math.dist(recent[-1], position)
                if step > 60:
                    raise ValueError(f"Penelope moved {step:.1f} units in one frame at {frame}")
            recent.append(position)
            previous_frame = frame
            if entering_exit:
                if len(recent) < recent.maxlen or math.dist(recent[0][:2], recent[-1][:2]) < 50:
                    raise ValueError("Penelope did not approach the exit continuously")
                walking = entering_exit = False
        elif "exec 3967 [7] 30 anim30" in line or "exec 3967 [4] 34 job34" in line:
            if previous_frame != int(line.split()[2]) - 1:
                raise ValueError("Missing position at the start of Penelope's walk")
            walking = True
        elif line.startswith("trigger3: 50342 enter:"):
            if not walking:
                raise ValueError("Missing Penelope walk before the exit")
            entering_exit = True
        yield line
    if entering_exit:
        raise ValueError("Missing Penelope position after the exit trigger")


def verify_escort_walk(lines):
    # The short replay first crosses regions directly, then routes within one.
    walk = 0
    moved = False
    start = None
    for line in lines:
        if "exec 3967 [7] 30 anim30" in line or "exec 3967 [4] 34 job34" in line:
            if walk and not moved:
                raise ValueError("Penelope never started the first walk")
            walk += 1
            moved = False
            start = None
        elif walk == 1 and line.startswith("walk30 frame ") and " actor 31 " in line and " vel " in line:
            distance = float(line.split(" d ")[1].split()[0])
            if start is None:
                start = distance
            moved |= (" floor 1 " in line and float(line.split(" vel ")[1]) > 100 and distance < start - 50)
        elif walk == 2 and line.startswith("track 31 f "):
            position = tuple(map(float, line.split()[9:12]))
            if start is None:
                start = position
            moved |= math.dist(start, position) > 50
        elif walk and line.startswith("player3: 0x30 walk of 31 ") and "placed" in line:
            raise ValueError(f"Penelope was placed during walk {walk}")
        elif line.startswith("trigger3: 50342 enter:"):
            if walk != 2 or not moved:
                raise ValueError("Penelope did not walk into the exit")
            walk = 0
        yield line


SQUID_ROUND = (
    "interact 24 uses 44938 (cid 0x21)",
    "ship3: 44092/0 broadside 0 by its user 24's cannon 44908/",
    "optwatch: bif 111 option 2115 of 4094: ",
)

SQUID = (
    SEA,
    "exec 4093 [122] 1E chkptasks",
    "task3: state 4092 -> 2 (state 1)",
    "task3: state 4094 -> 1 (state 0)",
    "route: step 1's script 4093 command 122 ran ",
    *(SQUID_ROUND * 3),
    "exec 4095 [3] 1E chkptasks",
    "task3: state 4094 -> 2 (state 1)",
    *SQUID_ENDING[1:],
)

SWORD = (
    "flow: world 31 p_ext loaded ",
    "combo3: actor 31: 10 definitions, 0 in the list",
    "combo3: def 35035 into the list",
    "task3: state 4200 -> 1 (state 0)",
    "combo3: start def 35035 grf ",
    "select guard 47680 action 47795: s ",
    "combo3: start def 35027 grf ",
    "combo3: start def 35023 grf ",
    "combo3: start def 35019 grf ",
)

DUEL = (
    "flow: world 31 p_ext loaded ",
    "task3: state 4200 -> 1 (state 0)",
    *("combo3: start def 35031 grf " for _ in range(4)),
    "combo3: start def 35033 grf ",
    *(f"hit3: guard 47680 hp {hp}/1000 flags 0x8 -> hit" for hp in (990, 980)),
    "trigger3: 51319 fires (1 task pairs)",
    "task3: state 4200 -> 2 (state 1)",
    "task3: state 4202 -> 1 (state 0)",
    *(f"hit3: guard 47680 hp {hp}/1000 flags 0x8 -> hit" for hp in (970, 960, 950, 940)),
    "trigger3: 51320 fires (1 task pairs)",
    "task3: state 4202 -> 2 (state 1)",
    "task3: state 4204 -> 1 (state 0)",
    *(f"hit3: guard 47680 hp {hp}/1000 flags 0x8 -> hit" for hp in (930, 920, 910, 900)),
    "trigger3: 51321 fires (1 task pairs)",
    "task3: state 4204 -> 2 (state 1)",
    "task3: state 4205 -> 1 (state 0)",
    "hit3: guard 47680 hp 890/1000 flags 0x10 -> knocked out",
    "task3: state 4205 -> 2 (state 1)",
    "task3: state 1823 -> 1 (state 0)",
    "task3: state 1823 -> 2 (state 1)",
    "task3: state 4207 -> 1 (state 0)",
    "jobend3: job 4145 state 1 (",
    "route: completed at frame ",
    "jobend3: job 4145 state 8 (",
    "flow: transition to world 0 requested ",
    "flow: movie 371 skipped (headless,",
    "flow: world 0 dvd_menu loaded ",
)

ROWBOAT_HIT = (
    *WATER_RECOVERY,
    "row3: jolly 50641 cannon -1 -> 0 ",
    "row3: jolly 50641 shot 62592 (cid 0x59)",
    "breakable 64178 hit by 62592 (filter 0x100 bytes 0x2), event 0 ",
)

JOLLY = (
    *WATER_RECOVERY,
    "row3: jolly 50641 cannon -1 -> 0 ",
    *(f"breakable 64178 hit by 62592 (filter 0x100 bytes 0x2), event {i} at " for i in range(6)),
    "task3: state 4064 -> 2 (state 1)",
    "task3: state 4065 -> 1 (state 0)",
    "task3: state 4065 -> 2 (state 1)",
    "task3: state 4066 -> 1 (state 0)",
    "task3: state 4066 -> 2 (state 1)",
    "jobend3: job 4038 state 1 ",
    "jobend3: job 4038 state 2 ",
    "jobend3: job 4038 state 0 ",
)

RECON = (
    "flow: world 31 p_ext loaded ",
    "task3: state 3892 -> 1 (state 0)",
    "task3: state 3892 -> 2 (state 1)",
    "task3: state 3896 -> 1 (state 0)",
    # Five turns, three prompts per turn. The seeded dialogue must resolve all nine IDs each turn.
    *(f"screen3: choice 3839 lines {ids}" for ids in (
        "4105 4111 4097", "4115 4153 4145", "4157 4133 4101",
        "4111 4105 4097", "4153 4115 4145", "4133 4101 4157",
        "4103 4151 4127", "4137 4099 4147", "4117 4149 4093",
        "4119 4135 4087", "4107 4155 4091", "4125 4109 4141",
        "4135 4087 4119", "4155 4107 4091", "4141 4109 4125",
    )),
    "route: completed at frame ",
    "exec 3902 [34] 1E chkptasks",
    "task3: state 3896 -> 2 (state 1)",
    "task3: state 3904 -> 1 (state 0)",
    "task3: state 3904 -> 2 (state 1)",
    "jobend3: job 3848 state 1 ",
    "jobend3: job 3848 state 8 ",
    "flow: transition to world 31 requested (point 424,",
    "flow: movie 367 skipped (headless,",
    "flow: world 31 p_ext loaded ",
    "task3: state 3904 -> 3 (state -1)",
)

HEIST_ENTRY = (
    SEA,
    "exec 2423 [1] 1E chkptasks",
    "exec 2423 [2] 68 exit",
    "scpt3: exit 3825 triggered (point 51044)",
    "exit 3825: state 0 -> 1 ",
    "exit 3825: state 1 -> 3 ",
    "exit 3825: state 3 -> 4 ",
    "exit 3825: fired ",
    "flow: transition to world 31 requested (point 51044,",
    "flow: world 31 p_ext loaded ",
    "task3: state 4147 -> 1 (state -1)",
)

HARBOUR_EXIT = (
    "row3: 50641 state -1 -> 2 ",
    "exec 4165 [43] 1E chkptasks",
    "task3: state 4164 -> 2 (state 1)",
    "task3: state 4167 -> 1 (state 0)",
    "task3: broadcast 0x1D object 51608 ",
    "exec 4168 [2] 1E chkptasks",
    "task3: state 4167 -> 2 (state 1)",
    "task3: state 4169 -> 1 (state 0)",
    "row3: 50641 state 2 -> 1 ",
    "exec 4170 [42] 1E chkptasks",
    "task3: state 4169 -> 2 (state 1)",
    "task3: state 4171 -> 1 (state 0)",
    "route: completed at frame ",
)

PLANK = (
    "flow: world 31 p_ext loaded ",
    "task3: state 4150 -> 1 (state -1)",
    "exec 4152 [180] 6C x6C",
    "exec 4152 [188] 6C x6C",
    "exec 4152 [255] 1F x1F",
    "exec 4152 [213] 6C x6C",
    "exec 4152 [221] 6C x6C",
    "exec 4152 [331] 1F x1F",
    "exec 4152 [245] 6C x6C",
    "exec 4152 [252] 6C x6C",
    "exec 4152 [359] 1F x1F",
    "exec 4152 [401] 1E chkptasks",
    "task3: state 4150 -> 2 (state 1)",
    "task3: state 4164 -> 1 (state 0)",
    *HARBOUR_EXIT,
)

HARBOUR = (
    "flow: world 31 p_ext loaded ",
    "task3: state 4164 -> 1 (state -1)",
    *HARBOUR_EXIT,
)

HEIST_SQUID_KO = ("task3: broadcast 0x10 object 46470 ",)
HEIST_SQUID = (
    "flow: world 31 p_ext loaded ",
    "exec 4180 [34] 1E chkptasks",
    "task3: state 4176 -> 2 (state 1)",
    "task3: state 4182 -> 1 (state 0)",
    "route: step 1's task 4182 state 1 ",
    *(HEIST_SQUID_KO * 60),
    "exec 4183 [1] 2F rand",
    *(HEIST_SQUID_KO * 20),
    "task3: state 4182 -> 2 (state 1)",
    "task3: state 4184 -> 1 (state 0)",
    "exec 4185 [3] 1E chkptasks",
    "task3: state 4184 -> 2 (state 1)",
    "task3: state 4186 -> 1 (state 0)",
    "exec 4187 [1] 18 x18",
)

WHARF_VOLLEY = (
    "interact 24 uses 44938 (cid 0x21)",
    "ship3: 44092/0 broadside 0 by its user 24's cannon 44908/",
    "ship3: 44092/0 fires side 0 from 44908 at 19322 ",
    "ship3: 62684/0 hit by 24957 (44092/0) ",
)

WHARF = (
    "flow: world 31 p_ext loaded ",
    "task3: state 4147 -> 1 (state -1)",
    "exec 4148 [80] 15 vcall15",
    "ship3: battle state 0 -> 1 ",
    "route: step 1's script 4148 command 80 ran ",
    *(WHARF_VOLLEY * 4),
    "ship3: 62684/0 hit by 24957 (44092/0) side 0 damage 10: 30 / 30 ",
    *WHARF_VOLLEY,
    "ship3: 62684/0 hit by 24957 (44092/0) side 1 damage 10: 30 / 0 ",
    "ship3: 62684 mode 4 -> 5 (phase 2, ",
    "task3: state 4147 -> 2 (state 1)",
    "task3: state 4150 -> 1 (state 0)",
    "ship3: battle state 1 -> 0 ",
    "exec 4152 [1] 1F x1F",
)

ASCENT = (
    "flow: world 31 p_ext loaded ",
    "task3: state 4169 -> 2 (state 1)",
    "task3: state 4171 -> 1 (state 0)",
    "trigger3: 51611 fires (1 task pairs)",
    "task3: state 4171 -> 2 (state 1)",
    "task3: state 4172 -> 1 (state 0)",
    "exec 4173 [1] 17 startscpt",
    "task3: state 4172 -> 2 (state 1)",
    "task3: state 4176 -> 1 (state 0)",
    "route: completed at frame ",
    "exec 4180 [34] 1E chkptasks",
    "task3: state 4176 -> 2 (state 1)",
    "task3: state 4182 -> 1 (state 0)",
)

# Checkpoint, frame budget, trace flags, ordered proof.
SCENARIOS = {
    "recon-meet": ("31:3854", 9100, dict(SLY2_LANGUAGE="dutch"), RECON_MEET),
    "duo-keep": ("31:3938", 9100, dict(SLY2_LANGUAGE="dutch", SLY3_ALARMPRINT="1"), DUO_KEEP),
    "jolly-wheels": ("31:4044", 5300, dict(SLY3_ROWPRINT="1", SLY2N_BRKDEBUG="2",
                                           SLY2N_EVENTPRINT="1"), JOLLY_WHEELS),
    "jolly-ram": ("31:4051", 2820, dict(SLY2_LANGUAGE="english", SLY3_ROWPRINT="1",
                                        SLY2N_BRKDEBUG="2", SLY2N_EVENTPRINT="1"), JOLLY_RAM),
    "jolly-board": ("31:4039", 7100, dict(SLY2_LANGUAGE="dutch", SLY3_ROWPRINT="1"), JOLLY_BOARD),
    "sea-chest": ("32:4012", 1100, dict(SLY3_SHIPPRINT="1", SLY2N_PICKUPPRINT="1", SLY2N_SNDLOG="1",
                                      SLY2N_TRACKOID="44111,44092:1", SLY2_LANGUAGE="dutch"), SEA_CHEST),
    "sea-chart": ("32:4012", 1000, dict(SLY3_SHIPPRINT="1"), SEA_CHART),
    "ascent": ("31:4169", 14500, dict(SLY2_LANGUAGE="dutch", SLY2N_RANDSEED="5", SLY3_TRIGPRINT="1"), ASCENT),
    "wharf": ("31:4147", 8160, dict(SLY3_SHIPPRINT="2", SLY2N_INTERPRINT="1"), WHARF),
    "heist-squid": ("31:4176", 15300, dict(SLY2_LANGUAGE="dutch", SLY3_BCASTPRINT="1"), HEIST_SQUID),
    "rc-sentry": ("31:3916", 2100, dict(SLY2N_HITDEBUG="1", SLY2N_ACTDEBUG="1", SLY2N_DETSTATE="1",
                                        SLY2N_DETDEBUG="1", SLY2N_DETOID="38546", SLY3_RCPRINT="1",
                                        SLY2_LANGUAGE="dutch"), RC_SENTRY),
    "rc-marker": ("31:3916", 3500, dict(SLY2N_MARKERPRINT="1"), RC_MARKER),
    "harbour": ("31:4164", 3200, dict(SLY2_LANGUAGE="dutch", SLY2N_RANDSEED="1", SLY3_ROWPRINT="1", SLY3_BCASTPRINT="1"), HARBOUR),
    "plank": ("31:4150", 8490, dict(SLY2_LANGUAGE="dutch", SLY3_ROWPRINT="1", SLY3_BCASTPRINT="1"), PLANK),
    "squid-intro": ("32:4074", 10620, dict(SLY2N_OPTWATCH="2119"), SQUID_INTRO),
    "squid-clear": ("32:4084", 8670, dict(SLY2N_OPTWATCH="2117,2119,2120"), SQUID_CLEAR),
    "escort-route": ("31:3963", 13550, dict(SLY2_LANGUAGE="dutch", SLY3_TRIGPRINT="1",
                                            SLY2N_TRACKOID="31:1"), ESCORT_ROUTE),
    "escort": ("31:3979", 3100, dict(SLY2_LANGUAGE="dutch", SLY3_TRIGPRINT="1",
                                      SLY2N_TRACKOID="31:1", SLY3_WALKPRINT="1"), ESCORT),
    "squid-redux": ("32:4088", 4030, dict(SLY2N_OPTWATCH="2114,2115,2119"), SQUID_REDUX),
    "squid-tar-high": ("32:4080", 3520, dict(SLY2N_OPTWATCH="2114,2115"), SQUID_TAR_HIGH),
    "squid-redux-high": ("32:4088", 6950, dict(SLY2N_OPTWATCH="2114,2115,2119"), SQUID_REDUX_HIGH),
    "squid-tar": ("32:4080", 3520, dict(SLY2N_OPTWATCH="2114,2115"), SQUID_TAR),
    "jolly": ("31:4062", 4550, dict(SLY2_LANGUAGE="dutch", SLY3_ROWPRINT="1", SLY3_DEATHPRINT="1",
                                   SLY2N_DMGSTATE="1", SLY2N_BRKDEBUG="2"), JOLLY),
    "recon": ("31:3892", 14600, dict(SLY2_LANGUAGE="dutch", SLY3_SCREENHOOKPRINT="1"), RECON),
    "heist-entry": ("32:4146", 480, dict(SLY2N_EXITPRINT="1"), HEIST_ENTRY),
    "island": ("32:4012", 8530, dict(SLY3_SHIPPRINT="2", SLY2N_INTERPRINT="1"), ISLAND),
    "rowboat-hit": ("31:4062", 1750, dict(SLY3_ROWPRINT="1", SLY3_DEATHPRINT="1", SLY2N_DMGSTATE="1", SLY2N_BRKDEBUG="2"), ROWBOAT_HIT),
    "squid": ("32:4092", 10600, dict(SLY3_SHIPPRINT="2", SLY2N_INTERPRINT="1", SLY2N_OPTWATCH="2115"), SQUID),
    "rowboat": ("31:4062", 2670, dict(SLY3_ROWPRINT="1", SLY3_DEATHPRINT="1", SLY2N_DMGSTATE="1"), ROWBOAT),
    "duel": ("31:4186", 9560, dict(SLY3_COMBODBG="1", SLY2N_HITDEBUG="1", SLY3_TRIGPRINT="1"), DUEL),
    "battle": ("32:4121", 8600, dict(SLY3_SHIPPRINT="2", SLY2N_INTERPRINT="1"), BATTLE),
    "sword": ("31:4186", 5210, dict(SLY3_COMBODBG="1", SLY2N_SELDEBUG="1"), SWORD),
    "squid-ending": ("32:4096", 4100, {}, SQUID_ENDING),
    "rings": ("33:4107", 16550, dict(SLY2N_RANDSEED=None, SLY2N_EVENTPRINT="2", SLY2_LANGUAGE="dutch"), RINGS),
    "dive-retry": ("33:4107", 24320, dict(SLY2N_RANDSEED=None, SLY2N_EVENTPRINT="2",
                                           SLY3_DIVEPRINT="1", SLY2_LANGUAGE="dutch"), DIVE_RETRY),
    "water-recovery": ("31:4062", 1650, dict(SLY3_DEATHPRINT="1", SLY2N_DMGSTATE="1"), WATER_RECOVERY),
    "dive-intro": ("32:4102", 4230, {}, DIVE_INTRO),
    "ext-sail": ("31:4005", 6000, dict(SLY2_LANGUAGE="dutch"), EXT_SAIL),
    "shark-bites": ("33:4116", 2460, dict(SLY3_DIVEPRINT="1"), SHARK_BITES),
    "dive": ("33:4116", 7200, dict(SLY3_DIVEPRINT="1", SLY2_LANGUAGE="dutch"), DIVE),
    "deck": ("32:4121", 1500, dict(SLY3_SHIPPRINT="2", SLY2N_INTERPRINT="1"), DECK),
}


def verify(lines, expected, *, usa=False):
    if expected is SHARK_BITES:
        expected = tuple(event.format(shark=54516 if usa else 54519) for event in expected)
    if expected is JOLLY_BOARD:
        lines = verify_boarding(lines)
    if expected is SEA_CHEST:
        lines = verify_sea_chest(lines)
    if expected is SEA_CHART:
        lines = verify_chart(lines)
    if expected is RC_SENTRY:
        lines = verify_sentry(lines)
    if expected is RC_MARKER:
        # A reveal can list live discs yet fail to select one (waypoint -1).
        # Exercise each stick independently after the previous reveal expires.
        lines = ("RC waypoint selected" if re.match(r"^markers: L3 at \S+ waypoint \d+\s*$", line)
                 else "active objective marker" if line.startswith("  marker ") and
                 " kind 1 inworld 1 removed 0 " in line else line for line in lines)
    triggers = escort_triggers(usa)
    if expected is ESCORT or expected is ESCORT_ROUTE:
        lines = verify_escort_positions(lines)
    if expected is ESCORT:
        lines = verify_escort_walk(lines)
    pickups = ("event 5 of 54398 ", "event 5 of 54732 ", "event 5 of 54373 ")
    strict_events = pickups if expected is RINGS or expected is DIVE_RETRY else ()
    if expected is SEA_CHEST:
        strict_events = SEA_CHEST[3:]
    if expected is RC_SENTRY:
        strict_events = ("sentry: targeted shot", "rc3: 38546 hit by ", "sentry: hit confirmed")
    if expected is JOLLY_RAM:
        boat = 64276 if usa else 64279
        strict_events = (f"event 4 of {boat} ", f"event 5 of {boat} ", "task3: state 4053 -> 2 ")
        expected = tuple(event.format(pad=62561 if usa else 62564, boat=boat, shot=62589 if usa else 62592)
                         for event in expected)
    if expected is JOLLY_WHEELS:
        strict_events = ("event 5 of 45199 ", *(f"task3: state {n} -> 2 " for n in range(4044, 4048)))
        if usa:
            expected = tuple(event.replace("62592", "62589") for event in expected)
    if expected is ESCORT_ROUTE:
        strict_events = triggers[:3]
    if expected is ESCORT:
        strict_events = triggers[-1:]
    if usa and (expected is ESCORT or expected is ESCORT_ROUTE):
        names = dict(zip(ESCORT_TRIGGERS, triggers))
        expected = tuple(names.get(event, event) for event in expected)
    if expected is DIVE:
        # The shot can land while the shark turns, lunges or returns.
        # Only the five 40 HP sharks finish at -10. Fish start at 1 HP.
        shark = 54516 if usa else 54519
        ko = re.compile(rf"^dive3: creature {shark} state [0-3] -> 4 \(hp -10,")
        lines = (SHARK_KO if ko.match(line) else line for line in lines)
        strict_events = (SHARK_KO,)
    if expected is SQUID_TAR_HIGH:
        lines = verify_tar_damage(lines, 4082, 31)
    if expected is SQUID_REDUX_HIGH:
        lines = verify_tar_damage(lines, 4090, 50)
    if expected is BATTLE:
        strict_events = ("ship3: 44092/0 broadside ", "ship3: 44092/0 fires side ",
                         "ship3: 44989/3 hit by 24957 (44092/0) ", "ship3: 44989 mode 5 -> 7 ")
    if expected is HEIST_SQUID:
        strict_events = HEIST_SQUID_KO
    replay["verify"](lines, expected, strict_events, usa=usa)


if __name__ == "__main__":
    replay["run"](HERE, SCENARIOS, verify, __doc__, sizes={"rings": "800x450", "dive-retry": "800x450"},
                  usa_scenarios={"dive", "shark-bites", "escort", "escort-route", "recon-meet", "duo-keep", "jolly-board", "jolly-wheels", "jolly-ram", "sea-chart", "rc-marker", "rc-sentry",
                                 "squid-intro", "squid-tar-high", "squid-clear", "squid-redux-high", "squid", "squid-ending"})
