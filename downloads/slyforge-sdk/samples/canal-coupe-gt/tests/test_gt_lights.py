"""Check the GT against its real exported lamps, even when both sets of anchors match."""
import json
from pathlib import Path
import unittest

from gt_fit import check_mounts, lens_clearances, points, read_glb


class LensAlignment(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        files = Path(__file__).resolve().parents[1] / 'files'
        path = files / 'assets/models/vehicles/body.glb'
        doc = read_glb(path)
        vehicle, = json.loads((files / 'vehicles.json').read_text(encoding='utf-8-sig'))['vehicles']
        cls.mounts = check_mounts(doc, vehicle['mounts'])
        cls.lamps = []
        for _ in points(doc, path.read_bytes(), lamps=cls.lamps):
            pass

    def test_four_projectors_attached(self):
        gaps = lens_clearances(self.lamps, self.mounts)
        self.assertEqual(len(gaps), 4)
        for suffix in ('', '_aux'):
            self.assertAlmostEqual(gaps['headlight_left' + suffix], gaps['headlight_right' + suffix], places=5)

    def test_reject_detached_sources(self):
        for name, pos in self.mounts.items():
            if not name.startswith('headlight_'):
                continue
            x, y, z = pos
            for error, coords in [('ground', (x, 0, z)), ('buried', (x, y, z-.03)),
                                  ('floating', (x, y, z+.03)), ('mirrored', (-x, y, z))]:
                with self.subTest(lamp=name, error=error), self.assertRaises(ValueError):
                    lens_clearances(self.lamps, {**self.mounts, name: coords})


if __name__ == '__main__':
    unittest.main()
