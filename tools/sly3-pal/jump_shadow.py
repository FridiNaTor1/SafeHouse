"""Compare the shadow on a fixed Venice quay with long shadows off and on. Requires Pillow."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from PIL import Image


def capture(exe, data, renderer, root, enabled):
    root.mkdir()
    route = root / "jump.route"
    route.write_text("after-warp 0\ninput 251 CROSS@130+16,CROSS@151+15\n", encoding="ascii")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE", "XDG_"))}
    for key in ("USERPROFILE", "HOME", "LOCALAPPDATA", "APPDATA", "XDG_CONFIG_HOME",
                "XDG_DATA_HOME", "XDG_CACHE_HOME", "SAFEHOUSE_CRASH_DIR", "SLY2N_AUTOSAVEDIR"):
        env[key] = str(root)
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_HIDDENWINDOW="1", SLY2N_RANDSEED="100",
               SLY3_START="8120,1600,180,-2.8", SLY3_CAMAT="7400,2140,1080,7800,1370,200",
               SLY2N_ROUTE=f"{route}@0", SLY2N_SHOTAT="119,147,165,182,225")
    cmd = [str(exe), "--data-dir", str(data), "--user-dir", str(root / "profile"),
           "--headless", "--no-mod-packages", "--fixed-dt", "--frames", "251", "--world", "3:424",
           "--renderer", renderer, "--size", "960x540", "--long-shadows", str(int(enabled))]
    subprocess.run(cmd, check=True, cwd=root, env=env, stdout=subprocess.DEVNULL, timeout=120)


def compare(root, frame):
    # The character is on the left. Sample only the pavement to its right.
    files = [next((root / mode).rglob(f"frame_{frame:06d}_*.png")) for mode in ("short", "long")]
    with Image.open(files[0]) as short, Image.open(files[1]) as long:
        if short.size != (960, 540) or short.size != long.size:
            raise ValueError(f"Unexpected sizes {short.size}, {long.size}")
        a, b = short.load(), long.load()
        return sum(sum(a[x, y][:3]) - sum(b[x, y][:3]) > 15
                   for y in range(175, 420) for x in range(355, 900))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("--renderer", choices=("opengl", "vulkan"), default="opengl")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="quay-shadow-") as directory:
        root = Path(directory)
        for enabled, mode in enumerate(("short", "long")):
            capture(args.exe.resolve(), args.data.resolve(), args.renderer, root / mode, enabled)
        counts = {frame: compare(root, frame) for frame in (119, 147, 165, 182, 225)}
        print(args.renderer, "additional shaded pixels", counts)
        if counts[119] > 50 or counts[225] > 50:
            raise SystemExit("Grounded shadow or lighting changed")
        if min(counts[147], counts[165], counts[182]) < 200:
            raise SystemExit("Shadow cut off during double jump")


if __name__ == "__main__":
    main()
