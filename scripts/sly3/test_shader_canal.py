#!/usr/bin/env python3
"""Numerical reference for the canal probe. No game, assets or GPU required."""

import math
from pathlib import Path
import re
import struct
import unittest


SRC = Path(__file__).resolve().parents[2] / "Sly3-Release"
SAMPLES = {
    1: [(0., 0.)],
    2: [(.25, .25), (-.25, -.25)],
    4: [(-.125, -.375), (.375, -.125), (-.375, .125), (.125, .375)],
}


def smoothstep(a, b, x):
    t = min(1., max(0., (x - a) / (b - a)))
    return t * t * (3. - 2. * t)


def mask(error, distance, up, half_pixel=0., slope_error=0.):
    tolerance = min(.8, max(.2, distance * .00008))
    dz = max(0., abs(error) - min(3., half_pixel), slope_error - .5)
    return smoothstep(.992, .9999, up) * (1. - smoothstep(.45 * tolerance, tolerance, dz))


def project(size, roll, offset, u, v, elevation):
    # Reversed-Z perspective as in CAMERA::MatWorldToClip. Intersect the actual
    # subpixel ray with a horizontal plane, then unproject its D32F at centre.
    width, height = size
    pitch, roll = math.radians(-5.), math.radians(roll)
    eye, near = 163., 10.
    sy = math.tan(math.radians(25.))
    sx = sy * width / height
    x, y = 2. * u - 1., 2. * v - 1.
    right = sx * math.cos(pitch) * math.sin(roll)
    up = sy * math.cos(pitch) * math.cos(roll)
    ray_z = math.sin(pitch) + x * right + y * up
    sample_z = ray_z + 2. * (offset[0] * right / width + offset[1] * up / height)
    def d32(z):
        return struct.unpack("f", struct.pack("f", near * z / (elevation - eye)))[0]

    depth = d32(sample_z)
    assert 0. < depth <= 1.
    w = depth / near
    reconstructed = eye + ray_z / w
    distance = math.sqrt(1. + (x * sx) ** 2 + (y * sy) ** 2) / w
    half_pixel = (abs(right) / width + abs(up) / height) / w
    rise = 2. * max(right / width, up / height, key=abs)
    dd = (d32(sample_z + rise) - depth, depth - d32(sample_z - rise))
    err = min(abs(d * eye / near + rise) for d in dd)
    slope_error = max(0., err - 5e-7 * abs(depth * eye / near)) * eye / max(abs(rise), 1e-8)
    return reconstructed, distance, half_pixel, slope_error


class CanalTests(unittest.TestCase):
    def test_disc_ids(self):
        source = (SRC / "shader_canal.h").read_text(encoding="utf-8")
        table = (SRC / "regionids.cpp").read_text(encoding="utf-8")
        body = table.split("s_aoidEurope[]", 1)[1].split("};", 1)[0]
        ranges = [(int(k), int(v)) for k, v in re.findall(r"\{(\d+),\s*(-?\d+)\}", body)]
        for field, usa, pal in (("channelTex", 150971, 150979), ("channelBmp", 150972, 150980)):
            self.assertIn(f"{field} = sly3::OidFromUsa({usa})", source)
            self.assertEqual(usa + next(v for k, v in reversed(ranges) if k <= usa), pal)

    def test_resolved_sample(self):
        old_misses = {1: 0, 2: 0, 4: 0}
        for size in [(753, 424), (985, 554), (1280, 720), (1920, 1080), (3840, 2160)]:
            for roll in (-25, 0, 25):
                for count, offsets in SAMPLES.items():
                    for offset in offsets:
                        for u, v in ((.3, .15), (.5, .45), (.7, .2)):
                            args = size, roll, offset, u, v
                            dz, distance, *msaa = project(*args, 0.)
                            allowance = msaa if count > 1 else ()
                            old_misses[count] += mask(dz, distance, 1.) == 0.
                            self.assertEqual(mask(dz, distance, 1., *allowance), 1., args)
                            self.assertEqual(mask(dz, distance, .99, *allowance), 0., args)
                            for dry in (-8., 8.):
                                dz, distance, *msaa = project(*args, dry)
                                allowance = msaa if count > 1 else ()
                                self.assertEqual(mask(dz, distance, 1., *allowance), 0., args)
        self.assertEqual(old_misses[1], 0)
        for count in (2, 4):
            self.assertGreater(old_misses[count], 0)

    def test_horizon_and_non_msaa(self):
        self.assertEqual(mask(4., 1e5, 1., 100.), 0.)
        self.assertEqual(mask(.21, 1000., 1.), 0.)
        self.assertAlmostEqual(mask(.145, 1000., 1.), .5)

    def test_false_crossing(self):
        # A horizontal ledge 8 cm above water at the row where reprojecting
        # the 2x sample at pixel centre puts it exactly on the channel plane.
        pitch = math.tan(math.radians(-5.)) / math.tan(math.radians(25.))
        v = .5 * (1. - pitch - 163. * .5 / (720. * 8.))
        dz, distance, bound, error = project((1280, 720), 0, (.25, .25), .85, v, 8.)
        self.assertEqual(mask(dz, distance, 1., bound), 1.)
        self.assertEqual(mask(dz, distance, 1., bound, error), 0.)


if __name__ == "__main__":
    unittest.main()
