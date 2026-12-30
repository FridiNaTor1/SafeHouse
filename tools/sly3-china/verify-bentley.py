"""Native Bentley regression checks. Requires Pillow and one extracted PAL or USA installation."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

from PIL import Image, ImageStat

APPROACH = """after-warp 0
waittask 3565 1 2700
wait 95
aim 12 -2170 0 walk -
wait 26
"""
CASES = {
    "trigger": ("28:3562", 1140, "968,1005,1035,1070,1120", dict(SLY3_GADGETSLOTS="6", SLY3_GADGETS="1"),
                APPROACH + "input 180 L1@0+6,LY=255@28+20,L1@104+6\n"),
    "grapple": ("28:3562", 1620, "1005,1298,1303,1316,1320,1331,1339,1393,1424,1458,1476,1485,1505,1540,1580",
                dict(SLY3_GADGETSLOTS="13", SLY3_GRAPPLEPRINT="1", SLY2N_ROPEPRINT="2"), APPROACH +
                """input 250 L1@0+6,LY=255@28+20,L1@104+6,L1@231+6
point 195 1292 0 60 CROSS@99+5,CROSS@132+5
input 220 SQUARE@25+22,SQUARE@90+120
"""),
    "hover": ("28:3573", 318, "138,154,168,181,189,194,201,210,220,239",
              dict(SLY3_GADGETS="1", SLY2N_JUMPPRINT="25", SLY2N_SNDLOG="1", SLY2N_BENTLEYPRINT="0-5"),
              """after-warp 0
