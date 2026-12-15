"""Build the guide with the SDK and replay its actual HUD in a fresh game profile.

python -B hud_documents_host.py GAME CLI DATA SCRATCH [--dismiss]
Use a local PAL or USA installation, a command-enabled CLI and Pillow.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from PIL import Image


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def replay(game, cli, data, scratch, dismiss=False):
    region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
    assert region in ("Europe", "USA")
    root = Path(tempfile.mkdtemp(prefix="hud-document-", dir=scratch))
    print(root, flush=True)
    home = root / "profile"
    mods = home / "Mods"
    mods.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "HOME", "TMP", "TEMP"), str(home)))
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_AUTOSAVEDIR=str(home / "writes"), SAFEHOUSE_CRASH_DIR=str(home / "crash"))

    def run(name, *cmd):
        log = root / (name + ".log")
        with log.open("wb") as stream:
            result = subprocess.run(cmd, cwd=root, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                    timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        if result.returncode:
            raise RuntimeError(f"{name} exited {result.returncode}, see {log}")
        return log.read_text(encoding="utf-8", errors="replace")

    guide = Path(__file__).resolve().parents[4] / "downloads/slyforge-sdk/guide/Hud-documents.md"
    markdown = guide.read_text(encoding="utf-8")
    snippets = re.findall(r"```cpp\n(.*?)```", markdown, re.S)
    source = snippets[0]
    if dismiss:
        start = 'extern "C" void sly_mod_update(float) {\n'
        assert source.count(start) == 1
        source = source.replace(start, start + snippets[1])
    project = root / "project/hud-document.slyn"
    run("new", cli, "new", project, "--region", region)
    (project.parent / "src/main.cpp").write_text(source, encoding="utf-8")
    manifest = project.parent / "manifest.json"
    model = json.loads(manifest.read_bytes())
    model["permissions"] = json.loads(markdown.split("```json\n", 1)[1].split("```", 1)[0])
    manifest.write_text(json.dumps(model), encoding="utf-8")
    run("build", cli, "build", project)
    package, = (project.parent / "dist").glob("*.sly3mod")
    info = json.loads(run("validate", cli, "package.validate", mods, package))
    assert info["Permissions"] == model["permissions"]
    mid, stamp = info["Id"], info["Digest"]
    run("install", cli, "package.install", mods, package, stamp)
    run("enable", cli, "package.enable", mods, mid, stamp)
    frames = (116, 136, 156, 176)
    env.update(SLY3_UI_TRACE="1", SLY2N_SHOTAT=",".join(map(str, frames)), SLY2_LANGUAGE="5" if region == "Europe" else "0")
    command = [game, "--data-dir", data, "--user-dir", home, "--mods", mods, "--languages-dir", home / "languages",
               "--headless", "--fixed-dt", "--mod-test-world", "--renderer", "opengl", "--size", "1280x720",
               "--guest-library", mods, "--guest-required", mid, "--no-mod-packages", "--screenshot", "final.png",
               "--frames", "200", "--press", "L3@125+6,L1@128+7,CROSS@148+3,CIRCLE@168+3,L1@188+3"]
    (root / "command.json").write_text(json.dumps(list(map(str, command)), indent=2))
    log = run("game", *command)
    assert all(t in log for t in (f"sly-runtime: active {mid} ", "native test floor ready",
                                      "200 frames: update ", f"sly-runtime: released {mid}")), root
    assert not re.search(r"quarantined|guest shutdown failed|sly-runtime: (revoked|rejected|skipped)", log), root
    events = re.findall(r"guest ui: frame=\d+ modal=(\d+) pressed=(\d+)", log)
    assert events == [("0", "256"), ("1", "16"), ("0" if dismiss else "1", "32"), ("0", "64")], events
    pictures = {}
    readings = (80, 80, 0, 80) if dismiss else (80, 80, 25, 25)
    for frame, percent in zip(frames, readings):
        file, = root.glob(f"frame_{frame:06d}_t*.png")
        with Image.open(file) as image:
            assert image.size == (1280, 720)
            # The 640 x 448 HUD is centered inside the widescreen image.
            y = round(77 * 720 / 448)
            filled = sum(all(abs(a - b) <= 3 for a, b in zip(image.getpixel((x, y)), (83, 193, 255)))
                         for x in range(463, 805))
            focused = frame in (136, 156) and percent > 0
            expected = (255, 196, 66) if focused else (255, 255, 255)
            label = sum(all(abs(a - b) <= 3 for a, b in zip(image.getpixel((x, y)), expected))
                        for y in range(154, 184) for x in range(523, 799))
            if percent:
                assert label > 100, (file, label, expected)
            else:
                assert image.convert("RGB").crop((445, 51, 835, 212)).getbbox() is None, file
        assert abs(filled - 342 * percent / 100) < 4, (file, filled, percent)
        pictures[file.name] = {"gauge_pixels": filled, "focused": focused, "label_pixels": label, "sha256": digest(file)}
    report = dict(game=digest(game), cli=digest(cli), package=digest(package), region=region, dismiss=dismiss, permissions=model["permissions"],
                  events=events, pictures=pictures)
    (root / "report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print("PASS", region, "native HUD, owner input, Confirm,", "hide and remount" if dismiss else "Back, 80% to 25%")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("game", "cli", "data", "scratch"):
        parser.add_argument(name, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--dismiss", action="store_true")
    replay(**vars(parser.parse_args()))
