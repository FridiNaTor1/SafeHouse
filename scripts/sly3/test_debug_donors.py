"""Check the debug roster against a local extraction. No disc data is copied."""
import json
import os
import re
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[2] / "Sly3-Release"
WORLDS = {3: "v_ext", 8: "o_ext", 9: "o_quarry", 15: "h_ext", 16: "h_hotel",
          23: "c_ext", 25: "c_intro", 29: "c_hall_b", 31: "p_ext", 33: "p_dive", 34: "p_island_map", 36: "m_underwater", 37: "m_vault"}


class Roster(unittest.TestCase):
    def setUp(self):
        self.patrols = re.findall(r'\{"FK\$X(\w+)", "[^"]+", (\d+)(?:, 0x([A-F0-9]+))?\}',
                                  (SRC / "debug_encounters.cpp").read_text(encoding="utf-8"))
        self.roles = re.findall(r',\s*(\d+),\s*"[^"]+",\s*"FK\$X(\w+)"',
                                (SRC / "debug_cast.h").read_text(encoding="utf-8"))

    def test_roster(self):
        self.assertEqual(len(self.roles), 8)
        self.assertEqual(len({n for n, _, _ in self.patrols}), len(self.patrols))
        self.assertGreaterEqual(len(self.patrols), 27)
        self.assertEqual({int(c,16) for _,_,c in self.patrols if c and int(c,16)>=62},
                         set(range(62,68)))

    def check_disc(self, region):
        if not os.getenv("SLY3_INSTALLATIONS"):
            self.skipTest("Set SLY3_INSTALLATIONS to the local installations directory")
        base = Path(os.environ["SLY3_INSTALLATIONS"]) / ("sly3-" + region) / "Worlds"
        def header(world, name):
            level = WORLDS[world]
            folder = base / level
            groups = json.loads((folder / (level + ".world.json")).read_bytes())["groups"]
            match, = [g for g in groups if g["name"] == "FK$X" + name]
            with (folder / match["folder"] / "Objects.bin").open("rb") as stream:
                raw = stream.read(8)
            self.assertEqual(len(raw), 8, name)
            return raw[3], int.from_bytes(raw[5:8],"little")
        for group, number, cid in self.patrols:
            with self.subTest(group=group):
                self.assertEqual(header(int(number),group)[0], int(cid or "3a",16))
        for oid, group in self.roles:
            with self.subTest(group=group):
                main = 36 if group == "dmitri_swimmer" else 23
                alternate = 33 if main == 36 else (29 if group == "carmelita" else 25)
                primary = header(main, group)
                self.assertEqual(primary[1], int(oid))
                self.assertEqual(header(alternate, group), primary)
        for world,name,oid in [(15,"h_bullet_enemy",37428),(23,"c_rccar_bullet",38587),
                               (23,"panda_king_ammo_strong",35210),(15,"rock_throw_ammo",25099)]:
            with self.subTest(group=name):
                cid, actual = header(world,name)
                self.assertIn(cid, range(0x59,0x5e))
                self.assertEqual(actual,oid)

    def test_pal(self):
        self.check_disc("pal")

    def test_usa(self):
        self.check_disc("usa")


if __name__ == "__main__":
    unittest.main()
