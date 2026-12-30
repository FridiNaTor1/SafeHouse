"""Check the GT's packed texture coordinates after GLB quantisation."""
import argparse
import ast
from collections import Counter
from functools import lru_cache
from pathlib import Path
import struct
from gt_nodes import read_glb

ROOT = Path(__file__).resolve().parents[1]


def layout():
    # The palette is authored in Blender. Read its constants without bpy.
    tree = ast.parse((ROOT / "model/finishes.py").read_text(encoding="utf-8"))
    fields = {stmt.targets[0].id: ast.literal_eval(stmt.value)
              for stmt in tree.body if isinstance(stmt, ast.Assign)
              and isinstance(stmt.targets[0], ast.Name)
              and stmt.targets[0].id in ("TILES", "SWATCHES")}
    return fields["TILES"], len(fields["SWATCHES"])


TILES, COLOURS = layout()


@lru_cache(maxsize=65536)
def tile(point):
    u, v = point
    x, y = u * 1024 / 65535, (65535 - v) * 1024 / 65535
    if y >= 960:
        if v == 2048 and x < COLOURS * 42 and abs(x % 42 - 21) < .01:
            return "flat"
        raise ValueError(f"Outside the centre of a solid colour at {point}")
    for name, (left, bottom, width, height) in TILES.items():
        # Leave at least three texels for the bilinear filter at the seam.
        if left+3 <= x <= left+width-3 and bottom+3 <= y <= bottom+height-3:
            return name
    raise ValueError(f"Outside an atlas inset at {point}")


def triangle(a, b, c):
    region = tile(a)
    if region != tile(b) or region != tile(c):
        raise ValueError("Triangle crosses an atlas boundary")
    if region == "flat":
        if a != b or a != c:
            raise ValueError("Triangle spans multiple solid colours")
    elif (b[0]-a[0])*(c[1]-a[1]) == (b[1]-a[1])*(c[0]-a[0]):
        raise ValueError(f"Collapsed UV triangle on {region}")
    return region


def check(path):
    doc = read_glb(path)
    raw = path.read_bytes()
    data = memoryview(raw)[28 + struct.unpack_from("<I", raw, 12)[0]:]

    def values(index, kind):
        acc = doc["accessors"][index]
        if acc["type"] != kind or "sparse" in acc:
            raise ValueError(f"Invalid {kind} accessor")
        if kind == "VEC2" and (acc["componentType"] != 5123 or not acc.get("normalized")):
            raise ValueError("Expected packed normalized GT coordinates")
        fmt = struct.Struct("<" + ("2H" if kind == "VEC2" else
                                   {5121: "B", 5123: "H", 5125: "I"}[acc["componentType"]]))
        view = doc["bufferViews"][acc["bufferView"]]
        base = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
        stride = view.get("byteStride", fmt.size)
        return [fmt.unpack_from(data, base+i*stride) for i in range(acc["count"])]

    counts = Counter()
    for mesh in doc["meshes"]:
        for part in mesh["primitives"]:
            pbr = doc["materials"][part["material"]]["pbrMetallicRoughness"]
            if pbr["baseColorTexture"]["index"] != 0:
                raise ValueError("GT surfaces must share the embedded atlas")
            uv = values(part["attributes"]["TEXCOORD_0"], "VEC2")
            idx = values(part["indices"], "SCALAR")
            if len(idx) % 3 or len(uv) != doc["accessors"][part["attributes"]["POSITION"]]["count"]:
                raise ValueError("Texture or triangle stream is incomplete")
            for i in range(0, len(idx), 3):
                try:
                    region = triangle(*(uv[j] for j, in idx[i:i+3]))
                except ValueError as exc:
                    raise ValueError(f"{mesh['name']} face {i//3}: {exc}") from exc
                counts[region] += 1
    flat = counts.pop("flat", 0)
    if not flat or not counts:
        raise ValueError("Missing surface or solid-colour coordinates")
    print(f"GT atlas: {sum(counts.values())} textured triangles in {len(counts)} tiles, "
          f"{flat} solid-colour triangles. All mappings valid.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("model", nargs="?", type=Path, default=ROOT / "files/assets/models/vehicles/body.glb")
    check(parser.parse_args().model)
