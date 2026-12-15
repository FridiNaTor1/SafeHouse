"""Windows regression. Pass CLI, original downloads/slyforge-sdk/samples,
the v3 samples tree (<name>/<PAL|USA>/dist/*.sly3mod), and a scratch folder.
Optionally pass a second originals tree to test both Jetpack generations and
stale cross-generation approvals. Only temporary profiles under scratch are modified.
"""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


cli, originals, builds, scratch, *other = map(Path, sys.argv[1:])
assert len(other) <= 1, "Expected at most one alternate originals tree"


def run(*items, reject=False):
    p = subprocess.run([cli, "library", *items], timeout=30, capture_output=True, encoding="utf-8")
    assert p.returncode == int(reject), (items, p.stdout, p.stderr)
    if reject:
        assert p.stderr.strip() and not p.stdout
        return p.stderr.strip()
    return json.loads(p.stdout)


def contents(folder):
    return {f.relative_to(folder).as_posix(): f.read_bytes() for f in folder.rglob("*") if f.is_file()}


def sample(name, region):
    package, = (builds / name / region / "dist").glob("*.sly3mod")
    return package


def original_files(source, name, region, destination=None):
    original, = (source / name).glob(f"* - {region}.sly3mod")
    with zipfile.ZipFile(original) as z:
        if destination is not None:
            z.extractall(destination)
        return {entry: z.read(entry) for entry in z.namelist() if not entry.endswith("/")}


def fingerprint(files):
    return hashlib.sha256(b"".join(k.encode() + b"\0" + hashlib.sha256(v).digest()
                                   for k, v in sorted(files.items()))).hexdigest().upper()


