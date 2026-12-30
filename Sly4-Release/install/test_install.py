"""Exercise the private installer with synthetic archives and a sparse ISO."""
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


SECTOR = 2048
EXTRACTOR, LAUNCHER = map(Path, sys.argv[1:])


def make_sfo(title_id):
    key = b"TITLE_ID\0"
    value = title_id.encode() + b"\0"
    return (struct.pack("<4sIIII", b"\0PSF", 0x101, 36, 36 + len(key), 1)
            + struct.pack("<HHIII", 0, 0x204, len(value), len(value), 0) + key + value)


def make_psarc(name, manifest_offset=96, *, payload=b"synthetic archive member"):
    manifest = name.encode() + b"\n"
    stored_manifest = zlib.compress(manifest)
    payload_offset = manifest_offset + len(stored_manifest)
    header = struct.pack(">4sI4sIIIII", b"PSAR", 0x10004, b"zlib", 96, 30, 2, 65536, 3)

    def entry(block, size, offset):
        return bytes(16) + struct.pack(">I", block) + size.to_bytes(5, "big") + offset.to_bytes(5, "big")

    toc = (entry(0, len(manifest), manifest_offset) + entry(1, len(payload), payload_offset)
           + struct.pack(">HH", len(stored_manifest), len(payload)))
    return header + toc, stored_manifest + payload, payload_offset


def cooked_chunk(tag, payload):
    return struct.pack("<4sI", tag, len(payload) + 4) + payload


def record(name, lba, size, flags=0):
    name = name.encode()
    length = 33 + len(name) + (len(name) % 2 == 0)
    data = bytearray(length)
    data[0] = length
    struct.pack_into("<I", data, 2, lba)
    struct.pack_into(">I", data, 6, lba)
    struct.pack_into("<I", data, 10, size)
    struct.pack_into(">I", data, 14, size)
    data[25] = flags
    data[28:32] = b"\x01\x00\x00\x01"
    data[32] = len(name)
    data[33:33 + len(name)] = name
    return data


def make_iso(path, *, sparse=False, truncate_movie=False):
    if sparse:
        first_size = (1 << 32) - SECTOR
        second_lba = (1 << 21) + 48
        manifest_offset = (1 << 32) - 8
        # The compressed manifest starts eight bytes before 4 GiB and is
        # read across an ISO extent boundary in the small fixture below.
        header, data, payload_offset = make_psarc("fixture/large.bin", manifest_offset)
        first = (24, first_size)
        second = (second_lba, 2 * SECTOR)
        chunks = [(24 * SECTOR, header),
                  (second_lba * SECTOR + manifest_offset - first_size, data)]
        movie_lba = second_lba + 2
    else:
        # This manifest spans two non-adjacent extents. Keep its first few
        # bytes at the end of the first sector.
        header, data, payload_offset = make_psarc("fixture/small.bin", SECTOR - 5)
        stored = header.ljust(SECTOR - 5, b"\0") + data
        first = (24, SECTOR)
        second = (30, len(stored) - SECTOR)
        chunks = [(24 * SECTOR, stored[:SECTOR]), (30 * SECTOR, stored[SECTOR:])]
        movie_lba = 31
    movie = b"synthetic loose movie"
    sfo = make_sfo("BCUS98247")
    pvd = bytearray(SECTOR)
    pvd[:7] = b"\x01CD001\x01"
    root = record("\0", 17, SECTOR, 2)
    pvd[156:156 + len(root)] = root
    with path.open("wb") as iso:
        pieces = [(16 * SECTOR, pvd),
                  (17 * SECTOR, record("PS3_GAME", 18, SECTOR, 2)),
                  (18 * SECTOR, record("PARAM.SFO;1", 22, len(sfo)) + record("USRDIR", 19, SECTOR, 2)),
                  (19 * SECTOR, record("SLY4.PSARC;1", *first, 0x80)
                   + record("SLY4.PSARC;1", *second) + record("MOVIES", 20, SECTOR, 2)),
                  (20 * SECTOR, record("CLIP.BIK;1", movie_lba, len(movie))),
                  (22 * SECTOR, sfo), *chunks]
        for offset, content in pieces:
            iso.seek(offset)
            iso.write(content)
        if not truncate_movie:
            iso.seek(movie_lba * SECTOR)
            iso.write(movie)
    return payload_offset


def check(executable, *args, error=None, env):
    result = subprocess.run([str(executable), *map(str, args)], env=env, capture_output=True,
                            text=True, encoding="utf-8", errors="replace", timeout=45)
    if error is not None:
        assert result.returncode and error in result.stdout + result.stderr, result
    else:
        assert result.returncode == 0, result
    return result.stdout


