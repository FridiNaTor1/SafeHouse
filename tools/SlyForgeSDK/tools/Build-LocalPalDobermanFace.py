"""Use the source-admitted Doberman face shape in the local body preview."""
from copy import deepcopy
from importlib import import_module
from io import BytesIO
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

from PIL import ImageChops


ROOT_ID = "SCES-53409:2:50"
BODY = 3
FACE = 7
FACE_KEY = 119366
FACE_NODE = 34
FACE_MATERIAL = 16
FACE_MATERIAL_KEY = 146652


def startup_eye_material(raw, resource, source_catalog, decoder, mesh_reader, cache, links, material_index):
    records, controllers = [], []
    tables = decoder.read_render_tables(raw, mesh_reader.graphics_start(raw),
                                        material_records=records, controller_records=controllers)
    material = records[material_index]
    header = bytes.fromhex(material["header_hex"])
    if (material["key"], header[4], header[5], header[23], header[24]) != (FACE_MATERIAL_KEY, 1, 2, 1, 0):
        raise ValueError("Origineel PAL-oogmateriaal of graphics-controller wijkt af")
    offset, kind, payload = controllers[0]
    key, linked, flags, count, *_ = struct.unpack("<IIHH4fII", payload)
    if (offset, kind, key, linked, flags, count) != (0x24EB, 178, FACE_MATERIAL_KEY, 0xFFFFFFFF, 1, 3):
        raise ValueError("Oorspronkelijke PAL-oogcontroller heeft een ander startcontract")
    elf = (decoder.ROOT / "disc/SCES_534.09").read_bytes()
    helpers = import_module("Attach-LocalPalPreviewTextures")
    if helpers.digest(elf) != source_catalog["elf_sha256"] or helpers.digest(raw) != resource["sha256"]:
        raise ValueError("PAL-bronbytes wijken af")
    import_module("Build-PalTrainingCharacterMaterialPlan").frame_init_evidence(elf)

    binding, = material["bindings"]
    if binding["texture_refs"] != [9, 10, 11] or binding["palette_refs"] != [21, 22, 23, 24, 25, 26]:
        raise ValueError("Oorspronkelijke frames van het PAL-oogmateriaal wijken af")
    frames = []
    for frame, bitmap in enumerate(binding["texture_refs"]):
        ordered_palettes = binding["palette_refs"][frame * 2:frame * 2 + 2][::-1]
        selected = [next(link for link in links if (
            link["source_sha256"], link["texture_index"], link["palette_index"]) == (resource["sha256"], bitmap, palette)
            and material_index in link["material_indices"]) for palette in ordered_palettes]
        frames.append({"frame": frame, "sourcePasses": selected})
    base, additive = (helpers.palette_image(decoder, tables, cache, link) for link in frames[0]["sourcePasses"])
    if base.size != (32, 32) or additive.size != base.size \
            or any(image.getchannel("A").getextrema() != (255, 255) for image in (base, additive)):
        raise ValueError("De oorspronkelijke PAL-oogstartatlas is geen ondoorzichtige 32×32-textuur")
    png = BytesIO()
    ImageChops.add(base.convert("RGB"), additive.convert("RGB")).save(png, format="PNG")
    return png.getvalue(), {
        "palMaterialIndex": material_index, "palMaterialKey": material["key"],
        "palSourceFrames": frames, "previewFrame": 0, "controllerClass": kind,
        "controllerOffset": offset, "controllerSha256": helpers.digest(struct.pack("<H", kind) + payload),
        "previewLimit": helpers.PREVIEW + " The SDK displays the original start frame and does not play the eye controller.",
    }


