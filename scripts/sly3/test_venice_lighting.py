"""Offline checks. SLY3_INSTALLATIONS optionally points to extracted PAL/USA folders."""
import os
from pathlib import Path
import re
import struct
import unittest

SOURCE = Path(__file__).resolve().parents[2] / "Sly3-Release"
DATA = os.getenv("SLY3_INSTALLATIONS")


class RenderChecks(unittest.TestCase):
    def test_particle_discard_bound(self):
        # Exhaust the modulation inputs for every skipped vertex alpha.
        cpp = (SOURCE / "emitter.cpp").read_text(encoding="utf-8")
        limit = int(re.search(r"return v\.rgba\.a > (\d+)\.0f;", cpp)[1])
        self.assertIn("c.a >= 128.0", (SOURCE / "particle.frag").read_text(encoding="utf-8"))
        self.assertTrue(all(texel * alpha // 128 < 128
                            for alpha in range(limit + 1) for texel in range(256)))
        self.assertGreaterEqual(255 * (limit + 1) // 128, 128)
        self.assertEqual(cpp.count("if (canWriteZ)"), 2)
        self.assertIn("rgba.a == 0.0f && !pp->fPeDepthPrepass", cpp)

    def test_first_bake_independent_of_debug(self):
        cpp = (SOURCE / "game.cpp").read_text(encoding="utf-8")
        self.assertRegex(cpp, r"if \(UpdateWorldLightsFromSw\(psw.get\(\)\) > 0\)"
                              r" ApplyLighting\(scene, WorldLights\(\)\);\s+else ApproximateBakeLighting\(scene\);")
        lights = (SOURCE / "lightsw.cpp").read_text(encoding="utf-8")
        self.assertIn("serial != s_serial", lights)
        self.assertIn("SetWorldLight(&s_lightDefault, LIGHTREC{}, LIGHTSEL{}, false, false)", lights)

    def test_coin_ambient_both_paths(self):
        cpp = (SOURCE / "light.cpp").read_text(encoding="utf-8")
        self.assertIn("(fCoin || singleAmbient) ? 1.0f : 2.0f", cpp)
        self.assertEqual(cpp.count("(shadow1212 + lights.worldShader.w) * gWScale"), 2)
        scene = (SOURCE / "scene.cpp").read_text(encoding="utf-8")
        self.assertEqual(len(re.findall(r"ForwardGlobLighting\(.*sgs\.fCoin\);", scene)), 2)

    @unittest.skipUnless(DATA, "set SLY3_INSTALLATIONS for original PE records")
    def test_venice_curves(self):
        for edition in ("pal", "usa"):
            world = Path(DATA) / ("sly3-" + edition) / "Worlds/v_canal/World"

            def objects(name):
                return (next(world.glob("* " + name)) / "Objects.bin").read_bytes()

            # Blue guard burst. PE 580 = quadratic opacity. PE 587 = RGBA.
            guard = objects("ecto_swarmer")
            blue = struct.pack("<HHIHIHIHI", 587, 5, 50, 5, 100, 5, 200, 5, 255)
            colour = guard.index(blue)
            curve = guard.rindex(struct.pack("<H", 580), colour - 64, colour)
            a, b, c = struct.unpack_from("<fff", guard, curve + 2)
            self.assertEqual((a, b, c), (0, 1, -1))
            self.assertEqual(max(int(255 * (a + t/100 * (b + t/100 * c))) for t in range(101)), 63)

            # Each velocity-facing splash starts positive. Only the player
            # and side wakes have shrinking tails. Enemy spray keeps growing.
            for name, count in (("pe_v_boat_wake", 2), ("psys_v_wake_side", 2), ("pe_v_boat_wake_enemy", 0)):
                data = objects(name)
                crossings = 0
                for m in re.finditer(re.escape(struct.pack("<Hi", 594, 2)), data):
                    scale = data.index(struct.pack("<H", 581), m.end())
                    start = data.index(struct.pack("<H", 598), scale)
                    _, b, c = struct.unpack_from("<fff", data, scale + 2)
                    lo, hi = struct.unpack_from("<ff", data, start + 2)
                    self.assertTrue(0 < lo <= hi)
                    crossings += lo + b + c < 0
                self.assertEqual(crossings, count, (edition, name))


if __name__ == "__main__":
    unittest.main()
