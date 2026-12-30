"""Synthetic PAL/USA world records. No extracted game data or installation needed."""
import argparse
from copy import deepcopy
from hashlib import sha256
import json
from pathlib import Path
import struct
import subprocess
import tempfile
from zipfile import ZipFile, ZipInfo


EDITIONS = ["Europe", "USA"]
PATCH = "level.patch"
META = "mod.json"


def encoded(value):
    return json.dumps(value, separators=(",", ":")).encode()


def read(path):
    with ZipFile(path) as archive:
        return {key: archive.read(key) for key in archive.namelist()}


def store(path, files):
    with ZipFile(path, "w") as archive:
        for name, body in files.items():
            entry = ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            entry.create_system = 0
            archive.writestr(entry, body)
    return path


def invoke(exe, *args, reject=False, raw=False):
    cmd = ["dotnet", exe] if exe.suffix == ".dll" else [exe]
    result = subprocess.run([*cmd, *args], capture_output=True, timeout=300)
    assert result.returncode == int(reject), (args, result.stdout, result.stderr)
    if reject or raw:
        return result.stdout + result.stderr
    return json.loads(result.stdout)


def digest(files):
    h = sha256()
    for name in sorted(files):
        if name != "cover.png":
            h.update(name.encode() + b"\0")
            h.update(sha256(files[name]).digest())
    return h.hexdigest().upper()


def level(region, same_path=False, unpaired=False):
    europe = region == "Europe"
    # One world can have different IDs, hashes and group paths on the two discs.
    # Different world codes are independent levels, not a paired edition.
    code = ("demo_eu" if europe else "demo_us") if unpaired else "demo"
    group = "Demo" if same_path else "DemoPAL" if europe else "DemoUSA"
    return dict(record=3 if europe else 4, index=f"Worlds/{code}/{code}.world.json",
                fnv64="0123456789abcdef" if europe else "fedcba9876543210",
                path=f"Worlds/{code}/World/001 {group}/Objects.bin", format=3)


def objects(region):
    return b"\x00\x00" if region == "Europe" else struct.pack("<hBhihi", 1, 0, 8, 1, -1, 0)


def sized_group(size):
    # One object with a bounded body, so rejection tests isolate byte limits.
    data = bytearray(size)
    struct.pack_into("<hBhihi", data, 0, 1, 0, 8, 1, -1, size - 15)
    return data


def placement(group_id):
    groups = bytearray(92)
    struct.pack_into("<h", groups, 2, 1)
    struct.pack_into("<i", groups, 4 + 72, group_id)
    struct.pack_into("<i", groups, 4 + 80, 2)
    record = bytearray(79)
    struct.pack_into("<Bhihii", record, 0, 0, 8, 1, -1, 66, group_id)
    struct.pack_into("<h", record, 18, -1)
    struct.pack_into("<i", record, 68, 255)
    struct.pack_into("<i", record, 73, 2)
    return bytes(groups), b"\x01\x00" + bytes(record)


def snapshot(base, path, editions, unpaired=False):
    entries = dict(base)
    for region in editions:
        part = level(region, unpaired=unpaired)
        folder = f"editor/native-worlds/{region}/{part['record']:03d}/"
        entries[folder + META] = encoded(dict(format="safehouse-mod", format_version=1, files_format=3,
            game="sly3", regions=[region], worlds=[dict(record=part["record"],
            path=part["index"], fnv64=part["fnv64"])]))
        entries[folder + "files/" + part["path"]] = objects(region)
    return store(path, entries)


def package(base, path, doc, parts, blobs):
    manifest = dict(doc, levelParts=parts)
    payload = {key: data for key, data in base.items() if not key.startswith("files/")}
    payload[META] = encoded(manifest)
    return store(path, {**payload, **blobs})