def check(work, name, region, source, alternate=None):
    root = work / name / region / "Mods"
    package = sample(name, region)
    details = run("inspect", package)
    mod, digest = details["Id"], details["Digest"]
    live = root / "Packages" / mod
    legacy = live if region == "PAL" else live.with_name(mod + ".disabled")
    expected = original_files(source, name, region, legacy)
    assert contents(legacy) == expected
    previous = fingerprint(expected)
    assert run("list", root) == []
    review = run("inspect", package, root)
    prior = review["ReplacesLegacy"]
    assert prior["Digest"] == previous and prior["Folder"] == legacy.name
    assert prior["ReviewCode"] == hashlib.sha256(
        f"{legacy}\0{previous}\0{digest}".encode()).hexdigest().upper()
    assert not review["Enabled"] and not review["Diagnostics"]
    backup = root / prior["Backup"]
    assert backup.parent == root / ".slyforge" / "legacy-backups" and not backup.exists()
    assert backup.name == legacy.name + "-" + previous[:12]
    install = ("install", root, package, digest)
    migrate = (*install, "--replace-legacy", prior["ReviewCode"])
    run(*install, reject=True)
    run(*install, "--replace-legacy", "stale", reject=True)
    run("inspect", sample(name, "USA" if region == "PAL" else "PAL"), root, reject=True)

    def reject_modified():
        snapshot = contents(legacy)
        assert "Missing guest files" not in run("inspect", package, root, reject=True)
        run(*migrate, reject=True)
        assert contents(legacy) == snapshot and not backup.exists()

    cover = legacy / "cover.png"
    if "cover.png" in expected:
        cover.unlink()
        reject_modified()  # A newer package with its artwork stripped is not the first release.
    cover.write_bytes(expected.get("cover.png", b"") + b"!")
    reject_modified()
    if "cover.png" in expected:
        cover.write_bytes(expected["cover.png"])
    else:
        cover.unlink()
    manifest = legacy / "mod.json"
    manifest.write_bytes(expected["mod.json"] + b"\n")
    reject_modified()  # Even a semantically identical edited manifest invalidates review.
    manifest.write_bytes(expected["mod.json"])
    asset = next(k for k in expected if k.startswith("files/") and k.endswith(".json"))
    (legacy / asset).unlink()
    reject_modified()
    (legacy / asset).write_bytes(expected[asset])

    if alternate is not None:
        # Two original trees can each qualify. Approval binds to one tree only.
        second = original_files(alternate, name, region)
        assert ("cover.png" in second) != ("cover.png" in expected)
        assert {k: v for k, v in second.items() if k.startswith("files/")} == {
            k: v for k, v in expected.items() if k.startswith("files/")}
        if "cover.png" in second:
            cover.write_bytes(second["cover.png"])
        else:
            cover.unlink()
        reject_modified()  # A mixed package must fail even with original files.
        manifest.write_bytes(second["mod.json"])
        swapped = run("inspect", package, root)["ReplacesLegacy"]
        assert swapped["Digest"] == fingerprint(second)
        assert swapped["ReviewCode"] != prior["ReviewCode"] and swapped["Backup"] != prior["Backup"]
        run(*migrate, reject=True)
        assert contents(legacy) == second and not (root / swapped["Backup"]).exists()
        manifest.write_bytes(expected["mod.json"])
        if "cover.png" in expected:
            cover.write_bytes(expected["cover.png"])
        else:
            cover.unlink()
        run(*install, "--replace-legacy", swapped["ReviewCode"], reject=True)

    if region == "PAL":
        if name == "jetpack":
            # A valid vehicle under the old ability id must not qualify.
            with zipfile.ZipFile(sample("canal-coupe", region)) as z:
                body = {key: z.read(key) for key in z.namelist()}
            for key in ("mod.json", "files/vehicles.json"):
                body[key] = body[key].replace(b"canal-coupe", mod.encode())
            wrong_role = work / "wrong-role.sly3mod"
            with zipfile.ZipFile(wrong_role, "w") as z:
                for key, data in body.items():
                    z.writestr(key, data)
            assert run("inspect", wrong_role)["Kind"] == "coupe"
            run("inspect", wrong_role, root, reject=True)
        backup.mkdir(parents=True)
        run(*migrate, reject=True)
        assert backup.is_dir()
        backup.rmdir()
        extra = legacy / "my-settings"
        extra.mkdir()
        run(*migrate, reject=True)
        assert extra.is_dir()
        extra.rmdir()
        disabled = live.with_name(mod + ".disabled")
        live.rename(disabled)
        run(*migrate, reject=True)
        disabled.rename(live)
        custom = live.with_name("custom")
        live.rename(custom)
        run("inspect", package, root, reject=True)
        assert contents(custom) == expected
        custom.rename(live)
        duplicate = disabled / "mod.json"
        duplicate.parent.mkdir()
        duplicate.write_bytes(expected["mod.json"])
        run(*migrate, reject=True)
        duplicate.unlink()
        disabled.rmdir()
        # Fail after the directory swap. A locked cover must leave the entire old tree intact.
        old_cover = root / ".slyforge" / "covers" / (mod + ".png")
        old_cover.parent.mkdir(parents=True, exist_ok=True)
        old_cover.write_bytes(b"previous")
        with old_cover.open("rb") as reader:
            run(*migrate, reject=True)
            assert reader.read() == b"previous"
    assert contents(legacy) == expected and not backup.exists()
    # A leftover grant for this exact digest must not silently activate the new mod.
    grant = root / ".slyforge" / "grants" / (mod + ".json")
    grant.parent.mkdir(parents=True, exist_ok=True)
    grant.write_text(json.dumps(dict(id=mod, digest=digest, permissions=details["Permissions"])))
    assert not run(*migrate)["Enabled"] and not grant.exists()
    assert not run("list", root)[0]["Enabled"]
    assert contents(backup) == expected and (live / "binaries/main.wasm").is_file()
    run(*migrate, reject=True)
    assert run("enable", root, mod, digest)["ActiveRegions"] == details["Regions"]
    assert contents(backup) == expected
    edition = "covered" if "cover.png" in expected else "pre-cover"
    print(f"PASS {name} {region} {edition} migration, backup and explicit grant", flush=True)


with tempfile.TemporaryDirectory(dir=scratch) as temporary:
    for kind in ("jetpack", "canal-coupe"):
        for edition in ("PAL", "USA"):
            if kind == "jetpack" and other:
                check(Path(temporary) / "first", kind, edition, originals, other[0])
                check(Path(temporary) / "second", kind, edition, other[0], originals)
            else:
                check(Path(temporary), kind, edition, originals)
