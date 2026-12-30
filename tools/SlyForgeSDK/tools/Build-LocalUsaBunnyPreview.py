"""Prepare a local Sly 3 USA Bunny Swarmer preview from an installed extraction."""

import argparse
import hashlib
import importlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from urllib.parse import unquote


WORLD = "h_ext"
GROUP = 56
OID = 101530


def load_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2, allow_nan=False) + "\n", encoding="utf-8")


def decode_geometry(args, world, actor, objects, collision, stage):
    # The existing decoder reads the collision block before the object's section.
    resource = stage / "resource.bin"
    resource.write_bytes(collision + objects)
    request = {
        "graphicsEnd": 0,
        "objectBodyOffset": len(collision) + actor["offset"] + 13,
        "objectBodySize": actor["size"] - 13,
        "objectKey": OID,
        "classId": actor["cid"],
        "resource": f"{world}/npc_bunny_swarmer",
        "resourceId": f"SCUS-97464:{world}:{GROUP}",
    }
    request_path = stage / "request.json"
    temporary_model = stage / "raw.gltf"
    command = [str(args.decoder), str(resource), str(temporary_model), "--npc-request", str(request_path)]
    write_json(request_path, request)
    report = json.loads(subprocess.run(command, capture_output=True, check=True, timeout=30).stdout)
    if report["stop"] is not None:
        raise ValueError(f"Incomplete native shape table: {report['stop']}")
    convert = importlib.import_module("Convert-PalSlyPreviewAxes").convert
    files = []
    for row in report["shapes"]:
        if row["status"] not in {"rigid", "skinned"}:
            continue
        shape = {name: row[name] for name in ("shape", "start", "end")}
        write_json(request_path, {**request, "shape": shape})
        subprocess.run(command, check=True, timeout=30)
        converted = stage / f"shape-{shape['shape']}.gltf"
        convert(temporary_model, converted, pal_units_are_centimeters=True)
        files.append(converted)
    if len(files) != 9:
        raise ValueError(f"Expected nine ordinary Bunny Swarmer shapes, extracted {len(files)}.")
    return files


def assemble_geometry(files):
    first = load_json(files[0])
    model = {name: [] for name in ("bufferViews", "accessors", "meshes", "skins")}
    model.update(asset=first["asset"], scene=0, scenes=[{"nodes": [0]}], nodes=first["nodes"][:-1])
    binary = bytearray()
    for path in files:
        part = load_json(path)
        if part["nodes"][:-1] != model["nodes"][:len(first["nodes"]) - 1]:
            raise ValueError(f"Different source skeleton in {path.name}.")
        buffer, = part["buffers"]
        while len(binary) % 4:
            binary.append(0)
        start = len(binary)
        binary.extend((path.parent / unquote(buffer["uri"])).read_bytes())
        view_offset = len(model["bufferViews"])
        accessor_offset = len(model["accessors"])
        for view in part["bufferViews"]:
            view["byteOffset"] = start + view.get("byteOffset", 0)
            model["bufferViews"].append(view)
        for accessor in part["accessors"]:
            accessor["bufferView"] += view_offset
            model["accessors"].append(accessor)
        mesh, = part["meshes"]
        for primitive in mesh["primitives"]:
            primitive["indices"] += accessor_offset
            for name in primitive["attributes"]:
                primitive["attributes"][name] += accessor_offset
        skin, = part["skins"]
        skin["inverseBindMatrices"] += accessor_offset
        node = part["nodes"][-1]
        node.update(mesh=len(model["meshes"]), skin=len(model["skins"]))
        model["scenes"][0]["nodes"].append(len(model["nodes"]))
        model["nodes"].append(node)
        model["meshes"].append(mesh)
        model["skins"].append(skin)
    return model, binary


