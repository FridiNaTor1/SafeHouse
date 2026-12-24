"""Replay PAL Pirates pickpocket rewards with isolated profiles and the prize script active.

The positioning aids place guards within reach. The normal cane, magnet and
shake events remove each pocket entry. Use --evidence DIR for the PNGs and logs.
"""

import argparse
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def check(args, name, actor, loot, mesh, grip, shot, route, **settings):
    with tempfile.TemporaryDirectory(prefix="pal-prize-") as directory:
        root = Path(directory)
        path = root / "input.route"
        path.write_text(f"after-warp 0\n{route}\n", encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2_LANGUAGE="dutch", SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100",
                   SLY2N_ROUTE=f"{path}@0", SLY2N_UNSEEN="1", SLY2N_PICKUPPRINT="1",
                   SLY2N_POCKETPRINT="1", SLY2N_INTERPRINT="1", SLY2N_OPTWATCH="185,880,965",
                   SLY2N_SCENEOID="8491", SLY2N_SHOTAT=str(shot))
        env.update(settings)
        cmd = [args.exe, "--data-dir", args.data, "--user-dir", root, "--frames", str(shot + 170),
               "--headless", "--fixed-dt", "--no-mod-packages", "--world", "31:424", "--size", "800x450"]
        log = subprocess.run(cmd, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             text=True, errors="replace", timeout=150, check=True).stdout
        image = next(root.glob(f"frame_{shot:06}_*.png"), None)
        if args.evidence:
            args.evidence.mkdir(parents=True, exist_ok=True)
            (args.evidence / f"{name}.log").write_text(log, encoding="utf-8")
            if image:
                shutil.copyfile(image, args.evidence / f"{name}.png")
        for expected in ("disc: Europe v1.00 (SCES-53409)", f"pickup 8491: loot id {loot} ",
                         f"reach hold 8491: end 752 parent {actor} ", f"option 880 of {actor}: <t31>",
                         "option 185 of 8491:", "option 965 of 8491:"):
            if expected not in log:
                raise ValueError(f"{name} missing {expected}")
        # Actor-local target at the end of clip 751's grab. Without the grip mask
        # Sly and Bentley still hold the mesh, but at the wrist or below the hand.
        position = re.search(r"reach grab local 8491: ([-.\d]+) ([-.\d]+) ([-.\d]+)", log)
        if not position or not math.dist(tuple(map(float, position.groups())), grip) < 2:
            raise ValueError(f"{name} grab target outside the expected grip")
        if not image or not re.search(rf"sceneoid 8491 .* in 1 .* [1-9]\d* shown, .* {mesh}\+", log):
            raise ValueError(f"{name} prize mesh {mesh} missing from rendered scene")
        if log.count("pickup 8491: collected") != 1:
            raise ValueError(f"{name} should collect the prize exactly once")
        print(f"PASS {name} held and collected loot {loot}, mesh {mesh}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--evidence", type=Path)
    args = parser.parse_args()
    args.exe = args.exe.resolve(strict=True)
    args.data = args.data.resolve(strict=True)
    check(args, "Sly", 24, 1277, 8533, (30, 1, 132), 610, "wait 80\n" + "pocket 46739 250\n" * 4 + "wait 220",
          SLY3_START="8120,1600,180,-2.8", SLY3_STARTOID="24", SLY3_START_SCRIPTS="1")
    # Unlock both characters in the hideout. Move the hooked guard out and back
    # for each pull, letting the real rod handle all three takes.
    check(args, "Bentley", 25, 1276, 8536, (81, -44, 76), 820, "input 925 LEFT@40+3,CROSS@100+3,L1@407+501",
          SLY2N_F6AT="1", SLY2N_RANDSEED="101", SLY3_GADGETSLOTS="7", SLY3_FISHTEST="370,135,3,7",
          SLY2N_SETPOS="464:56253=4360 2520 1589;507:56253=4676 3012 1589;552:56253=4360 2520 1589;"
                       "592:56253=4785 3200 1589;637:56253=4360 2520 1589")
    # Rendering the hideout consumes random draws before the guards spawn.
    check(args, "Murray", 26, 1283, 8517, (5, -60, 162), 685,
          "input 825 RIGHT@40+3,CROSS@100+3,TRIANGLE@362+5,CIRCLE@388+4,"
          "CIRCLE@492+4,CIRCLE@542+4,CIRCLE@592+4",
          SLY2N_F6AT="1", SLY2N_SETPOS="359:46470=4754 1215 1134", SLY2N_SHOTAT="73,137,231,350,685")
