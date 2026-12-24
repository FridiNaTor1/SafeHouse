"""Verify the PAL and USA prologue lift conversation with off-screen captures (Pillow).

Replay the approach from boot. Starting directly at 35:4289 starts the
dialogue without placing Sly on the pipe above the two speakers.
"""

import argparse
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile

from PIL import Image, ImageStat

import replay


HERE = Path(__file__).resolve().parent
# Zero-based simulation frames. The screenshot counter starts at one.
PAL = {16799: 820, 17439: 822, 17487: 822, 17799: 824, 18099: 825}
USA = {16992: 823, 17648: 825, 17696: 825, 18109: 827, 18359: 828}


def check_scene(log, samples, usa):
    first = 823 if usa else 820
    lines = log.splitlines()
    replay.verify(lines, (
        "flow: world 35 m_ext loaded ", "exec 4297 [41] 55 holdfx", "exec 4297 [42] 55 holdfx",
        *(f"dialog {line}" for line in range(first, first + 7)),
        "exec 4297 [211] 56 releasefx", "task3: state 1800 -> 2 ",
        "scpt3: release proxy 15284 instance 24747", "scpt3: release proxy 15285 instance 9137",
    ), usa=usa)
    starts = {}
    for i, event in enumerate(lines):
        match = re.fullmatch(r"scpt3: frame (\d+) dialog (\d+)", event)
        if not match:
            continue
        frame, line = map(int, match.groups())
        if not first <= line < first + 7:
            continue
        speaker = 9137 if (line - first) % 2 == 0 else 24747
        # BindDialogTargets logs the live speaker and its five state
        # machines before SCPT logs the line. Target 3 is the actor itself.
        if not re.fullmatch(rf"talk: speaker class \S+: {speaker}", lines[i - 2]):
            raise ValueError(f"Wrong speaker for line {line}, expected {speaker}")
        targets = re.fullmatch(r"talk: speaker -?\d+ targets (.+) \(t [\d.]+\)", lines[i - 1])
        pointers = targets[1].replace(" - ", " ").split() if targets else []
        if len(pointers) != 5 or not all(int(value, 16) for value in pointers):
            raise ValueError(f"Missing animation target for speaker {speaker}, line {line}")
        if line in starts:
            raise ValueError(f"Repeated line {line}")
        starts[line] = frame
    for frame, line in samples.items():
        if not starts.get(line, math.inf) <= frame < starts.get(line + 1, -1):
            raise ValueError(f"Frame {frame} is outside line {line}, check the replay timing")


def check_pose(log, samples):
    # Measure distances to the actor's own centre. Both the lift's ascent
    # and the guard's scripted turn would move even a completely rigid pose.
    poses = {frame: {} for frame in samples}
    actors = set()
    for line in log.splitlines():
        if not line.startswith("xfdump "):
            continue
        fields = line.split()
        if fields[2] != "24747" or int(fields[1]) not in poses:
            continue
        frame, joint = int(fields[1]), int(fields[5].rstrip(":"))
        actors.add(fields[3])
        pos = tuple(map(float, fields[11:14]))
        if not all(map(math.isfinite, pos)):
            raise ValueError(f"Invalid pose at frame {frame}, record {joint}")
        poses[frame][joint] = pos
    if len(actors) != 1:
        raise ValueError(f"Expected one live elephant, found {len(actors)}")
    for frame, pose in poses.items():
        if not {2, 31, 74, 76} <= pose.keys():
            raise ValueError(f"Incomplete elephant pose at frame {frame}")
    # The upper body and both arm joints move between listening and
    # responding. Leave room for the blend and transform rounding.
    for joint in (31, 74, 76):
        distances = [math.dist(pose[2], pose[joint]) for pose in poses.values()]
        if distances[-1] - distances[0] < 20:
            raise ValueError(f"Missing elephant gesture at record {joint}: {distances}")
        print(f"Elephant record {joint}, distances from centre", *(f"{d:.1f}" for d in distances))


