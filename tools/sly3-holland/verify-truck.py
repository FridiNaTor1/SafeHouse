"""PAL controller replay of Frame Team Belgium from the live truck briefing through job cleanup."""

import math
from pathlib import Path
import re
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "sly3-pal"))
import replay


def route():
    # Turn the analog stick through 85, 20, 75. Include the dial's 0.1 radian
    # dead band on each reversal and hold briefly to let the knob settle.
    samples = []
    start = 0.0
    for number, direction in ((85, 1), (20, -1), (75, 1)):
        target = math.tau * number / 100 + direction * 0.1
        steps = math.ceil(abs(target - start) / 0.032)
        for i in range(1, steps + 18):
            angle = start + (target - start) * min(i, steps) / steps
            x, y = math.cos(angle), math.sin(angle)
            scale = max(abs(x), abs(y))
            lx, ly = round(127.5 * (1 + x / scale)), round(127.5 * (1 - y / scale))
            frame = len(samples) + 1
            samples.append(f"LX={lx}@{frame},LY={ly}@{frame}")
        start = target
    return f"""after-warp 0
waittask 3051 2 1350
aim 425 3650 -1560 run CROSS@15+6,CROSS@51+6,CROSS@188+6,CROSS@227+5
aim 55 3450 -1910 walk CROSS@2+6,CROSS@24+6
waitpo 93468 42
wait 90
input {len(samples)} {','.join(samples)}
wait 1380
waitpo 24 180
wait 45
"""


EVENTS = (
    "flow: world 15 h_ext loaded ", "task3: state 3051 -> 2 ", "task3: state 3056 -> 1 ",
    "trigger3: 94528 state 0 -> 1 ", "dial3: 93468 activated by 24 ", "dial3: 93468 state 0 -> 1 ",
    "route: step 4's player 93468 current ", "dial3: 93468 state 1 -> 3 ",
    "exec 1870 [1] 22 interact", "parent 24 -> 93468 grf 3 ", "exec 1870 [3] 29 interact5",
    "dial3: 93468 state 3 -> 4 ", "exec 1871 [5] 15 vcall15", "dial3: 93468 state 4 -> 5 ",
    "exec 3058 [51] 36 drop36", "exec 3058 [58] 1E chkptasks", "task3: state 3059 -> 2 ",
    "job 3025: complete", "jobend3: job 3025 state 1 ", "jobend3: job 3025 state 2 ",
    "jobend3: job 3025 state 0 ", "route: step 8's player 24 current ",
)
POS = re.compile(r"pos t ([0-9.]+) (24|113865) cid \S+ at (-?\d+) (-?\d+) (-?\d+) ang \S+ inworld ([01])")


def observe(lines):
    dialing = ended = False
    positions = {}
    distance = []
    active = 0
    for line in lines:
        if line.startswith("dial3: 93468 state 1 -> 3 "):
            dialing = True
        if line.startswith("dial3: 93468 state 4 -> 5 "):
            dialing = False
        if line.startswith("jobend3: job 3025 state 0 "):
            ended = True
        pos = POS.match(line)
        if pos and (dialing or ended):
            time, oid, x, y, z, live = pos.groups()
            if live != "1" and (dialing or oid == "24"):
                raise ValueError(f"Object {oid} removed at {time}")
            if dialing:
                # The actual authored point under the moving lock, sampled in the same frame.
                pair = positions.setdefault(time, {})
                pair[oid] = (int(x), int(y), int(z))
                if len(pair) == 2:
                    distance.append(math.dist(pair["24"], pair["113865"]))
                    del positions[time]
            if ended and oid == "24":
                active += 1
        yield line
    if len(distance) < 15 or positions or max(distance) > 160:
        raise ValueError(f"Lost truck lock at {max(distance, default=0):.1f} units in {len(distance)} pairs")
    if active < 3:
        raise ValueError("Missing Sly after job cleanup")
    print(f"Maximum distance to the lock point {max(distance):.1f} in {len(distance)} samples")


def verify(lines, expected):
    replay.verify(observe(lines), expected, ("dial3: 93468 activated ", "jobend3: job 3025 "))


if __name__ == "__main__":
    flags = dict(SLY2_LANGUAGE="dutch", SLY2N_HIDDENWINDOW="1", SLY3_DIALPRINT="1", SLY3_TRIGPRINT="1",
                 SLY2N_PARENTPRINT="1", SLY2N_POSPRINT="24,113865:90")
    with tempfile.TemporaryDirectory(prefix="sly3-truck-") as directory:
        root = Path(directory)
        (root / "truck.route").write_text(route(), encoding="ascii")
        replay.run(root, {"truck": ("15:3051", 3650, flags, EVENTS)}, verify, __doc__, sizes={"truck": "960x540"})
