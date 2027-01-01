"""Check Venice's authored light blocks, the job pause action and the restored bridge.

Pass an executable and one or more extracted PAL/USA installation directories.
These short checkpoint probes do not play through a mission or test collisions.
"""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def play(exe, data, checkpoint):
    with tempfile.TemporaryDirectory(prefix="sly3-hubs-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        for name in ("APPDATA", "LOCALAPPDATA", "HOME", "USERPROFILE", "XDG_CONFIG_HOME",
                     "XDG_DATA_HOME", "XDG_CACHE_HOME"):
            env[name] = directory
        env.update(SDL_AUDIODRIVER="dummy", SLY2N_FASTDIALOG="1", SLY2N_AUTOLOAD="0",
                   SLY2N_AUTOSAVEDIR=str(root / "saves"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_RANDSEED="100", SLY3_MENULOG="1", SLY3_TASKPRINT="1", SLY3_CMOPTPRINT="1")
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--mods", root / "mods", "--no-mod-packages",
               "--world", checkpoint, "--frames", "150", "--headless", "--fixed-dt"]
        if checkpoint == "3:2327":
            cmd.extend(["--press", "START@90+3"])
        return subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              env=env, cwd=root, text=True, errors="replace", timeout=150).stdout


def check(checkpoint, output):
    if checkpoint == "8:1806":
        # The two regional records use different object IDs. A missing SMA prints
        # "no SMA" in place of "snap" even when the task itself was restored.
        expected = (120319, 120320, 120321) if "SCES-53409" in output else (120313, 120314, 120315)
        bridge = re.findall(r"task3: +sm 2621 n [23]: object (\d+) sm (\d+) goal (\d+) snap", output)
        if not bridge or tuple(map(int, bridge[-1])) != expected:
            raise ValueError(f"{checkpoint}: expected a restored bridge goal {expected}, got {bridge}")
        return
    condition = 22 if checkpoint == "3:2327" else 23
    task = checkpoint.split(":")[1]
    if not re.search(rf"cmopt keys job -?\d+ task {task} -> .*?\(cond {condition}\)", output):
        raise ValueError(f"{checkpoint}: expected Venice condition {condition}")
    if checkpoint == "3:2327":
        menus = re.findall(r"menu: pause entries([^\r\n]*)", output)
        if not menus or "0x7B" not in menus[-1].split():
            raise ValueError(f"{checkpoint}: missing Abandon Job on active mission")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path, nargs="+")
    args = parser.parse_args()
    for data in args.data:
        for checkpoint in ("3:2327", "3:2141", "8:1806"):
            check(checkpoint, play(args.exe.resolve(strict=True), data.resolve(strict=True), checkpoint))
            print(f"{data.name} {checkpoint} passed")
