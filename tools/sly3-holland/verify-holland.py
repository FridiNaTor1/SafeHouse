"""Replay Holland scenarios against a local Sly 3 PAL v1.00 installation.

The --rowboat, --windmills, --rc-only and --rc-impact checkpoints also accept the USA retail installation.

By default, run the three Hangar C checkpoints and the RC regression.
Use --rc-defense for the full tank and guard waves.
Use --rc-impact for a guard thrown onto solid ground in the first wave.
Use --rowboat for boarding, all nine gates and the runway handoff to h_dogfight.
Use --ceiling for a climb, warning, stall and recovery with aircraft audio on and off.
Use --airships for all four transmitters through the runway handoff or --first-airship for one.
Use --hotel to start with Bentley in the hotel and play through the fight.
Use --muggshot for Carmelita's fight through the original job ending.
Use --windmills for all four independent Windmill hacks or --windmills 3 for one exit.
Use --wolf-handoff for Bentley's four darts and the switch to Guru from PAL 15:3204.
Use --wolf-only for the ride and its end sequence. --hackathon-save copies
a chooser save to a temporary profile and tests the four-player HUD,
respawn, scoring and a shared power-up. This checks
game state, including the gauge bindings. Inspect the HUD layout separately.
Use --hackathon-final SAVE for a separate assisted two-player test of all
six board transitions. Both of these diagnostics inject power-ups.
Use --hackathon-replay SAVE for the controller-only two-seat clear. Configure
with -DSLY3_HOLLAND_REPLAY=ON and rebuild Sly3-Release for that test only.
It uses the original job, health, waves, scoring, docks and menu exit.

Example from the repository root on Windows
    python tools/sly3-holland/verify-holland.py build/windows-cross/bin/Sly3-Release.exe build/extract-check/data/installations/sly3-pal
"""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "sly3-pal"))
from hack_regions import board_event, fire_targets, object_id

PAL_SHA1 = "f0a74251b4c13f9fa040565db7bef0439ff3cb7e"
USA_SHA1 = "5941b7877e6bf5dfb8acb2d04a3c5059367f385b"

# Hull, runway entry point, then the first trigger and three alarms per task.
# These IDs belong to the extracted world. The task IDs are shared.
ROWBOAT = {
    "PAL": (93595, 93856, (
        (3281, 94599, (94196, 94199, 94201)),
        (3285, 94602, (94215, 94217, 94219)),
        (3287, 94606, (94227, 94229, 94231)),
    )),
    "USA": (93589, 93850, (
        (3281, 94593, (94190, 94193, 94195)),
        (3285, 94596, (94209, 94211, 94213)),
        (3287, 94600, (94221, 94223, 94225)),
    )),
}


def practice():
    # The tutorial samples the left and right banks and the four trap buttons.
    inputs = []
    for frame in range(1, 4034 - 30, 32):
        inputs.append(f"LX={255 if frame % 64 == 33 else 0}@{frame}+30")
        for button in ("TRIANGLE", "CIRCLE", "CROSS", "SQUARE"):
            inputs.append(f"{button}@{frame + 10}+6")
    return "after-warp 0\n" + ("input 4034 " + ",".join(inputs) + "\n") * 2


def check_ceiling(lines, muted):
    # Guard against retriggering the animation each frame or leaving it on after recovery.
    events = []
    sounds = 0
    complete = False
    for line in lines:
        if line.startswith("route: completed at frame "):
            complete = True
        if "reset in place" in line or "route: failed" in line:
            raise ValueError(line.strip())
        if not line.startswith("plane3: 95697 "):
            continue
        if "ceiling warning sound" in line:
            sounds += 1
        elif match := re.search(r"ceiling warning (on|off) gauge 95694 t ([0-9.]+)", line):
            events.append((match[1], float(match[2])))
        elif match := re.search(r"state (1 -> 3|3 -> 1) \(t ([0-9.]+)", line):
            events.append((match[1], float(match[2])))
    if not complete or [name for name, _ in events] != ["on", "1 -> 3", "3 -> 1", "off"]:
        raise ValueError(f"Unexpected ceiling warning sequence {events}")
    if events[-1][1] - events[0][1] < 1.0 or sounds != (0 if muted else 2):
        raise ValueError(f"Unexpected warning duration or sound count {events}, {sounds} sounds")


def check_trace(lines, objectives):
    # A task loaded from a checkpoint can already be complete (old state -1).
    # Only count live transitions and reject a reset between objectives.
    remaining = iter(objectives)
    expected = next(remaining)
    started = set()
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if line.startswith("jobend3: job 3101 state 9 "):
            raise ValueError(f"Hangar destroyed before the end of the replay. {line.strip()}")
        if isinstance(expected, str) and line.startswith("scpt3: ") and expected in line:
            expected = next(remaining, None)
            continue
        match = re.match(r"task3: state (\d+) -> (\d+) \(state (-?\d+)\)", line)
        if match:
            task, new, old = map(int, match.groups())
            if task in objectives and (new, old) == (1, 0):
                if task in started:
                    raise ValueError(f"Retry of task {task}")
                started.add(task)
            if task != expected or task not in started:
                continue
            if (new, old) == (1, 0) and task == objectives[-1]:
                expected = None
            elif (new, old) == (2, 1) and task != objectives[-1]:
                expected = next(remaining, None)
        elif (isinstance(expected, tuple) and line.startswith(f"flow: world {expected[0]} loaded ")
              and f"point {expected[1]}," in line):
            expected = next(remaining, None)
    if expected is not None:
        raise ValueError(f"Missing transition for {expected}")


