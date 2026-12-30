"""Exercise the actual title-world intro with a temporary, empty user profile.

Run with a Sly3-Release executable and an unpacked PAL or USA data directory.
"""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def run(exe, data, name, frames, press=None):
    with tempfile.TemporaryDirectory(prefix="sly3-intro-") as temp:
        root = Path(temp)
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY3_SCPTPRINT="1", SLY3_ALARMPRINT="1",
                   SLY2N_SKIPPRESS="1", SLY2N_SKIPPRINT="1", SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_AUTOSAVEDIR=str(root / "Saves"), SDL_AUDIODRIVER="dummy")
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", str(frames),
               "--headless", "--fixed-dt", "--no-mod-packages"]
        if press:
            cmd += ["--press", press]
        log = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=env, cwd=root, text=True, errors="replace", timeout=150).stdout
    required = ["flow: the attract (task 4253) started"]
    if name == "natural":
        required += ["exec 4262 [41]", "alarm 15086 set", "exec 4262 [42]"]
    else:
        required += ["exec 4262 [6]"]
    required += ["flow: the attract (task 4253) over", "exec 4268 [33] 50 title", "title: shown"]
    pos = 0
    for marker in required:
        index = log.find(marker, pos)
        if index < 0:
            raise ValueError(f"{name}: missing {marker} by frame {frames}")
        pos = index + len(marker)
    if log.count("title: shown") != 1 or "game: start from a save" in log or "exec 4271 " in log:
        raise ValueError(f"{name}: the intro must leave the title waiting for a separate press")
    skips = re.findall(r"skipcut: fast-forward over after (\d+) steps", log)
    if name == "hold":
        if len(skips) != 1 or int(skips[0]) > 60:
            raise ValueError(f"Expected a single short handoff, got {skips}")
    elif "skipcut: skipping" in log:
        raise ValueError(f"{name}: unexpected fast-forward")
    print(f"{name}: reached title", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    data = args.data.resolve(strict=True)
    run(exe, data, "hold", 500, "CIRCLE@80+152")
    run(exe, data, "start", 360, "START@80+4")
    run(exe, data, "natural", 4100)


if __name__ == "__main__":
    main()
