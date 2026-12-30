"""Replay Bump, Charge, Jump from the Kaine briefing through all three jumps."""

from pathlib import Path
import re
import runpy
import tempfile


HERE = Path(__file__).resolve().parent
NAME = "bump-charge-jump"
WORLD = "flow: world 35 m_ext loaded (frame 0, load 1,"
OPTIONS = dict(SLY2_LANGUAGE="dutch", SLY3_RCPRINT="1", SLY3_TRIGPRINT="1",
               SLY2N_ASEGATRACE="38566,38555", SLY2N_OPTWATCH="1177,1178",
               SLY2N_TRACKOID="38546:6")
SCENARIOS = {NAME: ("35:1844", 23500, OPTIONS, (WORLD, "jobend3: job 4412 state 1 "))}
SEAM = "input 24 CROSS@1+24,R2@3+3,L2@9+3,R2@15+3,L2@21+3"


def strikes(first, *, length=2600, duration=1, centre=False, outside=False, downhill=0,
            overtake=(), inside=(), ease=(), centreline=()):
    """Overlay shoulder attacks and short steering taps on normal path steering."""
    events = []
    for i, t in enumerate(range(3, length - 2, 6)):
        # Straighten before the crossing on the figure eight and the final climb.
        if (centre and 210 <= t < 480) or (downhill and t >= 1220):
            continue
        events.append(f"{'R2' if i % 2 == 0 else 'L2'}@{t}+3")
        if (downhill and 345 <= t < downhill) or t in centreline:
            continue
        if t in inside:
            events.append(f"LX=4@{t}+2")
        elif outside and 90 <= t < 210:
            events.append(f"LX=4@{t}+1")
        elif t >= first and not (outside and 780 <= t < 950 and i % 2):
            width = 3 if t in overtake else 1 if t in ease else duration
            events.append(f"LX=252@{t}+{width}")
    return ",".join(events)


def second_exit(usa):
    # The US route collects its fifth charge just before the crossing.
    if usa:
        return ",".join(f"LX=252@{t}+3" for t in range(3, 63, 6))
    # Overtake on the lower bend instead of sitting in the firing line.
    events = []
    for i, t in enumerate(range(315, 477, 6)):
        events.append(f"{'R2' if i % 2 == 0 else 'L2'}@{t}+3")
        events.append(f"LX=252@{t}+{2 if t < 435 else 1}")
    events.extend(f"LX=252@{t}+3" for t in range(675, 735, 6))
    return ",".join(events)


