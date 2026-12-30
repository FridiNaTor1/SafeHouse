"""Exercise Sly 3's Player menu and read the actual health and power HUD counters."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def player_menu(frame, refill=False):
    # R1+Select opens the menu. Navigate to Player, choose Refill or toggle
    # Infinite, then close it with R1+Select. One released tick per press.
    buttons = ["DOWN"] * 6 + ["CROSS"]
    if refill:
        buttons += ["DOWN"] * 3
    buttons.append("CROSS")
    presses = [f"R1@{frame}", f"SELECT@{frame}"]
    for key in buttons:
        frame += 2
        presses.append(f"{key}@{frame}")
    return presses + [f"R1@{frame + 2}", f"SELECT@{frame + 2}"]


def check(exe, data, actor, world, settings):
    actions = player_menu(180, refill=True) + player_menu(335) + player_menu(490)
    with tempfile.TemporaryDirectory(prefix="sly3-gauges-") as work:
        root = Path(work)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(LOCALAPPDATA=work, APPDATA=work, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1", SLY2N_PCOPT="debugkeys=1",
                   SLY3_GAUGEPRINT="1", **settings)
        env["SLY2N_SETCOUNT"] = ("h=20@100;p=15@100;h=10@255;p=0@255;"
                                 "h=10@405;p=0@405;h=20@535;p=15@535")
        cmd = [exe, "--data-dir", data, "--user-dir", root / "profile", "--no-mod-packages",
               "--world", world, "--headless", "--fixed-dt", "--frames", "620",
               "--press", ",".join(actions)]
        result = subprocess.run(cmd, cwd=work, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, errors="replace",
                                timeout=150, check=True)

    log = result.stdout
    if log.count("debug menu: health and power refilled") != 1:
        raise ValueError(f"{actor}: did not select Refill exactly once")
    # Inspect settled states on either side of each change. A one-shot refill
    # cannot survive the next drain, and disabling Infinite must restore drains.
    events = re.findall(rf"gauge3 \d+ \(player {actor}\): .*? health ([\d.]+) / ([\d.]+)"
                        r" power ([\d.]+) / ([\d.]+)", log)
    stable = []
    for h, ht, p, pt in events:
        if h == ht and p == pt and (not stable or stable[-1] != (h, p)):
            stable.append((h, p))
    full = ("1.00", "1.00")
    spent = ("0.50", "0.15")
    expected = [full, spent, full, ("0.25", "0.00"), full, spent]
    if stable != expected or log.count("setcount frame ") != 8:
        raise ValueError(f"{actor}: expected {expected}, observed {stable}")
    print(f"PASS player {actor}: Refill, Infinite on/off, ordinary depletion")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    exe, data = args.exe.resolve(strict=True), args.data.resolve(strict=True)
    check(exe, data, 24, "35:4326", {})
    # Isolate each additional character in the Venice controller fixture.
    for player in (25, 26):
        check(exe, data, player, "3:424", {"SLY3_START": "8120,1600,180,-2.8",
                                         "SLY3_STARTOID": str(player)})
