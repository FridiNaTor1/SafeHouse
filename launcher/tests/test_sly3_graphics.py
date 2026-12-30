#!/usr/bin/env python3
"""Replay the launcher's Graphics tab in a new disposable portable profile.

python -B launcher/tests/test_sly3_graphics.py path/to/safehouse.exe new-folder
Use --language nl --scale 1.5 for the small Dutch layout. No game files needed.
"""

import argparse
import configparser
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess


SEED = """[Sly 3 Quality]
Preset = Medium
Render Scale = 135
Mip Bias = -2
Max Mip Level = 8
Future = unchanged
[Graphics]
Internal Resolution = 2160
Anti-Aliasing = 16x
Draw Distance = 3
Fast Shadows = On
Long Shadows = Off
Outline Thickness = 25
[Display]
Upscaling = Off
Upscaling Preset = Performance
Upscaling Sharpness = 40
[SlyForge Shaders]
Bloom = 75
[Other]
Keep = unchanged
"""
QUALITY = "Sly 3 Quality"
BEFORE = "Sly 3 Previous Custom"
PRESET = "right,down"
DETAILS = PRESET + ",down,a,w,w,w"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("launcher", type=Path)
    parser.add_argument("output", type=Path, help="new directory for the portable copy and screenshots")
    parser.add_argument("--scale", type=float, default=1.0, choices=(1.0, 1.25, 1.5))
    parser.add_argument("--language", default="en", choices=sorted(f.stem for f in
                                    (Path(__file__).resolve().parents[1] / "lang").glob("*.json")))
    args = parser.parse_args()
    root = args.output.resolve()
    source = args.launcher.resolve(strict=True)
    root.mkdir(parents=True, exist_ok=False)
    (root / "portable.txt").touch()
    (root / "bin").mkdir()
    exe = root / "bin" / source.name
    shutil.copy2(source, exe)
    for lib in source.parent.glob("*.dll"):
        shutil.copy2(lib, exe.parent / lib.name)
    user = root / "data/user/sly3"
    ini = user / "Settings.ini"
    (user / "Mods/.slyforge").mkdir(parents=True)
    # A stale preference without a grant must never count as a working loader.
    saved = user / "Mods/.slyforge/shader-engine.json"
    dormant = b'{"selected":"sample","parallax":170,"pbr":175,"watch":false}'
    saved.write_bytes(dormant)
    cfg = root / "data/config/launcher.json"
    cfg.parent.mkdir(parents=True)
    cfg.write_text(json.dumps(dict(ui_scale=args.scale, language=args.language, check_updates=False)), encoding="utf-8")
    env = dict(os.environ, HOME=str(root), USERPROFILE=str(root), LOCALAPPDATA=str(root),
               APPDATA=str(root), XDG_CONFIG_HOME=str(root), XDG_DATA_HOME=str(root),
               SAFEHOUSE_LANGUAGE=args.language, PROJECTCANE_TEST_PROMPT_FAMILY="xbox")
    strings = json.loads((Path(__file__).resolve().parents[1] / "lang" / (args.language + ".json")).read_text("utf-8"))["strings"]

    def replay(case, nav, expected):
        run = root / case
        run.mkdir()
        image, layout = run / "screen.png", run / "layout.json"
        shutil.copy2(ini, run / "before.ini")
        command = [exe, "--screenshot", image, "--dump-layout", layout, "--live", "--screen", "settings:graphics",
                   "--game", "sly3", "--size", "960x600", "--language", args.language, "--nav", nav + ",w,w,w"]
        with (run / "stdout.txt").open("wb") as stream:
            subprocess.run(command, cwd=root, env=env, stdout=stream, stderr=subprocess.STDOUT, check=True, timeout=90)
        shutil.copy2(ini, run / "after.ini")
        assert struct.unpack(">II", image.read_bytes()[16:24]) == (960, 600), case
        ui = json.loads(layout.read_text("utf-8-sig"))
        f = ui["focus"]
        assert f and 0 <= f["x"] <= 961 - f["w"] and 0 <= f["y"] <= 601 - f["h"], (case, f)
        focused = [r["label"] for r in ui["entries"] if all(abs(r[a] - f[a]) < 1 for a in ("x", "y"))]
        assert strings.get(expected, expected) in focused, (case, expected, focused)
        state = configparser.ConfigParser(interpolation=None, strict=False)
        state.read(ini, encoding="utf-8-sig")
        assert state[QUALITY]["Future"] == state["Other"]["Keep"] == "unchanged", case
        assert state["SlyForge Shaders"]["Bloom"] == "75" and saved.read_bytes() == dormant, case
        print(case, state[QUALITY]["Preset"], flush=True)
        return state

    def seed():
        ini.write_text(SEED, encoding="utf-8")

    def edit(case, row, direction, label):
        seed()
        result = replay(case, DETAILS + ",down" * row + "," + direction, label)
        assert result[QUALITY]["Preset"] == "Custom", case
        assert result[BEFORE]["Internal Resolution"] == "2160" and result[BEFORE]["Max Mip Level"] == "8", case
        assert result[BEFORE]["Anti-Aliasing"] == "16x" and result[BEFORE]["Render Scale"] == "135", case
        return result

    seed()
    untouched = ini.read_bytes()
    replay("open", DETAILS, "Hide details")
    assert ini.read_bytes() == untouched
    state = replay("cycle", PRESET + ",right,right,right", "Graphics preset")
    assert state[QUALITY]["Preset"] == "Custom" and BEFORE not in state
    assert state[QUALITY]["Render Scale"] == "135" and state[QUALITY]["Max Mip Level"] == "8"
    assert state["Graphics"]["Internal Resolution"] == "2160" and state["Graphics"]["Anti-Aliasing"] == "16x"
    seed()
    state = replay("outline-off", PRESET + ",down,down,left", "Outline thickness")
    assert state["Graphics"]["Outline Thickness"] == "0" and state[QUALITY]["Preset"] == "Medium"
    state = replay("outline-on", PRESET + ",down,down,right", "Outline thickness")
    assert state["Graphics"]["Outline Thickness"] == "25"
    left = edit("fsr-left", 1, "left", "Internal resolution")
    assert left["Display"]["Upscaling"] == "On" and left["Display"]["Upscaling Preset"] == "Quality"
    right = edit("native-right", 1, "right", "Internal resolution")
    assert right["Display"]["Upscaling"] == "Off" and right["Graphics"]["Internal Resolution"] == "Native"
    assert right[QUALITY]["Parallax"] == "25" and right[QUALITY]["Parallax Range"] == "800"
    assert right[QUALITY]["PBR"] == "75" and right[QUALITY]["Anisotropy"] == "4"
    scaled = replay("scale-restart", DETAILS + ",down,down,left", "Resolution scale")
    assert scaled[QUALITY]["Render Scale"] == "95" and scaled[BEFORE]["Render Scale"] == "135"
    restored = replay("restore", DETAILS + ",down" * 16 + ",a", "Restore previous custom settings")
    assert restored[QUALITY]["Render Scale"] == "135" and restored["Graphics"]["Internal Resolution"] == "2160"
    assert restored["Graphics"]["Anti-Aliasing"] == "16x" and restored[QUALITY]["Mip Bias"] == "-2"
    for case, row, direction, label, section, key, value in (
        ("sharpness", 2, "right", "Sharpness", "Display", "Upscaling Sharpness", "45"),
        ("msaa", 3, "right", "MSAA", "Graphics", "Anti-Aliasing", "2x"),
        ("distance", 4, "right", "Draw distance", "Graphics", "Draw Distance", "1.25"),
        ("long", 5, "left", "Long shadows", "Graphics", "Long Shadows", "Off"),
        ("fast", 6, "right", "Fast shadows", "Graphics", "Fast Shadows", "On"),
        ("anisotropy", 7, "right", "Anisotropic filtering", QUALITY, "Anisotropy", "5"),
        ("filter", 8, "left", "Texture filtering", QUALITY, "Mip Filter", "0"),
        ("bias", 9, "left", "Mip bias", QUALITY, "Mip Bias", "-1"),
        ("base-only", 10, "right", "Maximum mip level", QUALITY, "Max Mip Level", "0"),
        ("pbr", 11, "left", "PBR", QUALITY, "PBR", "70"),
        ("pom", 12, "right", "Parallax", QUALITY, "Parallax", "30"),
        ("range", 14, "left", "Parallax distance", QUALITY, "Parallax Range", "750"),
        ("fade", 15, "right", "Parallax fade", QUALITY, "Parallax Fade", "40"),
    ):
        state = edit(case, row, direction, label)
        assert state[section][key] == value, (case, state[section][key], value)
        if row != 11:
            assert state[QUALITY]["PBR"] == "75"
        if row != 12:
            assert state[QUALITY]["Parallax"] == "25"


if __name__ == "__main__":
    main()
