"""Headless checks of three public Sly 3 reports, on any disc. All writes go to temporary profiles.

#76 / #81: Triangle in the open starts the lunge and Square the swing after it, and Triangle behind a guard
while sneaking lifts it for the takedown. #75: a new game's chooser shows only what is unlocked, and the
prologue's and Venice's bouncy pads throw Sly as high as on the PS2 (peaks measured with the disc's own program).
"""

import argparse
import csv
import os
from pathlib import Path
import re
import subprocess
import tempfile

OPEN_ATTACK = """after-warp 0
wait 160
move 6184 2320 40 900 -3000 3000 run
chase 0x3A -1 140 400 -3000 3000 walk
wait 10
input 200 TRIANGLE@1+8,SQUARE@30+8
wait 60
"""
SNEAK_ATTACK = """after-warp 0
wait 30
chase 0x3A -1 130 400 -3000 3000 walk
input 340 TRIANGLE@1+8,SQUARE@18+8
wait 60
"""


def require(ok, message):
    if not ok:
        raise ValueError(message)


def run(args, world, frames, route=None, **extra):
    with tempfile.TemporaryDirectory(prefix="sly3-reports-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory,
                   LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_RANDSEED=str(args.seed), SLY2N_FASTDIALOG="1", SLY3_PLAYERTRACE=str(root / "player.csv"),
                   SLY3_COMBODBG="1", SLY3_TAKEDOWNPRINT="1", SLY2N_HITDEBUG="1", SLY3_EPMPRINT="1")
        if route:
            (root / "input.route").write_text(route, encoding="ascii")
            env["SLY2N_ROUTE"] = f"{root / 'input.route'}@0"
        env.update(extra)
        cmd = [args.exe, "--data-dir", args.data, "--user-dir", root / "user", "--frames", str(frames),
               "--headless", "--fixed-dt", "--no-mod-packages", "--world", world]
        log = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             timeout=300, text=True, errors="replace", check=True).stdout
        rows = []
        if (root / "player.csv").exists():
            with (root / "player.csv").open(newline="") as stream:
                rows = list(csv.DictReader(stream))
        return log, rows


def peaks(rows):
    z = [float(row["z"]) for row in rows]
    return [b for a, b, c in zip(z, z[1:], z[2:]) if a < b >= c]


def check_attacks(args):
    log, _ = run(args, "3:424", 1500, OPEN_ATTACK, SLY3_START="8120,1600,180,-2.8")
    require(re.findall(r"start def (\d+)", log)[:2] == ["7557", "7581"], "Triangle and the swing after it did not start")
    require(re.search(r"^hit3: guard \d+ hp \d+/40 ", log, re.M), "The attack missed the guard")
    print("Passed the Triangle attack in the open", flush=True)
    log, _ = run(args, "3:424", 900, SNEAK_ATTACK, SLY3_START="5895,2131,165,-0.2986", SLY2N_UNSEEN="1")
    require(re.findall(r"start def (\d+)", log) == ["7561"], "Triangle did not lift the guard while sneaking")
    require("takedown: event 0x2A6 " in log and re.search(r"^hit3: guard \d+ hp 0/40 .*knocked out", log, re.M),
            "The sneak attack did not knock the guard out")
    print("Passed the sneak attack", flush=True)


def check_pads(args):
    # The first drop is from above; the bounces after it repeat. A PS2 peak is the highest point of Sly's position.
    for name, world, start, peak in (("prologue", "35:4302", "4090,-965,2700,0", 3078.9),
                                     ("Venice", "3:424", "5900,6916,480,0", 1252.0)):
        _, rows = run(args, world, 500, SLY3_START=start)
        found = [z for z in peaks(rows) if z > float(rows[0]["z"]) + 50]
        require(len(found) >= 3, f"The {name} pad did not throw Sly")
        require(all(abs(z - peak) < 6 for z in found), f"The {name} pad threw Sly to {found}, not {peak}")
        print(f"Passed the {name} pad: " + ", ".join(f"{z:.1f}" for z in found), flush=True)


def check_chooser(args):
    for done, count in (("", 1), ("m0_jbintro", 2), ("m0_jbintro,m0_navigate,m0_climb", 3)):
        log, _ = run(args, "0", 200, SLY3_EPMDONE=done)
        require(re.search(rf"^epmenu3: oid \d+, episode {count} of {count} ", log, re.M),
                f"Expected {count} open episode(s) with [{done}] complete")
    print("Passed the new game's episode chooser", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--seed", type=int, default=100)
    options = parser.parse_args()
    options.exe, options.data = options.exe.resolve(strict=True), options.data.resolve(strict=True)
    check_attacks(options)
    check_pads(options)
    check_chooser(options)
