"""Reproduce the marked guard pickup, throw and Feed the Croc ending on PAL or USA.

This is a focused interaction test. Two position changes skip the walk to the
guard and the return to the bank. All combat, carrying and throwing use input.
"""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


ROUTE = """after-warp 0
wait 805
teleport 6760 -6440 900
wait 19
aim 10 6620 -6260 walk -
input 108 TRIANGLE@2+3,CIRCLE@21+4,CIRCLE@32+3,CIRCLE@44+3,CIRCLE@58+3,CIRCLE@77+3
teleport -5754 -8203 1110
aim 18 -6249 -9198 walk -
input 80 SQUARE@4+3
wait 480
"""


def verify(log, usa):
    mouth = 120939 if usa else 120945
    expected = [
        r"carry-owner: .* parent 46470 .* murray 26 ",
        r"scpt: guard 46839 .* commands 2782 ",
        r"carry-release: frame ",
        rf"trigger3: {mouth} state 0 -> 1 ",
        r"scpt3: frame \d+ exec 2785 \[1\] ",
        r"scpt: guard 46839 .* commands 2784 ",
        r"task3: state 2793 -> 2 ",
        r"task3: state 2796 -> 1 ",
        r"route: completed at frame ",
        r"job 2780: complete",
        r"task3: state 2796 -> 3 ",
    ]
    if "route: failed" in log or "reset in place" in log or log.count("job 2780: complete") != 1:
        raise ValueError("Expected one completion without a retry")
    for event in expected:
        match = re.search("^" + event, log, re.M)
        if not match:
            raise ValueError(f"Missing or out-of-order event {event}")
        log = log[match.end():]


def run(exe, data):
    usa = (data / "SCUS_974.64").is_file()
    if usa == (data / "SCES_534.09").is_file():
        raise ValueError("Expected a single PAL or USA installation")
    with tempfile.TemporaryDirectory(prefix="feed-croc-") as directory:
        root = Path(directory)
        route = root / "pickup.route"
        route.write_text(ROUTE, encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2_LANGUAGE="english" if usa else "dutch", SLY2N_RANDSEED="100",
                   SLY2N_ROUTE=f"{route}@0", SLY2N_FASTDIALOG="1", SLY3_TASKPRINT="1",
                   SLY3_SCPTPRINT="1", SLY3_TRIGPRINT="1", SLY2N_TRANSLOG="1",
                   SLY2N_SCPTPRINT="1", SLY2N_CARRYPRINT="1")
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "3480", "--headless",
               "--fixed-dt", "--no-mod-packages", "--world", "8:2793", "--size", "640x480"]
        game = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, errors="replace", timeout=240, check=True)
        verify(game.stdout, usa)
    print(f"Passed {'USA' if usa else 'PAL'} 8:2793 marked guard, mouth trigger and job 2780 completion")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    run(args.exe.resolve(strict=True), args.data.resolve(strict=True))
