"""Generate the original Harbor Workshop rig, dock and Canal Canopies fabric."""

import argparse
import math
import random
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "models"))
from build_samples import binary_gltf, box, pack_glb


def canopy(output):
    size = 256
    colors = {
        "field": (17, 114, 118),
        "blue": (13, 61, 77),
        "gold": (206, 156, 60),
        "light": (244, 208, 122),
    }
    image = Image.new("RGB", (size, size), colors["field"])
    draw = ImageDraw.Draw(image)
    for left, right, color in [(0, 7, "blue"), (9, 15, "gold"), (22, 24, "light"),
                               (39, 43, "blue"), (51, 53, "gold")]:
        draw.rectangle((left, 0, right, 255), fill=colors[color])
        draw.rectangle((255 - right, 0, 255 - left, 255), fill=colors[color])
    for y in (16, 80, 144, 208):
        for x in (86, 128, 170):
            center = y + (16 if x == 128 else 0)
            draw.polygon([(x, center - 7), (x + 5, center), (x, center + 7), (x - 5, center)], fill=colors["gold"])
            draw.line((x - 9, center, x + 9, center), fill=colors["gold"])
    rng = random.Random(204)
    pixels = image.load()
    for y in range(size):
        for x in range(size):
            fold = 6 * math.cos(x * math.tau / 64) + 2 * math.cos(y * math.tau / 64)
            thread = (3 if x % 4 == 0 else -2) + (2 if y % 3 == 0 else -1) + rng.randrange(-4, 5)
            pixels[x, y] = tuple(max(0, min(255, round(value + fold + thread))) for value in pixels[x, y])
    image.save(output / "canal-canopy.png")


def dock():
    pine, cream, bronze, iron = (0.25, 0.19, 0.15), (0.44, 0.33, 0.20), (0.65, 0.35, 0.11), (0.07, 0.12, 0.17)
    parts = [("Canal surface", (0, -0.02, 0), (7.4, 0.03, 5.2), (0.07, 0.28, 0.34), 1)]
    parts.extend((f"Pier board {i + 1:02}", (0.95, 0.18, (i - 7) * 0.33), (3.45, 0.12, 0.31),
                  cream if i % 3 == 0 else pine, 1) for i in range(15))
    for x, z in [(-0.74, -2.29), (-0.74, 2.29), (2.54, -2.29), (2.54, 2.29)]:
        parts += [("Mooring pile", (x, 0.25, z), (0.17, 0.74, 0.17), pine, 1),
                  ("Mooring band", (x, 0.45, z), (0.195, 0.12, 0.195), bronze, 1)]
    for z in (-1.9, 1.9):
        parts += [("Lantern post", (2.40, 0.88, z), (0.075, 1.27, 0.075), iron, 1),
                  ("Lantern glass", (2.40, 1.59, z), (0.20, 0.21, 0.20), (1.0, 0.68, 0.22), 0.78),
                  ("Lantern cap", (2.40, 1.72, z), (0.25, 0.07, 0.25), iron, 1.2)]
    return binary_gltf(parts)


def skiff():
    teak, black, teal, brass = (0.30, 0.17, 0.095), (0.08, 0.10, 0.12), (0.10, 0.42, 0.47), (0.69, 0.45, 0.14)
    return binary_gltf([
        ("Painted hull", (0, 0.22, 0), (1.06, 0.42, 2.70), teal, 0.57),
        ("Forepeak", (0, 0.27, 1.41), (0.82, 0.31, 0.35), teal, 0.51),
        ("Deck", (0, 0.39, 0), (0.89, 0.09, 2.62), teak, 1),
        ("Port gunwale", (-0.46, 0.48, 0), (0.080, 0.12, 2.64), brass, 1),
        ("Starboard gunwale", (0.46, 0.48, 0), (0.080, 0.12, 2.64), brass, 1),
        ("Mast", (0.05, 0.98, 0.30), (0.073, 1.10, 0.073), black, 1),
        ("Pennant", (0.28, 1.39, 0.30), (0.39, 0.21, 0.025), (0.42, 0.26, 0.71), 0.74),
        ("Bench", (0, 0.50, -0.59), (0.83, 0.10, 0.29), teak, 1),
    ])


