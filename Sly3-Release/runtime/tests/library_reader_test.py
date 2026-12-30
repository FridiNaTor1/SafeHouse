"""Verify native discovery against an isolated SDK library. Use SDK-built Europe packages.

Compile from the repository root with LLVM-MinGW
clang++ -std=c++20 -static -DSLY_RUNTIME_BEHAVIOR=1 -ILibraries/include Sly3-Release/runtime/tests/library_reader_test.cpp -o reader.exe
"""
import argparse
from contextlib import contextmanager, ExitStack
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import wave
import zipfile


parser = argparse.ArgumentParser()
for key in ("reader", "cli", "hud", "jetpack", "coupe", "scratch"):
    parser.add_argument(key, type=Path)
args = parser.parse_args()
checks = 0


def invoke(*cmd):
    result = subprocess.run(cmd, check=True, capture_output=True, timeout=30, encoding="utf-8")
    return json.loads(result.stdout)


def library(*cmd):
    return invoke(args.cli, "library", *cmd)


def encoded(value):
    return json.dumps(value, separators=(",", ":")).encode()


@contextmanager
def change(path, data):
    original = path.read_bytes() if path.exists() else None
    if data is None:
        path.unlink()
    else:
        path.write_bytes(data)
    try:
        yield
    finally:
        if original is None:
            path.unlink()
        else:
            path.write_bytes(original)


