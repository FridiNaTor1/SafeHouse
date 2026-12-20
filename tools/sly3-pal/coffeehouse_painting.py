"""Verify the third PAL coffeehouse clue under the lens and unlock its safe. Requires Pillow."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from PIL import Image

import replay


EXPECTED = (
    "flow: world 5 v_apt loaded ",
    "panel3: 15342: 3 dials, code 113,",
    "task3: state 2396 -> 1 ",
    "po current: 25",
    "viewer3: 140057 state -1 -> 0 (actor 25,",
    "po current: 140057",
    "viewer3: 140057 state 0 -> 1 (actor 25, triangle 0,",
    "panel3: 15342 mode 0 -> 2 ",
    "po current: 15342",
    "panel3: 15342 mode 2 -> 0 ",
    "po current: 25",
    "task3: state 2396 -> 2 ",
)


def check_picture(path, scale, under_lens):
    with Image.open(path) as picture:
        if picture.size != (1280 * scale, 720 * scale):
            raise ValueError(f"Unexpected capture size {picture.size}")
        pixels = picture.convert("RGB")

    # Sample inside the painted strokes and their gaps, in 720p coordinates.
    # Just checking for gold would also accept the unmasked windows underneath.
    if under_lens:
        rows = ((315, "101011"), (322, "101001"), (328, "101011"),
                (335, "101001"), (343, "101011"))
    else:
        rows = ((315, "000000"), (328, "001111"), (343, "000000"))
    for y, row in rows:
        for x, bit in zip((1000, 1010, 1020, 1030, 1036, 1045), row):
            red, green, blue = pixels.getpixel((x * scale, y * scale))
            if (red - blue > 32 and green - blue > 15) != (bit == "1"):
                raise ValueError(f"Clue stroke or gap missing at {x},{y}: {red, green, blue}")
    for x in (80, 1260):
        if max(pixels.getpixel((x * scale, 320 * scale))) > 5:
            raise ValueError("Painting extends outside the 4:3 canvas")
    if under_lens:
        red, green, blue = pixels.getpixel((1200 * scale, 320 * scale))
        if not (red > 200 and green > 100 and blue < 20):
            raise ValueError("Right edge of the magnifying glass is clipped")


def run(args, scale):
    route = Path(__file__).with_name("coffeehouse-painting.route").resolve()
    replay.check_inputs(route.read_text(encoding="ascii"))
    size = f"{1280 * scale}x{720 * scale}"
    with tempfile.TemporaryDirectory(prefix="sly3-coffeehouse-") as directory:
        root = Path(directory)
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_"))}
        # Start Bentley at the painting. Interaction, lens movement and dials use pad input only.
        env.update(LOCALAPPDATA=directory, APPDATA=directory, SDL_AUDIODRIVER="dummy",
                   SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
                   SLY3_START="-3380,4995,100,-1.57", SLY3_STARTOID="25", SLY3_START_SCRIPTS="1",
                   SLY2N_ROUTE=f"{route}@0", SLY2N_RANDSEED="100", SLY2_LANGUAGE="dutch",
                   SLY2N_SHOTEVERY=directory, SLY2N_SHOTAT="510,590", SLY2N_FASTDIALOG="1",
                   SLY2N_TRANSLOG="1", SLY3_TASKPRINT="1", SLY3_JOBENDPRINT="1",
                   SLY2N_POPRINT="1", SLY3_PANELPRINT="1", SLY3_VIEWERPRINT="1")
        # Windows can constrain even a hidden window to the monitor. Set the actual
        # render target explicitly and check the PNG dimensions, including at 4K.
        command = [args.exe.resolve(strict=True), "--data-dir", args.data.resolve(strict=True),
                   "--user-dir", root, "--frames", "1550", "--world", "5:2396",
                   "--size", "1280x720", "--internal-res", str(720 * scale),
                   "--headless", "--fixed-dt", "--no-mod-packages", "--renderer", args.renderer]
        result = subprocess.run(command, cwd=root, env=env, check=True, timeout=180, text=True,
                                errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        # A requested renderer can fall back to OpenGL after device creation
        # or when the executable was built without a shader compiler.
        # The Vulkan backend also prints "OpenGL:" for the emulated GL API.
        used_vulkan = "Renderer: Vulkan (" in result.stdout
        actual = "vulkan" if used_vulkan else "opengl"
        if args.renderer != "auto" and actual != args.renderer:
            raise ValueError(f"Requested {args.renderer}, ran on {actual}")
        replay.verify(result.stdout.splitlines(), EXPECTED)
        for frame, detail in ((590, "clue"), (510, "windows")):
            picture, = root.glob(f"frame_{frame:06}_*.png")
            if args.evidence:
                args.evidence.mkdir(exist_ok=True, parents=True)
                shutil.copyfile(picture, args.evidence / f"painting-{actual}-{size}-{detail}.png")
            check_picture(picture, scale, under_lens=detail == "clue")
        print(f"Passed PAL coffeehouse clue and safe at {size} ({actual})")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--renderer", choices=("auto", "vulkan", "opengl"), default="auto")
    parser.add_argument("--evidence", type=Path, help="Keep a copy of each full-resolution capture")
    args = parser.parse_args()
    for scale in (1, 3):
        run(args, scale)
