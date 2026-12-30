#!/usr/bin/env python3
"""Synthetic regression tests for pack_resources. No game files or third-party modules."""

import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import warnings
import zipfile
import zlib

import pack_resources as pack


ROOT = "ResourcePacks/example/"
TEX = ROOT + "Textures/3x2_0123456789abcdef.png"
MAT = ROOT + "Materials/surface.png"
CONFIG = ROOT + "Materials.json"
POST = "ShaderPacks/evening/post.frag"


def png(w, h, color=2, bad_filter=False):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    header = struct.pack(">IIBBBBB", w, h, 8, color, 0, 0, 0)
    row = bytes([5 if bad_filter else 0]) + bytes(w * (3 if color == 2 else 4))
    data = zlib.compress(row * h)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", data[:3])
            + chunk(b"IDAT", data[3:]) + chunk(b"IEND", b""))


def sha(data):
    return hashlib.sha256(data).hexdigest()


class PackTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root / "source.zip"
        self.checksums = self.root / "SHA256SUMS.txt"
        self.target = self.root / "example.sly3mod"
        self.payload = {
            TEX: png(12, 8),
            MAT: png(24, 16, 6),
            CONFIG: json.dumps({"format": 1, "materials": {
                TEX.split("/")[-1]: {"atlas": "surface", "palettePair": True}}}).encode(),
            POST: b"vec3 sfShade(vec3 c,vec2 uv){return c;}\n",
        }

    def inputs(self, items, compression=zipfile.ZIP_STORED):
        with zipfile.ZipFile(self.source, "w", compression=compression) as source:
            for path, data in items:
                source.writestr(path, data)
        source_hash = sha(self.source.read_bytes())
        self.checksums.write_bytes(f"{source_hash}  source.zip\n".encode("ascii"))
        return pack.parser().parse_args([
            str(self.source), str(self.target), "--name", "Example 4×", "--author", "Artist",
            "--description", "A test.", "--scale", "4", "--source-sha256", source_hash,
        ])

    def reject(self, args):
        with self.assertRaises((ValueError, zipfile.BadZipFile, zlib.error)):
            pack.build(args)
        self.assertFalse(self.target.exists())
        self.assertFalse(list(self.root.glob(".sly3pack-*")))

    def test_author_fits_single_line_review(self):
        args = self.inputs(self.payload.items())
        for author in ("Maker\nFake version", "A\x00B", "é" * 51, " "):
            with self.subTest(author=author):
                args.author = author
                self.reject(args)

    def test_exact_bytes_and_determinism(self):
        args = self.inputs(self.payload.items())
        first = pack.build(args)
        self.assertEqual(sha(self.source.read_bytes()), args.source_sha256)
        self.assertEqual(sha(self.target.read_bytes()), first["sha256"])
        with zipfile.ZipFile(self.target) as mod:
            self.assertEqual(sorted(mod.namelist()), sorted([*self.payload, "mod.json", "SHA256SUMS"]))
            index = b""
            for name in sorted(self.payload):
                self.assertEqual(mod.read(name), self.payload[name])
                index += f"{sha(self.payload[name])}  {name}\n".encode("ascii")
            self.assertEqual(mod.read("SHA256SUMS"), index)
            self.assertEqual(json.loads(mod.read("mod.json")), {
                "format": "safehouse-mod", "format_version": 1, "id": "example",
                "name": "Example 4×", "game": "sly3", "version": "1.0.0", "author": "Artist",
                "regions": ["Europe", "USA"], "description": "A test.",
                "resource_pack": {"format": 1, "textures": 1, "materials": 1,
                                  "preset": "evening", "index_sha256": sha(index)},
            })
            self.assertTrue(all(i.compress_type == zipfile.ZIP_DEFLATED for i in mod.infolist()))
        with self.assertRaises(ValueError):
            pack.build(args)
        self.assertEqual(sha(self.target.read_bytes()), first["sha256"])
        self.target.unlink()
        second = pack.build(self.inputs(reversed(self.payload.items()), zipfile.ZIP_DEFLATED))
        self.assertEqual(first, second)

    def test_texture_only_with_short_streaming_blocks(self):
        with patch.object(pack, "BLOCK", 7):
            result = pack.build(self.inputs([(TEX, png(12, 8, 6))]))
        self.assertEqual((result["entries"], result["materials"], result["preset"]), (3, 0, ""))

    def test_trust_pin_and_checksum_list_are_both_required(self):
        args = self.inputs(self.payload.items())
        line = self.checksums.read_bytes()
        for content in (line + line, line.replace(b"source.zip", b"other.zip"), b"0" * 64 + line[64:]):
            self.checksums.write_bytes(content)
            self.reject(args)
        self.checksums.write_bytes(line)
        self.source.write_bytes(self.source.read_bytes() + b"x")
        self.reject(args)

    def test_disallowed_paths(self):
        for path in ("mod.json", "SHA256SUMS", "bin/entry.dll", ROOT + "Textures/",
                     ROOT + "Textures/../a.png", ROOT + "Materials/con.png", ROOT + "Materials/LPT1.png",
                     ROOT + "Textures/3x2_deadbeef.png", "ShaderPacks/aux/post.frag",
                     "ShaderPacks/é/post.frag", "ShaderPacks/preset/common.glsl",
                     "ResourcePacks/com0/Materials.json", ROOT + "Textures\\other.png",
                     TEX.replace("example", "other"), TEX.replace("example", "Example")):
            with self.subTest(path=path):
                self.reject(self.inputs([(TEX, self.payload[TEX]), (path, self.payload[TEX])]))
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            self.reject(self.inputs([(TEX, self.payload[TEX])] * 2))
        link = zipfile.ZipInfo(TEX)
        link.external_attr = 0o120777 << 16
        self.reject(self.inputs([(link, self.payload[TEX])]))

    def test_bad_pixels_and_dimensions(self):
        for data in (b"not an image", png(3, 2), png(12, 9), png(12, 8, bad_filter=True),
                     png(12, 8)[:-1], png(12, 8) + b"hidden", png(12, 8)[:-4] + bytes(4)):
            with self.subTest(data=data[:30]):
                self.reject(self.inputs([(TEX, data)]))

    def test_tile_axes_follow_both_palette_layers(self):
        shadow = TEX.split("/")[-1]
        colour = '3x2_0123456789abcdef.png'
        if colour == shadow:
            colour = '3x2_1234567890abcdef.png'
        def verify(a, b):
            doc = {"format": 1, "materials": {shadow: a, colour: b}}
            return pack.check_materials(json.dumps(doc).encode(), {shadow, colour}, {"surface"})
        for axes in ("x", "y", "xy", "none"):
            rule = {"atlas": "surface", "palettePair": True, "tileAxes": axes}
            self.assertEqual(verify(rule, rule), {"surface": (24,16)})
            for other in ({"tileAxes": "z"}, {"tileAxes": "none" if axes!="none" else "xy"},
                          {"palettePair": False}):
                with self.assertRaises(ValueError):
                    verify(rule, dict(rule, **other))

    def test_materials_and_shader(self):
        for changes in ({CONFIG: None}, {MAT: None}, {MAT: png(22, 16)}, {MAT: png(23, 16)},
                        {MAT: png(24, 16)}, {CONFIG: self.payload[CONFIG].replace(b"3x2", b"2x3")},
                        {CONFIG: self.payload[CONFIG].replace(b"surface", b"")},
                        {CONFIG: b'{"format":1,"materials":{},"materials":{}}'},
                        {CONFIG: b'{"format":1,"materials":[]}'}, {POST: b"\0"},
                        {POST: b"// vec3 sfShade(){}"}, {POST: b"#include x\n" + self.payload[POST]},
                        {POST: b"x" * 16385}, {"ShaderPacks/day/post.frag": self.payload[POST]}):
            with self.subTest(files=list(changes)):
                files = self.payload | changes
                self.reject(self.inputs((k, v) for k, v in files.items() if v is not None))

    def test_limits_include_metadata(self):
        args = self.inputs(self.payload.items())
        for key, limit in (("MAX_ENTRIES", len(self.payload) + 1), ("MAX_LAYER", 64),
                           ("MAX_TEXTURES", 0), ("MAX_ATLASES", 0)):
            with self.subTest(key=key), patch.object(pack, key, limit):
                self.reject(args)
        args = self.inputs([(TEX, self.payload[TEX])])
        with patch.object(pack, "MAX_BYTES", self.source.stat().st_size):
            self.reject(args)

    def test_native_manifest_limits(self):
        args = self.inputs(self.payload.items())
        for field, value in (("name", "a" * 99 + "×"), ("name", "Name##id"), ("name", "a\tb"),
                             ("version", "1.0"), ("version", "1.0.0-beta"), ("version", "1234567.0.0"),
                             ("description", "x" * 32768)):
            with self.subTest(field=field), patch.object(args, field, value):
                self.reject(args)

    def test_recheck_before_publish(self):
        args = self.inputs(self.payload.items())
        original = pack.verify

        def verify_then_change_list(path, hashes):
            checksum = original(path, hashes)
            self.checksums.write_bytes(b"")
            return checksum

        with patch.object(pack, "verify", side_effect=verify_then_change_list):
            self.reject(args)

    def test_no_publish_if_readback_fails(self):
        args = self.inputs(self.payload.items())
        with patch.object(pack, "verify", side_effect=ValueError("mismatch")):
            self.reject(args)


if __name__ == "__main__":
    unittest.main()
