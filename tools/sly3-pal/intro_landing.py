"""Verify the PAL title intro's two rail landings and slow-motion walk without input."""

import argparse
import csv
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile


def check(log, trace, dt):
    with trace.open(newline="") as stream:
        positions = {int(r["f"]): tuple(float(r[k]) for k in ("x", "y", "z"))
                     for r in csv.DictReader(stream) if r["oid"] == "24"}
    frames = {int(cmd): int(frame) for frame, cmd in
              re.findall(r"frame (\d+) exec 4262 \[(\d+)\]", log)}
    # Measure wall time at fixed dt. The slowed game clock advances only a
    # few milliseconds while the opening credit holds the camera.
    card = [frames.get(i, -1) for i in (131, 132, 134, 138)]
    if card[0] < 0 or any(a >= b for a, b in zip(card, card[1:])):
        raise ValueError(f"Opening credit failed to appear, release Sly and fade out in order: {card}")
    hold = (card[2] - card[0]) * dt
    if hold > 3.0:
        raise ValueError(f"Opening credit blocked Sly for {hold:.2f} seconds")
    # The first two segments stay on rails 15075 and 15084, both above
    # z=-3656. Falling through a rail can leave the actor in rail state 8.
    peaks = []
    for start, end, rail in ((23, 29, 15075), (39, 42, 15084), (98, 99, None)):
        if start not in frames or end not in frames or frames[start] >= frames[end]:
            raise ValueError(f"Missing intro segment 4262 [{start}] to [{end}]")
        # Script frames start at 1 and player trace frames at 0. No scripted
        # placements occur during these walks. At 50 Hz even the fast rail
        # landing moves <32 units per tick. A failed walk jumps 600+ units.
        peak = 0.0
        for f in range(frames[start], frames[end]):
            if f - 1 not in positions or f not in positions:
                raise ValueError(f"Missing player trace at frame {f}")
            if rail and positions[f][2] < -3656:
                raise ValueError(f"Rail {rail}, frame {f}: Sly fell to z={positions[f][2]:.1f}")
            step = math.dist(positions[f - 1], positions[f])
            if not math.isfinite(step) or step >= 64:
                raise ValueError(f"4262 [{start}], frame {f}: Sly moved {step:.1f} units in one tick")
            peak = max(peak, step)
        peaks.append(f"[{start}] {peak:.1f}")
    if "alarm 15086 set" not in log or "title: shown" not in log:
        raise ValueError("Missing second rail trigger or title")
    return ", ".join(peaks) + f", credit to release {hold:.2f}s"


def run(exe, data, dt):
    with tempfile.TemporaryDirectory(prefix="sly3-landing-") as temp:
        root = Path(temp)
        trace = root / "player.csv"
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY3_SCPTPRINT="1", SLY3_ALARMPRINT="1",
                   SLY3_PLAYERTRACE=str(trace), SLY2N_AUTOSAVEDIR=str(root / "Saves"),
                   SAFEHOUSE_CRASH_DIR=str(root / "crash"), SDL_AUDIODRIVER="dummy")
        if dt:
            env["SLY2N_FIXEDDT"] = str(dt)
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "4100",
               "--headless", "--fixed-dt", "--no-mod-packages", "--size", "640x480"]
        log = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=env, cwd=root, text=True, errors="replace", timeout=150).stdout
        peaks = check(log, trace, dt or 1.001 / 60)
        print(f"{1 / dt if dt else 59.94:g} Hz: reached title, peak units per tick {peaks}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    for step in (0.02, None, 1 / 30):
        run(args.exe.resolve(strict=True), args.data.resolve(strict=True), step)
