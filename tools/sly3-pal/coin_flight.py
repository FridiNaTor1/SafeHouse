"""Replay Venice chair drops and check the flight of each lit coin to the HUD."""

import argparse
import collections
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROUTE = """after-warp 0
waittask 2208 1 2000 -
wait 105
aim 105 -7775 7550 walk CROSS@8+6,CROSS@31+5
move -7755 7505 95 120 -95 1100 walk
move -7750 7195 85 120 -95 1100 walk
aim 100 -7900 6960 walk CROSS@18+5,CROSS@45+5
aim 165 -8310 6460 walk CROSS@32+5,CROSS@56+5
aim 200 -8735 5950 walk CROSS@68+5,CROSS@105+5
wait 30
aim 40 -8849 6006 walk SQUARE@6+5,SQUARE@24+4
wait 160
"""
# These are the game's existing observations. Keep logs and captures in the
# temporary profile only. The renderer runs at each requested capture.
FLIGHT = re.compile(r"^rip 9: t ([0-9.]+) .* world \((-?\d+) (-?\d+) (-?\d+)\)", re.M)
LIGHT = re.compile(r"^relight oid 9957 ib \d+ glob (\d+) pos (-?\d+) (-?\d+) (-?\d+) radius ([0-9.]+)", re.M)


def check(text):
    if text.count("pickup 9957: collected") < 2:
        raise ValueError("Did not collect both coins at the chair")
    positions = [tuple(map(int, row[1:])) for row in FLIGHT.findall(text) if 0.06 < float(row[0]) < 0.50]
    if len(positions) < 20:
        raise ValueError("Missing HUD flight samples")
    lights = collections.defaultdict(set)
    radii = set()
    for group, x, y, z, radius in LIGHT.findall(text):
        lights[(int(x), int(y), int(z))].add(group)
        radii.add(float(radius))
    # A tick can advance the camera between the particle update and draw.
    # Require several distinct in-flight positions with BOTH material layers.
    moving = {p for p, groups in lights.items() if len(groups) >= 2
              and min(math.dist(p, q) for q in positions) < 24}
    print(len(positions), "flight samples,", len(moving), "matched two-layer light positions, radii", sorted(radii))
    if len(moving) < 4 or len(radii) != 1 or min(radii) <= 0:
        raise ValueError("Flight reused ground lighting or lost its light radius")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--renderer", choices=("opengl", "vulkan"), default="opengl")
    opt = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="venice-coins-") as directory:
        root = Path(directory)
        route = root / "pickup.route"
        route.write_text(ROUTE, encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE", "XDG_"))}
        for name in ("USERPROFILE", "HOME", "LOCALAPPDATA", "APPDATA", "XDG_CONFIG_HOME",
                     "XDG_DATA_HOME", "XDG_CACHE_HOME", "SAFEHOUSE_CRASH_DIR", "SLY2N_AUTOSAVEDIR"):
            env[name] = directory
        env.update(SDL_AUDIODRIVER="dummy", SLY2N_HIDDENWINDOW="1", SLY2N_RANDSEED="100",
                   SLY2N_FASTDIALOG="1", SLY2N_ROUTE=f"{route}@0", SLY2N_RIPPRINT="1",
                   SLY2N_PICKUPPRINT="1", SLY2_LIGHTDBG="1", SLY2_LIGHTDBGOID="9957",
                   SLY2N_SHOTAT="776,788,794,798,802,806,810,814,818,822,830")
        args = [str(opt.exe.resolve()), "--data-dir", str(opt.data.resolve()), "--user-dir", str(root / "profile"),
                "--headless", "--no-mod-packages", "--fixed-dt", "--frames", "845", "--world", "3:2206",
                "--renderer", opt.renderer, "--size", "960x540"]
        result = subprocess.run(args, cwd=root, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, check=True, timeout=180)
        check(result.stdout.decode("utf-8", errors="replace"))


if __name__ == "__main__":
    main()
