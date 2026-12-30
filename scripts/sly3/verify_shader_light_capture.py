#!/usr/bin/env python3
"""Verify opt-in local-light captures against an independent synthetic reference.

Usage: python -B scripts/sly3/verify_shader_light_capture.py PATH [--partial]
PATH/{gl,vk}/{pools,overlap}-COUNT[-omitID].png must be 1024 x 576, RGBA8
or RGB8, top-left origin, no HUD, strength/look/bloom/grain disabled. The
diagnostic encodes sRGB(0.012 + raw irradiance). Default verification requires
both backends, both layouts at 8/16/32/64, and pools-64-omit9/-omit64. Extra
fixtures are checked too. Use --capacity 64 to test e.g. 65 inputs at Ultra.
Use --inputs 64 instead when COUNT denotes the budget for a fixed 64-light scene.

Dependencies: NumPy and Pillow. SciPy adds component sizes on failures.
Outputs are local analysis only. PNGs cannot prove pre-transfer precision.
"""
import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import sys

import numpy as np
from PIL import Image


WIDTH, HEIGHT = 1024, 576
X = (np.arange(WIDTH) + .5) * (1600 / WIDTH) - 800
Y = 450 - (np.arange(HEIGHT) + .5) * (900 / HEIGHT)
COLOURS = ((1., .42, .18), (.24, .64, 1.), (.28, 1., .46), (.89, .32, 1.))
NAME = re.compile(r"(pools|overlap)-(0|[1-9]\d{0,2})(?:-omit([1-9]\d{0,2}))?")
REQUIRED = {f"{layout}-{n}" for layout in ("pools", "overlap") for n in (8, 16, 32, 64)}
REQUIRED.update(("pools-64-omit9", "pools-64-omit64"))


@dataclass(frozen=True)
class Lamp:
    index: int
    x: float
    y: float
    z: float
    radius: float
    power: float

    def distance2(self, x, y):
        return (x - self.x) ** 2 + (y - self.y) ** 2 + self.z ** 2

    def score(self):
        eye_distance2 = self.x ** 2 + self.y ** 2 + (self.z - 1200) ** 2
        return self.power / (1 + eye_distance2 / self.radius ** 2)


def lamp(index, layout):
    j = index - 1
    x, y = j % 16 - 7.5, j // 16 - 3.5
    if layout == "overlap":
        return Lamp(index, 2 * x, 2 * y, 50, 240, .0075)
    return Lamp(index, 100 * x, 100 * y, 20, 42, .65)


def parse(name, inputs=None):
    match = NAME.fullmatch(name)
    if not match:
        raise ValueError(f"Unexpected capture name {name}")
    layout, count, omitted = match.groups()
    count, omitted = int(count), int(omitted or 0)
    if count > 128 or omitted > (count if inputs is None else inputs):
        raise ValueError(f"Out-of-range capture {name}")
    return layout, count, omitted


def reference_light(name, capacity, inputs=None):
    layout, count, omitted = parse(name, inputs)
    if inputs is not None:
        capacity, count = count, inputs
    lamps = [lamp(i, layout) for i in range(1, count + 1) if i != omitted]
    if len(lamps) > capacity:
        lamps = sorted(lamps, key=lambda source: (-source.score(), source.index))[:capacity]
    result = np.zeros((HEIGHT, WIDTH, 3), dtype=np.float64)
    for source in lamps:
        # Crop only to the conservative support box. No tile masks or GPU
        # counters are consulted by the reference calculation.
        x = np.flatnonzero(abs(X - source.x) < source.radius)
        y = np.flatnonzero(abs(Y - source.y) < source.radius)
        yy, xx = np.ix_(y, x)
        d2 = source.distance2(X[xx], Y[yy])
        falloff = np.maximum(0., 1. - d2 / source.radius ** 2)
        value = source.z / np.sqrt(d2) * falloff ** 2 * source.power
        result[yy, xx] += value[:, :, None] * COLOURS[(source.index - 1) % 4]
    return result


def expected(name, capacity, inputs=None):
    linear = np.clip(.012 + reference_light(name, capacity, inputs), 0., 1.)
    display = np.where(linear <= .0031308, 12.92 * linear, 1.055 * linear ** (1 / 2.4) - .055)
    return np.rint(display * 255).astype(np.uint8)


def capture(path):
    with Image.open(path) as image:
        if image.format != "PNG" or image.size != (WIDTH, HEIGHT) or image.mode not in ("RGBA", "RGB"):
            raise ValueError(f"{path.name} requires 1024x576 RGB/RGBA PNG, got {image.size} {image.mode}")
        return np.array(image.convert("RGB"))


def components(mask):
    try:
        from scipy.ndimage import label
    except ImportError:
        return {"available": False}
    labels, number = label(mask, structure=np.ones((3, 3)))
    sizes = np.bincount(labels.ravel())[1:]
    return {"count": int(number), "largest_pixels": int(sizes.max())}