def sweep(start, offset, steps=32):
    # Rotate the right stick. Player one uses route-relative frames.
    ring = [(None, 0), (218, 37), (255, None), (218, 218),
            (None, 255), (37, 218), (0, None), (37, 37)]
    presses = []
    for i in range(steps):
        for axis, value in zip(("RX", "RY"), ring[(i + offset) % 8]):
            if value is not None:
                presses.append(f"{axis}={value}@{start + 37 * i}+36")
    return ",".join(presses)


def replay_inputs():
    """Two scripted controllers. Only sticks and ordinary menu buttons."""
    route = []
    for block in range(8):
        controls = sweep(1, 0, 128)
        if block >= 2:
            start = 2600 if block == 2 else 48
            controls += "".join(f",CROSS@{f}+5" for f in range(start, 4680, 75))
        route.append(f"input 4740 {controls}")
    route.append("wait 1150")
    confirm = ",".join(f"CROSS@{f}+5" for f in range(25, 4800, 75))
    route.extend([f"input 4800 {confirm}"] * 4)
    finish = ",".join(f"CROSS@{f}+5" for f in range(25, 3401, 75))
    route.extend([f"input 4800 {finish},TRIANGLE@3630+6,TRIANGLE@4380+6", "wait 1500"])

    # Player two uses absolute frames, player one is relative to each block.
    pad = [sweep(5755 + 4740 * block, 2, 128) for block in range(5)]
    pad.append(sweep(29455, 2, 2))
    pad.extend(f"CROSS@{f}+5" for f in range(17350, 75000, 75))

    # Dock each ship whenever its exit opens. Separate the seats for the
    # gunship waves, then circle the perimeter with staggered patrols.
    pilot = ["1:dock", "2:dock", "1:-620 450@18550", "2:-620 -450@18550",
             "1:530 450@19950", "2:530 -450@19950", "1:30 -35@20000", "2:-175 -200@20000"]
    patrols = (("-540 320", "270 260", "-120 545"), ("639 -683", "639 -258", "214 -683"))
    for i, frame in enumerate(range(43620, 70400, 84)):
        for seat, patrol in enumerate(patrols, 1):
            pilot.append(f"{seat}:{patrol[i % 3]}@{frame}")
    return "\n".join(route) + "\n", ",".join(pad), ";".join(pilot)


def rowboat_events(first_step, region="PAL"):
    # A checkpoint can mark old tasks complete while it restores them. Require
    # the live boarding sequence and a stroke through each set of three gates.
    boat, runway, gates = ROWBOAT[region]
    expected = [
        "task3: state 3281 -> 1 (state 0)",
        "exec 3282 [28] 33 job33", f"row3: {boat} state 1 -> 2 ",
        f"route: step {first_step}'s player {boat} current ",
        f"row3: rower 26 in world 1 parent {boat} ",
        "exec 3282 [49] ", "exec 3282 [50] ", "exec 3282 [61] ",
    ]
    for step, (task, first, alarms) in enumerate(gates, start=first_step + 1):
        expected.append(f"row3: {boat} stroke ")
        for index, alarm in enumerate(alarms):
            expected.append(f"trigger3: {first + index} enter: SCPT {task + 1} alarm {alarm}")
        expected.append(f"task3: state {task} -> 2 (state 1)")
        expected.append(f"route: step {step}'s row ended: task {task} state 2 ")
    expected.extend((
        f"route: step {first_step + 4}'s task 3289 state 1 ", "route: completed at frame ",
        "exec 3290 [65] ", "task3: state 3289 -> 2 (state 1)",
        "task3: state 3292 -> 1 (state 0)", "task3: state 3292 -> 2 (state 1)",
        "task3: state 3295 -> 1 (state 0)", f"flow: transition to world 21 requested (point {runway},",
        "flow: world 21 h_dogfight loaded ", "exec 3297 [7] ",
    ))
    return expected


def check_heist(lines, expected, region="PAL"):
    boat = ROWBOAT[region][0]
    pending = iter(expected)
    goal = next(pending)
    entered = False
    active = False
    for line in lines:
        if line.startswith("flow: world 15 "):
            if entered:
                raise ValueError("Holland reloaded before the runway exit")
            entered = True
        if line.startswith("task3: state 3265 -> 1 "):
            if active:
                raise ValueError("Airship replay restarted")
            active = True
        if line.startswith("jobend3: job 3259 "):
            raise ValueError(line.strip())
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if line.startswith(f"row3: {boat} state 2 -> 3 ") or "reset in place" in line:
            raise ValueError(line.strip())
        if goal is None:
            continue
        if goal.startswith("exec "):
            if not (line.startswith("scpt3: ") and goal in line):
                continue
        elif not line.startswith(goal):
            continue
        if goal == f"row3: {boat} stroke " and "(row 1 " not in line:
            continue
        goal = next(pending, None)
    if not entered:
        raise ValueError("Holland was never loaded")
    if goal is not None:
        raise ValueError(f"Missing heist event {goal.strip()}")


# checkpoint -> route, frame budget, unique docks, unique locks
WINDMILLS = {
    "15:3173": ("windmill-one.route", 4070, 2, 3),
    "15:3181": ("windmill-two.route", 8250, 1, 4),
    "15:3189": ("windmill-three.route", 4650, 1, 2),
    "15:3196": ("windmill-four.route", 6150, 1, 2),
}


