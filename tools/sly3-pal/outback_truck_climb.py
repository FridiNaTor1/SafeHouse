"""Replay all three quarry truck phases and check the handoff to Sly's climbing camera."""

import math
from pathlib import Path

import replay


def camera(lines):
    """Match the live follow camera and player in world space after the script releases it."""
    gameplay = False
    first = pose = None
    samples = 0
    for line in lines:
        if line.startswith("task3: state 2918 -> 1 (state 0)"):
            gameplay = True
        if gameplay and line.startswith("hz "):
            parts = line.split()
            if "at" in parts:
                i = parts.index("at")
                pose = float(parts[3]), tuple(map(float, parts[i+1:i+4]))
        if gameplay and pose and line.startswith("cmeye ") and " cpmode 4 " in line:
            parts = line.split()
            time = float(parts[2])
            point = tuple(map(float, parts[4:7]))
            distance = float(parts[parts.index("dist")+1])
            if abs(time-pose[0]) <= 0.02 and 0 < distance < 1000 and math.dist(point, pose[1]) < 200:
                samples += 1
                if first is None:
                    first = point
                if samples >= 6 and math.dist(first, point) > 400:
                    yield "camera followed Sly away from the ramp"
                    gameplay = False
        yield line


def check(lines, expected, *, usa=False):
    events = list(expected)
    # Command 20 decrements both boss counters. Command 9 removes truck HP.
    for task in (2905, 2906, 2907):
        events.extend(("exec 2904 [20] 15 vcall15",)*5)
        events.append(f"task3: state {task} -> 2 (state 1)")
    events.extend(("task3: state 2908 -> 2 (state 1)", "player 0's character -> 24",
                   "task3: state 2910 -> 2 (state 1)", "task3: state 2918 -> 1 (state 0)",
                   "exec 2911 [201] 0B retire", "camera followed Sly away from the ramp"))
    replay.verify(camera(lines), events, usa=usa, strict_events=("exec 2904 [20] ",))


if __name__ == "__main__":
    name = "outback-truck-climb"
    start = ("flow: world 9 o_quarry loaded ", "player 0's character -> 2004",
             "task3: state 2905 -> 1 (state 0)")
    flags = {"SLY2_LANGUAGE": "dutch", "SLY2N_HZPRINT": "10", "SLY3_CMEYEPRINT": "1",
             "SLY2N_BARRIERPRINT": "1", "SLY2N_PARENTPRINT": "1",
             "SLY3_TRIGPRINT": "1", "SLY2N_PROJEND": "1", "SLY2N_OPTWATCH": "555,64"}
    replay.run(Path(__file__).resolve().parent, {name: ("9:2901", 8650, flags, start)},
               check, __doc__, sizes={name: "640x360"}, usa_scenarios=(name,), usa_routes=(name,))
