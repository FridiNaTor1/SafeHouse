#!/usr/bin/env python3
"""Offline coverage decoder checks. No engine, API or game profile required."""
import json
from pathlib import Path
import tempfile
import unittest

import numpy as np
from PIL import Image

import verify_shader_light_coverage as coverage


class CoverageTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.path = self.root / "frame-7-lights.json"

    def scene(self, n, w=16, h=9):
        self.row = dict(frame=7, width=w, height=h, fixture=False, capacity=128, eligible=n,
                        submitted=n, invalid=0, collected=n, culled=0, overflow=0, tiles=[n] * 144,
                        lights=[[i * 3 + 2, 0, 0, 1, 25] for i in range(n)])
        self.images = {i: np.zeros((h, w, 3), dtype=np.uint8) for i in range(0, n, 24)}

    def mask(self, start):
        return self.root / f"frame-7-coverage-{start:03d}.png"

    def measure(self):
        self.path.write_text(json.dumps(self.row), encoding="utf-8")
        for start, channels in self.images.items():
            Image.fromarray(channels).save(self.mask(start))
        return coverage.analyse(self.path)

    def test_all_slots_cross_rgb_and_batch_boundaries(self):
        self.scene(128)
        for i in range(128):
            self.images[i // 24 * 24][0, :1 + i % 16, (i // 8) % 3] |= 1 << (i % 8)
        row = self.measure()
        self.assertEqual(row["shaded"], 128)
        self.assertEqual(row["coveredPixels"], 16)
        self.assertEqual(row["maxAtPixel"], 128)
        self.assertEqual(row["pixelLightPairs"], sum(1 + i % 16 for i in range(128)))
        for i, record in enumerate(row["lights"]):
            self.assertEqual(record, {"slot": i, "pixels": 1 + i % 16, "id": 3 * i + 2})

    def test_submitted_not_equivalent_to_positive(self):
        self.scene(64)
        self.images[0][1, 1, 1] = 1  # slot 8
        self.images[48][2, 3, 1] = 128  # slot 63
        row = self.measure()
        self.assertEqual((row["submitted"], row["shaded"]), (64, 2))
        self.assertEqual([x["slot"] for x in row["lights"] if x["pixels"]], [8, 63])
        self.assertEqual(row["maxAtPixel"], 1)

    def test_no_lights_and_stale_bytes(self):
        self.scene(0)
        self.assertEqual(self.measure()["shaded"], 0)
        self.images[0] = np.zeros((9, 16, 3), dtype=np.uint8)
        self.assertEqual(self.measure()["shaded"], 0)
        self.images[0][0, 0, 0] = 1
        with self.assertRaisesRegex(ValueError, "unsubmitted slot"):
            self.measure()

    def test_missing_batch_and_unused_high_bits(self):
        self.scene(65)
        last = self.images.pop(48)
        with self.assertRaisesRegex(ValueError, "Missing coverage"):
            self.measure()
        self.images[48] = last
        last[3, 2, 2] = 2
        with self.assertRaisesRegex(ValueError, "unsubmitted slot 65"):
            self.measure()

    def shadows(self, slots, entries):
        self.scene(128)
        self.row["tileMasks"] = [[0xffffffff] * 4 for _ in range(144)]
        pixels = np.zeros((9, 16, 3), dtype=np.uint8)
        for i, rgb in enumerate(entries):
            pixels[0, i] = rgb
        out = self.root / "frame-7-lamp-shadows.png"
        Image.fromarray(pixels).save(out)
        self.row["lampShadows"] = dict(version=1, slots=slots, consumer="local",
            geometry=True, strength=.8, sourceRadiusCm=12, contactStrength=.6,
            sha256=coverage.digest(out))

    def test_separate_light_shadow_counts(self):
        # A lamp can use both paths in different pixels. Only count it once
        # in the union. One completed test has no blocker.
        self.shadows([127, 0, 63, 24], [(5, 2, 0x2d), (0, 1, 0x10), (4, 0, 4)])
        report = self.measure()
        self.assertEqual(report["shadowed"], 3)
        g = report["lampShadows"]["geometry"]
        c = report["lampShadows"]["contact"]
        self.assertEqual([x["slot"] for x in g["lights"]], [127, 0, 63, 24])
        self.assertEqual([x["pixels"] for x in g["lights"]], [1, 0, 2, 0])
        self.assertEqual([x["pixels"] for x in c["lights"]], [1, 1, 0, 0])
        self.assertEqual((g["lamps"], g["pixels"], g["pixelLightPairs"], g["testedPairs"]), (2, 2, 3, 4))
        self.assertEqual((c["lamps"], c["pixels"], c["pixelLightPairs"], c["testedPairs"]), (2, 2, 2, 2))

    def test_shadow_masks_fail_closed(self):
        for rgb, reason in [((1, 1, 0x11), "Both shadow paths"),
                            ((2, 0, 1), "without a completed test"),
                            ((0, 0, 2), "Unranked")]:
            self.shadows([0], [rgb])
            with self.assertRaisesRegex(ValueError, reason):
                self.measure()
        self.shadows([31, 31], [])
        with self.assertRaisesRegex(ValueError, "slots"):
            self.measure()
        self.shadows([97], [(1, 0, 1)])
        self.row["tileMasks"][128][3] ^= 2
        self.row["tiles"][128] -= 1
        with self.assertRaisesRegex(ValueError, "outside tile 128"):
            self.measure()
        self.shadows([77], [(1, 0, 1)])
        self.row["lampShadows"]["sha256"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "checksum"):
            self.measure()

    def test_contact_fallback_and_guest(self):
        self.shadows([10], [(0, 1, 16)])
        spec = self.row["lampShadows"]
        spec.update(consumer="sfIrradiance", geometry=False)
        self.assertEqual(self.measure()["lampShadows"]["contact"]["lamps"], 1)
        spec.update(contactStrength=0)
        with self.assertRaisesRegex(ValueError, "Contact test while disabled"):
            self.measure()
        self.shadows([10], [(1, 0, 1)])
        self.row["lampShadows"].update(consumer="sfIrradiance")
        with self.assertRaisesRegex(ValueError, "consumer"):
            self.measure()
        self.row["lampShadows"].update(consumer="local", geometry=False)
        with self.assertRaisesRegex(ValueError, "without an atlas"):
            self.measure()

    def test_tile_masks_and_png_origin(self):
        self.scene(2)
        self.row["tiles"] = [0] * 144
        self.row["tiles"][128] = 1  # upper left UV tile
        self.row["tileMasks"] = [[0] * 4 for _ in range(144)]
        self.row["tileMasks"][128][0] = 2
        self.images[0][0, 0, 0] = 2
        self.assertTrue(self.measure()["validatedTileMasks"])
        self.images[0][0, 0, 0] = 1
        with self.assertRaisesRegex(ValueError, "outside tile 128"):
            self.measure()
        self.images[0] = self.images[0][::-1]
        with self.assertRaisesRegex(ValueError, "Exceeded occupancy"):
            self.measure()

    def test_fixture_support_is_exact_in_each_plane(self):
        w, h = 320, 180
        self.scene(64, w, h)
        self.row["fixture"] = True
        y, x = np.indices((h, w), dtype=float)
        for i in range(64):
            cx, cy = 100 * (i % 16) - 750, 100 * (i // 16) - 350
            self.row["lights"][i] = [i + 1, cx, cy, 20, 42]
            footprint = ((x + .5) * 5 - 800 - cx) ** 2 + (450 - (y + .5) * 5 - cy) ** 2 < 42**2 - 20**2
            self.images[i // 24 * 24][footprint, (i // 8) % 3] |= 1 << (i % 8)
        row = self.measure()
        self.assertEqual((row["shaded"], row["maxAtPixel"]), (64, 1))
        self.images[48] = self.images[48][::-1]
        with self.assertRaisesRegex(ValueError, "fixture footprint"):
            self.measure()

    def test_invalid_metadata_and_dimensions(self):
        self.scene(2)
        self.row["lights"][1][0] = 2
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            self.measure()
        self.row["lights"][1][0] = 4
        self.row["width"] = 17
        with self.assertRaisesRegex(ValueError, "format/size"):
            self.measure()
        self.row["frame"] = 8
        with self.assertRaisesRegex(ValueError, "Frame number"):
            self.measure()


if __name__ == "__main__":
    unittest.main()
