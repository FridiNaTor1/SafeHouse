#!/usr/bin/env python3
"""Derive the data-only launcher sample from the reviewed Astra Jetpack Pro release."""

import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import struct
import tempfile
import zipfile


# Only this exact release is covered by the native flight implementation.
# Review the flight parameters and GLB layout before changing these pins.
PACKAGE_ID = "astra-jetpack-pro"
SOURCE_BYTES = 1_282_417
SOURCE_SHA256 = "b634f3da7d1c6bf03996a3d2e35ba42dc2dbeba5d15d08f99926de0b6513fd49"
BASE = "files/Gadgets/Definitions/" + PACKAGE_ID + "/"


def encode(value):
    return json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":"), allow_nan=False).encode()


def static_attachment(data: bytes) -> bytes:
    """Keep the original opaque chassis, materials and image without guest-controlled flames."""
    magic, version, size, length, kind = struct.unpack_from("<4sIII4s", data)
    if (magic, version, size, kind) != (b"glTF", 2, len(data), b"JSON"):
        raise ValueError("Expected a GLB 2.0 attachment")
    model = json.loads(data[20:20 + length])
    binary = data[28 + length:]
    if struct.unpack_from("<I4s", data, 20 + length) != (len(binary), b"BIN\0"):
        raise ValueError("Expected one embedded buffer")

    # The reviewed export appends eight emitters (four shared meshes). The
    # classic engine supplies its own trail and never moves those emitters.
    flames = [f"Astra flame {side} {n}" for side in "LR" for n in range(4)]
    if ([node["name"] for node in model["nodes"][33:]] != flames or
            [node["mesh"] for node in model["nodes"][:33]] != list(range(33)) or
            model["scenes"][0]["nodes"] != list(range(41)) or "animations" in model):
        raise ValueError("Unexpected Astra chassis or flame layout")
    model["scenes"][0]["nodes"] = list(range(33))
    del model["nodes"][33:]
    del model["meshes"][33:]

    # All retained accessors and views form continuous prefixes, including
    # the embedded image. Drop the unused pose samples and emitter geometry.
    primitives = [p for mesh in model["meshes"] for p in mesh["primitives"]]
    used = {a for p in primitives for a in [p["indices"], *p["attributes"].values()]}
    if used != set(range(len(used))):
        raise ValueError("Chassis accessors are not a prefix")
    del model["accessors"][len(used):]
    views = {v["bufferView"] for v in model["accessors"] + model["images"]}
    if views != set(range(len(views))):
        raise ValueError("Chassis buffer views are not a prefix")
    del model["bufferViews"][len(views):]
    end = max(v.get("byteOffset", 0) + v["byteLength"] for v in model["bufferViews"])
    binary = binary[:end]
    model["buffers"] = [{"byteLength": len(binary)}]
    binary += b"\0" * (-len(binary) % 4)
    text = encode(model)
    text += b" " * (-len(text) % 4)
    return (struct.pack("<4sIII4s", b"glTF", 2, 28 + len(text) + len(binary), len(text), b"JSON")
            + text + struct.pack("<I4s", len(binary), b"BIN\0") + binary)


def classic(payload: bytes) -> bytes:
    """Return one classic format-1 ZIP in memory. Do not copy the WASM or its grants."""
    if len(payload) != SOURCE_BYTES or hashlib.sha256(payload).hexdigest() != SOURCE_SHA256:
        raise ValueError("Expected the reviewed universal Astra Jetpack Pro 1.0.0 archive")
    with zipfile.ZipFile(io.BytesIO(payload)) as package:
        manifest = json.loads(package.read("mod.json"))
        guest = manifest.pop("runtime")
        if manifest["id"] != PACKAGE_ID or guest["key"] != PACKAGE_ID + ":ability":
            raise ValueError("Unexpected gadget identity")
        del manifest["permissions"]
        manifest.update(format_version=1, regions=["Europe v1.00", "Europe", "USA"])

        # modgadget.cpp uses the definition stem as the persistent item key
        # and requires matching model and sound filenames for native gadgets.
        path = BASE + "ability.json"
        definition = json.loads(package.read(path))
        definition["behavior"] = "jetpack"
        attachment = definition["attachment"]
        model = static_attachment(package.read(BASE + "Models/" + attachment["file"]))
        attachment["file"] = "ability.glb"
        files = {"mod.json": encode(manifest), "cover.png": package.read("cover.png"),
                 BASE + "Models/ability.glb": model}
        for event in ("start", "stop", "overheat"):
            field = event + "SoundFile"
            name = "ability-" + event + ".wav"
            files[BASE + "Audio/" + name] = package.read(BASE + "Audio/" + definition[field])
            definition[field] = name
        files[path] = encode(definition)

    stream = io.BytesIO()
    with zipfile.ZipFile(stream, "w", compression=zipfile.ZIP_STORED) as archive:
        for name in sorted(files):
            entry = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            archive.writestr(entry, files[name])
    return stream.getvalue()


def build(source: Path, output: Path) -> None:
    """Write the classic sample atomically without changing the Studio archive."""
    if output.exists() and output.samefile(source):
        raise ValueError("Refusing to overwrite the source package")
    with source.open("rb") as stream:
        result = classic(stream.read(SOURCE_BYTES + 1))
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as temp:
        name = Path(temp.name)
    try:
        name.write_bytes(result)
        os.replace(name, output)
    finally:
        name.unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, metavar="SOURCE.sly3mod")
    parser.add_argument("output", type=Path, metavar="INTERNAL.bin")
    args = parser.parse_args()
    try:
        build(args.source, args.output)
    except (OSError, ValueError) as error:
        parser.error(str(error))