waittask 3576 1 1240
wait 100
aim 210 1450 0 run CROSS@15+6,CROSS@34+5,CROSS@49+5,CROSS@64+110
"""),
}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def verify(case, directory, renderer):
    log = (directory / "game.txt").read_text(errors="replace")
    require("save: none" in log, "expected a clean profile")
    require(("Renderer: Vulkan (chosen)" in log) == (renderer == "vulkan"),
            "requested renderer missing")
    require(not re.search(r"^route: .*(timeout|failed|invalid|unknown)|^jobend3: job \d+ state [5-9] ", log, re.M),
            "replay failure or job reset")
    require("route: completed at frame" in log, "incomplete route")

    def events(*ordered):
        cursor = 0
        for event in ordered:
            position = log.find(event, cursor)
            require(position != -1, f"missing event {event}")
            cursor = position + len(event)

    def pixels(frame, box):
        file = next(directory.glob(f"frame_{frame:06d}_*.png"), None)
        require(file, f"missing frame {frame}")
        with Image.open(file) as image:
            require(image.size == (960, 540), "unexpected render size")
            return image.crop(box).convert("RGB")

    def red(frame, box=(260, 145, 700, 390)):
        return ImageStat.Stat(pixels(frame, box)).mean[0]

    def count(frame, box, predicate):
        image = pixels(frame, box)
        return sum(predicate(*color) for color in image.getdata())

    if case in ("trigger", "grapple"):
        def arrow(frame):
            return count(frame, (433, 182, 610, 334), lambda r,g,b: r > 148 and r > 1.25*g and g > 1.3*b and g > 80)
        require(arrow(1005) > 4000, "throw indicator missing")
        if case == "trigger":
            events("gadget: bentley starts 7", "bentley: state 0 -> 14", "bentley: state 14 -> 0")
            require(arrow(1070) < 2800, "throw indicator did not disappear")
            return f"marker {arrow(1005)} pixels, released {arrow(1070)}"
        events("grapple3: 6623 grapple 1 -> 2", "rope 6655: end 0 = 6651 ", "rope 6655: end 1 = 6635 ",
               "rope mesh 6653 glob 0 t ", "202 vertices", "grapple3: 6623 grapple 2 -> 4",
               "grapple3: 6623 grapple 4 -> 5", "grapple3: 6623 grapple 5 -> 1",
               "rope 6655: end 0 = -1 ", "rope 6655: end 1 = -1 ", "grapple3: 6623 charge 1 -> 2",
               "grapple3: 6623 charge 2 -> 1", "grapple3: 6623 charge 1 -> 2", "grapple3: 6623 charge 2 -> 3",
               "grapple3: 6623 blows up", "grapple3: 6623 state 1 -> -1", "bentley: state 18 -> 0")
        lengths = re.findall(r"^rope 6655 t \S+ mode 2, .* length ([\d.]+)", log, re.M)
        require(lengths and max(map(float, lengths)) > 1500, "rope did not extend")
        ribbon = (480, 360, 485, 398)
        require(red(1303, ribbon) > red(1393, ribbon) + 20, "rope not visible")
        for frame in (1303, 1424, 1458, 1485, 1540):
            require(count(frame, (94, 160, 139, 356), lambda r,g,b: g > 1.35*r and g > 1.15*b and g > 42) > 2600,
                    f"missing HUD frame {frame}")
        require(red(1424) > red(1458) + 15 and red(1485) > red(1476) + 15 and red(1540) > red(1505) + 8,
                "red flash failed to turn on, cancel or repeat")
        return f"rope {max(map(float, lengths)):.1f}, HUD retained, warning/cancel/retry {red(1424):.1f}/{red(1458):.1f}/{red(1485):.1f}"

    require(log.count("jump: oid 25 kind 6 t ") == 3, "expected three boosts")
    require(log.count("sound: sfx 83 ") == 1, "expected one boost loop")
    events(" anim 707 ", " anim 708 ", " anim 709 ", "bentley: state 2 -> 0")
    motion = re.search(r"^bentley: frame 210 .* state 2 pos \S+ \S+ (\S+) vel \S+ \S+ (\S+) anim 709 ", log, re.M)
    require(motion, "missing hover phase")
    z, vz = map(float, motion.groups())
    require(80 < z < 96 and -740 < vz < -650, f"incorrect hover descent at frame 210, z={z} vz={vz}")
    flames = count(201, (330, 355, 598, 445), lambda r,g,b: r >= 220 and g > 145 and b < 100)
    require(flames > 300, "missing hover flames")
    return f"3 boosts, clips 707-709, one sound, z={z:.3f} vz={vz:.3f}, flames {flames} pixels"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--renderer", choices=("opengl", "vulkan"), default="opengl")
    args = parser.parse_args()
    exe, data = args.exe.resolve(strict=True), args.data.resolve(strict=True)
    require(sum((data / boot).is_file() for boot in ("SCES_534.09", "SCUS_974.64")) == 1, "expected one extracted region")
    args.output.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="bentley-", dir=args.output.resolve()))
    print(root, flush=True)
    failed = []
    for case, (world, frames, shots, options, inputs) in CASES.items():
        d = root / case
        d.mkdir()
        (d / "input.route").write_text(inputs)
        env = {k:v for k,v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE"))}
        env.update(dict.fromkeys(("HOME","TEMP","TMP","LOCALAPPDATA","APPDATA","XDG_CONFIG_HOME","XDG_CACHE_HOME","XDG_DATA_HOME"), str(d)))
        env.update(SDL_AUDIODRIVER="dummy", SLY2N_HIDDENWINDOW="1", SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1",
                   SLY2N_TRANSLOG="1", SLY3_TASKPRINT="1", SLY2N_GADGETPRINT="1", SLY3_JOBENDPRINT="1",
                   SLY2N_AUTOSAVEDIR=str(d/"writes"), SAFEHOUSE_CRASH_DIR=str(d/"crash"),
                   SLY2N_ROUTE=f"{d/'input.route'}@0", SLY2N_SHOTAT=shots, **options)
        with (d / "game.txt").open("wb") as file:
            run = subprocess.run([exe, "--data-dir", data, "--user-dir", d/"profile", "--headless", "--fixed-dt",
                                  "--frames", str(frames), "--no-mod-packages", "--world", world, "--renderer", args.renderer,
                                  "--size", "960x540"], cwd=d, env=env, stdout=file, stderr=subprocess.STDOUT, timeout=300)
        try:
            require(run.returncode == 0, f"game exit {run.returncode}")
            print(case, "PASS", verify(case, d, args.renderer), flush=True)
        except ValueError as exc:
            failed.append(case)
            print(case, "FAIL", exc, flush=True)
    if failed:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
