"""Verify both Binocucom portraits before and after unloading mid-call. Requires Pillow."""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from PIL import Image


def check_picture(path):
    with Image.open(path) as frame:
        if frame.size != (640, 360):
            raise ValueError(f"Unexpected capture size {frame.size}")
        picture = frame.convert("RGB")
    # Inside the purple panels, clear of the rims and dialogue. A binding can
    # succeed but still display a cleared texture if the HUD resizes it.
    bentley = picture.crop((114, 180, 181, 255))
    sly = picture.crop((474, 199, 532, 254))
    green = sum(g > 90 and g > b + 15 for _, g, b in bentley.getdata())
    grey = sum(r >= 100 and g >= 80 and b >= 55 for r, g, b in sly.getdata())
    if green < 300 or grey < 500:
        raise ValueError(f"{path.name}: missing portrait pixels (Bentley {green}, Sly {grey})")


def check_trace(trace):
    loads = trace.split("flow: world 16 h_hotel loaded ")
    if len(loads) != 3 or "warpworld 16:2985 (frame 505)" not in loads[1]:
        raise ValueError("Expected a second hotel load during the first call")
    for index, log in enumerate(loads[1:], 1):
        if "binocucom open (actor 24, speaker 25)" not in log:
            raise ValueError(f"Load {index}: missing Sly/Bentley call")
        for camera, actor in (("304", 25), ("305", 24)):
            taken = re.findall(rf"rtgt bind id 0x{camera} .* parent {actor}\) taken ([01]) player 24", log)
            if not taken or "0" in taken:
                raise ValueError(f"Load {index}: portrait camera 0x{camera} unavailable")


def replay(args):
    with tempfile.TemporaryDirectory(prefix="sly3-portraits-") as directory:
        root = Path(directory)
        route = root / "reload.route"
        # A debug world reload while the dialogue is open bypasses its closing
        # keys. In-place restarts follow a different path and keep the actors.
        route.write_text("after-warp 0\nwait 505\nwarpworld 16:2985\nwait 800\n", encoding="ascii")
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE", "XDG_"))}
        for key in ("USERPROFILE", "HOME", "TEMP", "TMP", "LOCALAPPDATA", "APPDATA",
                    "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "SAFEHOUSE_CRASH_DIR"):
            env[key] = directory
        env.update(SDL_AUDIODRIVER="dummy", SLY2N_HIDDENWINDOW="1", SLY2N_RANDSEED="100",
                   SLY2N_FASTDIALOG="1", SLY2N_ROUTE=f"{route}@0", SLY2N_AUTOSAVEDIR=str(root / "writes"),
                   SLY2N_TRANSLOG="1", SLY3_SCPTPRINT="1", SLY2N_RTGTBIND="1",
                   SLY2N_SHOTAT="490,1050", SLY3_QUALITY_TRACE="1")
        cmd = [args.exe.resolve(), "--data-dir", args.data.resolve(), "--user-dir", root / "profile",
               "--headless", "--fixed-dt", "--frames", "1053", "--world", "16:2985",
               "--renderer", args.renderer, "--size", "640x360", "--upscale", "1" if args.fsr else "0"]
        if args.shader_mods:
            # Only copy an already granted engine into this disposable profile.
            mods = root / "Mods"
            for part in ("Packages/shader-engine", "ShaderPacks/venice-weather"):
                shutil.copytree(args.shader_mods / part, mods / part)
            grant = Path(".slyforge/grants/shader-engine.json")
            (mods / grant).parent.mkdir(parents=True)
            shutil.copyfile(args.shader_mods / grant, mods / grant)
            (mods / ".slyforge/shader-engine.json").write_text(
                '{"selected":"venice-weather","watch":false}', encoding="ascii")
            cmd += ["--mods", mods]
        else:
            cmd += ["--no-mod-packages"]
        result = subprocess.run(cmd, cwd=root, env=env, check=True, timeout=300, text=True,
                                errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        trace = result.stdout
        if ("Renderer: Vulkan (" in trace) != (args.renderer == "vulkan"):
            raise ValueError("Unexpected renderer")
        if args.fsr and " fsr=1 " not in trace:
            raise ValueError("FSR unavailable")
        if args.shader_mods and "studio-v2: active id=venice-weather " not in trace:
            raise ValueError("Venice Weather was not activated")
        check_trace(trace)
        for number in (490, 1050):
            frame, = root.glob(f"frame_{number:06}_*.png")
            check_picture(frame)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--renderer", choices=("opengl", "vulkan"), default="opengl")
    parser.add_argument("--fsr", action="store_true", help="Render the scene below the native HUD resolution")
    parser.add_argument("--shader-mods", type=Path, help="Mods folder with a granted Shader Engine and Venice Weather")
    replay(parser.parse_args())
    print("Both portraits visible before and after world reload")
