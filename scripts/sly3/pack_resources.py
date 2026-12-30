#!/usr/bin/env python3
"""Turn a checked ResourcePacks ZIP into a deterministic Sly 3 resource-only mod.

Python 3.10+, standard library only. Pass a trusted --source-sha256 separately
from the source ZIP's SHA256SUMS.txt. The output must be a new file.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import struct
import tempfile
import zipfile
import zlib


MAX_BYTES = 4 << 30
MAX_ENTRIES = 50_000
MAX_LAYER = 96 << 20
MAX_TEXTURES = 32_768
MAX_ATLASES = 8_192
BLOCK = 256 << 10
ID = r"[a-z0-9][a-z0-9-]{0,30}"
TEXTURE = r"([1-9][0-9]{0,3})x([1-9][0-9]{0,3})_[a-f0-9]{16}\.png"
DEVICE = re.compile(r"con|aux|prn|nul|(?:com|lpt)[0-9]")
SHA = re.compile(r"[a-f0-9]{64}")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(stream):
    h = hashlib.sha256()
    for block in iter(lambda: stream.read(BLOCK), b""):
        h.update(block)
    return h.hexdigest()


def check_source(path, checksums, expected):
    require(SHA.fullmatch(expected), "Supply a lowercase SHA-256 digest")
    matches = []
    with checksums.open(encoding="utf-8-sig") as file:
        for line in file:
            value, sep, name = line.rstrip("\r\n").partition("  ")
            if sep and name == path.name:
                matches.append(value)
    require(matches == [expected], "Expected exactly one matching source checksum")


def pack_id(value):
    require(re.fullmatch(ID, value) and not DEVICE.fullmatch(value),
            f"Invalid or reserved pack identifier: {value!r}")
    return value


def inventory(source, material_only=False):
    """Keep texture packs and opt-in native material packs disjoint."""
    files = {}
    textures, atlases, roots, presets = set(), set(), set(), set()
    total = 0
    require(len(source.filelist) + 2 <= MAX_ENTRIES, "Too many entries")
    for item in source.infolist():
        path = item.orig_filename  # zipfile truncates filename at NUL and normalizes Windows separators.
        require(path == item.filename and path.isascii() and path not in files,
                f"Invalid or duplicate path: {path!r}")
        require(not item.flag_bits & 0x41 and not item.external_attr & 0x410
                and stat.S_IFMT(item.external_attr >> 16) in (0, stat.S_IFREG)
                and item.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED),
                f"Expected an unencrypted regular file: {path}")
        total += item.file_size
        require(0 < item.file_size <= MAX_LAYER and total <= MAX_BYTES,
                f"Empty file or extraction limit exceeded: {path}")
        parts = path.split("/")
        match parts:
            case ["ResourcePacks", owner, "Textures", name] if re.fullmatch(TEXTURE, name):
                textures.add(name)
            case ["ResourcePacks", owner, "Materials", name] if name.endswith(".png"):
                atlases.add(pack_id(name[:-4]))
            case ["ResourcePacks", owner, "Materials.json"]:
                require(item.file_size <= 4 << 20, "Materials.json exceeds 4 MiB")
            case ["ShaderPacks", preset, "post.frag"]:
                presets.add(pack_id(preset))
                require(item.file_size <= 16 << 10, "Shader exceeds 16 KiB")
            case _:
                raise ValueError(f"Unexpected resource path: {path!r}")
        if parts[0] == "ResourcePacks":
            roots.add(pack_id(owner))
        files[path] = item
    if material_only:
        require(len(roots) == 1 and not textures and atlases and not presets,
                "Expected one material pack with atlases, no textures or shader preset")
    else:
        require(len(roots) == 1 and textures and len(presets) <= 1,
                "Expected one texture pack and at most one preset")
    require(len(textures) <= MAX_TEXTURES and len(atlases) <= MAX_ATLASES,
            "Too many texture or atlas files")
    owner = roots.pop()
    require(not atlases or f"ResourcePacks/{owner}/Materials.json" in files,
            "Material atlases require Materials.json")
    return owner, textures, atlases, next(iter(presets), ""), files, total


def unique_object(pairs):
    result = dict(pairs)
    require(len(result) == len(pairs), "Duplicate JSON property")
    return result


def texture_size(name):
    match = re.fullmatch(TEXTURE, name)
    require(match, f"Invalid texture name: {name!r}")
    size = tuple(map(int, match.groups()))
    require(max(size) <= 8192, f"Oversized texture name: {name}")
    return size


def check_materials(data, textures, atlases, material_only=False):
    config = json.loads(data.decode("utf-8"), object_pairs_hook=unique_object)
    require(isinstance(config, dict) and type(config.get("format")) is int and config["format"] == 1
            and isinstance(config.get("applyToReplacements", False), bool)
            and set(config) <= {"format", "materials", "applyToReplacements"},
            "Invalid Materials.json")
    rules = config.get("materials")
    require(isinstance(rules, dict) and len(rules) <= 32768, "Invalid material rules")
    if material_only:
        require(not textures and atlases and rules and not config.get("applyToReplacements"),
                "Material-only packs require native texture rules")
    used, paired, axes = set(), {}, {}
    for name, rule in rules.items():
        w, h = texture_size(name)
        require((material_only or name in textures) and isinstance(rule, dict),
                f"Missing texture or invalid material: {name}")
        atlas = rule.get("atlas", "")
        pair = rule.get("palettePair", False)
        luma = rule.get("heightSource", "")
        require(isinstance(atlas, str) and isinstance(pair, bool) and (not pair or atlas)
                and luma in ("", "luma") and not (atlas and luma), f"Invalid material source: {name}")
        if material_only:
            require(atlas and not pair and "heightSource" not in rule and "grain" not in rule,
                    f"Expected a single native atlas: {name}")
        limits = {"grain": (0, .15), "heightScale": (0, .12 if pair else .05),
                  "roughness": (.07, 1), "metallic": (0, 1), "normalScale": (0, 2), "emission": (0, 4)}
        if "tileAxes" in rule:
            require(pair and rule["tileAxes"] in ("x", "y", "xy", "none"), f"Invalid tile axes: {name}")
        for key in rule.keys() - {"atlas", "heightSource", "palettePair", "tileAxes"}:
            value = rule[key]
            require(key in limits and type(value) in (float, int)
                    and limits[key][0] <= value <= limits[key][1], f"Invalid {key} for {name}")
        require((not rule.get("grain") or luma) and (not rule.get("heightScale") or atlas or luma),
                f"Missing height source: {name}")
        if "atlas" in rule:
            used.add(pack_id(atlas))
        if pair:
            wrap = rule.get("tileAxes", "xy")
            require(axes.setdefault(atlas, wrap) == wrap, f"Conflicting tile axes: {atlas}")
            size = w * 8, h * 8  # Four quadrants, each holding a 4x surface.
            require(paired.setdefault(atlas, size) == size, f"Incompatible palette pair: {atlas}")
    require(used == atlases, "Missing or unused material atlas")
    return paired


def check_shader(data):
    # Check the entry point here. The native importer enforces the full shader language.
    code = re.sub(rb"//[^\r\n]*|/\*.*?\*/", b" ", data, flags=re.DOTALL)
    require(b"\0" not in data and b"/*" not in code
            and re.fullmatch(rb"[A-Za-z0-9_ \t\r\n.(){};,+*/%?:=!&|<>-]+", code)
            and re.search(rb"\bvec3\s+sfShade\s*\([^()]*\)\s*\{", code),
            "Expected a standalone post-processing shader")


def copy_png(read, name, scale, paired):
    """Copy and check PNG chunks, CRCs and the bounded, non-interlaced pixel stream."""
    require(read(8) == b"\x89PNG\r\n\x1a\n", f"Not a PNG: {name}")
    stream = zlib.decompressobj()
    seen_data = closed_data = palette = False
    remaining = None
    while True:
        length, tag = struct.unpack(">I4s", read(8))
        crc = zlib.crc32(tag)
        require(re.fullmatch(rb"[A-Za-z]{4}", tag), f"Bad PNG chunk: {name}")
        if remaining is None:
            require(tag == b"IHDR" and length == 13, f"Missing PNG header: {name}")
            header = read(13)
            crc = zlib.crc32(header, crc)
            w, h, depth, color, compression, filtering, interlace = struct.unpack(">IIBBBBB", header)
            require(0 < w <= 8192 and 0 < h <= 8192 and not (compression or filtering or interlace)
                    and depth == 8 and color in (2, 6), f"Expected non-interlaced RGB8 or RGBA8: {name}")
            if "/Textures/" in name:
                sw, sh = texture_size(name.rsplit("/", 1)[1])
                require(w * sh == h * sw and (scale is None or w == sw * scale),
                        f"Texture scale or aspect mismatch: {name}")
            else:
                atlas = name.rsplit("/", 1)[1][:-4]
                require(color == 6 and w % 2 == h % 2 == 0 and paired.get(atlas, (w, h)) == (w, h),
                        f"Invalid atlas format or dimensions: {name}")
            stride = 1 + w * (3 if color == 2 else 4)
            remaining = stride * h
        else:
            if tag == b"PLTE":
                require(not palette and not seen_data
                        and 0 < length <= 768 and length % 3 == 0, f"Invalid palette: {name}")
                palette = True
            elif tag == b"IDAT":
                require(not closed_data, f"Invalid pixel chunks: {name}")
                seen_data = True
            elif tag == b"IEND":
                require(not length and stream.eof and remaining == 0, f"Incomplete pixels: {name}")
            else:
                require(tag[0] & 32 and tag not in (b"acTL", b"fcTL", b"fdAT"),
                        f"Unsupported PNG chunk: {name}")
                closed_data |= seen_data
            while length:
                part = read(min(length, BLOCK))
                length -= len(part)
                crc = zlib.crc32(part, crc)
                if tag == b"IDAT":
                    while part:
                        raw = stream.decompress(part, min(BLOCK, remaining + 1))
                        require(not stream.unused_data and len(raw) <= remaining
                                and all(f <= 4 for f in raw[remaining % stride::stride]),
                                f"Invalid PNG scanlines: {name}")
                        remaining -= len(raw)
                        part = stream.unconsumed_tail
        require(struct.unpack(">I", read(4))[0] == crc, f"PNG checksum mismatch: {name}")
        if tag == b"IEND":
            break


def output_info(name, size):
    item = zipfile.ZipInfo(name, (2000, 1, 1, 0, 0, 0))
    item.create_system = 0
    item.external_attr = 0x20
    item.compress_type = zipfile.ZIP_DEFLATED
    item.file_size = size
    return item


def write_package(source, output, metadata, scale):
    material_only = getattr(metadata, "material_only", False)
    require(not material_only or scale is None, "--scale applies only to texture packs")
    owner, textures, atlases, preset, files, total = inventory(source, material_only)
    paired = {}
    hashes = {}
    # ASCII order places Materials.json before the corresponding atlas PNGs.
    for name in sorted(files):
        item = files[name]
        h = hashlib.sha256()
        left = item.file_size
        with source.open(item) as src, output.open(output_info(name, left), "w") as dst:
            def read(n):
                nonlocal left
                require(n <= left, f"Truncated input: {name}")
                part = src.read(n)
                require(len(part) == n, f"Short read: {name}")
                left -= n
                h.update(part)
                dst.write(part)
                return part

            if name.endswith(".png"):
                copy_png(read, name, scale, paired)
            elif name.endswith(".json"):
                paired = check_materials(read(left), textures, atlases, material_only)
            else:
                check_shader(read(left))
            require(left == 0 and not src.read(1), f"Trailing bytes: {name}")
        hashes[name] = h.hexdigest()

    index = "".join(f"{sha}  {name}\n" for name, sha in hashes.items()).encode("ascii")
    resource = {"format": 2 if material_only else 1, "textures": len(textures), "materials": len(atlases),
                "preset": preset, "index_sha256": hashlib.sha256(index).hexdigest()}
    manifest = {"format": "safehouse-mod", "format_version": 1, "id": owner,
                "name": metadata.name, "game": "sly3", "version": metadata.version,
                "author": metadata.author, "regions": ["Europe", "USA"],
                "description": metadata.description, "resource_pack": resource}
    doc = json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    require(len(doc) <= 32 << 10 and len(index) <= 8 << 20 and total + len(index) + len(doc) <= MAX_BYTES,
            "Manifest or cumulative extraction limit exceeded")
    for name, data in (("mod.json", doc), ("SHA256SUMS", index)):
        output.writestr(output_info(name, len(data)), data)
        hashes[name] = hashlib.sha256(data).hexdigest()
    return hashes, resource


def verify(path, hashes):
    require(path.stat().st_size <= MAX_BYTES, "Compressed archive exceeds 4 GiB")
    with zipfile.ZipFile(path) as output:
        require(output.namelist() == list(hashes), "Output paths differ")
        require(sum(entry.file_size for entry in output.infolist()) <= MAX_BYTES, "Output too large")
        for entry in output.infolist():
            with output.open(entry) as stream:
                require(entry.compress_type == zipfile.ZIP_DEFLATED
                        and digest(stream) == hashes[entry.filename], f"Verification failed: {entry.filename}")
    with path.open("rb") as stream:
        return digest(stream)


def build(args):
    source, target = args.source, args.output
    require(source.suffix.lower() == ".zip" and source.is_file() and not source.is_symlink(),
            "Choose a regular source ZIP")
    require(target.suffix.lower() == ".sly3mod" and not target.exists() and not target.is_symlink(),
            "Choose a new .sly3mod path")
    require(args.scale is None or args.scale > 0, "Invalid texture scale")
    require(0 < len(args.name.encode("utf-8")) <= 100 and "##" not in args.name
            and not re.search(r"[\x00-\x1f\x7f]", args.name), "Invalid display name")
    require(re.fullmatch(r"[0-9]{1,6}(?:\.[0-9]{1,6}){2}", args.version), "Invalid version")
    require(args.author.strip() and len(args.author.encode("utf-8")) <= 100
            and not re.search(r"[\x00-\x1f\x7f]", args.author) and args.description.strip(),
            "Expected an author (up to 100 bytes) and description")
    checksums = args.checksums or source.with_name("SHA256SUMS.txt")
    check_source(source, checksums, args.source_sha256)
    with source.open("rb") as stream, tempfile.TemporaryDirectory(
            dir=args.temp_dir or target.parent, prefix=".sly3pack-") as work:
        path = Path(work) / "checked.sly3mod"
        require(os.fstat(stream.fileno()).st_size <= MAX_BYTES, "Source archive exceeds 4 GiB")
        require(digest(stream) == args.source_sha256, "Source ZIP checksum mismatch")
        with zipfile.ZipFile(stream) as archive, zipfile.ZipFile(path, "x", allowZip64=True) as output:
            hashes, resource = write_package(archive, output, args, args.scale)
        checksum = verify(path, hashes)
        # Recheck the same input after streaming. Publish by a same-volume, no-clobber operation.
        stream.seek(0)
        require(digest(stream) == args.source_sha256 and os.path.samestat(os.fstat(stream.fileno()), source.stat()),
                "Source ZIP changed while packing")
        check_source(source, checksums, args.source_sha256)
        if os.name == "nt":
            path.rename(target)
        else:
            os.link(path, target)
    return {"sha256": checksum, "bytes": target.stat().st_size, "entries": len(hashes), **resource}


def parser():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--source-sha256", required=True, help="Trusted lowercase input ZIP digest")
    cli.add_argument("--checksums", type=Path, help="Defaults to SHA256SUMS.txt beside the source")
    cli.add_argument("--temp-dir", type=Path, help="Staging directory on the same volume as the output")
    cli.add_argument("--name", required=True)
    cli.add_argument("--version", default="1.0.0")
    cli.add_argument("--author", required=True)
    cli.add_argument("--description", required=True)
    cli.add_argument("--scale", type=int, help="Require a specific integer multiplier on both texture axes")
    cli.add_argument("--material-only", action="store_true",
                     help="Pack single-layer atlases for native texture hashes (resource_pack format 2)")
    return cli


if __name__ == "__main__":
    cli = parser()
    try:
        print(json.dumps(build(cli.parse_args()), indent=2))
    except (OSError, ValueError, zipfile.BadZipFile, zlib.error, RecursionError) as error:
        cli.error(str(error))
