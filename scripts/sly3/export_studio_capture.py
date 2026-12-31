#!/usr/bin/env python3
"""Pack one private, matched Shader Studio v2 view. Python 3.10+ and Pillow.

python -B export_studio_capture.py frame-12-lights.json capture.sfcapture

Reads only that file and the matching sibling frame-12-colour.png and
frame-12-depth.png. Never copies PNG metadata, host paths or JSON text.
"""
import argparse
from hashlib import sha256
from io import BytesIO
import json
import math
from pathlib import Path
import re
import struct
import sys

from PIL import Image


MAGIC = b"SFCAP2\r\n"
VERSION = 1
MAX_BYTES = 64 * 1024 * 1024
MAX_PIXELS = 4096 * 2160
HEADER = struct.Struct("<8sHBB5I4H2I3fI32f")
RECORD = struct.Struct("<I8f")
TILES = struct.Struct("<576I")
assert HEADER.size == 192 and RECORD.size == 36


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def uint(value, maximum=0xffffffff):
    return type(value) is int and 0 <= value <= maximum


def floats(values, count, limit=1.e9):
    require(isinstance(values, list) and len(values) == count and
            all(type(x) in (float, int) and -limit <= x <= limit for x in values), "Invalid numeric field")
    return struct.unpack(f"<{count}f", struct.pack(f"<{count}f", *values))


def unique(fields):
    result = {}
    for key, value in fields:
        require(key not in result, "Duplicate metadata key")
        result[key] = value
    return result


def read_file(path, limit):
    require(path.is_file() and not path.is_symlink() and 0 < path.stat().st_size <= limit, "Invalid local input")
    with path.open("rb") as stream:
        raw = stream.read(limit + 1)
    require(0 < len(raw) <= limit, "Input exceeds size limit")
    return raw


def pixels(path, expected, width, height, depth):
    raw = read_file(path, 48 * 1024 * 1024)
    require(sha256(raw).hexdigest() == expected, "Capture PNG does not match the recorded SHA-256")
    # The host writes non-interlaced, opaque RGBA8. Reject container extras
    # (including metadata) and unexpected formats before the image decoder.
    require(raw[:8] == b"\x89PNG\r\n\x1a\n" and raw[8:16] == b"\x00\x00\x00\rIHDR" and
            raw[16:29] == struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0), "Expected matching RGBA8 dimensions")
    offset, count = 33, 0
    while raw[offset+4:offset+8] == b"IDAT" and count < 1024:
        offset += 12 + int.from_bytes(raw[offset:offset+4], "big")
        count += 1
    require(count and raw[offset:] == b"\0\0\0\0IEND\xaeB\x60\x82", "Unexpected PNG chunks")
    with Image.open(BytesIO(raw), formats=("PNG",)) as image:
        image.verify()
    with Image.open(BytesIO(raw), formats=("PNG",)) as image:
        require(image.getchannel("A").getextrema() == (255, 255), "Expected opaque capture alpha")
        return image.convert("RGB").tobytes() if depth else image.tobytes()


def validate_camera(m, inverse, eye):
    # The game stores column-major GLM matrices. Reject a conventional Z
    # projection, a transposed matrix or a mismatched inverse/eye.
    require(m[2] == m[6] == m[10] == 0 and m[14] > 0 and
            abs(math.hypot(m[3], m[7], m[11]) - 1) < .05, "Expected reversed-Z perspective")
    for row in (0, 1, 3):
        terms = [m[row + j * 4] * v for j, v in enumerate((*eye, 1.))]
        require(abs(sum(terms)) <= .001 + 5.e-6 * sum(map(abs, terms)), "Camera eye mismatch")
    for a, b in ((m, inverse), (inverse, m)):
        for i in range(4):
            for j in range(4):
                terms = [a[i + 4*k] * b[k + 4*j] for k in range(4)]
                require(abs(sum(terms) - (i == j)) <= .001 + 1.e-5 * sum(map(abs, terms)), "Inverse matrix mismatch")


