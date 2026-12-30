#!/usr/bin/env python3
"""Verify shader settings in a private portable launcher on Windows.

python launcher/editor/tests/shader_options_ui.py PATH_TO_LAUNCHER [SCREENSHOT_DIR]
"""
import configparser
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def exercise(launcher, root, shots):
    shots.mkdir(parents=True, exist_ok=True)
    exe = root / "bin" / launcher.name
    exe.parent.mkdir()
    shutil.copy2(launcher, exe)
    for dll in launcher.parent.glob("*.dll"):
        shutil.copy2(dll, exe.parent / dll.name)
    (root / "portable.txt").touch()
    settings = root / "data/config/launcher.json"
    settings.parent.mkdir(parents=True)
    ini = root / "data/user/sly3/Settings.ini"
    ini.parent.mkdir(parents=True)
    env = dict(os.environ, HOME=str(root), LOCALAPPDATA=str(root), APPDATA=str(root),
               PROJECTCANE_TEST_PROMPT_FAMILY="xbox")

    def render(name, steps, label, action="", expected=None):
        image = shots / (lang + "-" + name + ".png")
        layout = image.with_suffix(".json")
        nav = ",".join(["right"] + ["down"] * steps + ([action] if action else []))
        subprocess.run([exe, "--screenshot", image, "--screen", "settings:graphics", "--game", "sly3",
                        "--live", "--size", "960x600", "--language", lang, "--dump-layout", layout,
                        "--nav", nav], cwd=root, env=dict(env, SAFEHOUSE_LANGUAGE=lang), check=True, timeout=30)
        ui = json.loads(layout.read_text(encoding="utf-8"))
        f = ui["focus"]
        assert f and 0 <= f["x"] <= 960 - f["w"] and 0 <= f["y"] <= 600 - f["h"], (name, f)
        assert any(row["label"] == label and abs(row["x"] - f["x"]) < 1 and abs(row["y"] - f["y"]) < 1
                   for row in ui["entries"]), (name, label, f)
        doc = configparser.ConfigParser(interpolation=None)
        doc.read(ini, encoding="utf-8-sig")
        assert doc["Other"]["Keep"] == "untouched"
        section = doc["SlyForge Shaders"]
        state = (section.getint("Bloom"), section.getint("Color Grading"), section.getint("Path Tracing", fallback=0))
        assert state == expected, (name, state, expected)

    for lang, scale, bloom, grading in [("nl", 1.5, "Lichtgloed", "Kleurcorrectie"), ("en", 1, "Bloom", "Color grading")]:
        settings.write_text(json.dumps(dict(ui_scale=scale, regions=dict(sly3="europe"))), encoding="utf-8")
        ini.write_text("[Other]\nKeep = untouched\n[SlyForge Shaders]\nBloom = 75\nColor Grading = 50\n", encoding="utf-8")
        render("bloom", 19, bloom, "left", (50, 50, 0))
        render("grading", 20, grading, "left", (50, 25, 0))
        render("off", 21, "Path tracing", expected=(50, 25, 0))
        render("balance", 21, "Path tracing", "right", (50, 25, 1))
        render("high", 21, "Path tracing", "right", (50, 25, 2))
        render("wrap", 21, "Path tracing", "right", (50, 25, 0))


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="safehouse-shader-ui-") as work:
        tree = Path(work).resolve()
        exercise(Path(sys.argv[1]).resolve(), tree, Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else tree / "shots")
    print("Shader settings passed in English and Dutch at 960x600, 100% and 150% scaling.")
