"""Compare native Test World frames for an installed guest moving between two cooked zones.
Usage: python Test-Levels.py GAME CLI DATA SCRATCH [opengl|vulkan]
Requires Pillow and NumPy. Every run creates private profiles inside SCRATCH.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

game, cli, data, scratch = (Path(arg).resolve(strict=True) for arg in sys.argv[1:5])
renderer = sys.argv[5] if len(sys.argv) > 5 else "opengl"
region = json.loads((data / "extraction_manifest.json").read_bytes())["region"]
root = Path(tempfile.mkdtemp(prefix=f"level-{region}-{renderer}-", dir=scratch))
shots = {"before": 36, "green": 74, "blue": 115, "exit": 152}
print(root, flush=True)

guest = Path(__file__).with_name("level_guest.cpp").read_text(encoding="utf-8")


def replay(mode):
    folder = root / ("denied","approved")[mode]
    mods = folder / "Mods"
    mods.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(folder), TMP=str(folder), SDL_AUDIODRIVER="dummy",
               SLY2N_SHOTAT=",".join(str(f) for f in shots.values()))

    def run(label, *cmd):
        result = subprocess.run(cmd, cwd=folder, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        (folder / (label + ".log")).write_bytes(result.stdout)
        if result.returncode:
            raise RuntimeError(f"{label} exited {result.returncode} in {folder}")
        return result.stdout.decode("utf-8", errors="replace")

    project = folder / "project/levels.slyn"
    run("new", cli, "new", project, "--region", region)
    manifest = project.parent / "manifest.json"
    doc = json.loads(manifest.read_bytes())
    rights = ["runtime.basic", "hud.write", "player.read", "entity.read"]
    doc["permissions"] = rights + (["level.write", "physics.write", "terrain.write", "player.write", "save.read", "save.write"] if mode else [])
    manifest.write_text(json.dumps(doc), encoding="utf-8")
    (project.parent / "src/main.cpp").write_text(f"constexpr unsigned enabled={mode};\n" + guest)
    run("build", cli, "build", project)
    archive, = (project.parent / "dist").glob("*.sly3mod")
    info = json.loads(run("inspect", cli, "library", "inspect", archive))
    assert info["Permissions"] == doc["permissions"] and info["Regions"] == [region]
    run("install", cli, "package.install", mods, archive, info["Digest"])
    run("enable", cli, "package.enable", mods, info["Id"], info["Digest"])
    args = (game, "--data-dir", data, "--user-dir", folder, "--mods", mods,
              "--headless", "--fixed-dt", "--renderer", renderer, "--size", "1280x720",
              "--mod-test-world", "--no-mod-packages", "--guest-library", mods,
              "--guest-required", info["Id"], "--frames", "162")

    for attempt in range(2 if mode else 1):
        log = run("game" + str(attempt), *args)
        assert "quarantined" not in log and "failure" not in log and "Result mismatch" not in log, folder
        assert ("Level probe passed" if mode else "Level denial passed") in log, folder
        assert ("Checkpoint restored" in log) == (attempt == 1)
        assert ("sly-runtime: released " + info["Id"]) in log
    output = {}
    for name, frame in shots.items():
        file, = folder.glob(f"frame_*{frame:06}_t*.png")
        with Image.open(file) as image:
            assert image.size == (1280, 720)
            output[name] = np.asarray(image.convert("RGB"), dtype=np.int16)
    print("PASS guest", folder.name, flush=True)
    return output



base, zones = replay(0), replay(1)
metrics = {}
for key, pixels in zones.items():
    # Compare terrain against the floor away from the character and the
    # permanent blue HUD badge, both present even in the denied run.
    floor = np.concatenate((pixels[300:, :350], pixels[300:, 930:]), axis=1)
    red, green, blue = floor.transpose(2, 0, 1)
    metrics[key] = dict(changed=int(np.count_nonzero(np.any(pixels != base[key],axis=2))),
                        green=int(np.count_nonzero((green > red+50) & (green > blue+20))),
                        blue=int(np.count_nonzero((blue > red+65) & (blue > green+35))))
print(metrics)
(root / "metrics.json").write_text(json.dumps(metrics, indent=2))
assert metrics["before"]["changed"] == 0
assert metrics["green"]["green"] > 40000 and metrics["blue"]["blue"] > 40000
assert metrics["exit"]["green"] == metrics["exit"]["blue"] == 0