def tile_masks(sources, matrix, eye):
    """Reproduce the CPU sphere/plane test for the staged records."""
    x, y, z, w = [matrix[i::4] for i in range(4)]
    def edge(axis, i, count):
        return [v - (2 * i / count - 1.) * t for v, t in zip(axis, w)]
    columns = [edge(x, i, 16) for i in range(17)]
    rows = [edge(y, i, 9) for i in range(10)]
    masks = [[0] * 4 for _ in range(144)]
    for slot, (_, px, py, pz, radius, *_) in enumerate(sources):
        bound = radius + 4.e-6 * max(1., *map(abs, (px, py, pz, *eye)))
        def inside(plane, sign=1):
            a, b, c, d = plane
            return sign * (a*px + b*py + c*pz + d) >= -bound * math.hypot(a, b, c)
        require(inside(z) and inside([a-b for a, b in zip(w, z)]), "Light is outside the camera depth range")
        xs = [i for i in range(16) if inside(columns[i]) and inside(columns[i+1], -1)]
        ys = [i for i in range(9) if inside(rows[i]) and inside(rows[i+1], -1)]
        require(xs and ys, "Unreachable submitted light")
        for j in ys:
            for i in xs:
                masks[j * 16 + i][slot // 32] |= 1 << (slot % 32)
    return masks


def encode(metadata, *, synthetic=False):
    match = re.fullmatch(r"frame-(\d{1,10})-lights\.json", metadata.name)
    require(match, "Expected frame-N-lights.json")
    data = json.loads(read_file(metadata, 256 * 1024).decode("utf-8-sig"), object_pairs_hook=unique)
    require(isinstance(data, dict) and isinstance(data.get("capture"), dict), "Missing capture metadata")
    capture = data["capture"]
    w, h, frame = data["width"], data["height"], data["frame"]
    require(uint(w, 4096) and uint(h, 4096) and 0 < w * h <= MAX_PIXELS, "Invalid capture dimensions")
    require(uint(frame) and frame == int(match[1]), "Frame number mismatch")
    require(uint(capture["version"]) and capture["version"] == VERSION and
            capture["depth"] == "reverse-z-rgb24-le", "Unsupported capture version or depth")
    backend = {"opengl": 1, "vulkan": 2, "synthetic": 3}.get(data["backend"])
    require((synthetic and backend == 3 and data["fixture"] is True and capture["input"] == "synthetic-plane") or
            (not synthetic and backend in (1, 2) and data["fixture"] is False and capture["input"] == "scene-pre-hud"),
            "Unsupported or mixed capture provenance")
    world, serial = capture["world"], capture["serial"]
    require(uint(world, 65535) and uint(serial), "Invalid world identity")
    eye = floats(capture["eye"], 3, 1.e8)
    matrix, inverse = floats(capture["worldToClip"], 16), floats(capture["clipToWorld"], 16)
    validate_camera(matrix, inverse, eye)
    n, capacity = data["submitted"], data["capacity"]
    require(uint(n, 128) and uint(capacity, 128) and n <= capacity and
            isinstance(data["lights"], list) and isinstance(capture["colours"], list) and
            len(data["lights"]) == n == len(capture["colours"]), "Invalid light counts")
    sources = []
    for entry, colour in zip(data["lights"], capture["colours"]):
        require(isinstance(entry, list) and len(entry) == 5 and uint(entry[0]) and
                entry[0] > (sources[-1][0] if sources else 0), "Invalid or duplicate light ID")
        p = floats(entry[1:], 4, 1.e8)
        c = floats(colour, 4, 65504.)
        require(p[3] > 0.0001 and min(c) >= 0 and max(c[:3]) > 0, "Invalid radius or colour")
        sources.append((entry[0], *p, *c))
    masks = data["tileMasks"]
    require(isinstance(masks, list) and len(masks) == 144 and
            all(isinstance(row, list) and len(row) == 4 and all(uint(v) for v in row) for row in masks)
            and masks == tile_masks(sources, matrix, eye), "Tile masks do not match the lights and camera")
    require(data["tiles"] == [sum(x.bit_count() for x in row) for row in masks], "Tile counts do not match")
    prefix = f"frame-{match[1]}-"
    colour_png, depth_png = [metadata.with_name(prefix + kind + ".png") for kind in ("colour", "depth")]
    blob = bytearray(HEADER.pack(MAGIC, VERSION, backend, 2 if synthetic else 1, w, h, world, serial, frame,
                                 capacity, n, 1, 0, w*h*4, w*h*3, *eye, HEADER.size, *matrix, *inverse))
    for source in sources:
        blob.extend(RECORD.pack(*source))
    blob.extend(TILES.pack(*(v for row in masks for v in row)))
    blob.extend(pixels(colour_png, capture["colourSha256"], w, h, False))
    blob.extend(pixels(depth_png, capture["depthSha256"], w, h, True))
    blob.extend(sha256(blob).digest())
    require(len(blob) <= MAX_BYTES, "Capture exceeds 64 MiB")
    return blob


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("metadata", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        require(args.output.suffix.lower() == ".sfcapture", "Expected .sfcapture output")
        blob = encode(args.metadata)
        with args.output.open("xb") as stream:
            stream.write(blob)
    except FileExistsError:
        sys.exit("Output already exists. Choose a new file.")
    except (OSError, ValueError, TypeError, KeyError, OverflowError, RecursionError, struct.error):
        sys.exit("Export failed. Check the capture format, matching inputs and destination.")
    print("SlyForge capture exported locally.")


if __name__ == "__main__":
    main()
