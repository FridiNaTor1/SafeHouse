"""Verify that the Moon Stone lights Cave B geometry as Sly swings past it."""

import argparse
from collections import defaultdict
import os
from pathlib import Path
import re
import subprocess
import tempfile


def check(log):
    if "light oid 8683 inworld 1 noctx 0 nobake 1 kind 1 " not in log:
        raise ValueError("Missing Moon Stone point light")
    # 126770 is the stationary cave geometry around the moving hooks. Track
    # each group's mean vertex brightness as the stone reaches and passes it.
    # A moving light on the character alone must not satisfy this check.
    groups = defaultdict(list)
    for group, value in re.findall(r"bakediff oid 126770 glob (\d+) at [^\n]*? here ([\d.]+)", log):
        groups[int(group)].append(float(value))
    changed = 0
    for samples in groups.values():
        if len(samples) < 4:
            continue
        nearby = samples[1:]
        if max(nearby) - samples[0] > 10 and max(nearby) - min(nearby) > 2:
            changed += 1
    if changed < 2:
        raise ValueError(f"Only {changed} rock groups responded to the moving Moon Stone")
    print(f"Cave B: {changed} rock groups brightened and tracked the Moon Stone")


def run(exe, data):
    with tempfile.TemporaryDirectory(prefix="sly3-cave-light-") as tmp:
        root = Path(tmp)
        route = root / "input.route"
        route.write_text("after-warp 0\nwait 310\nonlo 9607 0 11\ninput 328 CIRCLE@8+6\n",
                         encoding="ascii")
        # Headless play only runs the renderer on requested capture frames.
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100",
                   SLY2N_ROUTE=f"{route}@0", SLY2N_SHOTEVERY=str(root),
                   SLY2N_SHOTAT="310,335,385,420,440", SLY2_LIGHTDBG="1", SLY2N_BAKEDIFF="1",
                   SLY2N_AUTOSAVEDIR=str(root / "Saves"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SDL_AUDIODRIVER="dummy")
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "460",
               "--headless", "--fixed-dt", "--no-mod-packages", "--size", "640x480",
               "--world", "12:2831"]
        log = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=env, cwd=root, text=True, errors="replace", timeout=150).stdout
        check(log)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    run(args.exe.resolve(strict=True), args.data.resolve(strict=True))
