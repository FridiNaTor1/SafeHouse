"""Build original static GLBs and an original 128x128 texture. Python 3, no dependencies."""

import argparse
import base64
import json
import struct
import zlib
from pathlib import Path


def checker_png():
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    size = 128
    swatches = (bytes((34, 29, 59, 255)), bytes((197, 149, 50, 255)))
    rows = bytearray()
    for y in range(size):
        rows.append(0)
        for x in range(size):
            rows.extend(swatches[(x // 16 + y // 16) % 2])
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(rows))
        + chunk(b"IEND", b"")
    )


def box(center, size, lower_width=1):
    """Make six outward-facing quads with a separate UV square for each face."""
    signs = (
        (-1, -1, -1), (1, -1, -1), (1, 1, -1), (-1, 1, -1),
        (-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1),
    )
    x, y, z = center
    w, h, d = (component * 0.5 for component in size)
    points = [
        (x + sx * w * (lower_width if sy < 0 else 1), y + sy * h, z + sz * d)
        for sx, sy, sz in signs
    ]
    faces = (
        (0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4),
        (3, 7, 6, 2), (0, 4, 7, 3), (1, 2, 6, 5),
    )
    indices = (0, 1, 2, 0, 2, 3)
    uv = ((0, 1), (1, 1), (1, 0), (0, 0))
    vertices = [points[face[index]] for face in faces for index in indices]
    return vertices, [uv[index] for _ in faces for index in indices]


def binary_gltf(parts, texture=None):
    binary = bytearray()
    views = []
    accessors = []

    def accessor(values, shape):
        offset = len(binary)
        components = [component for value in values for component in value]
        binary.extend(struct.pack(f"<{len(components)}f", *components))
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(binary) - offset})
        columns = list(zip(*values))
        accessors.append({
            "bufferView": len(views) - 1, "componentType": 5126, "count": len(values), "type": shape,
            "min": [min(column) for column in columns], "max": [max(column) for column in columns],
        })
        return len(accessors) - 1

    meshes, materials, nodes = [], [], []
    for index, (name, center, size, color, taper) in enumerate(parts):
        points, uv = box(center, size, taper)
        primitive = {"attributes": {"POSITION": accessor(points, "VEC3"), "TEXCOORD_0": accessor(uv, "VEC2")},
                     "material": index}
        pbr = {"baseColorFactor": [*color, 1], "metallicFactor": 0, "roughnessFactor": 0.8}
        if texture is not None and index == 0:
            pbr["baseColorTexture"] = {"index": 0}
        materials.append({"name": name, "pbrMetallicRoughness": pbr})
        meshes.append({"primitives": [primitive]})
        nodes.append({"name": name, "mesh": index})

    gltf = {
        "asset": {"version": "2.0", "generator": "SlyForge SDK original samples"},
        "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}],
        "nodes": nodes, "meshes": meshes, "materials": materials,
        "buffers": [{"byteLength": len(binary)}], "bufferViews": views, "accessors": accessors,
    }
    if texture is not None:
        gltf["images"] = [{"uri": "data:image/png;base64," + base64.b64encode(texture).decode()}]
        gltf["textures"] = [{"source": 0}]

    return pack_glb(gltf, binary)


def pack_glb(gltf, binary):
    encoded = json.dumps(gltf, separators=(",", ":"), allow_nan=False).encode("utf-8")
    encoded += b" " * (-len(encoded) % 4)
    return (
        struct.pack("<4sII", b"glTF", 2, 28 + len(encoded) + len(binary))
        + struct.pack("<I4s", len(encoded), b"JSON") + encoded
        + struct.pack("<I4s", len(binary), b"BIN\x00") + binary
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="directory for generated files")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    texture = checker_png()
    wood, gold, dark, violet = (0.32, 0.14, 0.06), (0.60, 0.36, 0.08), (0.03, 0.03, 0.09), (0.32, 0.17, 0.56)
    models = {
        "checker-crate": [
            ("Crate sides", (0, 0.5, 0), (0.92, 0.97, 0.92), (1, 1, 1), 1),
            ("Crate base", (0, 0.05, 0), (1, 0.1, 1), wood, 1),
            ("Crate lid", (0, 1, 0), (1, 0.10, 1), gold, 1),
        ],
        "harbor-skiff": [
            ("Tapered hull", (0, 0.34, 0), (1.3, 0.68, 3.2), wood, 0.48),
            ("Deck", (0, 0.69, 0), (1.15, 0.10, 2.98), gold, 1),
            ("Mast", (0, 1.65, 0), (0.10, 1.91, 0.10), wood, 1),
            ("Harbor flag", (0.28, 2.32, 0), (0.48, 0.40, 0.035), violet, 1),
        ],
        "dock-robot": [
            ("Body", (0, 1.08, 0), (0.65, 0.58, 0.30), violet, 0.8),
            ("Head", (0, 1.61, 0), (0.47, 0.45, 0.36), dark, 0.85),
            ("Faceplate", (0, 1.61, 0.19), (0.33, 0.14, 0.04), gold, 1),
            *[(name, (side * gap, y, 0), size, color, 1)
              for side, label in ((-1, "Left"), (1, "Right"))
              for name, gap, y, size, color in (
                  (label + " arm", 0.46, 1.04, (0.18, 0.53, 0.18), dark),
                  (label + " leg", 0.18, 0.38, (0.23, 0.74, 0.25), dark),
              )],
        ],
    }
    (args.output / "harbor-checker.png").write_bytes(texture)
    for name, parts in models.items():
        (args.output / f"{name}.glb").write_bytes(binary_gltf(parts, texture if name == "checker-crate" else None))
    print(f"Built 3 static .glb samples and 1 replacement PNG in {args.output}")


if __name__ == "__main__":
    main()