def run(root):
    profile = root / "private profile"
    env = dict(os.environ, SAFEHOUSE_SLY4="1")
    for key, directory in {
        "HOME": "home", "XDG_CONFIG_HOME": "config", "XDG_DATA_HOME": "data",
        "XDG_CACHE_HOME": "cache", "XDG_STATE_HOME": "state", "XDG_RUNTIME_DIR": "runtime",
        "APPDATA": "roaming", "LOCALAPPDATA": "local",
    }.items():
        target = profile / directory
        target.mkdir(mode=0o700, parents=True)
        env[key] = str(target)
    if os.name == "nt":
        bulk = profile / "local/SafeHouse"
    elif sys.platform == "darwin":
        bulk = profile / "home/Library/Application Support/SafeHouse"
    else:
        bulk = profile / "data/SafeHouse"

    iso = root / "multi extent.iso"
    offset = make_iso(iso)
    summary, entry = map(json.loads, check(EXTRACTOR, "--sly4-dump", iso, env=env).splitlines())
    assert summary["members"] == 1 and summary["title_id"] == "BCUS98247", summary
    assert entry["path"] == "fixture/small.bin" and entry["offset"] == offset, entry
    if os.name != "nt":  # Avoid allocating the sparse gap on Windows.
        sparse = root / "large sparse.iso"
        offset = make_iso(sparse, sparse=True)
        _, entry = map(json.loads, check(EXTRACTOR, "--sly4-dump", sparse, env=env).splitlines())
        assert entry["offset"] == offset and offset > (1 << 32), entry

    # in development: nothing installs or starts it without SAFEHOUSE_SLY4=1 (platform/games.h sly4Open)
    closed = dict(env)
    del closed["SAFEHOUSE_SLY4"]
    check(LAUNCHER, "--install-sly4", iso, error="in development", env=closed)
    check(LAUNCHER, "--play", "sly4", error="in development", env=closed)
    check(EXTRACTOR, "--game", "sly4", "--source", iso, "--output", root / "closed", error="", env=closed)
    assert not (root / "closed").exists() and not (bulk / "installations/sly4").exists()
    check(LAUNCHER, "--install-sly4", iso, env=env)
    check(LAUNCHER, "--verify", "sly4", env=env)
    installed = bulk / "installations/sly4"
    assert "every file rebuilds exactly" in check(EXTRACTOR, "--sly4-check-install", installed, env=env)
    manifest_path = installed / "installation.json"
    original = manifest_path.read_bytes()
    manifest = json.loads(original)
    assert manifest["asset_version"] == 3 and manifest["format"] == "HPK1" and manifest["source"] == "iso", manifest
    assert manifest["archive_members"] == 1 and manifest["inventory"]["files"] == 1, manifest
    assert (installed / "MOVIES/CLIP.BIK").read_bytes() == b"synthetic loose movie"
    assert not (installed / "SLY4.PSARC").exists() and (installed / "data/index.hpi").is_file()
    for entry in manifest["files"]:
        assert hashlib.sha256((installed / entry["path"]).read_bytes()).hexdigest() == entry["sha256"], entry

    # An install from an older asset version is not read: the launcher (or the extractor) upgrades it.
    manifest_path.write_text(json.dumps({**manifest, "asset_version": 2}), encoding="utf-8")
    check(LAUNCHER, "--verify", "sly4", error="Assets need reinstalling", env=env)
    manifest_path.write_bytes(original)

    packs = installed / "data/files.hpk"
    intact = packs.read_bytes()
    packs.write_bytes(intact[:30])   # (the header and part of the one blob)
    check(EXTRACTOR, "--sly4-check-install", installed, error="MISMATCHES", env=env)
    check(LAUNCHER, "--verify", "sly4", error="data/files.hpk", env=env)
    damaged = bytearray(intact)
    damaged[-1] ^= 0xFF
    packs.write_bytes(damaged)
    check(LAUNCHER, "--verify", "sly4", error="data/files.hpk", env=env)
    packs.write_bytes(intact)
    index = installed / "data/index.hpi"
    index_bytes = index.read_bytes()
    index.unlink()
    check(EXTRACTOR, "--sly4-check-install", installed, error="index.hpi", env=env)
    index.write_bytes(index_bytes)
    check(LAUNCHER, "--verify", "sly4", env=env)

    # Upgrade in place from asset version 2 (the copied archive and its animation overlays), no disc needed.
    legacy = root / "legacy install"
    (legacy / "MOVIES").mkdir(parents=True)
    (legacy / "ANIMATIONS").mkdir()
    legacy_toc, legacy_data, _ = make_psarc("fixture/small.bin")
    archive_bytes = legacy_toc + legacy_data
    (legacy / "SLY4.PSARC").write_bytes(archive_bytes)
    (legacy / "MOVIES/CLIP.BIK").write_bytes(b"synthetic loose movie")
    (legacy / "ANIMATIONS/1.hko").write_bytes(b"HKO1")

    def entry_for(path):
        content = (legacy / path).read_bytes()
        return {"path": path, "size": len(content), "sha256": hashlib.sha256(content).hexdigest()}
    legacy_manifest = {"schema": 1, "game": "sly4", "asset_version": 2, "serial": "BCUS98247", "source": "iso",
                       "archive_members": 1,
                       "files": [entry_for("SLY4.PSARC"), entry_for("MOVIES/CLIP.BIK"), entry_for("ANIMATIONS/1.hko")]}
    (legacy / "installation.json").write_text(json.dumps(legacy_manifest), encoding="utf-8")
    (legacy / "SLY4.PSARC").write_bytes(archive_bytes[:-1] + bytes([archive_bytes[-1] ^ 1]))
    check(EXTRACTOR, "--game", "sly4", "--output", legacy, error="archive is damaged", env=env)
    assert json.loads((legacy / "installation.json").read_text())["asset_version"] == 2
    assert not legacy.with_name(legacy.name + ".staging").exists()
    (legacy / "SLY4.PSARC").write_bytes(archive_bytes)
    output = check(EXTRACTOR, "--game", "sly4", "--output", legacy, env=env)
    assert "Upgraded" in output, output
    upgraded = json.loads((legacy / "installation.json").read_text())
    assert upgraded["asset_version"] == 3 and upgraded["upgraded_from"] == 2, upgraded
    assert not (legacy / "SLY4.PSARC").exists() and not (legacy / "ANIMATIONS").exists()
    assert (legacy / "MOVIES/CLIP.BIK").read_bytes() == b"synthetic loose movie"
    assert {e["path"] for e in upgraded["files"]} == {e["path"] for e in manifest["files"]}
    assert "every file rebuilds exactly" in check(EXTRACTOR, "--sly4-check-install", legacy, env=env)
    check(EXTRACTOR, "--game", "sly4", "--output", legacy, error="--source", env=env)

    truncated = root / "truncated movie.iso"
    make_iso(truncated, truncate_movie=True)
    check(LAUNCHER, "--install-sly4", truncated, error="Invalid or truncated disc extent", env=env)
    assert manifest_path.read_bytes() == original
    assert not installed.with_suffix(".staging").exists()
    check(LAUNCHER, "--verify", "sly4", env=env)

    folder = root / "game/BCUS98247"
    (folder / "USRDIR").mkdir(parents=True)
    sfo = folder / "PARAM.SFO"
    sfo.write_bytes(make_sfo("WRONG0000"))
    data = folder / "USRDIR/SLY4.PSARC"
    data.write_bytes(b"encrypted".ljust(100, b"\0"))
    check(EXTRACTOR, "--sly4-dump", folder, error="BCUS98247", env=env)
    sfo.write_bytes(make_sfo("BCUS98247"))
    check(EXTRACTOR, "--sly4-dump", folder, error="unreadable", env=env)
    header, contents, _ = make_psarc("fixture/from-folder.bin")
    data.write_bytes(header + contents[:-1])
    check(EXTRACTOR, "--sly4-dump", folder, error="PSARC: member payload out of bounds", env=env)
    check(LAUNCHER, "--install-sly4", folder, error="PSARC: member payload out of bounds", env=env)
    assert manifest_path.read_bytes() == original
    check(LAUNCHER, "--verify", "sly4", env=env)

    damaged_toc = bytearray(header)
    struct.pack_into(">I", damaged_toc, 32 + 30 + 16, 2)
    data.write_bytes(damaged_toc + contents)
    check(EXTRACTOR, "--sly4-dump", folder, error="PSARC: member block index out of range", env=env)

    damaged_toc = bytearray(header)
    damaged_toc[32 + 30 + 25:32 + 30 + 30] = (32).to_bytes(5, "big")
    data.write_bytes(damaged_toc + contents)
    check(EXTRACTOR, "--sly4-dump", folder, error="PSARC: member payload out of bounds", env=env)

    data.write_bytes(header + contents)
    (folder / "USRDIR/EBOOT.BIN").write_bytes(b"ignored synthetic executable")
    movie = folder / "USRDIR/MOVIES/AREA/SCENE/CLIP.BIK"
    movie.parent.mkdir(parents=True)
    movie.write_bytes(b"synthetic nested movie")
    check(EXTRACTOR, "--game", "sly4", "--source", folder, "--output", folder / "children",
          error="inside the source folder", env=env)
    check(LAUNCHER, "--install-sly4", folder, env=env)
    check(LAUNCHER, "--verify", "sly4", env=env)
    assert json.loads(manifest_path.read_bytes())["source"] == "folder"
    assert not (installed / "SLY4.PSARC").exists()
    assert not (installed / "MOVIES/CLIP.BIK").exists()
    assert (installed / "MOVIES/AREA/SCENE/CLIP.BIK").read_bytes() == movie.read_bytes()
    assert not (installed / "EBOOT.BIN").exists()

    def install_member(name, payload):
        toc, stored, _ = make_psarc(name, payload=payload)
        data.write_bytes(toc + stored)
        check(LAUNCHER, "--install-sly4", folder, env=env)

    # Havok v3 tagfiles with generated skeleton and spline metadata.
    def tag_int(value):
        assert 0 <= value < 64
        return bytes([value << 1])

    def tag_string(value):
        return tag_int(len(value)) + value

    def tag_class(name, fields):
        return (tag_int(2) + tag_string(name) + bytes(2) + tag_int(len(fields))
                + b"".join(tag_string(field) + tag_int(kind) + (b"\0" if kind == 8 else b"")
                           for field, kind in fields))

    tagfile = struct.pack("<II", 0xCAB00D1E, 0xD011FACE) + tag_int(1) + tag_int(3)
    skeleton = (tagfile + tag_class(b"hkaSkeleton", [(b"name", 10)])
                + tag_int(4) + tag_int(1) + b"\x01" + tag_string(b"FixtureSkeleton") + tag_int(7))
    animation = (tagfile + tag_class(b"hkaSplineCompressedAnimation", [
        (b"numberOfTransformTracks", 2), (b"numFrames", 2), (b"maxFramesPerBlock", 2),
        (b"numBlocks", 2), (b"maskAndQuantizationSize", 2), (b"duration", 3),
        (b"blockDuration", 3), (b"frameDuration", 3), (b"blockOffsets", 0x12), (b"data", 0x11)])
        + tag_class(b"hkaAnimationBinding", [(b"animation", 8)])
        + tag_int(4) + tag_int(1) + b"\xff\x03"
        + b"".join(map(tag_int, (1, 2, 2, 1, 4))) + struct.pack("<3f", 1.0, 1.0, 1.0)
        + tag_int(1) + tag_int(4) + tag_int(0)  # One block starting at zero.
        + tag_int(4) + bytes(4)  # Identity transform mask.
        + tag_int(4) + tag_int(2) + b"\x01" + tag_int(1) + tag_int(7))

    profile = cooked_chunk(b"PRFN", b"fixture\0")
    for tag, payload in ((b"HKS", b"unsupported skeleton"), (b"HKS", skeleton), (b"HKA", animation)):
        profile += cooked_chunk(tag + b"F", cooked_chunk(tag + b"H", b"fixture.hkx\0")
                                + cooked_chunk(tag + b"D", payload))
    level = cooked_chunk(b"FORM", cooked_chunk(b"PROF", profile))
    name = "Levels/Fixture/All_Combined.san.cooked"
    install_member(name, level)
    # The animation and skeleton are installed as our native tables (codec 7); the other resource stays as it is.
    manifest = json.loads(manifest_path.read_bytes())
    assert manifest["inventory"]["codecs"]["hkx-native"]["blobs"] == 2, manifest["inventory"]
    assert manifest["inventory"]["cooked_levels"] == 1, manifest["inventory"]
    assert "every file rebuilds exactly" in check(EXTRACTOR, "--sly4-check-install", installed, env=env)
    check(LAUNCHER, "--verify", "sly4", env=env)

    # A conversion failure rolls back the transaction.
    before = manifest_path.read_bytes()
    toc, stored, _ = make_psarc(name, payload=b"corrupt cooked level")
    data.write_bytes(toc + stored)
    check(LAUNCHER, "--install-sly4", folder, error="Not a cooked level", env=env)
    assert manifest_path.read_bytes() == before
    assert not installed.with_suffix(".staging").exists()
    check(LAUNCHER, "--verify", "sly4", env=env)

with tempfile.TemporaryDirectory(prefix="sly4-install-") as scratch:
    run(Path(scratch))