def check_windmill(lines, checkpoint, *, usa=False):
    dock, lock = object_id(74225, usa), object_id(74254, usa)
    start = int(checkpoint.split(":")[1])
    hack = start + (3 if start in (3173, 3181) else 2)
    leave, handoff = hack + 2, hack + 4
    _, _, need_docks, need_locks = WINDMILLS[checkpoint]
    enter_event = f"task3: state {hack} -> 1 (state 0)"
    clear_event = f"task3: state {hack} -> 2 (state 1)"
    # The first board has an extra dock at the entrance and two swarm alarms.
    opening = ["scpt3: alarm 93899 set"] if start in (3173, 3181) else []
    if start == 3173:
        opening = ["task3: broadcast 0x4A object 74225 ", *opening,
                   "scpt3: alarm 93902 set", "scpt3: alarm 93904 set"]
    # The last dock ends the job instead of activating another traversal.
    final = start == 3196
    ending = (["jobend3: job 3164 state 1 ", "jobend3: job 3164 state 2 ",
               "jobend3: job 3164 state 0 "] if final else [f"task3: state {handoff} -> 1 (state 0)"])
    expected = iter((
        "flow: world 15 h_ext loaded ", f"task3: state {start} -> 2 (state 1)",
        enter_event, "exec 3168 [2] ", *(board_event(e, usa) for e in opening), clear_event,
        f"task3: state {leave} -> 1 (state 0)", f"exec {leave + 1} [1] ",
        f"task3: state {leave} -> 2 (state 1)", *ending,
        "route: completed at frame ",
    ))
    goal = next(expected)
    docks, locks = set(), set()
    started = False
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if line.startswith("jobend3: job 3164 ") and not (final and goal in ending and line.startswith(goal)):
            raise ValueError(f"Unexpected Windmill job transition {line.strip()}")
        if "reset in place" in line:
            raise ValueError(line.strip())
        if started and line.startswith((f"task3: state {hack} -> 1 ", "flow: world ", "flow: transition to world ")):
            raise ValueError("Windmill replay restarted or left the world")
        # Count unique objects. Repeated broadcasts for one lock cannot stand in for another.
        if started and (m := re.match(rf"task3: broadcast 0x1D object ({dock}|{lock}) (\S+) \(job 3164\)", line)):
            (docks if int(m[1]) == dock else locks).add(m[2])
        if goal is None:
            continue
        match = (line.startswith("scpt3: ") and goal in line) if goal.startswith("exec ") else line.startswith(goal)
        if not match:
            continue
        if goal == enter_event:
            started = True
        if goal == clear_event and (len(docks), len(locks)) != (need_docks, need_locks):
            raise ValueError(f"Windmill had {len(docks)}/{need_docks} docks and {len(locks)}/{need_locks} locks")
        goal = next(expected, None)
    if goal is not None:
        raise ValueError(f"Missing Windmill transition {goal.strip()}")


def check_airships(lines, count, first_step=None):
    # All four objectives activate together. A marker or landing alone
    # cannot count as a transmitter. Check each USE and its two live tasks.
    targets = ((3265, 94591), (3268, 94593), (3274, 94597), (3271, 94595))
    if not 1 <= count <= len(targets):
        raise ValueError(f"Unknown airship count {count}")
    start = "task3: state 3265 -> 1 (state 0)"
    sequence = ["flow: world 15 h_ext loaded ", "task3: state 3261 -> 2 (state 1)", start]
    for task, device in targets[:count]:
        sequence.extend(("pad3 30844: launch of 24 ", f"task3: broadcast 0x4E object {device} ",
                         f"task3: broadcast 0x1D object {device} ", f"task3: state {task} -> 2 (state 1)",
                         f"task3: state {task + 2} -> 1 (state 0)", f"task3: state {task + 2} -> 2 (state 1)"))
    if first_step is None:
        sequence.append("route: completed at frame ")
    else:
        sequence.extend(("task3: state 3277 -> 1 (state 0)", "task3: state 3277 -> 2 (state 1)"))
        sequence.extend(rowboat_events(first_step))
    check_heist(lines, sequence)


HOTEL_EVENTS = (
    "flow: world 16 h_hotel loaded ",
    "task3: state 3228 -> 1 (state 0)", "task3: state 3228 -> 2 (state 1)",
    "task3: state 3231 -> 1 (state 0)", "task3: broadcast 0x1D object 94580 ",
    "task3: state 3231 -> 2 (state 1)", "task3: state 3233 -> 1 (state 0)",
    "flow: transition to world 15 requested (point 93991,",
    "flow: world 15 h_ext loaded ", "task3: state 3233 -> 2 (state 1)",
    "task3: state 3235 -> 1 (state 0)", "task3: broadcast 0x12 object 28 ",
    "task3: state 3235 -> 2 (state 1)", "task3: state 3238 -> 1 (state 0)",
    "task3: broadcast 0x1D object 94581 ", "task3: state 3238 -> 2 (state 1)",
    "task3: state 1808 -> 1 (state 0)",
)


def check_muggshot(lines, hotel=False):
    # A contact alone is not a hit. Require each native HP change, the KO
    # and the job's normal return to idle in the same attempt.
    approach = HOTEL_EVENTS if hotel else ("flow: world 15 h_ext loaded ",)
    start = "task3: state 3247 -> 1 (state 0)"
    events = iter((*approach, "task3: state 1808 -> 2 (state 1)", start,
                   *(f"hit3: guard 93689 hp {hp}/1250 " for hp in range(1225, 0, -25)),
                   "hit3: guard 93689 hp 0/1250 flags 0x14 -> knocked out",
                   "task3: state 3247 -> 2 (state 1)", "task3: state 3248 -> 1 (state 0)",
                   "task3: state 3248 -> 2 (state 1)", "jobend3: job 3225 state 1 ",
                   "jobend3: job 3225 state 2 ", "jobend3: job 3225 state 0 ",
                   "route: completed at frame "))
    goal = next(events)
    entered = False
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if "reset in place" in line:
            raise ValueError("Muggshot replay restarted")
        if goal and line.startswith(goal):
            entered = True
            goal = next(events, None)
        elif (line.startswith(("jobend3: job 3225 ", "hit3: guard 93689 hp ", "task3: state 3247 -> 1 "))
              or (entered and line.startswith(("flow: world ", "flow: transition to world ")))
              or (hotel and re.match(r"task3: state (3228|3231|3233|3235|3238|1808) -> 1 \(state 0\)", line))):
            raise ValueError(f"Unexpected Muggshot event {line.strip()}")
    if goal is not None:
        raise ValueError(f"Missing Muggshot event {goal.strip()}")


