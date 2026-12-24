"""Windows regression for the developer-only package API. Pass SlyForge.Cli.exe,
downloads/slyforge-sdk/samples and a scratch directory outside the checkout.
"""
import json
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile


cli, samples, scratch = map(Path, sys.argv[1:])


def run(*items, reject=False):
    p = subprocess.run([cli, *items], timeout=30, capture_output=True, encoding="utf-8")
    assert p.returncode == int(reject), (items, p.stdout, p.stderr)
    if reject:
        assert p.stderr.strip() and not p.stdout
        return p.stderr.strip()
    return json.loads(p.stdout)


def variant(name, **changes):
    with zipfile.ZipFile(samples / name / "PAL" / "dist" / (name + ".sly3mod")) as source:
        data = {key: source.read(key) for key in source.namelist()}
    manifest = json.loads(data["mod.json"])
    manifest.update(changes)
    data["mod.json"] = json.dumps(manifest).encode()
    output = work / (name + ".sly3mod")
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED) as package:
        for key, body in data.items():
            package.writestr(key, body)
    return output


with tempfile.TemporaryDirectory(dir=scratch) as temporary:
    work = Path(temporary)
    root = work / "Mods"
    state = root / ".slyforge"
    original = samples / "canal-coupe/PAL/dist/canal-coupe.sly3mod"
    preview = run("package.validate", root, original)
    mod, digest = preview["Id"], preview["Digest"]
    assert not root.exists() and not preview["Diagnostics"] and preview["Permissions"]
    assert preview == run("library", "inspect", original, root)
    corrupt = work / "corrupt.sly3mod"
    corrupt.write_bytes(original.read_bytes()[:-32])
    run("package.validate", root, corrupt, reject=True)
    wrong = "0" * 64
    run("package.install", root, original, wrong, reject=True)
    assert not root.exists()
    installed = run("package.install", root, original, digest)
    grant = state / "grants" / (mod + ".json")
    cover = state / "covers" / (mod + ".png")
    live = root / "Packages" / mod
    assert not installed["Enabled"] and not grant.exists() and cover.is_file()
    run("package.enable", root, mod, wrong, reject=True)
    assert not grant.exists()
    active = run("package.enable", root, mod, digest)
    assert active["ActiveRegions"] == ["Europe"] and grant.is_file()
    approved = grant.read_bytes()
    run("package.remove", root, mod, wrong, reject=True)
    run("package.remove", root, "../" + mod, digest, reject=True)
    assert grant.read_bytes() == approved and live.is_dir()
    print("PASS review, separate activation and stale digest checks", flush=True)

    update = variant(mod, version="2.0.0")
    newer = run("package.validate", root, update)["Digest"]
    assert newer != digest
    updated = run("package.install", root, update, newer)
    assert updated["CanRollback"] and not updated["Enabled"] and not grant.exists()
    run("package.rollback", root, mod, digest, reject=True)
    assert run("package.enable", root, mod, newer)["Enabled"]
    restored = run("package.rollback", root, mod, newer)
    assert restored["Digest"] == digest and not restored["Enabled"] and not grant.exists()
    print("PASS update and rollback revoke previous permissions", flush=True)

    consumer = variant("canal-taxi", dependencies=[dict(id=mod, version=">=1.0.0")])
    review = run("package.validate", root, consumer)
    taxi, stamp = review["Id"], review["Digest"]
    assert review["Diagnostics"][0]["Code"] == "approval"
    run("package.install", root, consumer, stamp)
    run("package.enable", root, taxi, stamp, reject=True)
    run("package.enable", root, mod, digest)
    assert run("package.enable", root, taxi, stamp)["ActiveRegions"] == ["Europe"]
    assert taxi in run("package.remove", root, mod, digest, reject=True)
    assert not run("package.disable", root, mod)["Enabled"] and not grant.exists()
    blocked = next(x for x in run("library", "list", root) if x["Id"] == taxi)
    assert blocked["Enabled"] and not blocked["ActiveRegions"]
    assert blocked["Diagnostics"][0]["Code"] == "approval"
    run("package.disable", root, taxi)
    run("package.enable", root, mod, digest)
    print("PASS dependency grants, revocation and dependent removal guard", flush=True)

    preserved = [
        state / "saves" / mod / "profile.dat", root / "ModData" / mod / "private.dat",
        state / "legacy-backups" / (mod + "-original") / "mod.json",
        root / "Packages" / "legacy" / "mod.json",
    ]
    for path in preserved:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b'{"id":"legacy","format_version":1}')
    extra = live / "private.dat"
    extra.write_bytes(b"keep")
    run("package.remove", root, mod, digest, reject=True)
    assert extra.read_bytes() == b"keep"
    extra.unlink()
    run("package.remove", root, "legacy", digest, reject=True)
    foreign = json.loads(approved)
    foreign["id"] = taxi
    grant.write_text(json.dumps(foreign))
    run("package.remove", root, mod, digest, reject=True)
    assert json.loads(grant.read_bytes()) == foreign
    grant.write_bytes(approved)
    linked = work / "linked.png"
    linked.hardlink_to(cover)
    run("package.remove", root, mod, digest, reject=True)
    assert linked.samefile(cover)
    linked.unlink()
    # Simulate a publish interrupted between the live swap and snapshot rotation.
    pending = state / "pending" / mod / newer
    shutil.copytree(state / "rollback" / mod / newer, pending)
    extra = pending / "private.dat"
    extra.write_bytes(b"keep")
    run("package.remove", root, mod, digest, reject=True)
    assert extra.read_bytes() == b"keep"
    extra.unlink()
    with cover.open("rb"):
        run("package.remove", root, mod, digest, reject=True)
    assert grant.read_bytes() == approved and live.is_dir() and cover.is_file()
    removed = run("package.remove", root, mod, digest)
    assert removed["Removed"] and not removed["CleanupPending"] and removed["Digest"] == digest
    for path in (live, grant, cover, state / "rollback" / mod, state / "pending" / mod):
        assert not path.exists(), path
    assert not list(state.glob("retired-*"))
    assert all(path.read_bytes() == b'{"id":"legacy","format_version":1}' for path in preserved)
    remaining, = run("library", "list", root)
    assert remaining["Id"] == taxi and remaining["Diagnostics"][0]["Code"] == "missing"
    run("package.remove", root, mod, digest, reject=True)
    assert run("package.remove", root, taxi, stamp)["Removed"]
    fresh = run("package.install", root, original, digest)
    assert not fresh["Enabled"] and not fresh["CanRollback"]
    print("PASS ownership, pending updates, locked-file recovery, retained saves and clean reinstall", flush=True)

    assert run("library", "enable", root, mod, digest)["Enabled"]
    manifest = live / "mod.json"
    old = manifest.read_bytes()
    manifest.write_bytes(b"unreadable")
    assert not run("package.disable", root, mod)["Enabled"] and not grant.exists()
    manifest.write_bytes(old)
    # Read-only files can move on Windows but cannot be deleted in place.
    cover.chmod(stat.S_IREAD)
    delayed = run("library", "remove", root, mod, digest)
    assert delayed["CleanupPending"] and not live.exists() and not cover.exists()
    retired = Path(delayed["RetiredFolder"])
    assert retired.parent == state and retired.name.startswith("retired-")
    (retired / "cover.png").chmod(stat.S_IWRITE)
    assert run("library", "list", root) == []
    print("PASS revocation after corruption and explicit deferred cleanup")
