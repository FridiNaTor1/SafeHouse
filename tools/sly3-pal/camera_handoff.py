"""Check neutral camera handoffs from a PAL new game, without staging a save.

Run with Sly3-Release.exe and the path to the unpacked PAL directory. Only
the first three neutral script releases are compared. The shot immediately
after task 4290 intentionally changes direction in the original game.
"""

import argparse
import csv
import math
import os
from pathlib import Path
import subprocess
import tempfile

from replay import check_inputs


def check_trace(path, route):
    steps = [line.split() for line in route.splitlines() if line.strip() and not line.startswith("#")]
    handoffs = {i: int(s[1]) for i, s in enumerate(steps)
                if s[0] == "waittask" and int(s[1]) in (4276, 1799, 1800)}
    if set(handoffs.values()) != {4276, 1799, 1800}:
        raise ValueError("Missing expected task in camera route")
    previous = None
    with path.open(newline="") as stream:
        for row in csv.DictReader(stream):
            step = int(row["step"])
            if previous and step != int(previous["step"]) and step - 1 in handoffs:
                task = handoffs.pop(step - 1)
                if int(previous["step"]) != step - 1 or int(row["frame"]) != int(previous["frame"]) + 1:
                    raise ValueError(f"Task {task}: discontinuous trace")
                for sample in previous, row:
                    if (sample["buttons"], sample["lx"], sample["ly"]) != ("0", "128", "128"):
                        raise ValueError(f"Task {task}: unexpected player input at handoff")
                yaw = math.degrees(math.remainder(float(row["pan"]) - float(previous["pan"]), math.tau))
                print(f"Task {task}, frame {row['frame']}, yaw change {yaw:.4f} degrees")
                if not abs(yaw) < 1:
                    raise ValueError(f"Camera snapped at task {task}")
            previous = row
    if handoffs:
        raise ValueError(f"Missing handoffs for {list(handoffs.values())}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    data = args.data.resolve(strict=True)
    route = Path(__file__).with_name("kaine-camera.route")
    inputs = route.read_text(encoding="utf-8-sig")
    check_inputs(inputs)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        trace = root / "pad.csv"
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY2N_FASTDIALOG="1", SLY2N_ROUTE=f"{route}@0",
                   SLY2N_ROUTETRACE=str(trace), SAFEHOUSE_CRASH_DIR=str(root / "crash"))
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "21000", "--headless",
               "--fixed-dt", "--size", "640x480", "--no-mod-packages", "--world", "boot"]
        subprocess.run(cmd, cwd=exe.parent, env=env, check=True, stdout=subprocess.DEVNULL, timeout=360)
        check_trace(trace, inputs)


if __name__ == "__main__":
    main()