def check_rc_impact(lines, region):
    hook, guard = (88859, 96494) if region == "USA" else (88865, 96500)
    hooked = pending = landed = False
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if line.startswith(f"projectile {hook} hits {guard} (cid 0x3A):"):
            hooked = True
        # A separate hit (in particular, drowning) cannot satisfy this check.
        if line.startswith("hit: t "):
            pending = hooked and f" guard {guard} from {guard} filter 0x20000 amount -10 " in line
        elif pending and line.startswith("hit3: guard "):
            if line.startswith(f"hit3: guard {guard} hp 0/") and "-> knocked out" in line:
                landed = True
            pending = False
    if not landed:
        raise ValueError(f"No RC body impact depleted guard {guard}'s health (hook contact: {hooked})")


def check_defense(lines):
    # The last group shares its alarm. Require each turret to complete its
    # native response, then the all-clear, both live task completions and exit.
    tank = ("exec 113930 [1] ", "exec 113930 [7] ")
    events = iter(("task3: state 3131 -> 1 (state 0)",
                   "exec 3132 [21] ", "exec 3132 [28] ",
                   *tank, "alarm 93804 set", "exec 3132 [66] ",
                   *tank, "alarm 93804 set", "exec 3132 [85] ",
                   *tank, "alarm 93804 set", "exec 3132 [89] ",
                   *tank, *tank, *tank, "alarm 93804 set", "exec 3132 [113] ",
                   "alarm 93801 set", "exec 3132 [116] ", "task3: state 3131 -> 2 (state 1)",
                   "task3: state 3135 -> 1 (state 0)", "task3: state 3135 -> 2 (state 1)",
                   "jobend3: job 3101 state 1 ", "jobend3: job 3101 state 2 ",
                   "jobend3: job 3101 state 0 "))
    expected = next(events)
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if re.match(r"jobend3: job 3101 state [4-9] ", line) or "reset in place" in line:
            raise ValueError(line.strip())
        if expected and (line.startswith(expected) or (line.startswith("scpt3: ") and expected in line)):
            expected = next(events, None)
    if expected:
        raise ValueError(f"Missing RC defense event {expected.strip()}")


def check_wolf_handoff(lines):
    # A shield hit can log several contacts. Each dart must advance its own task.
    events = [r"flow: world 15 h_ext loaded ", r"po current: 25\b", r"task3: state 3204 -> 2 "]
    for task in range(3208, 3212):
        events.extend((f"task3: state {task} -> 1 ", "bentley: dart 684 ",
                       r"hit: .* guard 94494 from 684 filter 0x80000 ", f"task3: state {task} -> 2 "))
    events.extend((r"task3: state 3212 -> 1 ", r"scpt3: .*exec 3216 \[4\] 6E ",
                   r"binoc 25: .*state 1 -> 2 ", r"route: .*script 3216 command 4 ran ",
                   r"binoc 25: .*state 2 -> -1 ", r"scpt3: .*exec 3216 \[17\] 13 ",
                   r"po current: 29\b", r"po enable: 25 0 \(was 1\)", r"po enable: 29 1 \(was 0\)",
                   r"scpt3: .*exec 3216 \[18\] 39 ", r"scpt3: .*exec 3216 \[43\] 38 ",
                   r"route: .*script 3216 command 43 ran ", r"route: .*player 29 current "))
    pending = iter(events)
    goal = next(pending)
    first = last = None
    complete = loaded = False
    for line in lines:
        if (line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line)
                or (loaded and line.startswith(("flow: world ", "flow: transition to world ")))
                or re.match(r"jobend3: job 3202 state [4-9] |F9 complete job:|scpt3: .*exec 3216 \[(34|36|41)\]", line)):
            raise ValueError(line.strip())
        loaded = loaded or line.startswith("flow: world ")
        if goal:
            if re.match(goal, line):
                goal = next(pending, None)
            continue
        # Ignore the scripted walk. Only the player's final move should count.
        if line.startswith(("po current:", "po enable: 25 1 ", "po enable: 29 0 ")):
            raise ValueError(line.strip())
        if pos := re.match(r"pos t \S+ 29 cid 0x37 at (-?\d+) (-?\d+) (-?\d+) .*inworld 1\b", line):
            last = tuple(map(int, pos.groups()))
            first = first or last
        if line.startswith("route: completed at frame "):
            if (not first or first[0] - last[0] < 100 or not 100 <= last[2] <= 1100
                    or (last[0] - 1110)**2 + (last[1] - 5445)**2 > 120**2):
                raise ValueError(f"Missing Guru movement to the west: {first} -> {last}")
            complete = True
    if not complete:
        raise ValueError(f"Missing wolf handoff event: {goal or 'route completion'}")


