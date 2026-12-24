"""Check the tower rail, lift roof and neutral camera handoffs from a PAL new game.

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


def check_tower(path):
    # Sly can enter rail state even when he falls straight through the rail.
    # Verify he actually reaches the far end of the lowered tower and stops.
    with path.open(newline="") as stream:
        for row in csv.DictReader(stream):
            if row["oid"] != "24" or row["state"] != "8":
                continue
            pos = tuple(float(row[k]) for k in ("x", "y", "z"))
            if math.dist(pos, (-7015, 1873, -2629)) < 3 and abs(float(row["vz"])) < 1:
                print(f"Tower rail 4984 reached the far end at frame {row['f']}")
                return
    raise ValueError("Sly did not reach the end of the lowered tower rail")


def check_lift(log):
    # At the top the camera switches from the shaft to the exterior (0x1).
    # The roof owns its mask. Inheriting the shaft's 0xE makes it disappear.
    samples = [line for line in log.splitlines() if line.startswith("looid 34573 ")
               and " at 3814 -4138 2077 " in line and line.endswith(" grfCm 0x1")]
    if not samples:
        raise ValueError("Missing exterior camera view of Dr M's lift")
    for line in samples:
        if " mask 0xFF " not in line or " active 1 inworld 1 removed 0 " not in line:
            raise ValueError(f"Lift roof lost its own visibility mask or became inactive: {line}")
    print("Dr M's lift roof retained its visibility mask at the top")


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
        player = root / "player.csv"
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY2N_FASTDIALOG="1", SLY2N_ROUTE=f"{route}@0",
                   SLY3_PLAYERTRACE=str(player), SLY2N_LOOID="34573", SLY2N_RANDSEED="100",
                   SLY2N_ROUTETRACE=str(trace), SAFEHOUSE_CRASH_DIR=str(root / "crash"))
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "21000", "--headless",
               "--fixed-dt", "--size", "640x480", "--no-mod-packages", "--world", "boot"]
        run = subprocess.run(cmd, cwd=exe.parent, env=env, check=True, stdout=subprocess.DEVNULL,
                             stderr=subprocess.PIPE, text=True, errors="replace", timeout=360)
        check_tower(player)
        check_lift(run.stderr)
        check_trace(trace, inputs)


if __name__ == "__main__":
    main()
