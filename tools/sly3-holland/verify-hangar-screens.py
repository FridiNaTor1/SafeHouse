"""Verify both live Hangar C feeds in a temporary game profile. Requires Pillow.

Pass an executable and an extracted PAL or USA data directory. The test samples
the small monitors, expands each side with the original controls, and checks
the rendered trap colours and motion within the two sewer views.
"""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from PIL import Image, ImageChops


EDITIONS = {
    "SCES_534.09": ("PAL", "f0a74251b4c13f9fa040565db7bef0439ff3cb7e"),
    "SCUS_974.64": ("USA", "5941b7877e6bf5dfb8acb2d04a3c5059367f385b"),
}
FRAMES = (720, 960, 1200, 1440, 1920)
SMALL = ((0, 0, 182, 128), (458, 0, 640, 128))
LEFT = ((0, 0, 425, 290), SMALL[1])
RIGHT = (SMALL[0], (215, 0, 640, 290))


def check_frames(root, output=None):
    images = {}
    for frame in FRAMES:
        shot, = root.glob(f"frame_{frame:06d}_*.png")
        if output:
            shutil.copyfile(shot, output / shot.name)
        with Image.open(shot) as im:
            width = round(im.height * 4 / 3)
            x = (im.width - width) // 2
            # The original 640 by 480 HUD canvas is centred even on widescreen.
            images[frame] = im.crop((x, 0, x + width, im.height)).convert("RGB").resize((640, 480), Image.Resampling.BOX)

    def verify(side, frame, area, later=None):
        image = images[frame].crop(area)
        pixels = image.width * image.height
        r, _, b = image.split()
        primary, secondary = (r, b) if side == "left" else (b, r)
        # Orange heating panels in the left tunnel and blue platforms on the right.
        colour = ImageChops.subtract(primary, secondary)
        coverage = sum(colour.histogram()[51:]) / pixels
        if coverage < 0.06:
            raise ValueError(f"{side} sewer missing at frame {frame}, coverage {coverage:.1%}")
        if later:
            motion = ImageChops.difference(image, images[later].crop(area)).convert("L")
            changed = sum(motion.histogram()[16:]) / pixels
            if changed < 0.01:
                raise ValueError(f"{side} feed stalled at frames {frame} and {later}, motion {changed:.1%}")
            print(f"{side} feed coverage {coverage:.1%}, motion {changed:.1%}")

    verify("left", 720, (10, 70, 139, 112))
    verify("right", 720, (488, 23, 630, 106))
    verify("left", 960, (38, 84, 340, 235), 1200)
    verify("right", 1440, (290, 58, 616, 237), 1920)


def run(args, root):
    exe, data = args.exe.resolve(strict=True), args.data.resolve(strict=True)
    region = next((region for name, (region, digest) in EDITIONS.items()
                   if (data / name).is_file() and hashlib.sha1((data / name).read_bytes()).hexdigest() == digest), None)
    if not region:
        raise ValueError("Expected the extracted PAL or USA retail game")
    print(region, args.renderer, args.size, hashlib.sha256(exe.read_bytes()).hexdigest())
    # Input times follow the two banks of the original defence tutorial.
    route = root / "hangar.route"
    skip = ",".join(f"CROSS@{frame}+5" for frame in range(10, 2600, 60))
    route.write_text(f"after-warp 0\nwaittask 3124 1 2600 {skip}\n"
                     "input 1500 LX=0@243+16,TRIANGLE@247+4,LX=0@481+16,SQUARE@485+4,"
                     "LX=0@601+16,CIRCLE@605+4,LX=0@663+16,TRIANGLE@667+4,"
                     "LX=255@748+16,TRIANGLE@752+4,LX=255@983+16,CIRCLE@987+4,"
                     "LX=255@1247+16,SQUARE@1251+4,LX=255@1323+16,CIRCLE@1327+4\n", encoding="ascii")
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_", "CANE_"))}
    env.update(LOCALAPPDATA=str(root), APPDATA=str(root), TMP=str(root), TEMP=str(root),
               SDL_AUDIODRIVER="dummy", SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1",
               SLY2N_ROUTE=f"{route}@0", SLY2N_SHOTAT=",".join(map(str, FRAMES)),
               SLY3_INSETPRINT="1", SLY3_TASKPRINT="1", SLY2N_TRANSLOG="1",
               SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"))
    command = [exe, "--data-dir", data, "--user-dir", root / "profile", "--headless", "--fixed-dt",
               "--world", "19:3122", "--frames", str(FRAMES[-1] + 1), "--no-mod-packages",
               "--renderer", args.renderer, "--size", args.size]
    result = subprocess.run(command, cwd=root, env=env, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True, errors="replace", timeout=240)
    log = result.stdout
    if result.returncode or "task3: state 3124 -> 1" not in log or "route: failed" in log:
        raise ValueError(f"Unable to reach the live defence, exit {result.returncode}\n{log[-900:]}")
    if "OpenGL: " not in log or ("SafeHouse Vulkan" in log) != (args.renderer == "vulkan"):
        raise ValueError(f"Could not verify renderer {args.renderer}")
    if args.output:
        args.output.mkdir(parents=True, exist_ok=True)
    check_frames(root, args.output)
    rows = re.findall(r"^inset3: (\d+) rect (\d+) (\d+) (\d+) (\d+) pos ([-.\d]+) ([-.\d]+) ([-.\d]+)", log, re.M)
    if len(rows) != len(FRAMES) * 2:
        raise ValueError(f"Expected two cameras per sample, got {len(rows)} camera draws")
    for i, expected in enumerate((SMALL, LEFT, LEFT, RIGHT, RIGHT)):
        pair = rows[2 * i:2 * i + 2]
        rects = tuple(sorted(tuple(map(int, row[1:5])) for row in pair))
        if rects != expected or pair[0][5:] == pair[1][5:]:
            raise ValueError(f"Unexpected cameras or viewports at frame {FRAMES[i]}: {pair}")
    print("Both independent views passed at all five sample frames")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--renderer", choices=("vulkan", "opengl"), required=True)
    parser.add_argument("--size", choices=("1280x720", "1280x960"), default="1280x720")
    parser.add_argument("--output", type=Path, help="Optional directory for the five images")
    with tempfile.TemporaryDirectory(prefix="sly3-hangar-") as directory:
        run(parser.parse_args(), Path(directory))
