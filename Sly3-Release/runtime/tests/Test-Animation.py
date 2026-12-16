"""Animation73. Isolated native CPU + draw-record test, no OpenGL context.

Run with an LLVM MinGW toolchain on PATH. Pass --wasm-cc to check the
freestanding guest header too. Never accesses an installed game or profile.
"""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
TESTS = Path("Sly3-Release/runtime/tests")


def fixture(issue=""):
    binary = bytearray()
    views, accessors = [], []

    def data(kind, width, values, unsigned=False):
        array = struct.pack("<" + ("B" if unsigned else "f") * len(values), *values)
        views.append(dict(buffer=0, byteOffset=len(binary), byteLength=len(array)))
        binary.extend(array)
        accessors.append(dict(bufferView=len(views)-1, componentType=5121 if unsigned else 5126,
                              count=len(values)//width, type=kind))
        return len(accessors)-1

    xyz = data("VEC3", 3, [0, 0, 0, 1, 0, 0, 0, 1, 0])
    joint = data("VEC4", 4, [0, 1, 0, 0, 0, 2 if issue == "index" else 1, 0, 0, 0, 1, 0, 0], True)
    weights = data("VEC4", 4, [1, 0, 0, 0, .5, .2 if issue == "weight" else .5, 0, 0, 0, 1, 0, 0])
    identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    inverse = identity.copy()
    inverse[13] = -1
    if issue == "singular":
        inverse[0] = 0
    bind = data("MAT4", 16, identity + inverse)
    time = data("SCALAR", 1, [0, 0 if issue == "time" else 1])
    rise = data("VEC3", 3, [0, 1, 0, 0, float("nan") if issue == "nan" else 3, 0])
    fall = data("VEC3", 3, [0, 0, 0, 0, 1, 0])
    spin = data("VEC4", 4, [0, 0, 0, 1, 0, 0 if issue == "quaternion" else 1, 0, 0])

    def clip(name, accessor, node=1, path="translation", mode="LINEAR", **extras):
        return dict(name=name, samplers=[dict(input=time, output=accessor, interpolation=mode)],
                    channels=[dict(sampler=0, target=dict(node=node, path=path))], extras={"slyforge": extras})

    clips = [clip("rise", rise, category="lift", loop=True, next=["absent" if issue == "edge" else "drop"]),
             clip("drop", fall, blendSeconds=.5, mode="STEP"),
             clip("rotate", spin, path="rotation")] + [clip("filler"+str(i), rise) for i in range(8)]
    if issue == "duplicate":
        clips[-1]["name"] = "rise"
    doc = dict(asset={"version": "2.0"}, scene=0, scenes=[{"nodes": [0, 2]}],
               nodes=[dict(name="root", children=[1]), dict(name="tip", translation=[0, 1, 0]),
                      dict(name="mesh", skin=0, mesh=0, translation=[0, .25, 0])],
               skins=[dict(joints=[0, 1], skeleton=0, inverseBindMatrices=bind)],
               materials=[dict(doubleSided=True, pbrMetallicRoughness={"baseColorFactor":[1,.18,.01,1]})],
               meshes=[dict(primitives=[dict(material=0, attributes=dict(POSITION=xyz, JOINTS_0=joint, WEIGHTS_0=weights))])],
               animations=clips, accessors=accessors, bufferViews=views, buffers=[dict(byteLength=len(binary))])
    if issue == "cycle":
        doc["nodes"][1]["children"] = [0]
    chunk = json.dumps(doc, separators=(",", ":")).encode("ascii")
    chunk += b" " * (-len(chunk) % 4)
    return (struct.pack("<4sIII4s", b"glTF", 2, 28+len(chunk)+len(binary), len(chunk), b"JSON")
            + chunk + struct.pack("<I4s", len(binary), b"BIN\0") + binary)


def run(args, folder):
    def execute(*cmd):
        subprocess.run(cmd, check=True, cwd=ROOT, timeout=150)

    if args.wasm_cc:
        execute(args.wasm_cc, "--target=wasm32", "-nostdlib", "-std=c++20", "-fsyntax-only",
                "-Itools/SlyForgeSDK/guest/include", TESTS / "animation_guest.cpp")
    objects = []
    defines = ["-DSLY_RUNTIME_BEHAVIOR=1", "-DSLY3_EDITOR=0", "-std=c++20",
               "-ISly3-Release", "-ILibraries/include", "-Iplatform", "-Iplatform/render",
               "-Ieditor", "-ILibraries/cgltf", "-ILibraries/ufbx"]
    for file in ("Libraries/miniz/miniz.c", "Libraries/ufbx/ufbx.c", "editor/core/model.cpp",
                 "Sly3-Release/runtime/animation_api.cpp", TESTS / "animation_unittest.cpp"):
        path = Path(file)
        obj = folder / (path.stem + ".o")
        cc = [args.cc] if path.suffix == ".c" else [args.cxx, *defines]
        execute(*cc, "-c", path, "-o", obj)
        objects.append(obj)
    exe = folder / "Animation73.exe"
    execute(args.cxx, *objects, "-o", exe)
    cases = []
    for issue in ("", "index", "weight", "singular", "time", "nan", "quaternion", "edge", "duplicate", "cycle"):
        path = folder / ((issue or "valid") + ".glb")
        path.write_bytes(fixture(issue))
        cases.append(path)
    execute(exe, "downloads/slyforge-sdk/samples/canal-coupe/PAL/files/assets/models/vehicles/body.glb", *cases)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="clang")
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--wasm-cc")
    with tempfile.TemporaryDirectory(prefix="Animation73-") as directory:
        run(parser.parse_args(), Path(directory))