def robot():
    bronze, violet, dark, turquoise = (0.60, 0.35, 0.095), (0.31, 0.22, 0.61), (0.09, 0.11, 0.17), (0.18, 0.85, 0.79)
    bones = [
        ("Chassis", None, (0, 0.89, 0)),
        ("Head", 0, (0, 1.35, 0)),
        ("Arm.L", 0, (0.40, 1.19, 0)),
        ("Arm.R", 0, (-0.40, 1.19, 0)),
        ("Leg.L", 0, (0.17, 0.68, 0)),
        ("Leg.R", 0, (-0.17, 0.68, 0)),
    ]
    parts = [
        ("Jacket enamel", 0, (0, 1.02, 0), (0.57, 0.48, 0.31), violet, 0.79),
        ("Chest tag", 0, (0, 1.07, 0.171), (0.15, 0.12, 0.032), bronze, 1),
        ("Buckle", 0, (0, 0.78, 0), (0.44, 0.14, 0.31), bronze, 1),
        ("Head shell", 1, (0, 1.53, 0), (0.43, 0.39, 0.35), bronze, 0.86),
        ("Visor", 1, (0, 1.55, 0.177), (0.36, 0.14, 0.04), dark, 1),
        ("Antenna", 1, (0.135, 1.79, 0), (0.032, 0.17, 0.032), dark, 1),
        ("Signal light", 1, (0.135, 1.89, 0), (0.075, 0.056, 0.07), turquoise, 0.86),
    ]
    for i, side in enumerate((1, -1)):
        parts += [
            (f"Lens {i + 1}", 1, (side * 0.094, 1.55, 0.201), (0.12, 0.066, 0.028), turquoise, 1),
            (f"Sleeve {i + 1}", 2 + i, (side * 0.40, 1.03, 0), (0.17, 0.41, 0.19), violet, 0.83),
            (f"Gripper {i + 1}", 2 + i, (side * 0.40, 0.80, 0), (0.14, 0.15, 0.18), bronze, 1),
            (f"Piston {i + 1}", 4 + i, (side * 0.17, 0.46, 0), (0.15, 0.39, 0.15), dark, 1),
            (f"Boot {i + 1}", 4 + i, (side * 0.17, 0.19, 0.055), (0.19, 0.17, 0.29), bronze, 1),
        ]

    binary, views, accessors = bytearray(), [], []

    def accessor(values, shape, component="f", bounds=False):
        flat = [value for row in values for value in row]
        binary.extend(b"\0" * (-len(binary) % 4))
        offset = len(binary)
        binary.extend(struct.pack(f"<{len(flat)}{component}", *flat))
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(binary) - offset})
        entry = {"bufferView": len(views) - 1, "componentType": {"f": 5126, "B": 5121}[component],
                 "count": len(values), "type": shape}
        if bounds:
            columns = list(zip(*values))
            entry.update(min=[min(column) for column in columns], max=[max(column) for column in columns])
        accessors.append(entry)
        return len(accessors) - 1

    nodes, inverses = [], []
    for label, parent, position in bones:
        x, y, z = position
        relative = position if parent is None else tuple(a - b for a, b in zip(position, bones[parent][2]))
        if parent is not None:
            nodes[parent].setdefault("children", []).append(len(nodes))
        nodes.append({"name": label, "translation": relative})
        inverses.append((1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -x, -y, -z, 1))

    materials, primitives = [], []
    for name, joint, center, size, color, taper in parts:
        positions, coords = box(center, size, taper)
        materials.append({"name": name, "pbrMetallicRoughness": {
            "baseColorFactor": [*color, 1], "metallicFactor": 0, "roughnessFactor": 0.68,
        }})
        primitives.append({"material": len(materials) - 1, "attributes": {
            "POSITION": accessor(positions, "VEC3", bounds=True),
            "TEXCOORD_0": accessor(coords, "VEC2"),
            "JOINTS_0": accessor([(joint, 0, 0, 0)] * len(positions), "VEC4", "B"),
            "WEIGHTS_0": accessor([(1, 0, 0, 0)] * len(positions), "VEC4"),
        }})
    mesh_node = len(nodes)
    nodes.append({"name": "Dock robot", "mesh": 0, "skin": 0})
    inverse = accessor(inverses, "MAT4")
    time = accessor([(0,), (0.45,), (1.15,), (1.6,)], "SCALAR", bounds=True)
    turn = accessor([(0, math.sin(angle / 2), 0, math.cos(angle / 2)) for angle in (0, 0.42, -0.36, 0)], "VEC4")
    gltf = {
        "asset": {"version": "2.0", "generator": "SlyForge Harbor Workshop"},
        "scene": 0, "scenes": [{"nodes": [0, mesh_node]}], "nodes": nodes,
        "meshes": [{"name": "Dock robot", "primitives": primitives}], "materials": materials,
        "skins": [{"name": "Dock robot rig", "joints": list(range(len(bones))), "skeleton": 0,
                   "inverseBindMatrices": inverse}],
        "animations": [{"name": "Lookout", "samplers": [{"input": time, "output": turn}],
                        "channels": [{"sampler": 0, "target": {"node": 1, "path": "rotation"}}]}],
        "buffers": [{"byteLength": len(binary)}], "bufferViews": views, "accessors": accessors,
    }
    return pack_glb(gltf, binary)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="directory for the generated GLBs and PNG")
    output = parser.parse_args().output
    output.mkdir(parents=True, exist_ok=True)
    canopy(output)
    (output / "workshop-dock.glb").write_bytes(dock())
    (output / "harbor-skiff.glb").write_bytes(skiff())
    (output / "dock-robot.glb").write_bytes(robot())


if __name__ == "__main__":
    main()