def compare(actual, target, destination):
    # Floating transfer and float-to-unorm rounding may straddle a code
    # boundary. Report every mismatch, reject anything beyond one RGB code.
    diff = np.abs(actual.astype(np.int16) - target).max(axis=2)
    bad = diff > 1
    report = {"max_rgb_codes": int(diff.max()), "changed": int(np.count_nonzero(diff)),
              "over_tolerance": int(bad.sum()), "ok": not bad.any()}
    if bad.any():
        y, x = np.nonzero(bad)
        report["bounds_xyxy"] = [int(x.min()), int(y.min()), int(x.max()), int(y.max())]
        report["components_8_connected"] = components(bad)
        heat = np.zeros_like(actual, dtype=np.uint8)
        heat[diff == 1] = (60, 55, 20)
        heat[bad] = (255, 54, 41)
        Image.fromarray(heat).save(destination)
        report["heatmap"] = destination.name
    return report


def toggle(on, off, layout, index, destination):
    source = lamp(index, layout)
    inside = source.distance2(X[None, :], Y[:, None]) < source.radius ** 2
    signed = on.astype(np.int16) - off
    changed = np.any(signed != 0, axis=2)
    within = int(np.count_nonzero(changed & inside))
    outside = int(np.count_nonzero(changed & ~inside))
    peak = signed[inside].max(axis=0).tolist()
    Image.fromarray(np.abs(signed).astype(np.uint8)).save(destination)
    return {"changed_inside": within, "changed_outside": outside, "peak_rgb_codes": peak,
            "delta_image": destination.name,
            "ok": within > 0 and outside == 0 and max(peak) > 0 and int(signed.min()) >= -1}


def run(root, backends, capacity, partial, inputs=None):
    output = root / "analysis"
    output.mkdir(exist_ok=True)
    stats = {"format": "sRGB8(0.012 + irradiance)", "capacity": capacity if inputs is None else "filename",
             "inputs": inputs if inputs is not None else "filename", "partial": partial,
             "resolution": [WIDTH, HEIGHT], "missing": [], "captures": {}, "toggles": {}, "parity": {}}
    paths = {}
    for backend in backends:
        files = {path.stem: path for path in sorted((root / backend).glob("*.png"))
                 if path.stem.startswith(("pools-", "overlap-"))}
        if not partial:
            stats["missing"].extend(f"{backend}/{key}" for key in sorted(REQUIRED - files.keys()))
        paths[backend] = files
    names = sorted(set().union(*(files.keys() for files in paths.values())))
    if not names:
        raise ValueError("No matching local-light captures found")
    for name in names:
        layout, count, omitted = parse(name, inputs)
        reference = expected(name, capacity, inputs)
        frames = {}
        for backend, files in paths.items():
            if name not in files:
                continue
            path = files[name]
            frame = frames[backend] = capture(path)
            key = f"{backend}/{name}"
            check = compare(frame, reference, output / f"{backend}-{name}-errors.png")
            check["sha256"] = hashlib.sha256(path.read_bytes()).hexdigest()
            stats["captures"][key] = check
            if omitted:
                base = f"{layout}-{count}"
                if base not in files:
                    stats["missing"].append(f"{backend}/{base}")
                elif (count > capacity if inputs is None else inputs > count):
                    raise ValueError(f"{key} cannot isolate an emitter when other sources replace it at capacity")
                else:
                    stats["toggles"][key] = toggle(capture(files[base]), frame, layout, omitted,
                                                   output / f"{backend}-{name}-delta.png")
        if "gl" in frames and "vk" in frames:
            stats["parity"][name] = compare(frames["gl"], frames["vk"], output / f"gl-vk-{name}-errors.png")
    stats["ok"] = not stats["missing"] and all(item["ok"] for section in ("captures", "toggles", "parity")
                                               for item in stats[section].values())
    path = output / "lighting.json"
    path.write_text(json.dumps(stats, indent=2) + "\n", encoding="utf-8")
    print(f"{len(stats['captures'])} frames, {len(stats['toggles'])} isolated lights, "
          f"{len(stats['parity'])} pairs, {len(stats['missing'])} missing -> {path}")
    for section in ("captures", "toggles", "parity"):
        for key, check in stats[section].items():
            if not check["ok"]:
                print(f"FAILED {section} {key}: {check}")
    if not stats["ok"]:
        return 1
    print("Selected diagnostic RGB checks passed" if partial else "Diagnostic RGB checks passed")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--backend", choices=("gl", "vk"))
    parser.add_argument("--partial", action="store_true", help="check available frames only, plus omit pairs")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--capacity", type=int, default=128, choices=(8, 16, 32, 64, 128))
    mode.add_argument("--inputs", type=int, help="fixed emitter count, filename denotes capacity")
    args = parser.parse_args()
    if not args.root.is_dir():
        parser.error("capture directory not found")
    try:
        if args.inputs is not None and not 0 <= args.inputs <= 128:
            parser.error("--inputs must be in 0..128")
        return run(args.root, [args.backend] if args.backend else ["gl", "vk"], args.capacity, args.partial, args.inputs)
    except (OSError, ValueError) as error:
        print(f"Capture check failed: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
