"""Headless PAL character regressions. All writes go to temporary profiles.

The development start isolates each actor. A positioning aid places Bentley behind
a pickpocketable guard. Optional --venice-save runs the spin with scripts intact
from a copy of a post-recon Venice hideout save, using only controller input.
"""

import argparse
import csv
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile


STARTERS = sum(1 << item for item in (2, 3, 1, 5, 41, 17, 4, 7, 6))


def require(ok, message):
    if not ok:
        raise ValueError(message)


def run(args, actor, frames, buttons, save=None, **extra):
    with tempfile.TemporaryDirectory(prefix="pal-actions-") as directory:
        root = Path(directory)
        if save is not None:
            require(len(save) == 0x6808, "Unexpected PAL save size")
            (root / "Saves").mkdir()
            (root / "Saves/save1").write_bytes(save)
        route = root / "input.route"
        route.write_text(f"after-warp 0\n{buttons}\n", encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1", SLY2N_ROUTE=f"{route}@0",
                   SLY3_PLAYERTRACE=str(root / "player.csv"), SLY2N_DUMPSAVE=str(root / "dump"),
                   SLY3_COMBODBG="1", SLY2N_HITDEBUG="1")
        if actor is not None:
            env.update(SLY3_START="8120,1600,180,-2.8", SLY3_STARTOID=str(actor))
        env.update(extra)
        cmd = [args.exe, "--data-dir", args.data, "--user-dir", root, "--frames", str(frames),
               "--headless", "--fixed-dt", "--no-mod-packages", "--world", "3:424"]
        log = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             timeout=120, text=True, errors="replace", check=True).stdout
        require("disc: Europe v1.00 (SCES-53409)" in log, "Expected PAL SCES-53409")
        require(("save: none" if save is None else "flow: save loaded") in log, "Profile not loaded as expected")
        require("route: completed" in log and log.count("flow: world ") == 1, "Route interrupted")
        with (root / "player.csv").open() as stream:
            rows = list(csv.DictReader(stream))
        require(len(rows) == frames and all(int(row["oid"]) == (actor or 24) for row in rows), "Wrong actor")
        return log, rows, (root / "dump").read_bytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--venice-save", type=Path, help="Optional post-recon hideout checkpoint, read only")
    args = parser.parse_args()
    args.exe, args.data = args.exe.resolve(), args.data.resolve()

    log, _, fresh = run(args, 24, 260, "input 255 TRIANGLE@35+8,SQUARE@110+128")
    require(struct.unpack_from("<Q", fresh, 0x9C)[0] == STARTERS, "Wrong starter abilities")
    require(struct.unpack_from("<3i", fresh, 0x60) == (0, 0, 0), "Bentley slots should start empty")
    require(re.findall(r"start def (\d+)", log) == ["7557", "7581"], "Expected Triangle and a single swing")
    print("Passed fresh profile and Sly attacks", flush=True)

    legacy = bytearray(fresh)
    struct.pack_into("<Q", legacy, 0x9C, 1 << 8)
    struct.pack_into("<3i", legacy, 0x60, 6, 7, 8)
    struct.pack_into("<I", legacy, 0xAC, 73)
    _, rows, updated = run(args, 26, 160, "input 155 SQUARE@40+8,TRIANGLE@100+8", legacy)
    require(struct.unpack_from("<Q", updated, 0x9C)[0] == STARTERS | (1 << 8), "Missing purchase or starters")
    require(updated[0x60:0x6C] == legacy[0x60:0x6C] and updated[0xAC:0xB0] == legacy[0xAC:0xB0],
            "Legacy slots or coins changed")
    require([rows[i]["state"] for i in (38, 45, 93, 105, 150)] == ["0", "11", "0", "11", "0"],
            "Murray did not start and finish both attacks")
    print("Passed legacy profile and Murray attacks", flush=True)

    log, _, _ = run(args, 25, 150, "input 145 SQUARE@40+8,SQUARE@90+8", SLY3_FISHTEST="30,135,-1,36")
    require(len(re.findall(r"^hit: .*guard 19900 from 25 .*amount 5 ", log, re.M)) == 2 and
            re.findall(r"^hit3: guard 19900 hp (\d+)/100 ", log, re.M) == ["95", "90"], "Bentley missed")
    print("Passed Bentley hits and guard HP", flush=True)

    buttons = "input 425 SELECT@30+5,RIGHT@50+5,L1@70+4,TRIANGLE@105+1,L1@205+202"
    log, _, save = run(args, 25, 430, buttons, SLY3_FISHTEST="201,135,-1,65", SLY3_FISHPRINT="1")
    require(struct.unpack_from("<3i", save, 0x60) == (7, 0, 0), "Rod not assigned to L1 via Select")
    require(re.search(r"fishing: lure 2 .*?fishing: took \d+ from 19900 .*?fishing: state -1 ", log, re.S),
            "Magnet did not hook, retrieve and release")
    print("Passed Bentley gadget menu and pickpocket", flush=True)

    buttons = ("input 305 L1@30+5,CROSS@36+2,SQUARE@90+8,TRIANGLE@120+8,"
               "CROSS@150+6,SQUARE@156+5,L1@167+3,L1@220+5,CROSS@229+2,SQUARE@275+5")
    log, rows, _ = run(args, 24, 310, buttons, SLY3_GADGETSLOTS="38", SLY3_OUTFITPRINT="1", SLY2N_ASEGEVOWNER="24")
    # The change jump affects which side Sly's cane is on when Square is pressed.
    require(re.search(r"wears 1881 \(player 24\).*?clip 7939 owner 24 .*?wears -1 \(player 24\)", log, re.S),
            "Missing disguise, outfit jump or removal")
    require(log.count("start def ") == 1 and rows[274]["state"] == "23" and rows[274]["cdef"] in ("7579", "7581"),
            "Disguised attack or missing ground swing after removal")
    # The costume must swap on the clip's event in mid-air, even with a second
    # jump input. A zero-height change used to pass by applying the timed fallback.
    events = re.findall(r"^asegevfire t (\S+) clip 1878 owner 24 kind 11 n 1879 ", log, re.M)
    require(len(events) == 2 and log.count("the change's event 0x757") == 2, "Missing costume change event")
    for start, event in zip((29, 219), events):
        arc = rows[start:start + 50]
        height = max(float(row["z"]) for row in arc) - float(rows[start - 1]["z"])
        swap = min(arc, key=lambda row: abs(float(row["t"]) - float(event)))
        elapsed = float(event) - float(arc[0]["t"])
        require(0.20 < elapsed < 0.30 and 125 < height < 160 and swap["state"] == "3" and arc[-1]["state"] == "0",
                f"Bad costume change at frame {start} (height {height:.1f}, event {event})")
    require(rows[167]["state"] == "3" and rows[205]["state"] == "0", "Disguise jump failed to land")
    # A tap halfway into a normal jump cannot equip a disguise or queue one for landing.
    log, rows, _ = run(args, 24, 115, "input 110 CROSS@30+6,L1@47+3", SLY3_GADGETSLOTS="38", SLY3_OUTFITPRINT="1")
    require(rows[47]["state"] == "3" and rows[100]["state"] == "0", "Missing jump or landing")
    require("wears 1881 (player 24)" not in log and "the change's event 0x757" not in log,
            "Mid-air costume request was accepted")
    print("Passed ground costume changes, blocked airborne changes and attack after removal", flush=True)

    if args.venice_save:
        route = ("wait 90\ninput 273 CROSS@2,CROSS@65,CROSS@142,CROSS@228\nwait 240\n"
                 "input 195 TRIANGLE@35+4,SQUARE@60+120")
        log, _, _ = run(args, None, 810, route, args.venice_save.read_bytes())
        require(re.findall(r"start def (\d+)", log) == ["7557", "7551"] and "def 7551 clip 8242" in log,
                "Sly did not chain Triangle into the level-one spin")
        print("Passed Venice hideout and Sly spin with scripts")
    else:
        print("Skipped optional Venice hideout spin without --venice-save")


if __name__ == "__main__":
    main()
