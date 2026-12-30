#!/usr/bin/env python3
"""Check the Sly 3 binary's static gadget reader with a generated triangle and no game data."""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile


def glb(*, external=False, parts=1):
    vertices = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0)
    doc = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}] * parts}],
        "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3,
                       "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]}],
        "bufferViews": [{"buffer": 0, "byteLength": len(vertices)}],
        "buffers": [{"byteLength": len(vertices)}],
    }
    if external:
        doc["images"] = [{"uri": "outside.png"}]
    meta = json.dumps(doc, separators=(",", ":")).encode()
    meta += b" " * (-len(meta) % 4)
    data = struct.pack("<I4s", len(meta), b"JSON") + meta
    data += struct.pack("<I4s", len(vertices), b"BIN\0") + vertices
    return struct.pack("<4sII", b"glTF", 2, 12 + len(data)) + data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    exe = parser.parse_args().game.resolve(strict=True)
    cases = [
        ("triangle", glb(), 0, "sly3-gadget-attachment:valid"),
        ("external", glb(external=True), 1, "external image references"),
        ("parts", glb(parts=65), 1, "drawable part limit"),
        ("truncated", glb()[:20], 1, "gadget attachment:"),
    ]
    with tempfile.TemporaryDirectory(prefix="sly3-gadget-glb-") as work:
        env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY", "SAFEHOUSE_"))}
        env.update(dict.fromkeys(("HOME", "APPDATA", "LOCALAPPDATA", "TMP", "TEMP",
                                  "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_CONFIG_HOME"), work))
        for name, data, status, message in cases:
            file = Path(work) / (name + ".glb")
            file.write_bytes(data)
            result = subprocess.run([exe, "--check-gadget-attachment", file], cwd=work, env=env,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
            output = result.stdout.decode(errors="replace")
            if result.returncode != status or message not in output:
                raise SystemExit(f"{name} returned {result.returncode}\n{output[-1024:]}")
    print("Sly 3 gadget GLB checks passed")


if __name__ == "__main__":
    main()
