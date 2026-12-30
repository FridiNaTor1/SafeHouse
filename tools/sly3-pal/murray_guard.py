"""Murray's Outback combos from isolated PAL starts near two patrols."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def fight(exe, data, buttons, kangaroo=False):
    with tempfile.TemporaryDirectory(prefix="sly3-murray-") as tmp:
        root = Path(tmp)
        route = root / "input.route"
        route.write_text(f"after-warp 0\ninput 310 {buttons}\n", encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(SLY2_LANGUAGE="dutch", SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100",
                   SLY3_START="6381,3861,1155,0", SLY3_STARTOID="26", SLY2N_ROUTE=f"{route}@0",
                   SLY2N_HITDEBUG="1", SLY2N_CARRYPRINT="1", SLY2N_POCKETPRINT="1",
                   SLY2N_AUTOSAVEDIR=str(root / "Saves"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SDL_AUDIODRIVER="dummy")
        if kangaroo:
            env.update(SLY3_START="1632,-2127,803,1.748", SLY2N_FIXEDDT="0.02")
        command = [exe, "--data-dir", data, "--user-dir", root, "--frames", "270",
                   "--headless", "--fixed-dt", "--no-mod-packages", "--world", "8"]
        return subprocess.run(command, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, errors="replace", timeout=150, check=True).stdout


def check(exe, data):
    uppercut = "TRIANGLE@35+5"
    for guard in (46470, 119113):
        log = fight(exe, data, uppercut, kangaroo=guard == 119113)
        changes = re.findall(rf"launch state: t ([\d.]+) guard {guard} owner 26 state (\S+)", log)
        states = {change: float(t) for t, change in changes}
        if not {"2->3", "3->-1"} <= states.keys() or not 0 < states["3->-1"] - states["2->3"] < 1:
            raise ValueError(f"{guard} failed to get up after landing, {changes}")
    for frame in (61, 97):
        log = fight(exe, data, uppercut + f",CIRCLE@{frame}+4,CIRCLE@200+4")
        if "phase 2 state 4" not in log or log.count("pocket 46470: take 0 ") != 1:
            raise ValueError(f"Pickup or shake failed after Circle at {frame}")
    log = fight(exe, data, uppercut + ",SQUARE@61+4")
    if "state -1->0 move 0 hp 80" not in log or not re.search("hit3: guard 46470 hp 0/100 .* -> knocked out", log):
        raise ValueError("The follow-up did not knock out the airborne guard")
    log = fight(exe, data, "SQUARE@35+5")
    if "hit3: guard 46470 hp 80/100" not in log or "-> knocked out" in log:
        raise ValueError("An ordinary Square punch must keep its normal damage")
    print("PASS two landings, air and ground pickups, pocket rewards, juggling punch and regular punch")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    check(args.exe.resolve(strict=True), args.data.resolve(strict=True))