def check_wolf(lines):
    # The original ride script increments its private counter on 0x10. It only
    # updates 3219 for counts 1..14. Number 15 completes 3218 directly.
    ride = "task3: state 3218 -> 1 (state 0)"
    done = "task3: state 3218 -> 2 (state 1)"
    goals = iter((
        "flow: world 15 h_ext loaded ", "exec 3216 [43] ",
        "ride3: link 24818 rider 29", "task3: broadcast 0x1A object 94494 ",
        "task3: state 3212 -> 2 (state 1)", ride, done,
        "task3: state 3221 -> 1 (state 0)", "exec 3222 [1] ",
        "ride3: link 24818 rider -1", "exec 3222 [27] ",
        "task3: state 3221 -> 2 (state 1)", "task3: state 3158 -> 1 (state 0)",
        "task3: broadcast 0x24 object 3202 ", "jobend3: job 3202 state 1 ",
        "task3: state 3161 -> 1 (state 0)", "jobend3: job 3202 state 2 ",
        "jobend3: job 3202 state 0 ", "route: completed at frame ",
    ))
    expected = next(goals)
    started = False
    knockouts = updates = 0
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if re.match(r"jobend3: job 3202 state [4-9] ", line) or "reset in place" in line:
            raise ValueError(line.strip())
        if started and line.startswith((ride, "task3: state 3218 -> -", "flow: world ", "flow: transition to world ")):
            raise ValueError("Wolf replay restarted or left the world")
        if expected == done:
            if line.startswith("ride3: link 24818 rider -1"):
                raise ValueError("Rider lost the wolf before finishing")
            if re.match(r"task3: broadcast 0x10 object (96500|101536|113486) \S+ \(job 3202\)", line):
                if knockouts != updates:
                    raise ValueError("Missing HUD update between knockouts")
                knockouts += 1
            if line.startswith("optwatch: bif 111 option 1152 of 3219:"):
                updates += 1
                if updates != knockouts or updates >= 15:
                    raise ValueError("Unexpected wolf counter update")
        if expected is None:
            continue
        match = (line.startswith("scpt3: ") and expected in line) if expected.startswith("exec ") else line.startswith(expected)
        if not match:
            continue
        if expected == ride:
            started = True
        if expected == done and (knockouts, updates) != (15, 14):
            raise ValueError(f"Wolf had {knockouts}/15 knockouts and {updates}/14 HUD updates")
        expected = next(goals, None)
    if expected is not None:
        raise ValueError(f"Missing Wolf transition {expected.strip()} after {knockouts}/15 knockouts")
    return knockouts


def check_hackathon(lines):
    gauges, shared, lost = set(), set(), {}
    locks = {}
    deaths = 0
    restored = False
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if "has no power-up method" in line:
            raise ValueError("The power-up callback was not bound")
        if match := re.match(r"hackgame3: player (\d)'s gauge (\d+)", line):
            gauges.add(tuple(map(int, match.groups())))
        if match := re.match(r"hackgame3: power-up 3 shared to player (\d)", line):
            shared.add(int(match[1]))
        if match := re.match(r"hackgame3: player (\d) pad locks (\d+)", line):
            player, depth = map(int, match.groups())
            if abs(depth - locks.get(player, 0)) != 1:
                raise ValueError(f"Unbalanced controller lock for player {player}")
            locks[player] = depth
        if line.startswith("hackgame3: stat 1 +1 of a player 3 / 4 counted"):
            deaths += 1
        if not line.startswith("hackgame3 t "):
            continue
        ships = re.findall(r"ship (\d) hp (\d+) st (-?\d+) gun \d+ shots (\d+) laser (\d+)", line)
        for player, hp, state, shots, _ in ships:
            if hp == "0" and state in ("6", "-1"):
                lost[int(player)] = int(shots)
        # HP can be full even if another respawn stole the dock's release.
        # Each extra ship must fire again after its own death.
        if (lost.keys() == {3, 4} and "core 18/20 " in line and
                {int(ship[0]) for ship in ships} == {1, 2, 3, 4} and
                all(hp == "20" and state == "1" and int(shots) > lost.get(int(player), 0) and laser == "1"
                    for player, hp, state, shots, laser in ships)):
            restored = True
    # Player two defaults to Sly or Penelope depending on the save.
    if not ({(1, 92994), (3, 7465), (4, 6094)} <= gauges and gauges & {(2, 92990), (2, 92992)}):
        raise ValueError(f"Missing PAL gauge bindings. Observed {sorted(gauges)}")
    if locks != {1: 0, 2: 0, 3: 0, 4: 0}:
        raise ValueError(f"Expected all four controllers to lock and release. Observed {locks}")
    if deaths != 2 or shared != {1, 2, 4} or not restored:
        raise ValueError(f"Expected two counted deaths, four active ships and a shared laser. "
                         f"Deaths {deaths}, recipients {sorted(shared)}, restored {restored}")


def check_final(lines, report=False, replay=False):
    # A game over also displays a tally. The boss event and the final two
    # dock exits must precede the last result before it can count.
    expected = []
    for board in range(1, 6):
        expected.extend([f"hackgame3: round {board} over: every player docked (2 ships,",
                         "tally3: 3335 state 9 -> 0", f"hackgame3: round {board + 1} starts"])
    expected.extend(["boss 92862<92861 (in world 1 hp 300)", "scpt3: alarm 94450 set"])
    # The assisted run specifically exercises SyncBossKill, which reissues
    # 94448. A regular kill can already have signalled 94448 before 94450.
    if replay:
        expected.extend(["exec 3338 [77]", "kills 1/1 spawned 1 boss nil"])
    else:
        expected.extend(["scpt3: alarm 94448 set", "exec 3338 [77]"])
    expected.extend(["hackgame3: round 6 over: every player docked (2 ships,",
                     "tally3: 3335 state 9 -> 0", "jobend3: job 3334 state 3 ",
                     "jobend3: job 3334 state 8 ", "flow: world 0 dvd_menu loaded"])
    index = 0
    for line in lines:
        if line.startswith("route:") and re.search(r"fail|timeout|unknown|invalid", line):
            raise ValueError(line.strip())
        if "has no power-up method" in line or "scpt3: alarm 94419 set" in line:
            raise ValueError(line.strip())
        if index < len(expected) and expected[index] in line:
            if report:
                print(line.strip(), flush=True)
            index += 1
    if index < len(expected):
        raise ValueError(f"Missing Hackathon event {expected[index]}")


