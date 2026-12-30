"""Read synthetic PAL and USA indices through the bridge in the unzipped Windows kit."""

import ctypes
import json
from pathlib import Path
import sys
import tempfile


def verify(binary):
    bridge = ctypes.CDLL(str(binary.resolve(strict=True)), winmode=0x1100)
    inspect = bridge.sly_sdk_inspect_world
    inspect.argtypes = [ctypes.c_wchar_p, ctypes.c_int]
    inspect.restype = ctypes.c_void_p
    release = bridge.sly_sdk_free_result
    release.argtypes = [ctypes.c_void_p]
    release.restype = None

    def request(folder, number):
        buf = inspect(str(folder), number)
        if not buf:
            raise RuntimeError("The bridge returned no JSON")
        try:
            return json.loads(ctypes.string_at(buf))
        finally:
            release(buf)

    def store(file, data):
        file.write_text(json.dumps(data, ensure_ascii=False), encoding="utf-8")

    with tempfile.TemporaryDirectory(prefix="SlyForge Demo é ") as tmp:
        root = Path(tmp).resolve()
        manifest = root / "extraction_manifest.json"
        index = root / "Worlds/demo/demo.world.json"
        index.parent.mkdir(parents=True)
        assert request(root, 1)["error"] and request(root, -1)["error"]
        world = dict(record=1, code="demo", name="Haven – 港", episode=2,
                     path=index.relative_to(root).as_posix())
        group = dict(index=0, name="FK$XGuard", level=True)
        part = dict(group=0, kind="objects", file="Objects.bin",
                    objects=[dict(oid=25, cid=51, offset=4, size=48, **{"class": "Actor (51)"})])
        store(index, dict(format="sly2-world-parts", groups=[group], parts=[part]))
        original = index.read_bytes()
        for region in ("Europe", "USA"):
            store(manifest, dict(game="sly3", format_version=3, region=region, worlds=[world]))
            before = manifest.read_bytes()
            result = request(root, 1)
            assert result["schema"] == 1 and result["region"] == region and result["name"] == world["name"]
            guard, = result["groups"]
            assert guard["name"] == "Guard" and guard["objectsPart"] == "Worlds/demo/Objects.bin"
            assert guard["objects"] == [dict(oid=25, classId=51, className="Actor", offset=4, size=48)]
            assert request(root, 42)["error"]
            assert manifest.read_bytes() == before and index.read_bytes() == original
        world["path"] = "../demo.world.json"
        store(manifest, dict(game="sly3", format_version=3, region="USA", worlds=[world]))
        assert "outside" in request(root, 1)["error"]
        assert {path for path in root.rglob("*") if path.is_file()} == {manifest, index}
    print("PASS world inspector read-only PAL/USA, Unicode, group and object fields, invalid records and paths")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Enable Python assertions")
    verify(Path(sys.argv[1]))
