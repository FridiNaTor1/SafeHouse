"""Check isolated GLB previews using only an original, generated model.
Pass runtime, CLI, installation root, WPF game-samples.json and evidence root.
"""
import argparse
import json
import os
from pathlib import Path
import runpy
import struct
import tempfile
import zlib

base = runpy.run_path(str(Path(__file__).with_name("Test-GuestObject.py")))
execute, require, digest = (base[k] for k in ("execute", "require", "digest"))
OPTION = "--guest-object-preview"
NAME = "object-preview.glb"


def texture(index, side):
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))
    colour = bytes(c % 256 for c in (40 + 5*index, 200 - 3*index, 145 + index))
    rows = (b"\0" + colour * side) * side
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows, 0 if side <= 256 else 6)) + chunk(b"IEND", b""))


def model(count, side, scale=1, parts=160, external=False):
    # A tapered body assembled from repeated coloured tiles. Offset the origin
    # and reuse each embedded texture several times to exercise both limits.
    views, raw = [], bytearray()

    def view(data):
        raw.extend(bytes(-len(raw) % 4))
        views.append(dict(buffer=0, byteOffset=len(raw), byteLength=len(data)))
        raw.extend(data)
        return len(views) - 1

    faces = [0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 4, 6, 0, 6, 2,
             1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3]
    coords = [float((i >> k) & 1) - .5 for i in range(8) for k in range(3)]
    accessors = [
        dict(bufferView=view(struct.pack("<24f", *coords)), componentType=5126, count=8,
             type="VEC3", min=[-.5]*3, max=[.5]*3),
        dict(bufferView=view(struct.pack("<16f", *([0, 0, 1, 0, 0, 1, 1, 1]*2))),
             componentType=5126, count=8, type="VEC2"),
        dict(bufferView=view(struct.pack("<36H", *faces)), componentType=5123, count=36, type="SCALAR")]
    images, materials, meshes = [], [], []
    for i in range(count):
        images.append(dict(bufferView=view(texture(i, side)), mimeType="image/png"))
        materials.append(dict(doubleSided=True, pbrMetallicRoughness=dict(baseColorTexture=dict(index=i))))
        meshes.append(dict(primitives=[dict(attributes=dict(POSITION=0, TEXCOORD_0=1), indices=2, material=i)]))
    if external:
        images[0] = dict(uri="texture.png")
    nodes = []
    for i in range(parts):
        z, area = divmod(i % 160, 16)
        x, y = divmod(area, 4)
        width = scale * (.85 - .1 * max(0, abs(z - 4.5) - 1.5))
        nodes.append(dict(name=f"tile_{i}", mesh=i % count, scale=[width, .45 * scale, scale],
                          translation=[1.1 + (x-1.5)*width, -.5 + (y-1.5)*.45*scale, 1.75 + (z-4.5)*scale]))
    raw.extend(bytes(-len(raw) % 4))
    gltf = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=list(range(parts)))], nodes=nodes,
                meshes=meshes, materials=materials, textures=[dict(source=i) for i in range(count)], images=images,
                accessors=accessors, bufferViews=views, buffers=[dict(byteLength=len(raw))])
    data = json.dumps(gltf).encode("ascii")
    data += b" " * (-len(data) % 4)
    return (struct.pack("<4sIII4s", b"glTF", 2, 28+len(data)+len(raw), len(data), b"JSON")
            + data + struct.pack("<I4s", len(raw), b"BIN\0") + raw)


def negatives(folder, command, mode):
    other = folder / NAME
    other.write_bytes(model(1, 4))
    inside = folder / "Profile" / NAME
    inside.write_bytes(other.read_bytes())
    for label, flags in (("outside", ["--guest-object", mode, OPTION, other]),
                         ("relative", ["--guest-object", mode, OPTION, NAME]),
                         ("duplicate", ["--guest-object", mode, OPTION, inside, OPTION, inside]),
                         ("without-object", [OPTION, inside])):
        log = execute(folder, label, *command, *flags, "--frames", 3, expected=2)
        require("guest initialized" not in log, "Preview started in the wrong profile")
    for label, content, expected in (
            ("missing", None, "missing or linked package file"),
            ("malformed", b"invalid GLB", "not a binary GLB file"),
            ("hardlink", None, "invalid local object preview"),
            ("external", model(1, 4, external=True), "external image references"),
            ("too-many-images", model(129, 4), "up to 128 embedded preview images"),
            ("too-many-pixels", model(3, 1024), "preview images exceed 2097152 pixels"),
            ("too-many-parts", model(1, 4, parts=257), "drawable part limit")):
        bad = folder / label
        bad.mkdir()
        path = bad / NAME
        if label == "hardlink":
            os.link(other, path)
        elif content is not None:
            path.write_bytes(content)
        args = list(command)
        args[args.index("--user-dir") + 1] = bad
        args[args.index("--mods") + 1] = bad / "Mods"
        (bad / "Mods").mkdir()
        log = execute(folder, label, *args, "--guest-object", mode, OPTION, path, "--frames", 3, expected=1)
        require(expected in log and "guest initialized" not in log, f"Wrong rejection for {label}")


