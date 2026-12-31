#!/usr/bin/env python3
"""Measure positive per-lamp surface irradiance from a pinned Shader Studio view.

python -B scripts/sly3/verify_shader_light_coverage.py PATH [--expect-shaded 64]
Pass a frame-N-lights.json or its directory. Each frame-N-coverage-NNN.png
is a top-down linear RGB(A)8 image for slots NNN..NNN+23, red byte first,
least significant bit first. NNN is 000, 024, ... 120. No sRGB conversion,
dithering, resampling, HUD or compositing. Dependencies: NumPy and Pillow.

Writes analysis/frame-N-coverage.json alongside the capture directory's
inputs. Counts positive direct irradiance after contact attenuation, before
the surface's colour, exposure, blending and display transfer. Fog and
specular alone do not count. A submitted light may have no covered surface.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import sys

import numpy as np
from PIL import Image


LIMIT, BATCH = 128, 24
COLS, ROWS = 16, 9
BITS = ((np.arange(256)[:, None] >> np.arange(8)) & 1).astype(np.int64)
POPCOUNT = BITS.sum(axis=1).astype(np.uint8)


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def uint(value, maximum):
    return type(value) is int and 0 <= value <= maximum


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def metadata(path):
    match = re.fullmatch(r"frame-(\d+)-lights\.json", path.name)
    require(match and path.stat().st_size <= 1024 * 1024, "Expected bounded frame-N-lights.json")
    row = json.loads(path.read_text(encoding="utf-8-sig"))
    require(isinstance(row, dict) and row.get("frame") == int(match[1]), "Frame number mismatch")
    w, h = row.get("width"), row.get("height")
    require(uint(w, 16384) and uint(h, 16384) and 0 < w * h <= 4096 * 8192, "Invalid frame dimensions")
    n = row.get("submitted")
    require(uint(n, LIMIT) and uint(row.get("capacity"), LIMIT) and n <= row["capacity"], "Invalid light count")
    for field in ("eligible", "culled", "overflow", "invalid", "collected"):
        require(uint(row.get(field), 0xffffffff), f"Invalid {field}")
    require(row["collected"] == row["eligible"] + row["invalid"] and
            row["eligible"] == n + row["culled"] + row["overflow"], "Inconsistent source counts")
    require(isinstance(row.get("lights"), list) and len(row["lights"]) == n, "Invalid lights array")
    ids = set()
    for entry in row["lights"]:
        require(isinstance(entry, list) and len(entry) == 5 and uint(entry[0], 0xffffffff) and entry[0] > 0
                and all(type(v) in (float, int) and math.isfinite(v) for v in entry[1:]) and entry[4] > 0,
                "Invalid [id,x,y,z,radius] record")
        require(entry[0] not in ids, "Duplicate light ID")
        ids.add(entry[0])
    tiles = row.get("tiles")
    require(isinstance(tiles, list) and len(tiles) == COLS * ROWS and all(uint(t, n) for t in tiles),
            "Invalid 16x9 tile counts")
    require(row.get("maxTile", max(tiles)) == max(tiles), "Tile maximum mismatch")
    masks = row.get("tileMasks")
    if masks is not None:
        require(isinstance(masks, list) and len(masks) == len(tiles), "Invalid tile masks")
        for t, words in enumerate(masks):
            require(isinstance(words, list) and len(words) == 4 and all(uint(a, 0xffffffff) for a in words),
                    "Expected four u32 words per tile")
            mask = sum(word << (32 * i) for i, word in enumerate(words))
            require(not (mask >> n) and mask.bit_count() == tiles[t], f"Invalid mask for tile {t}")
            masks[t] = mask
    return row, f"frame-{match[1]}"


def read_mask(path, w, h):
    # Pillow converts 16-bit RGB PNGs into RGB8 on open. Reject them before
    # decoding so that no bits can silently change.
    with path.open("rb") as stream:
        header = stream.read(26)
    require(len(header) == 26 and header[24] == 8 and header[25] in (2, 6), f"Expected RGB8/RGBA8 in {path.name}")
    with Image.open(path) as image:
        require(image.format == "PNG" and image.size == (w, h), f"Wrong image format/size in {path.name}")
        return np.asarray(image)[:, :, :3]


def tile_union(rgb, start, seen):
    # Pixel centres select floor(uv * [16,9]). The PNG starts at the top
    # while the GPU tiles and their masks start at the bottom.
    h, w = rgb.shape[:2]
    xs = [(2 * i * w + COLS - 1) // (2 * COLS) for i in range(COLS + 1)]
    ys = [h - (2 * i * h + ROWS - 1) // (2 * ROWS) for i in range(ROWS + 1)]
    for y in range(ROWS):
        for x in range(COLS):
            tile = rgb[ys[y + 1]:ys[y], xs[x]:xs[x + 1]]
            r, g, b = map(int, np.bitwise_or.reduce(tile, axis=(0, 1)))
            seen[y * COLS + x] |= (r | (g << 8) | (b << 16)) << start


def check_plane(entry, counts, channel, bit):
    # Independent reference for the flat z=0 cm synthetic diagnostic. Test
    # the exact support of each source, not a thresholded preview colour.
    index, x, y, z, radius = entry
    h, w = channel.shape
    dx = (np.arange(w) + .5) * (1600 / w) - 800 - x
    dy = 450 - (np.arange(h) + .5) * (900 / h) - y
    xx = np.flatnonzero(abs(dx) < radius)
    yy = np.flatnonzero(abs(dy) < radius)
    d2 = dy[yy, None] ** 2 + dx[None, xx] ** 2 + z ** 2
    expected = (z > 0) & (d2 > 1.e-8) & (d2 < radius ** 2)
    hit = (channel[np.ix_(yy, xx)] & (1 << bit)) != 0
    require(counts == int(expected.sum()) and np.array_equal(hit, expected),
            f"Light {index} fixture footprint mismatch, got {counts}, expected {int(expected.sum())} pixels")


def lamp_shadows(path, prefix, data, files):
    """Count attenuated and tested light/surface pairs, never just ranked lights."""
    spec = data["lampShadows"]
    require(type(spec) is dict and spec.get("version") == 1, "Invalid lamp shadow version")
    slots, consumer = spec.get("slots"), spec.get("consumer")
    require(isinstance(slots, list) and len(slots) <= 4 and
            all(uint(i, data["submitted"] - 1) for i in slots) and len(slots) == len(set(slots)),
            "Invalid lamp shadow slots")
    require(consumer in ("local", "sfIrradiance") and type(spec.get("geometry")) is bool and
            (not spec["geometry"] or consumer == "local"), "Invalid shadow consumer")
    for key, limit in (("strength", 1), ("sourceRadiusCm", 100), ("contactStrength", 1)):
        require(type(spec.get(key)) in (int, float) and 0 <= spec[key] <= limit, "Invalid " + key)
    require(spec["strength"] > 0, "Empty lamp shadow request")
    file = path.parent / f"{prefix}-lamp-shadows.png"
    files[file.name] = digest(file)
    require(files[file.name] == spec.get("sha256"), "Lamp shadow checksum mismatch")
    rgb = read_mask(file, data["width"], data["height"])
    geom, contact, tested = (rgb[:, :, i] for i in range(3))
    ray, screen = tested & 15, tested >> 4
    valid = (1 << len(slots)) - 1
    require(not np.any((ray | screen) > valid), "Unranked shadow bit")
    require(not np.any(ray & screen), "Both shadow paths ran for the same light and pixel")
    require(not np.any((geom & ~ray) | (contact & ~screen)), "Shadow without a completed test")
    require(spec["geometry"] or not np.any(ray), "Geometry test without an atlas")
    require(spec["contactStrength"] or not np.any(screen), "Contact test while disabled")
    masks = data.get("tileMasks")
    require(masks is not None, "Shadow verification needs tile masks")
    seen = [0] * (COLS * ROWS)
    tile_union(rgb, 0, seen)
    for tile, bits in enumerate(seen):
        trial = bits >> 16
        mapped = sum(1 << slot for lane, slot in enumerate(slots)
                     if (trial | (trial >> 4)) & (1 << lane))
        require(not mapped & ~masks[tile], f"Shadow test outside tile {tile} mask")
    def summary(hit, tried):
        lights = []
        for lane, slot in enumerate(slots):
            lights.append({"slot": slot, "id": data["lights"][slot][0],
                           "tested": int(np.count_nonzero(tried & (1 << lane))),
                           "pixels": int(np.count_nonzero(hit & (1 << lane)))})
        return {"testedPairs": sum(item["tested"] for item in lights),
                "pixelLightPairs": sum(item["pixels"] for item in lights),
                "pixels": int(np.count_nonzero(hit)),
                "lamps": sum(item["pixels"] > 0 for item in lights), "lights": lights}
    return {"consumer": consumer, "geometry": summary(geom, ray), "contact": summary(contact, screen),
            "lamps": int(np.bitwise_or.reduce(geom | contact, axis=None)).bit_count()}


def analyse(path):
    data, prefix = metadata(path)
    n, w, h = data["submitted"], data["width"], data["height"]
    batches = {}
    for png in path.parent.glob(f"{prefix}-coverage-*.png"):
        match = re.fullmatch(rf"{prefix}-coverage-(\d{{3}})\.png", png.name)
        require(match and int(match[1]) in range(0, LIMIT, BATCH), f"Invalid batch {png.name}")
        batches[int(match[1])] = png
    missing = sorted(set(range(0, n, BATCH)) - batches.keys())
    require(not missing, f"Missing coverage batches {missing}")
    counts = [0] * n
    hits = np.zeros((h, w), dtype=np.uint8)
    seen = [0] * (COLS * ROWS)
    files = {path.name: digest(path)}
    for start, png in sorted(batches.items()):
        rgb = read_mask(png, w, h)
        files[png.name] = digest(png)
        tile_union(rgb, start, seen)
        for c in range(3):
            values = rgb[:, :, c]
            hits += POPCOUNT[values]
            totals = np.bincount(values.ravel(), minlength=256) @ BITS
            for b, total in enumerate(totals):
                slot = start + 8 * c + b
                if slot >= n:
                    require(not total, f"Nonzero bit for unsubmitted slot {slot} in {png.name}")
                    continue
                counts[slot] = int(total)
                if data.get("fixture"):
                    check_plane(data["lights"][slot], counts[slot], values, b)

    masks = data.get("tileMasks")
    for t, covered in enumerate(seen):
        require(covered.bit_count() <= data["tiles"][t], f"Exceeded occupancy in tile {t}")
        if masks is not None:
            require(not (covered & ~masks[t]), f"Shaded source outside tile {t} mask")
    report = {key: data[key] for key in ("frame", "width", "height", "backend", "fixture", "requested", "capacity",
              "collected", "eligible", "invalid", "culled", "submitted", "overflow", "shadowed", "contact")
              if key in data}
    report.update({
        "measurement": "positive direct surface irradiance after contact attenuation",
        "shaded": sum(v > 0 for v in counts), "coveredPixels": int(np.count_nonzero(hits)),
        "pixelLightPairs": sum(counts), "maxAtPixel": int(hits.max()),
        "validatedTileMasks": masks is not None, "sha256": files,
        "lights": [{"slot": i, "id": data["lights"][i][0], "pixels": pixels} for i, pixels in enumerate(counts)]
    })
    if "lampShadows" in data and not data.get("fixture"):
        report["lampShadows"] = lamp_shadows(path, prefix, data, files)
        report["shadowed"] = report["lampShadows"]["lamps"]
        report["measurement"] = "positive direct surface irradiance after geometry or contact attenuation"
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", type=Path, nargs="+")
    parser.add_argument("--expect-shaded", type=int, help="require exactly this many contributing lamps per view")
    parser.add_argument("--expect-submitted", type=int, help="require exactly this many submitted lamps per view")
    args = parser.parse_args()
    passed = True
    for target in args.paths:
        paths = sorted(target.glob("frame-*-lights.json")) if target.is_dir() else [target]
        if not paths:
            print(f"No light captures in {target}", file=sys.stderr)
            passed = False
        for path in paths:
            try:
                result = analyse(path)
                for key, value in (("submitted", args.expect_submitted), ("shaded", args.expect_shaded)):
                    if value is not None:
                        require(result[key] == value, f"Expected {value} {key}, measured {result[key]}")
                result["ok"] = True
                print(f"{path}: submitted {result['submitted']}, shaded {result['shaded']}, "
                      f"covered pixels {result['coveredPixels']}, peak per pixel {result['maxAtPixel']}")
                if "lampShadows" in result:
                    for kind in ("geometry", "contact"):
                        stats = result["lampShadows"][kind]
                        print(f"{kind}: {stats['lamps']} lamps, {stats['pixelLightPairs']} attenuated "
                              f"of {stats['testedPairs']} tested light/pixel pairs")
            except (OSError, ValueError, OverflowError) as error:
                result = {"ok": False, "error": str(error)}
                print(f"{path}: {error}", file=sys.stderr)
                passed = False
            if path.is_file() and re.fullmatch(r"frame-\d+-lights\.json", path.name):
                out = path.parent / "analysis"
                out.mkdir(exist_ok=True)
                name = path.name.replace("-lights.json", "-coverage.json")
                (out / name).write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
