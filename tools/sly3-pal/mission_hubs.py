"""Check Venice's authored light blocks, the job pause action and the restored bridge.

Pass an executable and one or more extracted PAL/USA installation directories.
The checkpoint probe checks the springboard attachment and collision records.
For one installation, --guru-save PATH also resumes a Dark Caves completion
save from the title and drives Bentley from the hideout to the springboard.
The bounce, travel to the marker and start of Unleash the Guru use game logic.
"""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def play(exe, data, checkpoint, save=None):
    with tempfile.TemporaryDirectory(prefix="sly3-hubs-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        for name in ("APPDATA", "LOCALAPPDATA", "HOME", "USERPROFILE", "XDG_CONFIG_HOME",
                     "XDG_DATA_HOME", "XDG_CACHE_HOME"):
            env[name] = directory
        env.update(SDL_AUDIODRIVER="dummy", SLY2N_FASTDIALOG="1", SLY2N_AUTOLOAD="0",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY2N_RANDSEED="100", SLY3_MENULOG="1", SLY3_TASKPRINT="1", SLY3_CMOPTPRINT="1")
        if checkpoint == "8:1806":
            pad = 118809 if (data / "SCES_534.09").is_file() else 118803
            env.update(SLY2N_CIDLIST="0x5E@100", SLY2N_SOELIST=f"{pad}@100", SLY2N_PADDEBUG="1")
        if save is not None:
            (root / "Saves").mkdir()
            (root / "Saves" / "save2").write_bytes(save.read_bytes())
            # Keep the save's guard sequence for the on-foot route.
            env.pop("SLY2N_RANDSEED", None)
            route = Path(__file__).resolve().with_name("guru-bridge.route")
            env.update(SLY2N_ROUTE=str(route), SLY2N_SAVEPRINT="1", SLY2_NOMOVIE="1",
                       SLY2N_PADDEBUG="1", SLY2N_HZPRINT="10")
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--mods", root / "mods", "--no-mod-packages",
               "--world", checkpoint, "--frames", "13500" if save else "150", "--headless", "--fixed-dt"]
        if checkpoint == "3:2327":
            cmd.extend(["--press", "START@90+3"])
        return subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              env=env, cwd=root, text=True, errors="replace", timeout=150).stdout


def check(checkpoint, output, pal):
    if checkpoint in ("8:1806", "boot"):
        # The two regional records use different object IDs. A missing SMA prints
        # "no SMA" in place of "snap" even when the task itself was restored.
        expected = (120319, 120320, 120321) if pal else (120313, 120314, 120315)
        bridge = re.findall(r"task3: +sm 2621 n [23]: object (\d+) sm (\d+) goal (\d+) snap", output)
        if not bridge or tuple(map(int, bridge[-1])) != expected:
            raise ValueError(f"{checkpoint}: expected a restored bridge goal {expected}, got {bridge}")
        pad, target = (118809, 133743) if pal else (118803, 133737)
        if f"pad3 {pad}: launch pad, target {target}, aseg 30862," not in output:
            raise ValueError(f"{checkpoint}: missing bridge springboard target or animation")
        if checkpoint == "boot":
            # A launch message alone does not mean the actor actually took off.
            # Bentley rebounds once before steering to the upper ledge.
            launch = rf"pad3 {pad}: launch of 25 to 5585 4480 3290 "
            events = [r"game: start from a save .*slot 2\)", r"task3: state 1806 -> 1 ",
                      rf"pad3 {pad}: contact of 25 ", launch,
                      r"hz \d+ .* at 55\d\d\.\d+ 44\d\d\.\d+ 34\d\d\.\d+ floor -1 ",
                      launch, r"hz \d+ .* at [56]\d{3}\.\d+ 4\d{3}\.\d+ 30\d\d\.\d+ floor 1 ",
                      r"task3: state 1806 -> 2 \(state 1\)", r"route: completed at frame "]
            failure = re.search(r"route: (?:failed|timeout|.*setpos).*", output)
            if failure:
                raise ValueError(f"Bentley resume: {failure.group()}")
            for event in events:
                match = re.search(event, output)
                if not match:
                    raise ValueError(f"Bentley resume: missing or out of order {event}")
                output = output[match.end():]
            return
        # Other pads share this template. Match the one parented to the lift.
        instance = rf"{pad} cid 0x5E inworld 1 parent {expected[0]} "
        positions = re.findall(rf"cidlist {instance}pos ([-.\d]+) ([-.\d]+) ([-.\d]+)", output)
        if len(positions) != 1 or any(abs(float(p) - wanted) > 2
                                      for p, wanted in zip(positions[0], (5540, 4481, 2315))):
            raise ValueError(f"{checkpoint}: misplaced or absent bridge springboard {positions}")
        collision = re.search(rf"soelist {instance}[^\r\n]*", output)
        if not collision or not all(re.search(rf"\[tag {tag} id 0x0 st 10 r \d+\]", collision[0])
                                    for tag in (30865, 30852)):
            raise ValueError(f"{checkpoint}: missing or disabled springboard collision")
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
    parser.add_argument("--guru-save", type=Path, help="Dark Caves completion save for one edition")
    args = parser.parse_args()
    if args.guru_save and len(args.data) != 1:
        parser.error("--guru-save needs exactly one installation of the matching edition")
    for data in args.data:
        pal = (data / "SCES_534.09").is_file()
        if pal == (data / "SCUS_974.64").is_file():
            parser.error(f"Expected a single PAL or USA installation in {data}")
        for checkpoint in ("3:2327", "3:2141", "8:1806"):
            check(checkpoint, play(args.exe.resolve(strict=True), data.resolve(strict=True), checkpoint), pal)
            print(f"{data.name} {checkpoint} passed")
        if args.guru_save:
            check("boot", play(args.exe.resolve(strict=True), data.resolve(strict=True), "boot", args.guru_save), pal)
            print(f"{data.name} Bentley springboard and job marker passed after Continue")
