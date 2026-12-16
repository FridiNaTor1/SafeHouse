"""Verify the development shader pass in an isolated Windows Test World.

Run with a private runtime executable, game data folder, output folder and backend.
Requires Python 3.9+ and Pillow. No installed profile or running game is used.
"""
from pathlib import Path
import json
import os
import runpy
import subprocess
import sys
import tempfile
import time

from PIL import Image

runtime, data, output = (Path(arg).resolve() for arg in sys.argv[1:4])
backend = sys.argv[4]
assert backend in {"opengl", "vulkan"}
sample = Path(__file__).resolve().parents[2] / "downloads/slyforge-sdk/guide/Shader-preview.py"
preview = runpy.run_path(str(sample))["preview"]
root = Path(tempfile.mkdtemp(prefix=f"shader-{backend}-", dir=output))
print(root, flush=True)
mods = root / "profile" / "Mods"
mods.mkdir(parents=True)
env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY2", "SLY3", "SLYFORGE_"))}
env.update(TEMP=str(root), TMP=str(root), SDL_AUDIODRIVER="dummy", SLYFORGE_DEV_SHADER="1",
           SLY2N_SHOTEVERY=str(root) + ":10", SLY2N_REALTIME="1")
args = [runtime, "--data-dir", data, "--user-dir", mods.parent, "--mods", mods, "--no-mod-packages",
        "--mod-test-world", "--headless", "--dev-inspect", "--fixed-dt", "--renderer", backend,
        "--size", "640x360", "--frames", "360"]

# A distinctive constant output avoids assumptions about animation or lighting.
graph = {"stage": "postColor", "nodes": [
    {"op": "scene"}, {"op": "scalar", "value": 0}, {"op": "multiply", "a": 0, "b": 1},
    {"op": "rgb", "value": [1, 0, 1]}, {"op": "add", "a": 2, "b": 3}
], "output": 4}
with (root / "game.log").open("wb") as log, subprocess.Popen(
        args, cwd=root, env=env, stdout=log, stderr=subprocess.STDOUT) as game:
    try:
        # Discovery precedes the renderer. Wait for a real baseline capture.
        deadline = time.monotonic() + 90
        while not list(root.glob("frame_000030_*.png")):
            if game.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError("No baseline frame. Inspect game.log in the output folder.")
            time.sleep(.025)
        applied, released = preview(game.pid, backend, graph, 1.7)
        assert applied["active"] and applied["backend"] == backend and applied["pass"] == applied["ticket"]
        assert not released["active"] and released["frame"] > applied["frame"]
        assert game.wait(timeout=90) == 0
    finally:
        if game.poll() is None:
            game.terminate()

captures = []
for path in sorted(root.glob("frame_*.png")):
    with Image.open(path) as image:
        rgb = image.convert("RGB")
        solid = rgb.getextrema() == ((255, 255), (0, 0), (255, 255))
        assert rgb.size == (640, 360) and (solid or rgb.getcolors(1) is None), path
    captures.append((int(path.name.split("_")[1]), solid))

# Ignore either boundary itself, since game screenshots number their first frame 1.
start, stop = applied["frame"], released["frame"]
before = [solid for frame, solid in captures if frame < start - 1]
during = [solid for frame, solid in captures if start + 1 < frame < stop - 1]
after = [solid for frame, solid in captures if frame > stop + 1]
summary = {"backend": backend, "installed": start, "released": stop, "captures": captures}
(root / "checks.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
assert len(captures) == 36 and before and not any(before) and len(during) >= 2 and all(during)
assert after and not any(after)
print(f"PASS {backend} with {len(before)} baseline, {len(during)} graded and {len(after)} restored frames")
