#!/usr/bin/env python3
"""Synthetic, asset-free atlas checks and a reproducible single-layer fixture."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import numpy as np
from PIL import Image

from studio_material_atlas import compose, load


def fixture(size=128):
    """Original staggered ceramic tiles, grouted grooves and a glazed stripe."""
    y, x = np.mgrid[:size, :size]
    u, v = (x + .5) / size, (y + .5) / size
    j = np.floor(v * 6)
    s = np.mod(u * 3 + .5 * j, 1)
    t = np.mod(v * 6, 1)
    distance = np.minimum(np.minimum(s, 1 - s), .5 * np.minimum(t, 1 - t))
    level = np.clip((distance - .028) / .04, 0, 1)
    height = level * level * (3 - 2 * level)
    glaze = (s > .16) & (s < .58) & (t > .14) & (t < .88)
    stripe = ((s - .72) ** 2 + (t - .5) ** 2 < .028) * height
    grain = np.sin((u + v) * 112) * np.sin(v * 151)
    dy, dx = np.gradient(height)
    nm = np.stack((-dx, -dy, np.full_like(dx, .86)), axis=-1)
    nm /= np.linalg.norm(nm, axis=2, keepdims=True)

    def image(a):
        return Image.fromarray(np.clip(np.rint(a), 0, 255).astype("uint8"))

    return compose(
        image(np.stack((57 + height * (117 + grain * 15), 54 + height * (68 + grain * 11),
                        57 + height * (37 + grain * 8)), axis=-1)),
        normal=image(nm * 127 + 128),
        detail=image(np.stack((128 + 9 * grain, 128 - 8 * grain, 255 + 0 * grain), axis=-1)),
        height=image(height * 255),
        ao=image(152 + 103 * height),
        roughness=image(np.where(glaze, 110, 231)),
        metallic=image(255 * stripe),
        specular=image(np.where(glaze, 255, 28)),
        emissive=image(np.stack((72 * stripe, 29 * stripe, 9 * stripe), axis=-1)))


class MaterialTests(unittest.TestCase):
    def setUp(self):
        self.base = Image.new("RGB", (4, 3), (77, 51, 35))
        self.normal = Image.new("RGB", self.base.size, (157, 93, 220))
        self.flat = Image.new("RGB", self.base.size, (128, 128, 255))

    def test_quadrants_and_factors(self):
        values = {k: Image.new("L", self.base.size, v) for k, v in
                  zip(("height", "ao", "roughness", "metallic", "specular"), (6, 11, 42, 93, 191))}
        atlas = compose(self.base, normal=self.normal, detail=self.flat, emissive=self.flat, **values)
        self.assertEqual(atlas.size, (8, 6))
        self.assertEqual(atlas.getpixel((3, 2)), (77, 51, 35, 255))
        self.assertEqual(atlas.getpixel((4, 2)), (157, 93, 220, 6))
        self.assertEqual(atlas.getpixel((3, 3)), (11, 42, 93, 191))
        self.assertEqual(atlas.getpixel((4, 3)), (128, 128, 255, 255))

    def test_partial_maps(self):
        atlas = compose(self.base, specular=Image.new("L", self.base.size, 44))
        self.assertEqual(atlas.getpixel((4, 0)), (128, 128, 255, 255))
        self.assertEqual(atlas.getpixel((0, 3)), (255, 255, 255, 44))
        self.assertEqual(atlas.getpixel((7, 5)), (0, 0, 0, 255))
        bump = compose(self.base, normal=self.normal, detail=self.normal)
        self.assertNotEqual(bump.getpixel((4, 0))[:3], self.normal.getpixel((0, 0)))

    def test_reject_invalid_or_missing_data(self):
        for invalid in ({}, {"unregistered": self.base}, {"ao": self.base},
                        {"normal": Image.new("RGB", (1, 1))}, {"detail": Image.new("RGB", self.base.size)}):
            with self.assertRaises(ValueError):
                compose(self.base, **invalid)
        with self.assertRaises(ValueError):
            compose(self.base.convert("RGBA").point(lambda x: x // 2), normal=self.normal)

    def test_fixture(self):
        image = np.asarray(fixture())
        self.assertEqual(image.shape, (256, 256, 4))
        self.assertEqual(np.unique(image[:128, :128, 3]).tolist(), [255])
        self.assertGreater(len(np.unique(image[:128, 128:, 3])), 3)
        self.assertEqual(np.unique(image[128:, :128, 3]).tolist(), [28, 255])

    def test_file_roundtrip(self):
        executable = Path(__file__).with_name("studio_material_atlas.py")
        with tempfile.TemporaryDirectory() as work:
            base, normal, out = (Path(work) / name for name in ("clay.png", "normal.png", "tile.png"))
            self.base.save(base)
            self.normal.save(normal)
            command = [sys.executable, "-B", executable, base, out, "--normal", normal]
            subprocess.run(command, capture_output=True, check=True)
            original = out.read_bytes()
            self.assertEqual(load(out).tobytes(), compose(self.base, normal=self.normal).tobytes())
            self.flat.save(normal)
            attempted = subprocess.run(command, capture_output=True)
            self.assertNotEqual(attempted.returncode, 0)
            self.assertEqual(out.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
