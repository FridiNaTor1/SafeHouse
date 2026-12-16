"""Rebuild both editable arena samples in a chosen output directory. Python 3.10+."""
import argparse
import json
from math import cos, sin, tau
from pathlib import Path
from struct import pack
from uuid import NAMESPACE_URL, uuid5
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

SOURCE = Path(__file__).resolve().parent
HEADERS = SOURCE.parents[1] / "include/sly"


def encode(value):
    return json.dumps(value, separators=(",", ":")).encode()


def model(boss):
    """Two original hovering robots. All parts use a bevelled elliptical hull."""
    data = bytearray()
    doc = dict(asset={"version": "2.0"}, scene=0, scenes=[{"nodes": []}], nodes=[],
               meshes=[], materials=[], accessors=[], bufferViews=[])
    palette = ((.024, .044, .08), (.96, .24, .056) if boss else (.025, .67, .56),
               (.95, .76, .23) if boss else (.85, .96, .97), (.012, .015, .034),
               (1., .88, .22) if boss else (.31, 1., .82))
    for rgb in palette:
        doc["materials"].append(dict(pbrMetallicRoughness=dict(baseColorFactor=[*rgb, 1.],
                                                            metallicFactor=.15, roughnessFactor=.55)))

    def accessor(values, index=False):
        data.extend(bytes(-len(data) % 4))
        start = len(data)
        for v in values:
            data.extend(pack("<H", v) if index else pack("<3f", *v))
        i = len(doc["accessors"])
        doc["bufferViews"].append(dict(buffer=0, byteLength=len(data) - start, byteOffset=start))
        entry = dict(bufferView=i, count=len(values), componentType=5123 if index else 5126,
                     type="SCALAR" if index else "VEC3")
        if not index:
            entry.update(min=list(map(min, zip(*values))), max=list(map(max, zip(*values))))
        doc["accessors"].append(entry)
        return i

    def hull(name, material, x, y, z, width, height, depth):
        sides = 12
        bevel = min(height * .24, width * .12, depth * .12)
        vertices, indices = [], []
        for dy, scale in ((0, .76), (bevel, 1), (height - bevel, 1), (height, .76)):
            for j in range(sides):
                angle = tau * j / sides
                vertices.append((width * scale * cos(angle) / 2, dy, depth * scale * sin(angle) / 2))
        for ring in range(3):
            for j in range(sides):
                a, b = ring*sides + j, ring*sides + (j + 1) % sides
                indices += [a, a+sides, b, b, a+sides, b+sides]
        top = 3 * sides
        for j in range(1, sides - 1):
            indices += [0, j, j+1, top, top+j+1, top+j]
        i = len(doc["nodes"])
        doc["nodes"].append(dict(name=name, mesh=i, translation=[x, y, z]))
        doc["scenes"][0]["nodes"].append(i)
        primitive = dict(attributes={"POSITION": accessor(vertices)}, indices=accessor(indices, True),
                         material=material)
        doc["meshes"].append(dict(name=name, primitives=[primitive]))

    hull("Core", 0, 0, .30, 0, .61, .48, .57)
    hull("Lift", 4, 0, .23, 0, .36, .12, .36)
    hull("Collar", 1, 0, .38, 0, .74, .19, .62)
    hull("Shell", 1, 0, .69, 0, .96, .58, .80)
    hull("Rim", 2, 0, .65, 0, .89, .14, .77)
    hull("Visor", 3, 0, .81, .21, .86, .34, .47)
    for sign, side in ((-1, "Left"), (1, "Right")):
        hull(side + "Eye", 4, sign*.15, .90, .43, .097, .15, .088)
        hull(side + "Joint", 0, sign*.46, .45, 0, .24, .34, .32)
        hull(side + "Pod", 1, sign*.54, .38, .08, .31, .28, .39)
        hull(side + "Trim", 2, sign*.54, .48, .08, .34, .07, .42)
        if boss:
            hull(side + "Tower", 2, sign*.30, 1.13, 0, .15, .37, .16)
    if boss:
        hull("Crown", 2, 0, 1.18, 0, .76, .14, .53)
        hull("Beacon", 2, 0, 1.27, 0, .17, .30, .17)
    else:
        hull("Aerial", 0, 0, 1.20, 0, .04, .20, .04)
        hull("Signal", 4, 0, 1.36, 0, .15, .14, .15)
    scale = 1.22 if boss else .86
    doc["nodes"].append(dict(name="Cinder" if boss else "Pip", scale=[scale]*3,
                             children=doc["scenes"][0]["nodes"]))
    doc["scenes"][0]["nodes"] = [len(doc["nodes"]) - 1]
    data.extend(bytes(-len(data) % 4))
    doc["buffers"] = [{"byteLength": len(data)}]
    meta = encode(doc)
    meta += b" " * (-len(meta) % 4)
    return (pack("<4sIII4s", b"glTF", 2, len(meta)+len(data)+28, len(meta), b"JSON")
            + meta + pack("<I4s", len(data), b"BIN\0") + data)


def export(root):
    files = {"src/main.cpp": (SOURCE / "main.cpp").read_text().encode(),
             "manifest.json": (SOURCE / "manifest.json").read_text().encode(),
             "files/assets/mod/pip.glb": model(False), "files/assets/mod/cinder.glb": model(True)}
    for header in ("npc.h", "boss.h"):
        files["include/" + header] = (HEADERS / header).read_text().encode()
    for folder, region in (("PAL", "Europe"), ("USA", "USA")):
        output = root / folder
        project = "NPC Arena.slyn"
        guid = str(uuid5(NAMESPACE_URL, "slyforge/npc-arena/" + region))
        metadata = dict(format="slymod", formatVersion=1, apiVersion=1, id="npc-arena",
                        name="NPC Arena", author="SlyForge", description="Pip and Cinder in the Test World",
                        version="1.0.0", game="sly3", regions=[region], changes=[],
                        workspace="slyforge.guest/1", projectGuid=guid)
        for name, content in files.items():
            (output / name).parent.mkdir(exist_ok=True, parents=True)
            (output / name).write_bytes(content)
        (output / "slyforge.project.json").write_bytes(
            encode(dict(schema=metadata["workspace"], projectGuid=guid, project=project)))
        with ZipFile(output / project, "w") as archive:
            for name, content in {"mod.json": encode(metadata), **files}.items():
                archive.writestr(ZipInfo(name), content, compress_type=ZIP_DEFLATED)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    export(parser.parse_args().output)
