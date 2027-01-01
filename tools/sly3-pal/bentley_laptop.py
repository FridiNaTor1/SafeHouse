"""Replay Bentley -> ThiefNet -> Bentley in the Venice safe house on PAL or USA."""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def check(log):
    # State 3 is Bentley at rest, 4 is ThiefNet. The same transition plays
    # both ways. 7042 belongs to the clip for its entire lifetime, whereas
    # the timed event on 6955 must still invert when played backwards.
    transitions = re.findall(
        r"sma 452 choose cur ([34]) goal ([34]) -> 3\.\.4 aseg 7277 t [\d.]+ object 25 "
        r"(.*?)(?=sma 452 choose [^\n]+ object 25 )", log, re.S)
    if [(a, b) for a, b, _ in transitions] != [("3", "4"), ("4", "3")]:
        raise ValueError("Expected Bentley to open ThiefNet and return via animation 7277")
    for start, end, block in transitions:
        switches = re.findall(r"addrem t [\d.]+ on ([01]) oid (7042|6955) owner 25 -> \S+ cid 0x2F parent 25", block)
        expected = [("1", "7042"), ("1" if start == "3" else "0", "6955"), ("0", "7042"), ("0", "6955")]
        if switches != expected:
            raise ValueError(f"Bentley {start} -> {end}: expected {expected}, got {switches}")


def run(exe, data, evidence):
    with tempfile.TemporaryDirectory(prefix="sly3-laptop-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_", "CANE_"))}
        for key in ("APPDATA", "LOCALAPPDATA", "HOME", "USERPROFILE", "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME"):
            env[key] = directory
        env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(root / "saves"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_JOBSTARTSH="1", SLY2N_SMADEBUG="1", SLY2N_ADDREMDBG="1", SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100")
        if evidence:
            env.update(SLY2N_SHOTEVERY=directory, SLY2N_SHOTAT="200,230,245,345,360,374,383")
        # Decline the Hazard Room prompt, then navigate using the D-pad.
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--mods", root / "mods", "--no-mod-packages",
               "--world", "3:2136", "--frames", "430", "--headless", "--fixed-dt", "--size", "800x450",
               "--press", "TRIANGLE@35+3,LEFT@110+3,LEFT@220+3,RIGHT@350+3"]
        log = subprocess.run(cmd, check=True, cwd=root, env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True, errors="replace", timeout=150).stdout
        if evidence:
            out = evidence / data.name
            out.mkdir(parents=True, exist_ok=True)
            for picture in root.glob("frame_*.png"):
                shutil.copyfile(picture, out / picture.name)
        check(log)
        print(f"{data.name}: Bentley laptop events passed in both directions")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path, nargs="+")
    parser.add_argument("--evidence", type=Path, help="Keep the transition frames for visual inspection")
    args = parser.parse_args()
    for installation in args.data:
        run(args.exe.resolve(strict=True), installation.resolve(strict=True), args.evidence)
