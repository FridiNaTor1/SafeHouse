"""Replay the Venice rooftop spin and count models per update, independent of GPU speed."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def check(trace, guard):
    # endo_swarmer: one indefinitely repeating burst, one model per update.
    # The former command loop exhausted all 64 iterations on the same tick.
    bursts = re.findall(rf"pe rip t ([0-9.]+) comp {guard + 2} model {guard + 24} count (\d+)", trace)
    if len(bursts) < 8:
        raise ValueError(f"Too few spiral bursts for guard {guard}: {len(bursts)}")
    ticks = [float(t) for t, _ in bursts]
    if len(set(ticks)) != len(ticks) or any(int(n) != 1 for _, n in bursts):
        raise ValueError(f"Expected one spiral per update, got {len(bursts)} bursts in {len(set(ticks))} ticks")
    if not any(all(0.016 < ticks[j + 1] - ticks[j] < 0.017 for j in range(i, i + 7))
               for i in range(len(ticks) - 7)):
        raise ValueError("Missing eight consecutive 60 Hz updates of the spiral")
    attacks = re.findall(rf"damage: t ([0-9.]+) 24 from {guard} \(filter 0x200 ", trace)
    if not any(f"act: t {t} guard {guard}: its hit on 24 landed" in trace for t in attacks):
        raise ValueError("The spin did not hit Sly")
    print(f"Guard {guard}: {len(ticks)} updates, one spiral model each, spin hit Sly")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--renderer", choices=("opengl", "vulkan"), default="opengl")
    args = parser.parse_args()
    if (args.data / "SCES_534.09").is_file():
        guard, proxy = 144817, 157938
    elif (args.data / "SCUS_974.64").is_file():
        guard, proxy = 144809, 157931
    else:
        parser.error("Expected extracted PAL or USA game data")
    with tempfile.TemporaryDirectory(prefix="venice-pigeon-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE", "XDG_"))}
        for key in ("USERPROFILE", "HOME", "LOCALAPPDATA", "APPDATA", "XDG_CONFIG_HOME",
                    "XDG_DATA_HOME", "XDG_CACHE_HOME", "SAFEHOUSE_CRASH_DIR", "SLY2N_AUTOSAVEDIR"):
            env[key] = directory
        env.update(SDL_AUDIODRIVER="dummy", SLY2N_HIDDENWINDOW="1", SLY2N_RANDSEED="100",
                   SLY2N_FASTDIALOG="1", SLY3_START="8120,1600,180,-2.8", SLY3_START_SCRIPTS="1",
                   SLY2N_SETPOS="205:24=10102 2700 1080", SLY2N_SPAWNFIRST=str(proxy),
                   SLY2N_HITDEBUG="1", SLY2N_ACTDEBUG="1", SLY2N_RIPPRINT="1", SLY2N_SHOTAT="540")
        cmd = [args.exe.resolve(), "--data-dir", args.data.resolve(), "--user-dir", root / "profile",
               "--headless", "--no-mod-packages", "--fixed-dt", "--frames", "620", "--world", "3:2268",
               "--renderer", args.renderer, "--size", "960x540", "--screenshot", root / "shot.png"]
        result = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, check=True, timeout=180)
        check((result.stdout + result.stderr).decode("utf-8", errors="replace"), guard)


if __name__ == "__main__":
    main()