def recompute(folder):
    digest = hashlib.sha256()
    for path in sorted((p for p in folder.rglob("*") if p.is_file()), key=lambda p: p.relative_to(folder).as_posix()):
        name = path.relative_to(folder).as_posix()
        digest.update(name.encode("ascii") + b"\0" + hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest().upper()


def exercise(work):
    root = work / "Native Mods"
    packages, grants = root / "Packages", root / ".slyforge" / "grants"
    enabled = {}

    def expect(*excluded, region="Europe", expected=None, sea=None):
        global checks
        checks += 1
        found = invoke(args.reader, root, region, *([sea] if sea else []))
        records = enabled if expected is None else expected
        wanted = [records[k] for k in sorted(records) if k not in excluded]
        assert found == wanted, (checks, found, wanted)

    expect()
    ids = []
    for package in (args.hud, args.jetpack, args.coupe):
        info = library("inspect", package)
        identifier = info["Id"]
        ids.append(identifier)
        library("install", root, package, info["Digest"])
        expect()  # Install never auto-enables a guest.
        library("enable", root, identifier, info["Digest"])
        with zipfile.ZipFile(package) as archive:
            runtime = json.loads(archive.read("mod.json"))["runtime"]
            enabled[identifier] = {
                "id": identifier, "kind": {"jetpack":"ability", "coupe":"vehicle"}.get(info["Kind"],info["Kind"]),
                "key": runtime.get("key", ""),
                "files": sorted(name[6:] for name in archive.namelist() if name.startswith("files/")),
                "module": hashlib.sha256(archive.read("binaries/main.wasm")).hexdigest(),
                "worldRead": "world.read" in info["Permissions"]
            }
        expect()
    expect(region="USA", expected={})
    hud, jetpack, coupe = ids
    print("Three CLI-installed packages matched module bytes, asset names, keys, regions and held file locks.")
    for identifier in ids:
        folder = packages / identifier
        grant = grants / (identifier + ".json")
        base = json.loads(grant.read_bytes())
        assert base["digest"] == recompute(folder)
        for data in (None, b"{}", b"x" * 4097, encoded(dict(base, id="wrong-id")),
                     encoded(dict(base, digest="0" * 64)), encoded(dict(base, permissions=[])),
                     encoded(dict(base, extra=True)), encoded(base)[:-1] + b',"id":"wrong"}'):
            with change(grant, data):
                expect(identifier)
        for file in ("mod.json", "binaries/main.wasm", *("files/" + f for f in enabled[identifier]["files"])):
            path = folder / file
            with change(path, None):
                expect(identifier)
            with change(path, path.read_bytes() + b" "):
                expect(identifier)
        with change(folder / "extra.bin", b"!"):
            expect(identifier)
        (folder / "Overlay").mkdir()
        expect(identifier)
        (folder / "Overlay").rmdir()
        for path in (grant, folder / "mod.json", folder / "binaries/main.wasm"):
            link = work / "hardlink"
            os.link(path, link)
            try:
                expect(identifier)
            finally:
                link.unlink()
        expect()
    print("Missing, malformed or changed grants, files, extra contents and hard links isolated per package.")

    # Malformed metadata must fail even with a matching local fingerprint.
    folder = packages / hud
    grant = grants / (hud + ".json")
    base = json.loads(grant.read_bytes())
    doc = json.loads((folder / "mod.json").read_bytes())
    for key, value in (("id", "other"), ("game", "sly2"), ("version", "01.2.3"), ("version", "1.2"),
                       ("version", "1.2.3."), ("format_version", 1), ("dependencies", [hud]), ("unknown", 1),
                       ("regions", []), ("regions", ["Europe"] * 2), ("regions", ["Europe", "PAL"]),
                       ("runtime", dict(doc["runtime"], entrypoint="main.wasm"))):
        with change(folder / "mod.json", encoded(dict(doc, **{key: value}))):
            with change(grant, encoded(dict(base, digest=recompute(folder)))):
                expect(hud)
    duplicate_key = encoded(doc)[:-1] + b',"game":"sly3"}'
    with change(folder / "mod.json", duplicate_key):
        with change(grant, encoded(dict(base, digest=recompute(folder)))):
            expect(hud)
    with change(folder / "binaries/main.wasm", b"\0asm\x01\0\0\0"):
        with change(grant, encoded(dict(base, digest=recompute(folder)))):
            expect(hud)
    rights = ["runtime.basic", "hud.write", "world.read"]
    with change(folder / "mod.json", encoded(dict(doc, regions=["Europe", "USA"], permissions=rights))):
        with change(grant, encoded(dict(base, digest=recompute(folder), permissions=rights))):
            allowed = dict(enabled[hud], worldRead=True)
            expect(region="USA", expected={hud: allowed})
            expect(expected={**enabled, hud: allowed})
    print("Malformed ABI, region, version, dependency, duplicate keys and module rejected with matching digest.")

    # Recompute the approval after each change. Size, count and permission
    # failures must be rejected independently of the digest and other guests.
    def private_audio(sizes, accepted, permission=True):
        private = folder / "files/assets/mod"
        assets = {f"clip{i}": "wav" for i in range(len(sizes))}
        rights = doc["permissions"] + (["assets.read"] if permission else [])
        with ExitStack() as edits:
            for path in (folder / "files", folder / "files/assets", private):
                if not path.exists():
                    path.mkdir()
                    edits.callback(path.rmdir)
            for name, size in zip(assets, sizes):
                data = io.BytesIO()
                with wave.open(data, "wb") as audio:
                    audio.setparams((1, 2, 22050, 0, "NONE", ""))
                    audio.writeframes(bytes(size - 44))
                assert data.tell() == size
                edits.enter_context(change(private / (name + ".wav"), data.getvalue()))
            edits.enter_context(change(folder / "mod.json", encoded(dict(doc, assets=assets, permissions=rights))))
            edits.enter_context(change(grant, encoded(dict(base, digest=recompute(folder), permissions=rights))))
            if accepted:
                expect()  # Private names must stay out of the game overlay.
            else:
                expect(hud)

    mib = 1024 * 1024
    private_audio([mib // 4] * 32, True)
    private_audio([46] * 33, False)
    private_audio([mib] * 8, True)
    private_audio([mib] * 8 + [46], False)
    private_audio([mib + 2], False)
    private_audio([46], False, permission=False)
    print("Private asset count, byte budgets, overlay isolation and permission checks passed.")

    # Simulate another local manager granting a second HUD. Lexicographically first wins.
    other = "another-hud" if hud != "another-hud" else "backup-hud"
    second = packages / other
    (second / "binaries").mkdir(parents=True)
    (second / "binaries/main.wasm").write_bytes((folder / "binaries/main.wasm").read_bytes())
    (second / "mod.json").write_bytes(encoded(dict(doc, id=other)))
    with change(grants / (other + ".json"), encoded(dict(base, id=other, digest=recompute(second)))):
        winner, loser = sorted([hud, other])
        expected = {**enabled, other: dict(enabled[hud], id=other)}
        expect(loser, expected=expected)
        expect(loser, expected=expected)
        with change(grants / (winner + ".json"), b"bad"):
            expect(winner, expected=expected)

    # Distinct vehicles keep identically named assets private. The manifest key
    # must match its own ID. Independent approvals beyond slot eight survive discovery.
    with ExitStack() as copies:
        expected = dict(enabled)
        for n in range(14):
            identifier = f"zz-vehicle-{n}"
            target = packages / identifier
            shutil.copytree(packages / coupe, target)
            metadata = target / "mod.json"
            original = json.loads(metadata.read_bytes())
            vehicle = target / "files/vehicles.json"
            config = json.loads(vehicle.read_bytes())
            config["vehicles"][0]["id"] = identifier
            vehicle.write_bytes(encoded(config))
            metadata.write_bytes(encoded(dict(original, id=identifier, runtime=dict(original["runtime"],key=identifier))))
            record = grants / (identifier + ".json")
            approval = dict(id=identifier, digest=recompute(target), permissions=original["permissions"])
            copies.enter_context(change(record, encoded(approval)))
            expected[identifier] = dict(enabled[coupe], id=identifier, key=identifier)
            if n == 0:
                expect(expected=expected)
                with change(metadata, encoded(dict(original,id=identifier))):
                    with change(record, encoded(dict(approval,digest=recompute(target)))):
                        expect()
        expect(expected=expected)
        with change(grants / (coupe + ".json"), None):
            expect(coupe, expected=expected)
    print("Private vehicle registrations, duplicate key rejection and expanded library passed.")

    @contextmanager
    def configure(identifier, **fields):
        target = packages / identifier
        record = grants / (identifier + ".json")
        metadata = target / "mod.json"
        with change(metadata, encoded(dict(json.loads(metadata.read_bytes()), **fields))):
            with change(record, encoded(dict(json.loads(record.read_bytes()), digest=recompute(target)))):
                yield

    def order(*ids):
        global checks
        checks += 1
        found = invoke(args.reader, root, "Europe")
        assert [p["id"] for p in found] == list(ids), (checks, found, ids)

    with configure(hud, launch="sea"):
        expect(hud)
        expect(hud, sea="other")
        expect(sea=hud)
        with configure(coupe, dependencies=[{"id": hud}]):
            expect(hud, coupe)
    for bad in ("campaign", True, {"mode": "sea"}, None):
        with configure(hud, launch=bad):
            expect(hud, sea=hud)
    with configure(coupe, launch="sea"):
        expect(coupe, sea=coupe)
    print("Explicit sea launch, campaign isolation, dependency and ABI checks passed.")

    fields = {f"option{i}": {"type": "boolean", "default": True} for i in range(47)}
    fields["sf_bloom"] = {"type": "number", "default": 0.6, "min": 0, "max": 2, "step": 0.05}
    with configure(hud, settings=fields):
        expect()
    with configure(hud, settings=dict(fields, extra={"type": "boolean", "default": False})):
        expect(hud)
    print("Approved guest accepted 48 settings and rejected 49.")

    # Ordinal order would put the car first. The graph requires the reverse.
    with configure(coupe, dependencies=[{"id":hud, "version":">=1.0.0"}]), \
         configure(hud, dependencies=[{"id":jetpack, "version":"=1.0.0"}]):
        order(jetpack, hud, coupe)
        with configure(jetpack, version="1.0.1"):
            order(jetpack)
        with configure(jetpack, regions=["USA"]):
            order()
        with change(grants/(jetpack+".json"), None):
            order()
        with configure(jetpack, dependencies=[{"id":coupe}]):
            order()
        with configure(jetpack, dependencies=[{"id":hud}]):
            order()
        with configure(hud, dependencies=[{"id":"missing-provider"}]):
            order(jetpack)
    for version in ("", "1.0.0", ">=0.9.9", ">=1.0.0", "=1.0.0"):
        with configure(coupe, dependencies=[{"id":jetpack, "version":version}]):
            order(hud,jetpack,coupe)
    with configure(jetpack, version="100000000000000000000000.2.0"), \
         configure(coupe, dependencies=[{"id":jetpack, "version":">=99999999999999999999999.2.0"}]):
        order(hud,jetpack,coupe)
    for version in (None, 42, "=", ">=", "==1.0.0", "1", ">1.0.0", ">=1.0.1", ">=01.0.0", "1.0.0-rc", "1.0.0 ", "*"):
        with configure(coupe, dependencies=[{"id":hud, "version":version}]):
            order(hud,jetpack)
    for invalid in ([{"id":hud}, {"id":hud}], [{"id":coupe}], [{"id":hud,"grant":True}],
                    [{"id":"../foo"}], [{"version":"1.0.0"}], None, {}, 1, [{"id":f"n{i}"} for i in range(17)]):
        with configure(coupe, dependencies=invalid):
            order(hud,jetpack)
    print("Dependency order, transitive rejection, versions, invalid schema and cycles passed.")
    library("disable", root, jetpack)
    expect(jetpack)
    print("Duplicate kind resolution, fallback after rejection and CLI revocation passed.")


with tempfile.TemporaryDirectory(prefix="native-library-", dir=args.scratch.resolve()) as tmp:
    exercise(Path(tmp))
print(f"PASS: {checks} standalone native discovery checks")
