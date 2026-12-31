#!/usr/bin/env python3
"""Unit tests for local capture packaging with wholly synthetic inputs."""
from hashlib import sha256
import json
from pathlib import Path
import struct
import tempfile
import unittest

from PIL import Image, PngImagePlugin

import export_studio_capture as capture


class CaptureTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.json = self.root / "frame-7-lights.json"
        self.colour = self.root / "frame-7-colour.png"
        self.depth = self.root / "frame-7-depth.png"
        Image.new("RGBA", (16, 9), (57, 91, 156, 255)).save(self.colour)
        Image.new("RGBA", (16, 9), (0x51, 0x33, 0x10, 255)).save(self.depth)
        self.meta = {
            "version": 1, "input": "synthetic-plane", "depth": "reverse-z-rgb24-le",
            "world": 3, "serial": 12, "eye": [0, 0, 0],
            "worldToClip": [9/16, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, -1, 0, 0, 10, 0],
            "clipToWorld": [16/9, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, .1, 0, 0, -1, 0],
            "colours": [[.5, 1., .3, .4]],
            "colourSha256": sha256(self.colour.read_bytes()).hexdigest(),
            "depthSha256": sha256(self.depth.read_bytes()).hexdigest(),
        }
        self.row = {
            "backend": "synthetic", "fixture": True, "frame": 7, "width": 16, "height": 9,
            "submitted": 1, "capacity": 64, "lights": [[6, 0, 0, -10., 50.]],
            "tileMasks": [[1, 0, 0, 0] for _ in range(144)], "tiles": [1] * 144,
            "capture": self.meta,
        }

    def encode(self, synthetic=True):
        self.json.write_text(json.dumps(self.row), encoding="utf-8")
        return capture.encode(self.json, synthetic=synthetic)

    def test_exact_data_and_integrity(self):
        self.row["private"] = "excluded-test-marker"
        raw = self.encode()
        self.assertEqual(raw[:8], b"SFCAP2\r\n")
        self.assertEqual(struct.unpack_from("<HBB5I", raw, 8), (1, 3, 2, 16, 9, 3, 12, 7))
        self.assertEqual(struct.unpack_from("<I", raw, 192)[0], 6)
        start = 192 + 36 + 144 * 16
        self.assertEqual(raw[start:start + 144*4], bytes((57, 91, 156, 255)) * 144)
        self.assertEqual(raw[start+144*4:-32], bytes((0x51, 0x33, 0x10)) * 144)
        self.assertEqual(raw[-32:], sha256(raw[:-32]).digest())
        self.assertNotIn(b"excluded-test-marker", raw)
        self.assertEqual(raw, self.encode())

    def test_empty_and_full_grid(self):
        for count in (0, 128):
            self.row.update(submitted=count, capacity=128, tiles=[count] * 144,
                            lights=[[i+1, 0, 0, -10., 50.] for i in range(count)],
                            tileMasks=[[0xffffffff if count else 0] * 4 for _ in range(144)])
            self.meta["colours"] = [[.2, 1., .2, 1.]] * count
            self.assertEqual(len(self.encode()), 192 + count * 36 + 2304 + 144 * 7 + 32)

    def test_mixed_files_and_provenance(self):
        with self.assertRaises(ValueError):
            self.encode(synthetic=False)
        self.row["frame"] = 9
        with self.assertRaises(ValueError):
            self.encode()
        self.row["frame"] = 7
        self.depth.write_bytes(self.colour.read_bytes())
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            self.encode()

    def test_inconsistent_numeric_fields(self):
        for obj, key, wrong in ((self.row, "width", 4097), (self.row, "height", 0), (self.row, "height", 12),
                                (self.row, "submitted", 129), (self.row, "backend", "opengl"),
                                (self.row, "lights", [[6, 0, 0, -10, -1]]),
                                (self.meta, "version", 2), (self.meta, "depth", "standard"),
                                (self.meta, "eye", [100, 0, 0]), (self.meta, "clipToWorld", [0] * 16),
                                (self.meta, "colours", [[1, 0, float("nan"), .1]])):
            with self.subTest(field=key):
                original = obj[key]
                obj[key] = wrong
                with self.assertRaises(ValueError):
                    self.encode()
                obj[key] = original

    def test_wrong_tiles_and_duplicate_ids(self):
        self.row["tileMasks"][17][0] = 0
        self.row["tiles"][17] = 0
        with self.assertRaisesRegex(ValueError, "Tile masks"):
            self.encode()
        self.row["submitted"] = 2
        self.row["lights"] *= 2
        self.meta["colours"] *= 2
        with self.assertRaisesRegex(ValueError, "duplicate light"):
            self.encode()

    def test_wrong_alpha_and_extra_metadata(self):
        text = PngImagePlugin.PngInfo()
        text.add_text("Description", "excluded-test-marker")
        for alpha, metadata in ((0, None), (255, text)):
            Image.new("RGBA", (16, 9), (9, 4, 8, alpha)).save(self.colour, pnginfo=metadata)
            self.meta["colourSha256"] = sha256(self.colour.read_bytes()).hexdigest()
            with self.assertRaises(ValueError):
                self.encode()


if __name__ == "__main__":
    unittest.main()