def attach_local_textures(model, graphics, bulk_header, output):
    decoder = importlib.import_module("Extract-PalTrainerTextures")
    materials = []
    palettes, textures, _, _ = decoder.read_render_tables(bytes(16) + graphics, 16, material_records=materials)
    bulk_size, _ = struct.unpack("<II", bulk_header)
    if not 0 < bulk_size < len(graphics):
        raise ValueError("Invalid native graphics bulk size.")
    # The native alignment is relative to the original world stream, not Graphics.bin.
    pixel_data = graphics[-bulk_size:]
    slots, images, gltf_textures = {}, [], []
    model["materials"] = []
    # Use the first frame's original color pass in this interchange preview.
    for index in (2, 4, 5, 6):
        source = materials[index]
        material = {"name": f"Bunny material {index}",
                    "pbrMetallicRoughness": {"metallicFactor": 0, "roughnessFactor": 1}}
        color_frame = source["bindings"][0]
        t, p = color_frame["texture_refs"][0], color_frame["palette_refs"][0]
        width, height, rgba = decoder.texture_rgba(palettes[p], textures[t], pixel_data)
        name = f"npc-bunny-swarmer-{index}.png"
        decoder.Image.frombytes("RGBA", (width, height), rgba).save(output / name)
        material["pbrMetallicRoughness"]["baseColorTexture"] = {"index": len(images)}
        material.update(alphaMode="MASK", alphaCutoff=0.5)
        gltf_textures.append({"source": len(images)})
        images.append({"uri": name})
        slots[index] = len(model["materials"])
        model["materials"].append(material)
    for mesh in model["meshes"]:
        for primitive in mesh["primitives"]:
            primitive["material"] = slots[primitive["extras"]["palMaterialIndex"]]
    model.update(images=images, textures=gltf_textures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--installation", type=Path, required=True)
    parser.add_argument("--recomp", type=Path, required=True, help="Local Sly3Recomp checkout for the existing Python helpers.")
    parser.add_argument("--decoder", type=Path, required=True, help="Local pal_sly_skin_preview executable with --npc-request.")
    parser.add_argument("--output", type=Path, default=Path(os.environ["LOCALAPPDATA"]) / "SlyModTools" / "USA Catalog")
    args = parser.parse_args()
    if load_json(args.installation / "installation.json")["disc"] != "SCUS_974.64":
        raise ValueError("This recipe expects an extracted Sly 3 USA installation.")
    sys.path.insert(0, str(args.recomp))
    world = args.installation / "Worlds" / WORLD
    index = load_json(world / f"{WORLD}.world.json")
    parts = {part["kind"]: part for part in index["parts"] if part.get("group") == GROUP}
    actor, = (record for record in parts["objects"]["objects"] if record["oid"] == OID and record["cid"] == 0x3A)
    objects = (world / parts["objects"]["file"]).read_bytes()
    graphics = (world / parts["graphics"]["file"]).read_bytes()
    collision = bytes.fromhex(parts["collision"]["hex"])
    bulk_header = bytes.fromhex(parts["bulk"]["hex"])
    args.output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="slyforge-bunny-", dir=args.output) as temporary:
        stage = Path(temporary)
        model, binary = assemble_geometry(decode_geometry(args, WORLD, actor, objects, collision, stage))
        attach_local_textures(model, graphics, bulk_header, stage)
        binary_file = stage / "npc-bunny-swarmer.bin"
        binary_file.write_bytes(binary)
        model["buffers"] = [{"uri": binary_file.name, "byteLength": len(binary)}]
        file = stage / "npc-bunny-swarmer.gltf"
        write_json(file, model)
        manifest = stage / "catalog.json"
        current = args.output / manifest.name
        rows = [row for row in load_json(current) if row.get("target") != f"sly3:usa:{WORLD}:{GROUP}:{OID}"] if current.is_file() else []
        rows.append({"target": f"sly3:usa:{WORLD}:{GROUP}:{OID}", "file": file.name,
                     "objectsSha256": hashlib.sha256(objects).hexdigest(),
                     "graphicsSha256": hashlib.sha256(graphics).hexdigest()})
        write_json(manifest, rows)
        for asset in [binary_file, *(stage.glob("npc-bunny-*.png")), file, manifest]:
            asset.replace(args.output / asset.name)
    print(args.output / file.name)


if __name__ == "__main__":
    main()
