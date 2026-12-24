"""Compare PAL and USA canal chase timings with every frame rendered.

Requires Pillow. Use --paced for a hidden window with native presentation
and a 60 Hz timer. Both modes use a deterministic simulation step. The CSV
measures host intervals, including driver stalls. It cannot measure display FPS.
"""

import argparse
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import re
from statistics import median
import subprocess
import tempfile

from PIL import Image, ImageChops, ImageStat

import replay


ROUTE = Path(__file__).with_name("canal-drivers.route").resolve()
EDITIONS = {"PAL": ("SCES-53409", 56253, 150060), "USA": ("SCUS-97464", 56250, 150052)}
ORDER = (("PAL", "opengl"), ("PAL", "vulkan"), ("USA", "vulkan"), ("USA", "opengl"))


def run(exe, data, renderer, root, paced=False):
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE_", "CANE_"))}
    env.update(HOME=str(root), XDG_CONFIG_HOME=str(root), XDG_DATA_HOME=str(root), XDG_CACHE_HOME=str(root))
    env.update(LOCALAPPDATA=str(root), APPDATA=str(root), SDL_AUDIODRIVER="dummy", SLY2_LANGUAGE="english",
               SLY2N_ROUTE=f"{ROUTE}@0", SLY2N_RANDSEED="100", SLY2N_FASTDIALOG="1", SLY2N_TRANSLOG="1",
               SLY3_TASKPRINT="1", SLY3_JOBENDPRINT="1", SLY2N_HITDEBUG="1", SLY2N_GUARDLIST="*750",
               SLY2N_AUTOSAVEDIR=str(root / "writes"), SAFEHOUSE_CRASH_DIR=str(root / "crash"),
               SLY2N_HIDDENWINDOW="1", SLY2N_RENDERALL="1", SLY2N_FRAMETIMES=str(root / "perf.csv"))
    command = [exe, "--data-dir", data, "--user-dir", root, "--frames", "850", "--no-mod-packages",
               "--fixed-dt", "--world", "4:1804", "--size", "1280x720", "--renderer",
               renderer, "--screenshot", root / "last.png"]
    if paced:
        (root / "Settings.ini").write_text(
            "[Display]\nWindow Mode = Windowed\nFrame Rate Limit = 60\nVSync = Off\n"
            "Internal Resolution = Native\n", encoding="utf-8")
    else:
        command.append("--headless")
    result = subprocess.run(command, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0), timeout=120,
                            text=True, errors="replace")
    if result.returncode:
        raise RuntimeError(f"Exit {result.returncode}: {result.stdout[-1000:]}")
    return result.stdout


def check_route(log, region, renderer):
    # The Vulkan adapter also prints an OpenGL version string. Verify the
    # actual backend here, even if --renderer silently fell back to OpenGL.
    device = re.findall(r"^OpenGL: (.+) / (.+)$", log, re.M)
    if len(device) != 1 or ("SafeHouse Vulkan" in device[0][1]) != (renderer == "vulkan"):
        raise ValueError(f"{renderer} not active: {device}")
    _, guard, gun = EDITIONS[region]
    required = ("save: none", "flow: world 4 v_canal loaded ", "task3: activate 1804 ",
                "route: step 1 at frame 0 ", f"hit: t 8.959 guard {guard} from {gun} filter 0x100 amount -1 ",
                "guards 750 t 12.51: game paused 0 / 0 / 0", "route: step 2 at frame 750 ",
                "route: completed at frame 790 ", "850 frames: update ")
    lines = iter(log.splitlines())
    for event in required:
        if not any(line.startswith(event) for line in lines):
            raise ValueError(f"Missing event: {event}")
    if re.search(r"^route: .*(?:failed|timeout|invalid|unknown)|reset in place|^jobend3: job \d+ state [5-9] ", log, re.M):
        raise ValueError("Unexpected route failure or mission restart")
    poses = re.findall(rf"^guards 750 .*: {guard} \w+ at (.+?) stack 9C A9 9D .+ hp 40/40 ", log, re.M)
    if len(poses) != 3 or len(set(poses)) != 3:
        raise ValueError(f"Expected three healthy drivers still aboard, got {poses}")
    return " / ".join(device[0]), sorted(poses)


