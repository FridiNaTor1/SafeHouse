"""Minimal model for character-specific native gadget menu tests."""
import json
import struct


def variant(mods):
    """A single weighted triangle exercises the normal player-variant loading path."""
    folder = mods / "PlayerModels"
    folder.mkdir()
    model = dict(schema=1, id="probe", name="Probe", model="probe.glb")
    (folder / "sly.json").write_text(json.dumps(model), encoding="utf-8")
    blocks = [
        ("VEC3", 3, struct.pack("<9f", -.2, 0, 0, .2, 0, 0, 0, .4, 0)),
        ("VEC3", 3, struct.pack("<3f", 0, 0, 1) * 3),
        ("VEC4", 3, bytes(12)),
        ("VEC4", 3, struct.pack("<4f", 1, 0, 0, 0) * 3),
        ("MAT4", 1, struct.pack("<16f", *(int(i % 5 == 0) for i in range(16)))),
    ]
    views, accessors, data = [], [], b""
    for i, (kind, count, block) in enumerate(blocks):
        views.append(dict(buffer=0, byteOffset=len(data), byteLength=len(block)))
        accessors.append(dict(bufferView=i, count=count, type=kind, componentType=5121 if i == 2 else 5126))
        data += block
    accessors[0].update(min=[-.2, 0, 0], max=[.2, .4, 0])
    attrs = dict(POSITION=0, NORMAL=1, JOINTS_0=2, WEIGHTS_0=3)
    gltf = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0, 1])],
                nodes=[dict(name="Sly_XF_0"), dict(mesh=0, skin=0)],
                meshes=[dict(primitives=[dict(attributes=attrs)])],
                skins=[dict(joints=[0], inverseBindMatrices=4)], buffers=[dict(byteLength=len(data))],
                bufferViews=views, accessors=accessors)
    doc = json.dumps(gltf).encode()
    doc += b" " * (-len(doc) % 4)
    chunks = struct.pack("<I4s", len(doc), b"JSON") + doc + struct.pack("<I4s", len(data), b"BIN\0") + data
    (folder / "probe.glb").write_bytes(struct.pack("<4sII", b"glTF", 2, 12 + len(chunks)) + chunks)