def main(cli, portable, root):
    def lib(*args, **kwargs):
        return invoke(cli, "library", *args, **kwargs)

    def app(*args, **kwargs):
        return invoke(portable, *args, **kwargs)

    project = root / "Starter" / "Regional Demo.slyn"
    app("new", project, "--author", "Portable QA", "--template", "ui")
    base = read(project)
    dual = snapshot(base, root / "Regional Demo.slyn", EDITIONS)
    inputs = [snapshot(base, root / (region + ".slyn"), [region]) for region in EDITIONS]
    destination = root / "regional-demo.sly3mod"
    built = app("build", dual, "--region", "both", "-o", destination)
    assert built["levelPartsByRegion"] == {"Europe": 1, "USA": 1}
    files = read(destination)
    manifest = json.loads(files[META])
    assert manifest["regions"] == EDITIONS and manifest["levelParts"] == {r: [level(r)] for r in EDITIONS}
    assert manifest["permissions"][-1] == PATCH and manifest["permissions"].count(PATCH) == 1
    names = {r: f"files/Regional/{r}/" + level(r)["path"] for r in EDITIONS}
    for r in EDITIONS:
        assert files[names[r]] == objects(r)
    assert not any(name.startswith("files/Worlds/") for name in files)
    approved = digest(files)
    info = lib("inspect", destination)
    assert info["Digest"] == approved == built["digest"] and info["IndependentUi"]
    assert [p["Region"] for p in info["LevelParts"]] == EDITIONS
    invoke(cli, "unpack", dual, root / "Editor" / "Regional Demo.slyn", raw=True)
    invoke(cli, "build", root / "Editor" / "Regional Demo.slyn", raw=True)
    assert (root / "Editor/dist/regional-demo.sly3mod").read_bytes() == destination.read_bytes()
    print("PASS one dual project built byte-identically in Studio CLI and Portable", approved, flush=True)

    different = snapshot(base, root / "Unpaired.slyn", EDITIONS, unpaired=True)
    original = destination.read_bytes()
    error = app("build", different, "--region", "both", "-o", destination, "--replace", reject=True)
    assert b"demo_us" in error and b"demo_eu" in error, error
    assert destination.read_bytes() == original
    print("PASS unrelated worlds report both missing counterparts and preserve the previous package", flush=True)

    for r, source in zip(EDITIONS, inputs):
        output = root / (r + ".sly3mod")
        app("build", source, "-o", output)
        single = read(output)
        assert json.loads(single[META])["levelParts"] == [level(r)]
        assert single["files/" + level(r)["path"]] == objects(r)
        assert "Region" not in lib("inspect", output)["LevelParts"][0]
    merged = root / "merged.sly3mod"
    app("combine", *inputs, "-o", merged)
    assert merged.read_bytes() == destination.read_bytes()
    print("PASS legacy single arrays, separate object files and matching combined build", flush=True)

    mods = root / "Mods"
    assert not lib("install", mods, destination, approved)["Enabled"]
    assert lib("enable", mods, info["Id"], approved)["ActiveRegions"] == EDITIONS
    for r in EDITIONS:
        for how in ("stage-test", "stage-enabled"):
            folder = root / (how + "-" + r)
            args = [destination, approved] if how == "stage-test" else []
            lib(how, mods, *args, r, folder)
            live = folder / "Packages" / info["Id"]
            assert all((live / key).read_bytes() == data for key, data in files.items())
            grant = json.loads((folder / ".slyforge/grants/regional-demo.json").read_bytes())
            assert grant == dict(id=info["Id"], digest=approved, permissions=manifest["permissions"])
    us = mods / "Packages" / info["Id"] / names["USA"]
    us.write_bytes(b"\x00\x00")
    changed = lib("list", mods)[0]
    assert changed["Digest"] != approved and not changed["Enabled"] and not changed["ActiveRegions"]
    lib("enable", mods, info["Id"], approved, reject=True)
    us.write_bytes(objects("USA"))
    assert lib("list", mods)[0]["ActiveRegions"] == EDITIONS
    print("PASS one grant, both complete staged trees and inactive-edition tamper detection", flush=True)

    # In a USA-only legacy overlay the Europe-only level path must not conflict.
    legacy = mods / "Packages/old"
    legacy.mkdir()
    (legacy / META).write_bytes(encoded(dict(format="safehouse-mod", format_version=1,
                                            id="old", game="sly3", regions=["USA"])))
    for r in EDITIONS:
        overlay = legacy / "files" / level(r)["path"]
        overlay.parent.mkdir(parents=True, exist_ok=True)
        overlay.write_bytes(b"synthetic")
        status = lib("list", mods)[0]
        if r == "Europe":
            assert status["ActiveRegions"] == EDITIONS and not status["Diagnostics"]
        else:
            assert status["ActiveRegions"] == ["Europe"]
            assert [x["Region"] for x in status["Diagnostics"]] == ["USA"]
            lib("stage-enabled", mods, "USA", root / "blocked", reject=True)
            lib("stage-enabled", mods, "Europe", root / "available")
        overlay.unlink()

    # Real guest owners are matched on their logical game paths, independently
    # of whether the package uses single or dual physical file names.
    def candidate(region):
        doc = dict(manifest, regions=["USA"], id="neighbor")
        part = level(region)
        return package(files, root / "neighbor.sly3mod", doc, [part], {"files/" + part["path"]: objects(region)})
    neighbor = candidate("Europe")
    assert lib("inspect", neighbor, mods)["Diagnostics"] == []
    hit = candidate("USA")
    conflict = lib("inspect", hit, mods)
    assert [(i["Region"], i["Code"]) for i in conflict["Diagnostics"]] == [("USA", "conflict")]
    lib("install", mods, hit, conflict["Digest"])
    lib("enable", mods, "neighbor", conflict["Digest"], reject=True)
    print("PASS active-edition conflicts with legacy overlays and other guest packages", flush=True)

    logical = level("Europe", True)["path"]
    same = {r: [level(r, True)] for r in EDITIONS}
    stored = {r: f"files/Regional/{r}/" + logical for r in EDITIONS}
    valid = package(files, root / "same.sly3mod", manifest, same, {stored[r]: objects(r) for r in EDITIONS})
    assert len(lib("inspect", valid)["LevelParts"]) == 2

    def reject(doc, blobs):
        invalid = root / "invalid.sly3mod"
        package(files, invalid, doc, doc["levelParts"], blobs)
        lib("inspect", invalid, reject=True)

    grouped, blobs = deepcopy(same), {}
    for number, r in enumerate(EDITIONS, 1):
        table = "Worlds/demo/World/Groups.bin"
        grouped[r].append(dict(grouped[r][0], path=table))
        groups, obj = placement(number)
        blobs[stored[r]] = obj
        blobs[f"files/Regional/{r}/" + table] = groups
    assert len(lib("inspect", package(files, root / "groups.sly3mod", manifest, grouped, blobs))["LevelParts"]) == 4
    reject(dict(manifest, levelParts=grouped), {**blobs, stored["USA"]: blobs[stored["Europe"]]})
    print("PASS identical logical names and separate group table validation", flush=True)

    valid_blobs = {names[r]: objects(r) for r in EDITIONS}
    for replacement in [
        {"regions": ["USA", "Europe"]}, {"regions": ["Europe"]}, {"levelParts": [level("Europe")]},
        {"levelParts": {"Europe": [level("Europe")]}},
        {"levelParts": {"Europe": [], "USA": [level("USA")]}},
        {"levelParts": dict(manifest["levelParts"], Extra=[])},
        {"levelParts": dict(manifest["levelParts"], USA=[dict(level("USA"), region="USA")])},
        {"levelParts": dict(manifest["levelParts"], USA=[dict(level("USA"), fnv64="bad")])},
        {"levelParts": dict(manifest["levelParts"], Europe=[level("Europe")]*2)},
        {"permissions": manifest["permissions"][:-1]},
        {"permissions": manifest["permissions"] + [PATCH]},
    ]:
        reject(dict(manifest, **replacement), valid_blobs)
    reject(manifest, {names["Europe"]: objects("Europe")})
    reject(manifest, {**valid_blobs, "files/" + level("Europe")["path"]: objects("Europe")})
    reject(manifest, {**valid_blobs, names["USA"]: b"\xff\xff"})
    print("PASS invalid region arrays, malformed maps, permissions, names and payloads rejected", flush=True)

    inventory = {r: [dict(level(r), path=level(r)["path"].replace("001 ", f"{i:03d} "))
                     for i in range(1, 9)] for r in EDITIONS}
    blobs = {f"files/Regional/{r}/" + part["path"]: b"\x00\x00" for r in EDITIONS for part in inventory[r]}
    assert len(lib("inspect", package(files, root / "sixteen.sly3mod", manifest, inventory, blobs))["LevelParts"]) == 16
    extra = dict(level("USA"), path=level("USA")["path"].replace("001 ", "009 "))
    inventory["USA"].append(extra)
    reject(dict(manifest, levelParts=inventory), {**blobs, "files/Regional/USA/" + extra["path"]: b"\x00\x00"})
    mib = 1024 * 1024
    reject(manifest, {**valid_blobs, names["USA"]: sized_group(64 * mib + 1)})
    # Three 64 MiB groups and two 32 MiB groups span both regional sets.
    # Reuse buffers to avoid keeping the entire package in the Python process.
    parts = {"Europe": inventory["Europe"][:2], "USA": inventory["USA"][:3]}
    keys = [f"files/Regional/{r}/" + part["path"] for r in EDITIONS for part in parts[r]]
    large, half = sized_group(64 * mib), sized_group(32 * mib)
    full = dict(zip(keys, [large, large, large, half, half]))
    path = package(files, root / "limit.sly3mod", manifest, parts, full)
    assert len(lib("inspect", path)["LevelParts"]) == 5
    reject(dict(manifest, levelParts=parts), {**full, keys[-1]: sized_group(32 * mib + 1)})
    print("PASS 16 level parts, 64 MiB per object group, 256 MiB across editions and all three limits +1", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("studio_cli", type=Path)
    parser.add_argument("portable_cli", type=Path)
    parser.add_argument("--keep", type=Path, help="New folder to keep synthetic projects, packages and profiles")
    opts = parser.parse_args()
    args = [p.resolve(strict=True) for p in (opts.studio_cli, opts.portable_cli)]
    if opts.keep:
        opts.keep.mkdir()
        main(*args, opts.keep.resolve())
    else:
        with tempfile.TemporaryDirectory(prefix="slyforge-dual-") as directory:
            # Windows hosted runners can expose TEMP as RUNNER~1. The library
            # intentionally rejects aliases when it writes a player profile.
            main(*args, Path(directory).resolve(strict=True))