def controller_route(*, usa=False):
    # Loops only watch the live task or launch script. The car steers under
    # normal acceleration, steering, shoulder attacks, damage and collisions.
    steps = ["after-warp 0", "waittask 4418 1 14000 -", "waitpo 38546 600"]

    def laps(task, curve, events):
        steps.extend([f"loop 14 {task} -1", f"drivepath {curve} 640 190 2600 {events}",
                      SEAM, "endloop", "endloop"])

    def ramp(task, launch, points, *, approach=None):
        steps.extend([f"waittask {task} 1 1500 -", f"loop 1 {launch} 1"])
        if approach:
            steps.append(approach)
        # On the third lane the last pickup leads directly to the final turn.
        steps.append("holdbtn CROSS")
        for i, (x, y) in enumerate(points):
            radius = 175 if i == len(points) - 1 else 350
            steps.append(f"move {x} {y} {radius} 360 -5500 -850 walk")
        steps.extend(["input 25 CROSS@1+25", "endloop", "holdbtn off", f"waittask {task} 2 2200 -"])

    # The US landing closes on the first drone earlier. Shorten the
    # steering taps at the first contact and pass left after the third crest.
    opening = strikes(30, length=2400, duration=2, ease=range(333, 435) if usa else ())
    steps.extend(["loop 1 4418 -1", f"drivepath 15956 790 205 2400 {opening}", SEAM])
    if usa:
        for inside in ((), (), range(195, 297)):
            events = strikes(150, inside=inside)
            steps.extend(["holdbtn off", f"drivepath 15956 640 190 2600 {events}", SEAM])
    laps(4418, 15956, strikes(150))
    ramp(4421, 4423, [(-15328, -14016), (-15276, -13080), (-15120, -12156), (-15013, -11584)],
         approach=f"drivepath 15956 640 190 2600 {strikes(3)}")

    # The upper and lower lanes cross at the entry. Follow the lower branch
    # until the nearest point of the patrol curve is unambiguous.
    steps.extend(["waittask 4424 1 2200 -", "waitpo 38546 600", "input 97 CROSS@1+97", "holdbtn CROSS"])
    for x, y in [(-3340, 22165), (-3050, 21180), (-2300, 20385), (-1260, 20190),
                 (-230, 20700), (330, 21755), (115, 22855), (-720, 23620), (-1910, 23915)]:
        steps.append(f"move {x} {y} 490 260 -4600 -2300 walk")
    # Stay left of the first drone on the US entry straight.
    crossing = SEAM + ",LX=4@1+17" if usa else SEAM
    steps.extend(["holdbtn off", "loop 1 4424 -1", f"drivepath 15970 640 190 2600 {strikes(21, centre=True)}", crossing])
    laps(4424, 15970, strikes(150, centre=True, outside=True))
    ramp(4426, 4428, [(-6292, 24737), (-6466, 25164), (-6503, 25623), (-6355, 26233),
                      (-6091, 26618), (-5707, 26881), (-5099, 27029), (-4644, 26994),
                      (-4221, 26823), (-3790, 26250), (-3076, 25630), (-2826, 25384)],
         approach=f"drivepath 15970 575 190 2600 {second_exit(usa)}")

    steps.extend(["waittask 4429 1 2200 -", "waitpo 38546 600", "loop 1 4429 -1"])
    for lap, window in enumerate(((), range(861, 963), range(849, 921))):
        # On the US entry the second drone catches us later, in the bend.
        relax = range(1053, 1113) if usa and lap == 1 else ()
        events = strikes(150, downhill=510, overtake=window, centreline=relax)
        steps.extend(["holdbtn off", f"drivepath 15981 640 190 2600 {events}", SEAM])
    laps(4429, 15981, strikes(150, downhill=670))
    # The US fifth pickup is at the previous hairpin. Follow the actual
    # track around the narrow wall before aiming for the same final ramp.
    climb = [(21200, 3520), (21726, 3807), (22226, 4178), (22472, 4768),
             (22339, 5304), (21995, 5814), (21670, 6250), (21380, 6691),
             (21043, 7336), (20857, 7806), (20666, 8547), (20616, 9050)] if usa else []
    ramp(4431, 4433, climb + [(20636, 9543), (20796, 10213), (21109, 10729), (21569, 11019), (22271, 11030),
                      (22708, 10780), (22966, 10149), (22956, 9665), (23210, 9160),
                      (23200, 8580), (23080, 7780), (22910, 7040), (22752, 6431)])
    steps.extend(["waittask 4434 1 1800 -", "waittask 4434 2 4800 -"])
    return "\n".join(steps) + "\n"


# The arrival trigger executes its first script command before it logs the
# trigger itself. Require both within the same active exit task, in either order.
COURSES = {4418: (15956, 4419), 4424: (15970, 4425), 4429: (15981, 4430)}
EXITS = {4421: (16503, 4423), 4426: (16508, 4428), 4431: (16513, 4433)}
TASKS = (1844, 4418, 4421, 4424, 4426, 4429, 4431, 4434)