def run(exe, data, checkpoint, frames, route, objectives=(), save=None, final=False, replay=False, defense=False,
        airships=0, muted=False, region="PAL", rc_impact=False):
    with tempfile.TemporaryDirectory(prefix="sly3-holland-") as directory:
        root = Path(directory)
        profile = root / "profile"
        profile.mkdir()
        tape = root / "input.route"
        tape.write_text(route, encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, SDL_AUDIODRIVER="dummy", SLY2N_RANDSEED="100",
                   SLY2N_ROUTE=f"{tape}@0", SLY2N_FASTDIALOG="1", SLY3_TASKPRINT="1",
                   SLY2N_TRANSLOG="1", SLY2N_AUTOSAVEDIR=str(root / "writes"),
                   SAFEHOUSE_CRASH_DIR=str(root / "crash"))
        if checkpoint == "21:1807":
            env["SLY3_PLANEPRINT"] = "1"
            if muted:
                env["SLY3_PLANENOSND"] = "1"
        handoff = checkpoint == "15:3204"
        if handoff:
            env.update(SLY2_LANGUAGE="dutch", SLY3_SCPTPRINT="1", SLY3_JOBENDPRINT="1",
                       SLY2N_HITDEBUG="1", SLY2N_GANGDEBUG="1", SLY2N_BINOCPRINT="1",
                       SLY2N_POPRINT="1", SLY2N_POSPRINT="29:12", SLY2N_POSPRINTALL="1")
        if checkpoint == "15:3212":
            env.update(SLY3_SCPTPRINT="1", SLY3_JOBENDPRINT="1", SLY3_BCASTPRINT="1",
                       SLY3_RIDEPRINT="1", SLY2N_OPTWATCH="1152")
        if checkpoint == "15:3261":
            env.update(SLY2N_PADDEBUG="1", SLY3_JOBENDPRINT="1", SLY3_BCASTPRINT="1",
                       SLY3_SCPTPRINT="1", SLY3_ROWPRINT="1", SLY3_TRIGPRINT="1")
        if checkpoint in ("15:1808", "16:3228"):
            env.update(SLY2N_HITDEBUG="1", SLY3_JOBENDPRINT="1")
            if checkpoint == "16:3228":
                env["SLY3_BCASTPRINT"] = "1"
            else:
                env["SLY2N_RANDSEED"] = "1"
        if checkpoint == "15:3281":
            env.update(SLY3_SCPTPRINT="1", SLY3_ROWPRINT="1", SLY3_TRIGPRINT="1")
        if checkpoint in WINDMILLS:
            env["SLY2_LANGUAGE"] = "english" if region == "USA" else "dutch"
            env.update(SLY3_SCPTPRINT="1", SLY3_ALARMPRINT="1", SLY3_JOBENDPRINT="1", SLY3_BCASTPRINT="1")
        if checkpoint == "15:3129":
            env.update(SLY3_SCPTPRINT="1", SLY3_ALARMPRINT="1", SLY3_JOBENDPRINT="1")
            if rc_impact:
                env["SLY2N_HITDEBUG"] = "1"
        command = [str(exe), "--data-dir", str(data), "--user-dir", str(profile),
                   "--frames", str(frames), "--headless", "--fixed-dt",
                   "--no-mod-packages"]
        if handoff:
            command.extend(("--renderer", "opengl", "--size", "640x360"))
        if save is None:
            command.extend(("--world", checkpoint))
        else:
            (profile / "Saves").mkdir()
            shutil.copyfile(save, profile / "Saves" / "save1")
            if replay:
                movement, pad, pilot = replay_inputs()
                tape.write_text(route + movement, encoding="ascii")
                env.update(SLY3_SPLITSEATS="s,s", SLY3_HACKGAMEPRINT="2",
                           SLY3_SPLITPRESS2=pad, SLY3_HACKGAMEPILOT=pilot, SLY3_HACKATHON_REPLAY="1",
                           SLY3_SCPTPRINT="1", SLY3_TALLYPRINT="1", SLY3_ALARMPRINT="1", SLY3_JOBENDPRINT="1")
            elif final:
                # The stock diagnostic power-up clears waves. Suspend it
                # during the board change so the final boss can register.
                powers = ";".join(f"1:2@{frame}" for frame in range(185, 42700, 52)
                                  if frame < 34750 or frame > 35600)
                env.update(SLY3_SPLITSEATS="s,s", SLY3_HACKGAMEPRINT="2",
                           SLY3_SPLITPRESS2="RX=255@5900+120", SLY3_HACKGAMEPOWER=powers,
                           SLY3_HACKGAMEPILOT="1:dock;2:dock;1:-610 -480@40775;2:-610 480@40775",
                           SLY3_SCPTPRINT="1", SLY3_TALLYPRINT="1", SLY3_ALARMPRINT="1", SLY3_JOBENDPRINT="1")
            else:
                # Deliberately trigger overlapping deaths, then grant the shared
                # laser to the third ship after both extra ships have respawned.
                env.update(SLY3_SPLITSEATS="s,s,s,s", SLY3_HACKPLAYERS="4", SLY3_HACKGAMEPRINT="2",
                           SLY3_HACKGAMEKILL="3@900;4@910", SLY3_HACKGAMEPOWER="3:3@1320",
                           SLY3_SPLITPRESS2=sweep(5755, 2), SLY3_SPLITPRESS3=sweep(5755, 2),
                           SLY3_SPLITPRESS4=sweep(5755, 2))
        print(f"Running {region} {checkpoint}", flush=True)
        with subprocess.Popen(command, cwd=root, env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT if handoff else None,  # Position samples use stderr.
                              text=True, errors="replace") as game:
            try:
                if checkpoint == "21:1807":
                    check_ceiling(game.stdout, muted)
                elif rc_impact:
                    check_rc_impact(game.stdout, region)
                elif defense:
                    check_defense(game.stdout)
                    print("All six tanks and the remaining guards cleared, job 3101 complete", flush=True)
                elif checkpoint == "15:3261":
                    # after-warp is the tape header, not a numbered input step.
                    commands = [s.split()[0] for s in route.splitlines() if s.strip() and not s.lstrip().startswith("#")]
                    first_step = commands.index("waitpo") if "waitpo" in commands else None
                    if airships == 4 and first_step is None:
                        raise ValueError("Missing boarding input")
                    check_airships(game.stdout, airships, first_step)
                    print(f"Airship transmitters placed ({airships}/4)", flush=True)
                elif checkpoint in ("15:1808", "16:3228"):
                    check_muggshot(game.stdout, hotel=checkpoint == "16:3228")
                    print("Muggshot defeated and job 3225 complete", flush=True)
                elif checkpoint == "15:3281":
                    check_heist(game.stdout, rowboat_events(1, region), region)
                    print("Murray boarded, crossed nine gates and reached the dogfight briefing", flush=True)
                elif checkpoint in WINDMILLS:
                    check_windmill(game.stdout, checkpoint, usa=region == "USA")
                    print(f"{WINDMILLS[checkpoint][0]} cleared with the original exit", flush=True)
                elif handoff:
                    check_wolf_handoff(game.stdout)
                    print("Wolf hit by all four darts, scope closed and Guru movement confirmed", flush=True)
                elif checkpoint == "15:3212":
                    print(f"Wolf {check_wolf(game.stdout)}/15, job complete and task 3161 live", flush=True)
                elif save is None:
                    check_trace(game.stdout, objectives)
                elif final or replay:
                    check_final(game.stdout, report=True, replay=replay)
                else:
                    check_hackathon(game.stdout)
            except Exception:
                game.kill()
                raise
            if game.wait():
                raise RuntimeError(f"Game exited with code {game.returncode}")
        print(f"Passed {region} {checkpoint}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--hackathon-save", type=Path, help="Test Hackathon only with a local PAL episode chooser save.")
    modes.add_argument("--hackathon-final", type=Path, metavar="SAVE",
                       help="Test the PAL boss and final tally with diagnostic power-ups.")
    modes.add_argument("--hackathon-replay", type=Path, metavar="SAVE",
                       help="Replay all six PAL boards with controller inputs (SLY3_HOLLAND_REPLAY build).")
    modes.add_argument("--wolf-handoff", action="store_true", help="Check Bentley's four darts and Guru control on PAL.")
    modes.add_argument("--wolf-only", action="store_true", help="Ride the wolf through all 15 pilots and the mission exit.")
    modes.add_argument("--rc-defense", action="store_true", help="Finish the full RC defense from 15:3129.")
    modes.add_argument("--ceiling", action="store_true", help="Check the aircraft warning with audio on and off.")
    modes.add_argument("--rowboat", action="store_true", help="Row from 15:3281 through the runway transition.")
    modes.add_argument("--airships", action="store_true", help="Place all four transmitters and row to the runway in one run.")
    modes.add_argument("--first-airship", action="store_true", help="Place the first transmitter from PAL 15:3261.")
    modes.add_argument("--hotel", action="store_true", help="Play PAL 16:3228 through Muggshot's defeat and job exit.")
    modes.add_argument("--muggshot", action="store_true", help="Fight Muggshot as Carmelita from PAL 15:1808.")
    modes.add_argument("--windmills", nargs="?", const="all", choices=("all", "1", "2", "3", "4"),
                       help="Replay all four Windmill hacks or test a single board and its exit.")
    modes.add_argument("--rc-only", action="store_true", help="Only check the RC chopper hook regression.")
    modes.add_argument("--rc-impact", action="store_true", help="Check a thrown guard's body impact from 15:3129.")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    data = args.data.resolve(strict=True)
    region = "PAL"
    boot, digest = data / "SCES_534.09", PAL_SHA1
    if (args.rowboat or args.rc_only or args.rc_impact or args.windmills) and not boot.exists():
        region = "USA"
        boot, digest = data / "SCUS_974.64", USA_SHA1
    if not boot.is_file() or hashlib.sha1(boot.read_bytes()).hexdigest() != digest:
        parser.error(f"Expected a supported Sly 3 {region} installation for this scenario.")
    print("Sly3-Release SHA256", hashlib.sha256(exe.read_bytes()).hexdigest())
    if args.ceiling:
        for muted in (False, True):
            run(exe, data, "21:1807", 620, "after-warp 0\ninput 610 LY=255@60+220,LY=0@410+190\n", muted=muted)
        return
    if args.rowboat or args.airships or args.first_airship:
        rowing = (f"waitpo {ROWBOAT[region][0]} 3900\nrow 3281 2700\nrow 3285 2200\n"
                  "row 3287 2600\nwaittask 3289 1 800\nwait 120\n")
        if args.rowboat:
            run(exe, data, "15:3281", 8000, "after-warp 0\n" + rowing, region=region)
            return
        decks = ["first"] if args.first_airship else ["first", "second", "third", "fourth"]
        route = "".join((HERE / f"{deck}-airship.route").read_text(encoding="ascii") for deck in decks)
        if args.airships:
            route += rowing
        run(exe, data, "15:3261", 19000 if args.airships else 4800, route, airships=len(decks))
        return
    if args.hotel or args.muggshot:
        # Aiming lets Carmelita strafe. Keep steering as she exits that view
        # so she faces Muggshot before firing. Both approaches need to get
        # inside his grenade arc before holding position for the volley.
        cycle = 37
        shots = ",".join(f"R1@{6 + cycle * i}+9" for i in range(2040 // cycle))
        last = ",".join(f"R1@{2 + cycle * i}+9" for i in range(470 // cycle))
        approach = (HERE / "hotel.route").read_text(encoding="ascii") if args.hotel else "after-warp 0\n"
        route = (approach + "waittask 3247 1 4370\nwait 45\n"
                 "chase 0x40 93689 950 240 -1300 2700 walk follow jump=55\n"
                 "chase 0x40 93689 -1 24 -1300 2700 walk follow strength=0.55 press=TRIANGLE@1+5\n"
                 f"input 2050 {shots}\ninput 480 {last}\nwait 1100\n")
        run(exe, data, "16:3228" if args.hotel else "15:1808", 18600 if args.hotel else 8100, route)
        return
    if args.windmills:
        for board, (checkpoint, (tape, frames, _, _)) in enumerate(WINDMILLS.items(), 1):
            if args.windmills not in ("all", str(board)):
                continue
            route = fire_targets((HERE / tape).read_text(encoding="ascii"), region == "USA")
            run(exe, data, checkpoint, frames, route, region=region)
        return
    if args.rc_defense:
        run(exe, data, "15:3129", 23000, (HERE / "rc-defense.route").read_text(), defense=True)
        return
    if args.wolf_handoff:
        run(exe, data, "15:3204", 9600, (HERE / "wolf-handoff.route").read_text(encoding="ascii"))
        return
    if args.wolf_only:
        run(exe, data, "15:3212", 30000, (HERE / "wolf-ride.route").read_text())
        return
    if args.hackathon_save or args.hackathon_final or args.hackathon_replay:
        route = (HERE / "hackathon-menu.route").read_text().rstrip() + "\n"
        if args.hackathon_replay:
            run(exe, data, "Hackathon (two controllers)", 70400, route,
                save=args.hackathon_replay.resolve(strict=True), replay=True)
        elif args.hackathon_final:
            cross = ",".join(f"CROSS@{frame}+5" for frame in range(25, 4800, 75))
            route += f"input 4800 {cross}\n" * 7
            # Cross confirms the final tally. Triangle leaves the result screen.
            confirm = ",".join(f"CROSS@{frame}+5" for frame in range(25, 2800, 75))
            route += f"input 4800 {confirm},TRIANGLE@3190+6\nwait 2400\n"
            run(exe, data, "Hackathon final (assisted)", 45800, route,
                save=args.hackathon_final.resolve(strict=True), final=True)
        else:
            run(exe, data, "Hackathon", 6810, route + f"input 1400 {sweep(1, 0)}\n",
                save=args.hackathon_save.resolve(strict=True))
        return
    if args.rc_impact and region == "USA":
        # The USA defense tape throws both guards into the water. Aim the
        # first throw back over the hangar to exercise solid contact.
        route = (HERE / "rc-impact-usa.route").read_text(encoding="ascii")
        run(exe, data, "15:3129", 2250, route, region=region, rc_impact=True)
        return
    # Require two separate tank responses. Both must release the mission's
    # wait after the grapple. A hook launch or a guard hit alone cannot pass.
    script, alarm, tape = ((113924, 93798, "rc-chopper-usa.route") if region == "USA"
                           else (113930, 93804, "rc-chopper.route"))
    if args.rc_impact:
        route = (HERE / tape).read_text(encoding="ascii").split("waitcmd 3132 61 ", 1)[0]
        run(exe, data, "15:3129", 2800, route + "wait 240\n", region=region, rc_impact=True)
        return
    tank = (f"exec {script} [1]", f"exec {script} [7]", f"alarm {alarm} set")
    # The PAL route intercepts both patrols during the second tank's approach.
    # Check the firing sequence in the trace while the player defends the hangar.
    firing = ("exec 113928 [2]",) if region == "PAL" else ()
    run(exe, data, "15:3129", 9050 if region == "PAL" else 8250, (HERE / tape).read_text(encoding="ascii"),
        ("exec 3132 [21]", "exec 3132 [28]", *tank, "exec 3132 [66]", "exec 3132 [67]",
         "exec 3132 [82]", *firing, *tank, "exec 3132 [85]"), region=region)
    if args.rc_only:
        return
    run(exe, data, "15:3102", 10300, (HERE / "hangar-c-brawl.route").read_text(),
        (3102, ("19 h_hangar_c", 93698), 3104, 3108, 3112, 3116))
    run(exe, data, "19:3116", 6500, practice(), (3116, 3121, 3122, 3124))
    run(exe, data, "19:3122", 12100, (HERE / "hangar-c-defense.route").read_text(),
        (3122, 3124, 3127, ("15 h_ext", 93791), 3129, 3131))


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError) as error:
        raise SystemExit(f"Holland replay failed. {error}") from None