def replay(args, root, row, region, run_negatives):
    kind, owner = row["Kind"], row["Id"]
    mode = base["MODES"][kind]
    folder = root / (kind + "-" + region)
    library, profile = folder / "Guest", folder / "Profile"
    library.mkdir(parents=True)
    (profile / "Mods").mkdir(parents=True)
    package, grant, _, wasm = base["inspect_sample"](folder, args.cli, row)
    execute(folder, "install", args.cli, "library", "install", library, package, grant)
    execute(folder, "enable", args.cli, "library", "enable", library, owner, grant)
    command = [args.runtime, "--data-dir", args.data / base["REGIONS"][region],
               "--user-dir", profile, "--mods", profile / "Mods", "--no-mod-packages", "--mod-test-world",
               "--guest-library", library, "--guest-required", owner, "--headless", "--fixed-dt",
               "--renderer", "opengl", "--size", "960x540"]
    if run_negatives:
        negatives(folder, command, mode)
    count, side, scale = (128, 128, 1) if mode == "air" else (32, 256, .45)
    local = profile / NAME
    local.write_bytes(model(count, side, scale))
    signature = digest(local)
    require(local.stat().st_size > 1024*1024, "Expected a larger local preview")
    log = execute(folder, "game", *command, "--guest-object", mode, OPTION, local,
                  "--frames", base["FRAMES"], "--press", base["PRESS"], "--screenshot", "end.png", trace=True)
    size = "2.720,1.440,8.000" if mode == "air" else "1.530,0.810,4.500"
    require(f"guest object preview {owner} batches=160 images={count} size={size} pose=off" in log
            and "160 meshes, 1920 triangles" in log, "Wrong geometry or texture budget")
    result = base["verify"](log, folder, kind, region, owner, None)
    require(digest(package) == row["Sha256"].upper() and digest(local) == signature
            and not any(digest(path) == signature for path in library.rglob("*.glb")),
            "Preview or package was changed or the private mesh entered the approved library")
    result.update(packageSha256=digest(package), wasmSha256=wasm, previewSha256=signature,
                  previewImages=count, previewPixels=count*side*side, previewBatches=160, sizeMeters=size,
                  previewRejectedCases=11 if run_negatives else 0)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "cli", "data", "samples", "output"):
        parser.add_argument(name, type=lambda s: Path(s).resolve(strict=True))
    parser.add_argument("--regions", nargs="+", choices=base["REGIONS"], default=["USA", "Europe"])
    parser.add_argument("--kinds", nargs="+", choices=base["MODES"], default=["biplane", "ship"])
    parser.add_argument("--positive-only", action="store_true")
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix="object-preview-", dir=args.output))
    print(root, flush=True)
    version = "slyforge-guest-object-preview/1"
    host = args.runtime.read_bytes()
    require(b"--guest-object-preview-support\0" in host and (version + "\0").encode() in host,
            "Preview support absent. The runtime has not been started.")
    del host
    require(execute(root, "probe", args.runtime, OPTION + "-support").strip() == version, "Unsupported runtime")
    summary = dict(runtimeSha256=digest(args.runtime), samples=str(args.samples), cases={})
    rows = json.loads(args.samples.read_bytes())
    for region in args.regions:
        base["check_installation"](args.data / base["REGIONS"][region], region)
        for kind in args.kinds:
            row, = [r for r in rows if r.get("Kind") == kind]
            label = kind + "-" + region
            print("RUN", label, flush=True)
            result = replay(args, root, row, region, not args.positive_only and not summary["cases"])
            summary["cases"][label] = result
            (root / "results.json").write_text(json.dumps(summary, indent=2))
            print("PASS", label, flush=True)
    require(summary["runtimeSha256"] == digest(args.runtime), "Runtime changed during replay")


if __name__ == "__main__":
    main()