def progress(lines):
    """Keep normal replay validation and verify each circuit before it closes."""
    events = iter((task, state) for task in TASKS for state in (1, 2))
    active = None
    for raw in lines:
        line = raw.rstrip()
        if line.startswith("flow: save loaded"):
            raise ValueError("A fresh profile is required")
        if line.startswith("route:") and re.search(r"used up|steps skipped|bad line|taskreq|taskforce|teleport", line):
            raise ValueError(line)
        if line.startswith(("route: completed ", "jobend3: job 4412 state 1 ")):
            if active or next(events, None) is not None:
                raise ValueError("Mission or route ended before the final task")
        transition = re.match(r"task3: state (\d+) -> ([12]) \(state ([01])\)", line)
        if transition and int(transition[1]) in TASKS:
            task, state, old = map(int, transition.groups())
            if old + 1 != state or next(events, None) != (task, state):
                raise ValueError(f"Unexpected task transition: {line}")
            if state == 1:
                active = task
                pickups, clips = [], set()
                rolling = spawned = 0
                intro = init = player = path = gate = airborne = False
                goal = launch = start_height = None
            else:
                if task == 1844 and not intro:
                    raise ValueError("Missing briefing script 4416")
                if task in COURSES:
                    if not (init and player and path and rolling >= 2 and len(clips) == 2):
                        raise ValueError(f"Missing RC, drones or shoulder attacks on {task}")
                    if goal != 5 or pickups != [0, 1, 2, 3, 4, 5] or spawned < 5:
                        raise ValueError(f"Incomplete charge on {task}: {pickups}, goal {goal}, spawns {spawned}")
                if task in EXITS and not (gate and airborne):
                    raise ValueError(f"Missing gate, launch or ascent on {task}")
                active = None
        if active == 1844 and re.match(r"scpt3: frame \d+ exec 4416 \[1\] ", line):
            intro = True
        elif active in COURSES:
            curve, script = COURSES[active]
            if re.match(rf"scpt3: frame \d+ exec {script} \[1\] ", line):
                init = True
            elif re.match(r"route: step \d+'s player 38546 current ", line):
                player = True
            elif re.match(rf"rccar3: path {curve} s \d+ of \d+ closed 1 ", line):
                path = True
            elif re.match(r"rccar3: 15881 mode 2 drive 900 .* vel [1-9]\d{2,} wheels [1-4] ", line):
                rolling += 1
            elif re.match(r"scpt3: frame \d+ splice starts SCPT 38476$", line):
                spawned += 1
            elif line.startswith("ASEGATRACE,update,"):
                clip = re.match(r"ASEGATRACE,update,[^,]*,[^,]*,(38566|38555),38546,", line)
                if clip:
                    clips.add(clip[1])
            elif line.startswith("optwatch: bif 111 option 117"):
                value = re.fullmatch(r"optwatch: bif 111 option (117[78]) of 4417: (\d+)", line)
                if value and value[1] == "1178":
                    goal = int(value[2])
                elif value and (not pickups or pickups[-1] != int(value[2])):
                    pickups.append(int(value[2]))
        elif active in EXITS:
            trigger, script = EXITS[active]
            if line.startswith(f"trigger3: {trigger} fires ("):
                gate = True
            start = re.match(rf"scpt3: frame (\d+) exec {script} \[1\] ", line)
            if start:
                launch = int(start[1])
            # Measure ascent within the continuous part of the jump, before
            # the script switches to the landing segment of the cinematic.
            if launch is not None and line.startswith("track 38546 f "):
                fields = line.split()
                elapsed = int(fields[3]) - launch
                if 0 < elapsed <= 6:
                    start_height = float(fields[11])
                if 84 <= elapsed <= 96 and start_height is not None:
                    airborne |= float(fields[11]) - start_height > 500
        yield raw
    if active or next(events, None) is not None:
        raise ValueError("Incomplete mission")


def main():
    replay = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))

    def verify(lines, expected, *, usa=False):
        replay["verify"](progress(lines), expected, usa=usa)

    with tempfile.TemporaryDirectory(prefix="sly3-bump-") as directory:
        root = Path(directory)
        (root / f"{NAME}.route").write_text(controller_route(), encoding="ascii")
        (root / f"{NAME}-usa.route").write_text(controller_route(usa=True), encoding="ascii")
        replay["run"](root, SCENARIOS, verify, __doc__, sizes={NAME: "640x360"},
                      usa_scenarios=SCENARIOS, usa_routes=SCENARIOS, rc_scenarios=SCENARIOS)


if __name__ == "__main__":
    main()