def timing(path, paced=False):
    # game.cpp logs the previous frame at the next start. Frame 849,
    # including the synchronizing screenshot, has no row and is excluded.
    with path.open(newline="") as stream:
        rows = list(csv.DictReader(stream))
    if len(rows) != 849:
        raise ValueError(f"Expected 849 intervals, got {len(rows)}")
    fields = ("update_ms", "draw_ms", "swap_ms", "wait_ms", "frame_ms")
    for index, row in enumerate(rows):
        if (int(row["frame"]), int(row["step"]), int(row["steps"])) != (index, index, 1):
            raise ValueError(f"Unexpected simulation step at frame {index}: {row}")
        for key in fields:
            value = float(row[key])
            if not math.isfinite(value) or value < 0:
                raise ValueError(f"Invalid {key} at frame {index}")
            row[key] = value
        if row["draw_ms"] == 0 or row["frame_ms"] == 0:
            raise ValueError(f"Missing rendering at frame {index}")
        if paced and (row["cap"], row["vsync"]) != ("60", "0"):
            raise ValueError(f"Unexpected frame limiter at frame {index}")
    if paced and not any(row["wait_ms"] > 0.1 for row in rows):
        raise ValueError("No measured frame limiter wait")
    return rows


def describe(rows):
    # Fixed window inside active controller input, after 150 warmup frames.
    sample = rows[150:750]
    times = sorted(row["frame_ms"] for row in sample)
    p95, p99 = (times[math.ceil(q * len(times)) - 1] for q in (0.95, 0.99))
    peak = max(sample, key=lambda row: row["frame_ms"])
    return (f"p50 {median(times):.3f}, p95 {p95:.3f}, p99 {p99:.3f}, "
            f">33.33 ms {sum(t > 1000 / 30 for t in times)}, "
            f"peak {peak['frame_ms']:.3f} at {peak['frame']} "
            f"(update {peak['update_ms']:.3f}, draw {peak['draw_ms']:.3f}, submit {peak['swap_ms']:.3f}), "
            f"warmup max {max(row['frame_ms'] for row in rows[:150]):.3f}")


def picture(path):
    with Image.open(path) as image:
        if image.size != (1280, 720) or ImageStat.Stat(image.convert("L")).stddev[0] < 5:
            raise ValueError(f"Wrong size or blank frame: {path}")
        return image.convert("RGB")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("pal", type=Path)
    parser.add_argument("usa", type=Path)
    parser.add_argument("--out", type=Path, help="New folder to keep CSVs and final images")
    parser.add_argument("--paced", action="store_true", help="Use a hidden window and the 60 Hz limiter")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    data = {"PAL": args.pal.resolve(), "USA": args.usa.resolve()}
    for region, directory in data.items():
        meta = json.loads((directory / "installation.json").read_bytes())
        if (meta["game"] != "sly3" or meta["serial"] != EDITIONS[region][0]
                or not (directory / meta["disc"]).is_file()):
            parser.error(f"Expected extracted {region} Sly 3 data")
    replay.check_inputs(ROUTE.read_text(encoding="utf-8"))
    print(f"SHA256 {hashlib.sha256(exe.read_bytes()).hexdigest()}")
    mode = "hidden window at 60 Hz, VSync off" if args.paced else "offscreen, no limiter"
    print(f"v_canal 4:1804, 1280x720 {mode}, fixed dt, host intervals 150-749 (600 per run) in ms.")
    print("Repeat in reverse order. No guaranteed cold driver cache.", flush=True)
    if args.out:
        args.out.mkdir()
    devices = {}
    reference = None
    for i, (region, renderer) in enumerate((*ORDER, *reversed(ORDER)), 1):
        with tempfile.TemporaryDirectory(prefix="sly3-canal-") as temp:
            root = Path(temp)
            log = run(exe, data[region], renderer, root, args.paced)
            device, poses = check_route(log, region, renderer)
            if renderer not in devices:
                devices[renderer] = device
                print(f"{renderer}: {device}")
            elif devices[renderer] != device:
                raise ValueError(f"Device changed: {devices[renderer]} -> {device}")
            rows = timing(root / "perf.csv", args.paced)
            image = picture(root / "last.png")
            if args.out:
                stem = f"{i}-{region}-{renderer}"
                for name, ext in (("perf", "csv"), ("last", "png")):
                    (args.out / f"{stem}.{ext}").write_bytes((root / f"{name}.{ext}").read_bytes())
            if reference is None:
                reference, drivers = image, poses
            if poses != drivers:
                raise ValueError(f"Driver positions changed: {drivers} -> {poses}")
            difference = ImageStat.Stat(ImageChops.difference(reference, image))
            error = sum(difference.mean) / 3
            print(f"{i} {region} {renderer}: {describe(rows)}, final RGB MAE vs run 1 {error:.3f}/255", flush=True)


if __name__ == "__main__":
    main()