def teeth_span(image):
    # Dr. M faces the camera during the long speech. Both shots avoid the
    # passing lift beams. Count rows with several pale yellow teeth pixels
    # to ignore isolated highlights and tolerate rasterisation differences.
    pixels = image.convert("RGB").load()
    rows = []
    for y in range(360, 388):
        samples = (pixels[x, y] for x in range(450, 488))
        if sum(r > 60 and g > 50 and g > 1.65 * b and 0.8 * g < r < 1.3 * g
               for r, g, b in samples) >= 3:
            rows.append(y)
    if len(rows) < 3:
        raise ValueError("Dr. M's teeth were not visible during the long speech")
    return rows[0], rows[-1] - rows[0] + 1


def check_frames(root, samples):
    speech = min(samples.values()) + 2
    mouth = []
    for frame, line in samples.items():
        files = list(root.glob(f"frame_{frame + 1:06d}_t*.png"))
        if len(files) != 1:
            raise ValueError(f"Expected one capture for frame {frame + 1}, got {len(files)}")
        path = files[0]
        with Image.open(path) as image:
            if image.size != (640, 480) or ImageStat.Stat(image.convert("L")).stddev[0] < 5:
                raise ValueError(f"Wrong size or blank frame: {path}")
            if line == speech:
                mouth.append(teeth_span(image))
    (top1, wide), (top2, narrow) = mouth
    if abs(top1 - top2) > 4 or wide - narrow < 6:
        raise ValueError(f"Dr. M's mouth did not visibly close during the long speech: {mouth}")
    print(f"Dr. M, line {speech}, visible teeth span {wide} to {narrow} pixels")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--renderer", choices=("auto", "opengl", "vulkan"), default="auto")
    args = parser.parse_args()
    exe, data = args.exe.resolve(strict=True), args.data.resolve(strict=True)
    usa = (data / "SCUS_974.64").is_file()
    if usa == (data / "SCES_534.09").is_file():
        parser.error("Expected one extracted Sly 3 Europe or USA installation")
    edition = "USA" if usa else "PAL"
    samples = USA if usa else PAL
    route = HERE / ("kaine-camera-usa.route" if usa else "kaine-camera.route")
    replay.check_inputs(route.read_text(encoding="utf-8-sig"))
    with tempfile.TemporaryDirectory(prefix="sly3-lift-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_", "CANE_"))}
        env.update(HOME=directory, XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory, XDG_CACHE_HOME=directory)
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_HIDDENWINDOW="1", SLY2_LANGUAGE="english" if usa else "dutch", SLY2N_ROUTE=f"{route}@0",
                   SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1", SLY2N_TRANSLOG="1", SLY3_TASKPRINT="1",
                   SLY3_SCPTPRINT="1", SLY2N_TALKPRINT="1", SLY2N_AUTOSAVEDIR=str(root / "writes"),
                   SLY2N_XFDUMP="24747@" + ",".join(map(str, samples)),
                   SLY2N_SHOTAT=",".join(str(f + 1) for f in samples), SAFEHOUSE_CRASH_DIR=str(root / "crash"))
        cmd = [exe, "--data-dir", data, "--user-dir", root, "--frames", "20100" if usa else "19450", "--headless",
               "--fixed-dt", "--no-mod-packages", "--world", "boot", "--size", "640x480", "--renderer", args.renderer]
        log = subprocess.run(cmd, check=True, cwd=root, env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, text=True, errors="replace", timeout=360,
                             creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)).stdout
        # Vulkan also emits an OpenGL compatibility string. Check the actual
        # device in case the requested renderer fell back during startup.
        device = re.search(r"^OpenGL: (.+) / (.+)$", log, re.M)
        if not device:
            raise ValueError("Missing renderer device")
        backend = "vulkan" if "SafeHouse Vulkan" in device[2] else "opengl"
        if args.renderer not in ("auto", backend):
            raise ValueError(f"Expected {args.renderer}, got {backend}")
        print(f"{edition} lift on {backend}, {device[1]}")
        check_scene(log, samples, usa)
        check_pose(log, samples)
        check_frames(root, samples)
    print(f"Passed {edition} lift conversation, elephant pose and Dr. M's mouth movement")


if __name__ == "__main__":
    main()
