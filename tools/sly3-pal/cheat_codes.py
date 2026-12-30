"""Verify PAL cheat input, feedback and effects with disposable player profiles."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def run(exe, data, world, frames, buttons, code, sound, expected, extra=()):
    paused = world != "0"
    first = 165 if paused else 400
    inputs = ["START@90+3"] if paused else []
    inputs.extend(f"{button}@{first + 10 * i}+3" for i, button in enumerate(buttons.split()))
    with tempfile.TemporaryDirectory(prefix="sly3-cheat-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2_LANGUAGE="dutch", SLY3_EPMPRINT="1", SLY2N_CHEATLOG="1", SLY2_NOMOVIE="1",
                   SLY2N_TRANSLOG="1", SLY3_MENULOG="1", SLY2N_AUTOSAVEDIR=str(root / "writes"),
                   SAFEHOUSE_CRASH_DIR=str(root / "crash"))
        if ":" in world:
            env.update(SLY3_TASKPRINT="1", SLY3_CHALPRINT="1")
        if world == "21:1807":
            env["SLY2N_EVENTPRINT"] = "1"
        elif ":" in world:
            env["SLY2N_FASTDIALOG"] = "1"
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", str(frames), "--world", world,
               "--headless", "--fixed-dt", "--no-mod-packages", "--press", ",".join([*inputs, *extra])]
        log = subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             env=env, cwd=root, text=True, errors="replace", timeout=150).stdout
    outcomes = re.findall(r'^cheat: "([^"]+)" .*?\(sound (0x[0-9A-F]+)\)', log, re.M)
    if outcomes != [(code, sound)]:
        raise ValueError(f"{world} {code}: unexpected feedback {outcomes}")
    pos = 0
    for marker in ("disc: Europe v1.00 (SCES-53409)", "save: none", *expected, f"{frames} frames:"):
        index = log.find(marker, pos)
        if index < 0:
            raise ValueError(f"{world} {code}: missing {marker}")
        pos = index + len(marker)
    loads = sum(marker.startswith("flow: world ") for marker in expected)
    if log.count("flow: world ") != loads or log.count("flow: transition to world ") != loads:
        raise ValueError(f"{world} {code}: unexpected world change")
    print(f"Passed {world} {code} ({sound})", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    args = parser.parse_args()
    exe, data = args.exe.resolve(strict=True), args.data.resolve(strict=True)
    menu = ("flow: world 0 dvd_menu loaded", "episode 1 of 1 (")
    run(exe, data, "0", 820, "R1 UP UP R1 R1 DOWN", "Every episode open", "0x34",
        (*menu, "applied (sound 0x34)", "state 4 -> 2 (episode 2,", "state 4 -> 2 (episode 3,"),
        ("DOWN@565+4", "DOWN@687+4"))
    run(exe, data, "0", 656, "R1 RIGHT DOWN RIGHT R1 RIGHT", "Episode 1 (Venice)", "0x34",
        (*menu, "episode 3 Venice started from the chooser", "applied (sound 0x34)", "flow: world 3 v_ext loaded"))
    run(exe, data, "3", 410, "LEFT R2 RIGHT L1 R2 L1", "Job 1825", "0x7E",
        ("flow: world 3 v_ext loaded", "menu: pause entries", "Complete this part of the episode first"))
    run(exe, data, "3:2327", 410, "LEFT R2 RIGHT L1 R2 L1", "Job 1825", "0x34",
        ("flow: world 3 v_ext loaded", "task3: state 1825 -> 3", "menu: pause entries",
         "applied (sound 0x34)", "flow: movie 345 skipped (headless", "flow: world 0 dvd_menu loaded"))
    run(exe, data, "21:1807", 410, "R1 R1 RIGHT DOWN DOWN RIGHT", "Dogfight plane", "0x34",
        ("flow: world 21 h_dogfight loaded", "menu: pause entries", "event 5 of 95697 (cid 0x52)",
         "applied (sound 0x34)"))
    run(exe, data, "37:4518", 410, "LEFT L2 L1 L2 R2 RIGHT", "Job 1841", "0x34",
        ("flow: world 37 m_vault loaded", "task3: state 1841 -> 3", "menu: pause entries",
         "challenge3: start 4228 (mode 1 job 4327 world 35 task 1841", "applied (sound 0x34)",
         "flow: world 35 m_ext loaded", "task3: activate 1841 -> 4 (state 1)"))


if __name__ == "__main__":
    main()
