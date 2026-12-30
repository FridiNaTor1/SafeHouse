"""Attach locally decoded PAL atlas previews without changing the source glTFs."""
import argparse
import hashlib
from importlib import import_module
from io import BytesIO
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from urllib.parse import quote, unquote

from PIL import Image, ImageChops


FIXTURES = {
    "sly3:pal:i_trainer:50:19900": ("SCES-53409:2:50", 19900, "i_trainer/050-doberman_guard.bin"),
    "sly3:pal:i_trainer:97:25": ("SCES-53409:2:97", 25, "i_trainer/097-bentley.bin"),
    "sly3:pal:i_trainer:176:26": ("SCES-53409:2:176", 26, "i_trainer/176-murray.bin"),
}
ATTACHMENT = "palSdkTextureAttachment"
PREVIEW = "Opaque kind 1 neutral preview: clamped encoded grayscale-base plus additive RGB. Original GS lighting, filtering, fog and framebuffer composition are outside this preview."


def digest(data):
    return hashlib.sha256(data).hexdigest()


def json_bytes(value):
    return (json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + "\n").encode("utf-8")


def local_path(root, relative):
    if not isinstance(relative, str) or "\\" in relative or ":" in relative:
        raise ValueError(f"Ongeldig lokaal PAL-pad: {relative}")
    parts = relative.split("/")
    if any(part in {"", ".", ".."} for part in parts):
        raise ValueError(f"Ongeldig lokaal PAL-pad: {relative}")
    path = root.joinpath(*parts).resolve()
    if not path.is_relative_to(root):
        raise ValueError(f"PAL-pad valt buiten de lokale map: {relative}")
    return path


def palette_image(decoder, tables, cache, link):
    palettes, bitmaps, _, section = tables
    width, height, rgba = decoder.texture_rgba(
        palettes[link["palette_index"]], bitmaps[link["texture_index"]], section)
    if (width, height) != (link["width"], link["height"]) or digest(rgba) != link["rgba_sha256"]:
        raise ValueError(f"PAL-decodering wijkt af voor {link['resource']} → {link['file']}")
    png = local_path(cache, link["file"]).read_bytes()
    if digest(png) != link["png_sha256"]:
        raise ValueError(f"PAL-PNG-controlesom wijkt af voor {link['file']}")
    with Image.open(BytesIO(png)) as image:
        if image.size != (width, height) or image.convert("RGBA").tobytes() != rgba:
            raise ValueError(f"PAL-PNG-pixels wijken af voor {link['file']}")
    return Image.frombytes("RGBA", (width, height), rgba)


def derive(row, catalog, fixture, resource, links, decoder, mesh_reader, materials, cache, files):
    resource_id, object_id, resource_name = fixture
    current = json.loads(local_path(catalog, row["file"]).read_bytes())
    previous = current.get("extras", {}).get(ATTACHMENT, {})
    source_name = previous.get("sourceModel", row["file"])
    model_bytes = local_path(catalog, source_name).read_bytes()
    doc = json.loads(model_bytes)
    source = doc.get("extras", {}).get("palSource", {})
    if (source.get("resource"), source.get("objectKey")) != (resource_name, object_id):
        raise ValueError(f"{row['name']}: glTF hoort niet bij PAL-resource {resource_id}/{object_id}")
    if any(doc.get(field) for field in ("materials", "images", "textures")):
        raise ValueError(f"{row['name']}: bronmodel heeft al materialen of textures")
    if previous and digest(model_bytes) != previous.get("sourceModelSha256"):
        raise ValueError(f"{row['name']}: bronmodel is na de eerdere koppeling gewijzigd")
    files[source_name] = model_bytes

    source_parent = Path(source_name).parent
    for buffer in doc["buffers"]:
        name = (source_parent / unquote(buffer["uri"])).as_posix()
        data = local_path(catalog, name).read_bytes()
        if len(data) != buffer["byteLength"]:
            raise ValueError(f"PAL-modelbuffer heeft een onjuiste lengte: {name}")
        files[name] = data
        immutable = f"preview-buffers/{digest(data)}.bin"
        files[immutable] = data
        buffer["uri"] = immutable

    source_data = local_path(materials.ROOT.resolve() / "assets/level-resources", resource_name).read_bytes()
    if resource["resource_id"] != resource_id or digest(source_data) != resource["sha256"]:
        raise ValueError(f"{row['name']}: SHA-256 van het originele PAL-resource wijkt af")
    render_source = materials.read_render_source(resource, links)
    tables = decoder.read_render_tables(source_data, mesh_reader.graphics_start(source_data))
    cache_images = {}
    primitives = [primitive for mesh in doc["meshes"] for primitive in mesh["primitives"]]
    slots = sorted({entry["extras"]["palMaterialIndex"] for entry in primitives})
    if not slots:
        raise ValueError(f"{row['name']}: geen PAL-materiaalreferenties in het glTF-model")

    bindings = {}
    doc.update(materials=[], images=[], textures=[])
    for slot in slots:
        result = materials.resolve_material(slot, render_source, cache_images, allow_kind7=True)
        if result["binding"] != "opaque_pal_kind1_preview":
            raise ValueError(f"{row['name']}: PAL-materiaal {slot} valt buiten de opaque kind 1-preview")
        selected = {
            entry["png"]: next(link for link in links if (
                link["texture_index"], link["palette_index"], link["file"]
            ) == (entry["texture_index"], entry["palette_index"], entry["png"]) and slot in link["material_indices"])
            for entry in result["source_slots"]
        }
        source_links = [selected[path] for path in result["preview_images"]]
        base, additive = (palette_image(decoder, tables, cache, link) for link in source_links)
        if base.size != additive.size or any(img.getchannel("A").getextrema() != (255, 255) for img in (base, additive)):
            raise ValueError(f"{row['name']}: PAL-materiaal {slot} bevat onverwachte afmetingen of transparantie")
        target_png = BytesIO()
        ImageChops.add(base.convert("RGB"), additive.convert("RGB")).save(target_png, format="PNG")
        blob = target_png.getvalue()
        name = f"preview-textures/{digest(blob)}.png"
        files[name] = blob
        index = len(doc["materials"])
        doc["images"].append({"uri": quote(name)})
        doc["textures"].append({"source": index})
        doc["materials"].append({
            "name": f"PAL materiaal {slot}",
            "pbrMetallicRoughness": {"baseColorTexture": {"index": index}, "metallicFactor": 0, "roughnessFactor": 1},
            "extras": {"palMaterialIndex": slot, "palMaterialKey": result["material_key"],
                       "palSourcePasses": source_links, "previewLimit": PREVIEW},
        })
        bindings[slot] = index

    for primitive in primitives:
        primitive["material"] = bindings[primitive["extras"]["palMaterialIndex"]]
    doc["extras"][ATTACHMENT] = {
        "version": 1, "sourceModel": source_name, "sourceModelSha256": digest(model_bytes),
        "resourceId": resource_id, "sourceResourceSha256": resource["sha256"], "previewLimit": PREVIEW,
    }
    data = json_bytes(doc)
    result_name = f"{Path(source_name).stem}.textured-{digest(data)[:16]}.gltf"
    files[result_name] = data
    return {**row, "file": result_name}, {
        "name": row["name"], "file": result_name, "resourceId": resource_id,
        "materials": len(bindings), "primitives": len(primitives), "sourceModelSha256": digest(model_bytes),
    }


