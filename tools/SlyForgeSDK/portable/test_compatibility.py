"""Read-only .sly3mod inspection tests. Uses synthetic fixtures and a stock C starter."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import tempfile
from zipfile import ZipFile, ZipInfo


def main(cli, root):
    def call(*args, reject=False):
        command = ["dotnet", cli] if cli.suffix == ".dll" else [cli]
        proc = subprocess.run([*command, *args], cwd=root, capture_output=True, timeout=300)
        if reject:
            assert proc.returncode != 0 and not proc.stdout, (args, proc.stdout, proc.stderr)
            return
        assert proc.returncode == 0, (args, proc.stderr)
        return json.loads(proc.stdout)

    def store(name, manifest, entries):
        path = root / (name + ".sly3mod")
        with ZipFile(path, "w") as archive:
            archive.writestr("mod.json", json.dumps(manifest))
            for key, blob in entries.items():
                archive.writestr(key, blob)
        return path

    v1 = dict(format="safehouse-mod", format_version=1, game="sly3", id="compatibility",
              files_format=3, regions=["Europe"], worlds=[{"record": 3}])
    files = {"files/Worlds/demo/World/001 Demo/Objects.bin": b"metadata only",
             "files/Audio/demo.wav": b"metadata only", "files/Shaders/demo.frag": b"metadata only"}
    one = store("overlay", v1, files)
    data = call("inspect", one)
    assert not data["runtimeTested"]
    meta = data["capabilities"]
    assert meta["inspection"] == "metadata-only" and meta["runtime"] == "overlay" and not meta["wasm"]
    assert meta["worldFiles"] == meta["worldReferences"] == meta["audioFiles"] == meta["shaderFiles"] == 1
    assert meta["levelParts"] == "none" and meta["filesFormat"] == 3 and not meta["deviceTested"]
    assert call("--inspect", one, "--region", "PAL") == data
    call("inspect", one, "--region", "both", reject=True)
    assert meta["platformFiles"] == [dict(format="GLSL", evidence="filename-only",
                                         count=1, examples=["files/Shaders/demo.frag"])]
    assert call("inspect", one, "--target", "windows")["requestedTarget"] == "windows-x64"
    call("inspect", one, "--target", "windows", "--host", "504bc81", reject=True)
    hints = {"files/asset" + suffix: b"metadata only" for suffix in
             (".dll", ".so", ".dylib", ".apk", ".nro", ".metallib", ".spv", ".dxil", ".wgsl")}
    inventory = call("inspect", store("platform", v1, hints), "--target", "all")
    assert inventory["capabilities"]["inspection"] == "metadata-only"
    assert len(inventory["capabilities"]["platformFiles"]) == len(hints)
    assert inventory["capabilities"]["shaderFiles"] == 4 and len(inventory["notes"]) == 2
    call("check", one, reject=True)
    print("PASS overlay metadata, file hints and filter boundaries", flush=True)

    lua = dict(v1, format_version=2, runtime=dict(api=1, entry="scripts/main.lua"))
    marker = root / "never-created"
    scripts = {"scripts/main.lua": b'io.open("never-created","w"):close()'}
    two = store("lua", lua, scripts)
    capability = call("inspect", two)["capabilities"]
    assert capability["luaApi"] == 1 and capability["runtime"] == "lua" and not marker.exists()
    assert capability["worldFiles"] == 0 and capability["worldReferences"] == 1
    assert not capability["wasm"] and capability["worldReferences"] == 1
    print("PASS Lua API metadata without running or extracting a script", flush=True)

    bad = [
        (lua, {}), (dict(lua, runtime=dict(api=2, entry="scripts/main.lua")), scripts),
        (dict(v1, format_version=3), files), (dict(v1, format_version=4), files),
        (dict(v1, launch="sea"), files), (dict(v1, levelParts=[]), files),
        (v1, {"binaries/main.wasm": b"bad"}), (v1, {"files/../bad": b"bad"}),
        (v1, {"MOD.JSON": b"{}"}), (v1, {"files/a": b"x", "files/A": b"y"}),
        (dict(v1, description="x"*65536), files),
    ]
    linked = ZipInfo("files/link")
    linked.create_system = 3
    linked.external_attr = 0o120777 << 16
    bad.append((v1, {linked: b"target"}))
    for index, (manifest, items) in enumerate(bad):
        call("inspect", store("bad-" + str(index), manifest, items), reject=True)
    invalid = root / "invalid.sly3mod"
    invalid.write_bytes(one.read_bytes().replace(b"compatibility", b"COMPatibility", 1))
    call("--inspect", invalid, reject=True)
    call("inspect", store("too-many", v1, {f"files/{i}": b"" for i in range(4096)}), reject=True)
    print("PASS invalid metadata, incomplete runtimes, path, CRC and ZIP limits", flush=True)

    project = root / "New" / "New.slyn"
    package = root / "new.sly3mod"
    call("new", project, "--template", "c", "--author", "Portable QA")
    built = call("build", project, "-o", package)
    before = sha256(package.read_bytes()).digest()
    info = call("--inspect", package, "--region", "both")
    validated = info["capabilities"]
    assert validated == built["capabilities"] == call("check", package)["capabilities"]
    assert validated["manifestVersion"] == 3 and validated["inspection"] == "validated-package"
    assert validated["runtime"] == "wasm" and validated["abi"] == "0.1" and validated["wasm"]
    assert validated["levelParts"] == "none" and not info["runtimeTested"]
    assert validated["platformFiles"] == []
    assert before == sha256(package.read_bytes()).digest()
    with ZipFile(package) as archive:
        manifest = json.loads(archive.read("mod.json"))
    call("inspect", store("invalid-wasm", manifest, {"binaries/main.wasm": b"not a module"}), reject=True)
    print("PASS v3 still uses full guest validation and does not change the package", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="slyforge-inspect-") as directory:
        main(options.cli.resolve(strict=True), Path(directory))
