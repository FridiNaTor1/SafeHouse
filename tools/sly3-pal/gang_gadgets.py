"""Headless Sly 3 gang gadget regression. Run with a private executable and the PAL or USA data directory."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def check(ok, problem):
    if not ok:
        raise ValueError(problem)


def play(args, actor, slots, inputs, frames, **extra):
    with tempfile.TemporaryDirectory(prefix="sly3-gang-") as directory:
        root = Path(directory)
        route = root / "input.route"
        route.write_text(f"after-warp 0\ninput {frames - 10} {inputs}\n", encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory,
                   XDG_CACHE_HOME=directory, LOCALAPPDATA=directory, APPDATA=directory,
                   SLY2N_AUTOSAVEDIR=str(root / "Saves"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SDL_AUDIODRIVER="dummy", SLY2N_ROUTE=f"{route}@0", SLY2N_FIXEDDT="0.02",
                   SLY2N_FASTDIALOG="1", SLY2N_RANDSEED="100", SLY2N_GADGETPRINT="1",
                   SLY3_START="6381,3861,1155,0", SLY3_STARTOID=str(actor), SLY3_GADGETS="1",
                   SLY3_GADGETSLOTS=slots)
        env.update(extra)
        command = [args.exe, "--data-dir", args.data, "--user-dir", root, "--frames", str(frames),
                   "--headless", "--fixed-dt", "--no-mod-packages", "--world", "8"]
        log = subprocess.run(command, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             timeout=180, text=True, errors="replace", check=True).stdout
        check("route: completed" in log, f"Route interrupted for actor {actor}, inputs {inputs}")
        return log


def check_bentley(log):
    # The slot ids are Sly 3 ids. The ability log uses the original shared action ids.
    check(re.findall(r"gadget: bentley starts (\d+) ", log) == ["8", "34", "10"],
          "Unexpected action order for Size Destabilizer, Insanity Strike and Adrenaline Burst")
    check(re.findall(r"gadget: strike (\d+) clip (-?\d+)", log) == [("8", "374"), ("34", "377")],
          "Strike clips were not bound to the corresponding actions")
    check("apply aseg 693:" in log, "Adrenaline Burst used the fallback walk")


def check_murray(log):
    check(re.findall(r"gadget: murray starts (\d+) ", log) == ["14"],
          "Murray did not start Temporal Lock exactly once")
    check(log.count("gadget: murray Temporal Lock released t ") == 1, "Missing or duplicate activation")
    frozen = {}
    released = set()
    for guard, mode, time in re.findall(r"gadget: guard (\d+) mode (-?\d+) \(t ([\d.]+)\)", log):
        if mode == "14":
            frozen[guard] = float(time)
        elif guard in frozen and float(time) > frozen[guard]:
            released.add(guard)
    check(frozen and set(frozen) == released, "Temporal Lock did not freeze and release the same guards")


def check_binoc(log):
    states = re.findall(r"binoc 26: t ([\d.]+) state (-?\d+) -> (-?\d+) view 0 ", log)
    check([(a, b) for _, a, b in states] == [("-1", "0"), ("0", "1"), ("1", "2"), ("2", "-1")],
          f"Incomplete Murray binocucom sequence {states}")
    start, opened, closing, end = [float(t) for t, _, _ in states]
    check(start < opened < closing < end, f"Missing open or close animation {states}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    args.exe, args.data = args.exe.resolve(strict=True), args.data.resolve(strict=True)
    check_bentley(play(args, 25, "14,12,9", "L1@35+4,L2@110+4,R2@185+4", 250, SLY2N_APPLYDEBUG="693"))
    print("PASS Bentley strikes and Adrenaline Burst", flush=True)
    check_murray(play(args, 26, "22", "L1@35+4", 550))
    print("PASS Murray Temporal Lock", flush=True)
    # Remove Murray through Character before his normal release frame. The
    # same guards must thaw even though he no longer receives actor updates.
    swap = play(args, 26, "22", "L1@35+4,R1@110,SELECT@110,DOWN@112,CROSS@114,CROSS@116", 235,
                SLY2N_DEBUGMENUPRINT="1", SLY2N_PCOPT="debugkeys=1")
    check("character: Sly (was Murray)" in swap, "Character selection did not change from Murray to Sly")
    check_murray(swap)
    print("PASS changing characters during Temporal Lock", flush=True)
    check_binoc(play(args, 26, "", "R3@35+4,R3@115+4", 200, SLY2N_BINOCPRINT="1"))
    print("PASS Murray binocucom", flush=True)


if __name__ == "__main__":
    main()
