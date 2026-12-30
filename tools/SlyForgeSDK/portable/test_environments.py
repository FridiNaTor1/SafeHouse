"""Synthetic project and package tests for all supported environment locations."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


EDITIONS = ["Europe", "USA"]


def run(cli, *args, reject=False):
    command = ["dotnet", cli] if cli.suffix == ".dll" else [cli]
    result = subprocess.run([*command, *args], capture_output=True, timeout=300)
    assert result.returncode == int(reject), (args, result.stderr, result.stdout)
    if not reject:
        return json.loads(result.stdout)


def read(path):
    with ZipFile(path) as archive:
        return {key: archive.read(key) for key in archive.namelist()}


def store(path, files, *, method=0, flags=0):
    with ZipFile(path, "w") as archive:
        for name, body in files.items():
            entry = ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            entry.create_system = 0
            archive.writestr(entry, body if isinstance(body, bytes) else json.dumps(body).encode(),
                             compress_type=method, compresslevel=1 if method == ZIP_DEFLATED else None)
    if flags:
        # Set the first entry's local and central flags as emitted by Studio.
        data = bytearray(path.read_bytes())
        central = int.from_bytes(data[-6:-2], "little")
        for offset in (6, central + 8):
            data[offset:offset+2] = flags.to_bytes(2, "little")
        path.write_bytes(data)
    return path


def custom():
    name = "files/SlyForge/Levels/islands/"
    return {
        "mod.json": dict(format="safehouse-mod", format_version=1, category="world", level_design=1,
                         id="islands", name="Islands", game="sly3", author="SDK QA", version="1.0.0",
                         description="Two small islands", regions=EDITIONS),
        name + "LevelDesign.json": dict(version=1, base="water", land=["##" + "."*62] + ["."*64]*63,
                                       spawn=dict(x=0, y=0), npcs=[]),
        name + "atmosphere.json": dict(version=1, world=3, water=True, sky=True, waterGroup=-1)
    }


def snapshot(base, path, regions, profiles):
    files = dict(base)
    files["mod.json"] = dict(json.loads(base["mod.json"]), regions=regions)
    for region, profile in profiles.items():
        files[f"editor/native-atmosphere/{region}/{profile['world']}.json"] = profile
    return store(path, files)


def main(cli, root):
    def inspect(path):
        return run(cli, "inspect", path)["capabilities"]

    bundle = custom()
    level = store(root/"level.sly3mod", bundle)
    report = inspect(level)
    assert report["inspection"] == "metadata-only" and report["runtime"] == "level-design"
    assert report["levelDesignVersion"] == 1 and report["atmosphereScope"] == "custom-level"
    assert report["levelDesignAtmosphere"] and not report["nativeAtmosphereRecords"]
    assert not report["wasm"] and "matching-world-data" not in report["requirements"]
    flagged = root/"flags.sly3mod"
    for flags in (2, 4, 6, 0x806):
        assert inspect(store(flagged, bundle, method=ZIP_DEFLATED, flags=flags)) == report
    for method, flags in [(0, 6), (ZIP_DEFLATED, 1), (ZIP_DEFLATED, 0x40)]:
        run(cli, "inspect", store(flagged, bundle, method=method, flags=flags), reject=True)
    plain = {k: v for k, v in bundle.items() if not k.endswith("atmosphere.json")}
    assert inspect(store(root/"plain.sly3mod", plain))["atmosphereScope"] == "none"
    native = {"mod.json": dict(format="safehouse-mod", format_version=1, game="sly3", id="native", regions=["Europe"]),
              "files/levels/10/atmosphere.json": dict(version=1, world=10, sky=True),
              "files/levels/3/atmosphere.json": dict(version=1, world=3, sky=False)}
    report = inspect(store(root/"native.sly3mod", native))
    assert report["nativeAtmosphereRecords"] == [3, 10] and report["atmosphereScope"] == "native-world"
    assert not report["levelDesignAtmosphere"] and report["inspection"] == "metadata-only"
    print("PASS custom level with and without atmosphere, classic game world profiles", flush=True)

    for bad in [
        {k: v for k, v in bundle.items() if not k.endswith("LevelDesign.json")},
        {**bundle, "mod.json": dict(bundle["mod.json"], id="different")},
        {**bundle, "mod.json": dict(bundle["mod.json"], regions=["USA"])},
        {**bundle, "files/SlyForge/Levels/islands/atmosphere.json": bytes(16385)},
        {**native, "files/levels/40/atmosphere.json": b"{}"},
        {**native, "files/levels/03/atmosphere.json": b"{}"},
        {**native, "mod.json": dict(native["mod.json"], atmospheres={"Europe": [3]})},
    ]:
        run(cli, "inspect", store(root/"bad.sly3mod", bad), reject=True)
    print("PASS malformed standalone levels and unsupported or oversized profiles rejected", flush=True)

    starter = root/"starter"/"Mist.slyn"
    run(cli, "new", starter, "--template", "c", "--author", "SDK QA")
    base = read(starter)
    profiles = {"Europe": dict(version=1, world=3, sky=True, water=True, fogNear=20),
                "USA": dict(version=1, world=3, sky=False, water=False, fogNear=50)}
    dual = snapshot(base, root/"Mist.slyn", EDITIONS, profiles)
    out = root/"mist.sly3mod"
    built = run(cli, "build", dual, "--region", "both", "--target", "all", "-o", out)
    assert built["capabilities"]["atmosphereScope"] == "regional-guest"
    assert built["atmospheresByRegion"] == {"Europe": [3], "USA": [3]}
    assert built["capabilities"] == inspect(out)
    assert {"world.read", "level.write"} <= set(built["permissions"])
    assert "level.patch" not in built["permissions"]
    packed = read(out)
    for region in EDITIONS:
        assert json.loads(packed[f"files/Regional/{region}/levels/3/atmosphere.json"]) == profiles[region]
    print("PASS two distinct regional guest profiles, scopes, permissions and payloads", flush=True)

    split = [snapshot(base, root/(r + ".slyn"), [r], {r: profiles[r]}) for r in EDITIONS]
    joined = root/"merged.sly3mod"
    run(cli, "combine", *split, "-o", joined)
    assert joined.read_bytes() == out.read_bytes()
    single = snapshot(base, root/"one.slyn", EDITIONS, {"Europe": profiles["Europe"]})
    report = run(cli, "check", single, "--region", "both")
    assert report["atmospheresByRegion"] == {"Europe": [3], "USA": []}
    print("PASS byte-identical combined output and optional one-sided atmosphere", flush=True)

    original = sha256(out.read_bytes()).digest()
    invalid = snapshot(base, root/"bad.slyn", EDITIONS, {"USA": dict(profiles["USA"], fogFar=10)})
    run(cli, "build", invalid, "--replace", "-o", out, reject=True)
    assert sha256(out.read_bytes()).digest() == original
    packed["files/Regional/USA/levels/3/atmosphere.json"] = dict(profiles["USA"], world=4)
    run(cli, "inspect", store(root/"wrong-world.sly3mod", packed), reject=True)
    print("PASS rejected invalid fog and mismatched records without replacing output", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("--keep", type=Path, help="New folder to keep synthetic fixtures")
    opt = parser.parse_args()
    cli = opt.cli.resolve(strict=True)
    if opt.keep:
        opt.keep.mkdir()
        main(cli, opt.keep.resolve())
    else:
        with tempfile.TemporaryDirectory(prefix="slyforge-environments-") as directory:
            main(cli, Path(directory))
