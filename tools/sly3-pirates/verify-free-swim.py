"""Exercise the Deep Sea Danger checkpoint on a stock PAL or USA installation."""

from pathlib import Path
import math
import re
import runpy


HERE = Path(__file__).resolve().parent
REPLAY = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))
SWIM = (
    "flow: world 33 p_dive loaded ",
    "task3: state 4107 -> 2 (state 1)",
    "dive3: 27666 shot ",
)
SAMPLE = re.compile(
    r"dive3: 27666 t ([\d.]+) state 1 mode 0 pos (-?\d+) (-?\d+) (-?\d+) "
    r"vel (-?\d+) (-?\d+) (-?\d+) pan ([-\d.]+) "
)


def verify(lines, expected, *, usa=False):
    first = None
    samples = 0
    sustained = turned = False

    def observe():
        nonlocal first, samples, sustained, turned
        for line in lines:
            match = SAMPLE.match(line)
            if match:
                t, x, y, z, vx, vy, vz, pan = map(float, match.groups())
                if first is None:
                    first = t, x, y, z, pan
                start, x0, y0, z0, initial = first
                if t - start < 5:
                    samples += 1
                    if abs(z - z0) > 10 or abs(vz) > 10:
                        raise ValueError(f"Uncommanded descent at rest: {line.strip()}")
                # One tap travels ~800 units. A hold has to continue driving.
                if math.hypot(x - x0, y - y0) > 1200 and math.hypot(vx, vy) > 700:
                    sustained = True
                if sustained and math.cos(pan - initial) < .98:
                    turned = True
            yield line

    REPLAY["verify"](observe(), expected, usa=usa)
    if samples < 4 or not sustained or not turned:
        raise ValueError(f"Free swim: idle samples={samples}, held stroke={sustained}, camera stick={turned}")


if __name__ == "__main__":
    REPLAY["run"](HERE, {"free-swim": ("33:4107", 1650, {"SLY3_DIVEPRINT": "1"}, SWIM)},
                  verify, __doc__, usa_scenarios={"free-swim"})