def add_face(base_row, base_report, files, resource, links, decoder, mesh_reader, cache, native_decoder):
    helpers = import_module("Attach-LocalPalPreviewTextures")
    batch = import_module("Export-PalNpcBatch")
    scenes = import_module("Export-PalNpcScenes")
    source_catalog = batch.read_json(batch.ROOT / "analysis/pal-character-catalog.json")
    with TemporaryDirectory(prefix="sly-pal-doberman-face-") as temp:
        temp = Path(temp)
        shapes = temp / "parts"
        assemblies = temp / "scenes"
        batch.stage(source_catalog, shapes, native_decoder, [ROOT_ID], include_rigid=True)
        assembly = scenes.stage(shapes, assemblies, [ROOT_ID])
        actor, = assembly["actors"]
        trainer = next(context for context in actor["contexts"] if context["resource_id"] == ROOT_ID)
        if (actor["resource_id"], actor["object_key"], actor["source_sha256"], trainer["stage"], trainer["primary_key"]) \
                != (ROOT_ID, 19900, resource["sha256"], 2, 12):
            raise ValueError("De oorspronkelijke PAL-Doberman-selectie wijkt af")
        for context in actor["contexts"]:
            if not {BODY, FACE}.issubset(context["initial_draw_shapes"]):
                raise ValueError("PAL-lichaam en masker zijn niet beide toegelaten door de oorspronkelijke drawselectie")
        raw = helpers.local_path(batch.RESOURCES.resolve(), resource["file"]).read_bytes()
        body, face = (actor["shapes"][index] for index in (BODY, FACE))
        if (face["pal_draw_key"], face["pal_shape_node"], face["source_geometry"], face["start"]) \
                != (FACE_KEY, FACE_NODE, "rigid", 137339) or raw[137339 + 48:137339 + 51] != bytes([9, 255, 255]):
            raise ValueError("De oorspronkelijke PAL-maskerbinding of shape-local controller wijkt af")
        model = helpers.local_path(assemblies.resolve(), actor["gltf"]).read_bytes()
        geometry = helpers.local_path(assemblies.resolve(), actor["buffer"]).read_bytes()
        if (helpers.digest(model), helpers.digest(geometry)) != (actor["gltf_sha256"], actor["buffer_sha256"]):
            raise ValueError("Controlesom van de oorspronkelijke PAL-scène wijkt af")

    eye, eye_evidence = startup_eye_material(raw, resource, source_catalog, decoder, mesh_reader, cache, links, FACE_MATERIAL)
    original = json.loads(files[base_row["file"]])
    doc = json.loads(model)
    original_material, = original["materials"]
    if original_material["extras"]["palMaterialIndex"] != 13:
        raise ValueError("Het oorspronkelijke PAL-lichaam gebruikt een ander materiaal")
    scene = doc["scenes"][trainer["scene"]]
    rig_count = actor["rig_nodes"]
    selected_nodes = [shape["node"] for shape in (body, face)]
    if any(node not in scene["nodes"] for node in selected_nodes):
        raise ValueError("De PAL-maskergeometrie staat niet in de oorspronkelijke scène")
    roots = [node for node in scene["nodes"] if node < rig_count]
    drawable_nodes = [deepcopy(doc["nodes"][index]) for index in selected_nodes]
    meshes = [doc["meshes"][node["mesh"]] for node in drawable_nodes]
    skins = [doc["skins"][node["skin"]] for node in drawable_nodes]
    for index, node in enumerate(drawable_nodes):
        node["mesh"] = node["skin"] = index

    mapping = {13: 0, FACE_MATERIAL: 1}
    for mesh in meshes:
        for primitive in mesh["primitives"]:
            primitive["material"] = mapping[primitive["extras"]["palMaterialIndex"]]
    expected_face = {primitive["extras"]["palMaterialIndex"] for primitive in meshes[1]["primitives"]}
    if expected_face != set(mapping):
        raise ValueError("Oorspronkelijk PAL-masker mist de gezicht- of oogprimitieven")

    eye_name = f"preview-textures/{helpers.digest(eye)}.png"
    buffer_name = f"preview-buffers/{helpers.digest(geometry)}.bin"
    files[eye_name] = eye
    files[buffer_name] = geometry
    doc.update(
        scene=0,
        scenes=[{"name": "PAL Doberman · body and face", "nodes": [*roots, rig_count, rig_count + 1]}],
        nodes=[*doc["nodes"][:rig_count], *drawable_nodes],
        meshes=meshes, skins=skins,
        buffers=[{"uri": buffer_name, "byteLength": len(geometry)}],
        images=[*original["images"], {"uri": eye_name}],
        textures=[*original["textures"], {"source": 1}],
        materials=[original_material, {
            "name": "PAL eye · original startup frame",
            "pbrMetallicRoughness": {"baseColorTexture": {"index": 1}, "metallicFactor": 0, "roughnessFactor": 1},
            "extras": eye_evidence,
        }],
    )
    doc["extras"][helpers.ATTACHMENT] = original["extras"][helpers.ATTACHMENT]
    doc["extras"]["palSdkDobermanFacePreview"] = {
        "sourceSceneSha256": actor["gltf_sha256"], "sourceBufferSha256": actor["buffer_sha256"],
        "scope": "Source-admitted body and head only. In-world auxiliary modifiers and effect passes are outside this preview.",
        "stage": trainer["stage"], "lookupKey": trainer["primary_key"],
        "initialDrawShapes": trainer["initial_draw_shapes"], "renderedShapes": [BODY, FACE],
        "faceNode": FACE_NODE, "faceDrawKey": FACE_KEY,
    }
    data = helpers.json_bytes(doc)
    name = f"doberman.body-face-{helpers.digest(data)[:16]}.gltf"
    files[name] = data
    report = {**base_report, "file": name, "materials": len(doc["materials"]),
              "primitives": sum(len(mesh["primitives"]) for mesh in meshes), "renderedShapes": [BODY, FACE]}
    return {**base_row, "file": name}, report
