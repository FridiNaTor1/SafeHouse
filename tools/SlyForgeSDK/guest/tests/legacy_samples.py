"""Windows regression. Pass CLI, original downloads/slyforge-sdk/samples,
the v3 samples tree (<name>/<PAL|USA>/dist/*.sly3mod), and a scratch folder.
Only temporary profiles under the scratch folder are modified.
"""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


cli, originals, builds, scratch = map(Path, sys.argv[1:])


def run(*items, reject=False):
    p = subprocess.run([cli, "library", *items], timeout=30, capture_output=True, encoding="utf-8")
    assert p.returncode == int(reject), (items, p.stdout, p.stderr)
    if reject:
        assert p.stderr.strip() and not p.stdout
        return
    return json.loads(p.stdout)


def contents(folder):
    return {f.relative_to(folder).as_posix(): f.read_bytes() for f in folder.rglob("*") if f.is_file()}


def sample(name, region):
    package, = (builds / name / region / "dist").glob("*.sly3mod")
    return package


def check(work, name, region):
    root = work / name / region / "Mods"
    package = sample(name, region)
    details = run("inspect", package)
    mod, digest = details["Id"], details["Digest"]
    live = root / "Packages" / mod
    legacy = live if region == "PAL" else live.with_name(mod + ".disabled")
    original, = (originals / name).glob(f"* - {region}.sly3mod")
    with zipfile.ZipFile(original) as z:
        z.extractall(legacy)
        expected = {entry: z.read(entry) for entry in z.namelist()}
    fingerprint = hashlib.sha256(b"".join(k.encode() + b"\0" + hashlib.sha256(v).digest()
                                         for k, v in sorted(expected.items()))).hexdigest().upper()
    assert run("list", root) == []
    review = run("inspect", package, root)
    prior = review["ReplacesLegacy"]
    assert prior["Digest"] == fingerprint and prior["Folder"] == legacy.name
    assert not review["Enabled"] and not review["Diagnostics"]
    backup = root / prior["Backup"]
    assert backup.parent == root / ".slyforge" / "legacy-backups" and not backup.exists()
    install = ("install", root, package, digest)
    migrate = (*install, "--replace-legacy", prior["ReviewCode"])
    run(*install, reject=True)
    run(*install, "--replace-legacy", "stale", reject=True)
    run("inspect", sample(name, "USA" if region == "PAL" else "PAL"), root, reject=True)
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
        cover = legacy / "cover.png"
        cover.write_bytes(expected["cover.png"] + b"!")
        run("inspect", package, root, reject=True)
        run(*migrate, reject=True)
        assert cover.read_bytes() == expected["cover.png"] + b"!"
        cover.write_bytes(expected["cover.png"])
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
    print(f"PASS {name} {region} migration, backup and explicit grant", flush=True)


with tempfile.TemporaryDirectory(dir=scratch) as temporary:
    for kind in ("jetpack", "canal-coupe"):
        for edition in ("PAL", "USA"):
            check(Path(temporary), kind, edition)