def publish(output, files, catalog_bytes):
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix=".pal-texture-stage-", dir=output) as temp:
        stage = Path(temp)
        pending = []
        for name, data in files.items():
            path = local_path(output, name)
            if path.exists():
                if path.read_bytes() != data:
                    raise ValueError(f"Een bestaand lokaal bron- of previewbestand wijkt af: {path}")
                continue
            staged = local_path(stage, name)
            staged.parent.mkdir(parents=True, exist_ok=True)
            staged.write_bytes(data)
            pending.append((staged, path))
        index = stage / "catalog.json"
        index.write_bytes(catalog_bytes)
        for staged, path in pending:
            path.parent.mkdir(parents=True, exist_ok=True)
            os.replace(staged, path)
        index_target = local_path(output, "catalog.json")
        if not index_target.exists() or index_target.read_bytes() != catalog_bytes:
            os.replace(index, index_target)


def attach(catalog, output, recomp, native_decoder):
    sys.path.insert(0, str(recomp))
    sys.dont_write_bytecode = True
    decoder = import_module("Extract-PalTrainerTextures")
    mesh_reader = import_module("Export-PalMeshes")
    materials = import_module("Prepare-PalTrainerWorldMaterials")
    if materials.ROOT.resolve() != recomp:
        raise ValueError("De PAL-decoder komt niet uit de gekozen Sly3Recomp-map")
    cache = (recomp / "assets/textures/batch").resolve()
    index = json.loads((recomp / "assets/level-resources/index.json").read_bytes())
    resources = {resource["file"]: resource for level in index["levels"] for resource in level["resources"]}
    texture_manifest = json.loads((cache / "batch-all.json").read_bytes())
    rows = json.loads(local_path(catalog, "catalog.json").read_bytes())
    files = {}
    result = []
    reports = []
    for row in rows:
        fixture = FIXTURES.get(row["target"])
        if fixture is None:
            if catalog == output:
                result.append(row)
            continue
        resource_name = fixture[2]
        links = [link for link in texture_manifest["bindings"] if link["resource"] == resource_name]
        for link in links:
            local_path(cache, link["file"])
        updated, report = derive(row, catalog, fixture, resources[resource_name], links,
                                 decoder, mesh_reader, materials, cache, files)
        if fixture[0] == "SCES-53409:2:50":
            updated, report = import_module("Build-LocalPalDobermanFace").add_face(
                updated, report, files, resources[resource_name], links,
                decoder, mesh_reader, cache, native_decoder.resolve(strict=True))
        result.append(updated)
        reports.append(report)
    if not reports:
        raise ValueError("Geen van de ondersteunde originele PAL-modellen staat in de lokale SDK-catalogus")
    publish(output, files, json_bytes(result))
    return reports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog", type=Path,
                        default=Path(os.environ["LOCALAPPDATA"]) / "SlyModTools" / "PAL Catalog")
    parser.add_argument("--output", type=Path, help="Write an independent staged catalog of the supported models.")
    parser.add_argument("--recomp", type=Path, required=True, help="Local Sly3Recomp checkout and its decoded texture cache.")
    parser.add_argument("--doberman-decoder", type=Path,
                        default=Path(__file__).resolve().parents[1] / "verification/pal-catalog-tool/pal-s3-model-export.exe",
                        help="Native PAL model decoder compiled by Build-LocalPalCatalog.ps1.")
    args = parser.parse_args()
    catalog = args.catalog.resolve()
    output = (args.output or catalog).resolve()
    try:
        result = attach(catalog, output, args.recomp.resolve(strict=True), args.doberman_decoder)
    except (ImportError, OSError, StopIteration, KeyError, TypeError, ValueError) as error:
        parser.exit(1, f"PAL-texturekoppeling mislukt: {error}\n")
    print(json.dumps({"catalog": str(output / "catalog.json"), "verified": result}, ensure_ascii=False))


if __name__ == "__main__":
    main()
