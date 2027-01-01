"""Check the debug roster against a local extraction. No disc data is copied."""
import json
import os
import re
import struct
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[2] / "Sly3-Release"


class Roster(unittest.TestCase):
    def setUp(self):
        self.cast = (SRC / "debug_cast.inc").read_text(encoding="utf-8")
        self.ride = (SRC / "debug_ride.h").read_text(encoding="utf-8")
        self.encounters = (SRC / "debug_encounters.cpp").read_text(encoding="utf-8")
        self.patrols = re.findall(r'\{"FK\$X(\w+)", "[^"]+", (\d+)(?:, 0x([A-F0-9]+))?\}',
                                  self.encounters)
        self.roles = re.findall(r',\s*(\d+),\s*"[^"]+",\s*"FK\$X(\w+)"',
                                (SRC / "debug_cast.h").read_text(encoding="utf-8"))

    def test_roster(self):
        self.assertEqual(len(self.roles), 8)
        self.assertEqual(len({n for n, _, _ in self.patrols}), len(self.patrols))
        self.assertGreaterEqual(len(self.patrols), 27)
        self.assertEqual({int(c,16) for _,_,c in self.patrols if c and int(c,16)>=62},
                         set(range(62,68)))

    def test_temporary_rider(self):
        step = self.cast.split("std::string step(", 1)[1]
        takeover = step.split("s.guest && s.guest != current", 1)[1].split("RemoveLo(", 1)[0]
        self.assertIn("CID_GURU", takeover)
        self.assertIn("PloLinkRider3(PloRideLink3(PguardFromLo(current))) == s.guest", takeover)
        self.assertRegex(takeover, r"if \(!debugEnabled\) sly3::GuruJumpOff3\(s.guest\);\s+return \{\};")

    def test_firework_path(self):
        self.assertIn("CID_PANDA_KING && !sly3::debugprops::pandaRocket(record)", self.cast)
        self.assertIn("world == landWorld || world == alternateLand", self.ride)
        self.assertIn('group.starts_with("FK$Xpanda_king_ammo_")', self.ride)
        self.assertIn("OidFromUsa(35210), S3CID(0x52)", self.ride)
        launch = self.encounters.split("static void launch(", 1)[1].split("const char* step(", 1)[0]
        for source in ("landWorld", "alternateLand"):
            self.assertIn("pandaRocket(sly3::debugprops::" + source + ")", launch)
        self.assertIn("PfnVt<AimMissile>(tmpl, 78)", launch)
        # Reused missiles must also get a new destination after initial velocity.
        self.assertLess(launch.index("SetAloVelocityTo("), launch.index("aim(shot, nullptr, point)"))
        self.assertLess(launch.index("aim(shot, nullptr, point)"), launch.index("CheckLoRootNow("))

    def check_disc(self, region):
        if not os.getenv("SLY3_INSTALLATIONS"):
            self.skipTest("Set SLY3_INSTALLATIONS to the local installations directory")
        base = Path(os.environ["SLY3_INSTALLATIONS"]) / ("sly3-" + region) / "Worlds"
        manifest = json.loads((base.parent / "extraction_manifest.json").read_bytes())
        levels = {x["record"]: x["code"] for x in manifest["worlds"]}
        fallback = re.search(r'diver \? (\d+) : \(r.cid == sly3::CID_CARMELITA \? (\d+) : sly3::debugprops::alternateLand\)', self.cast)
        self.assertIsNotNone(fallback)
        swim, fox = map(int, fallback.groups())
        primary_world = int(re.search(r'landWorld = (\d+)', self.ride)[1])
        land = int(re.search(r'alternateLand = (\d+)', self.ride)[1])
        self.assertEqual((levels[primary_world], levels[land]), ("c_ext", "c_intro"))

        def objects(world, name):
            level = levels[world]
            folder = base / level
            groups = json.loads((folder / (level + ".world.json")).read_bytes())["groups"]
            match, = [g for g in groups if g["name"] == "FK$X" + name]
            return folder / match["folder"] / "Objects.bin"

        def header(world, name):
            with objects(world, name).open("rb") as stream:
                count, mode, cid, oid = struct.unpack("<hBhi", stream.read(9))
            self.assertGreater(count, 0, name)
            self.assertEqual(mode, 0, name)
            return cid, oid

        def clip(data, cid, oid):
            # Unfiltered nested LO header, followed by its bounded body.
            i = data.index(struct.pack("<Bhi", 0, cid, oid))
            size = struct.unpack_from("<i", data, i + 9)[0]
            self.assertGreater(size, 0)
            self.assertLessEqual(i + 13 + size, len(data))
            return data[i + 13:i + 13 + size]
        for group, number, cid in self.patrols:
            with self.subTest(group=group):
                self.assertEqual(header(int(number),group)[0], int(cid or "3a",16))
        for oid, group in self.roles:
            with self.subTest(group=group):
                main = 36 if group == "dmitri_swimmer" else primary_world
                alternate = swim if main == 36 else (fox if group == "carmelita" else land)
                primary = header(main, group)
                self.assertEqual(primary[1], int(oid))
                self.assertEqual(header(alternate, group), primary)
        for world in (primary_world, land):
            with self.subTest(world=world):
                guru = objects(world, "shaman").read_bytes()
                clip(guru, 0x82, 768)  # leap
                clip(guru, 0x84, 767)  # ride
                panda = objects(world, "panda_king").read_bytes()
                for oid in (1792, 1793, 1791, 1794):
                    animation = clip(panda, 0x82, oid)
                    if oid == 1792:
                        for tick in (30, 65):
                            self.assertIn(struct.pack("<Bhi", 11, tick, 0x704), animation)
                self.assertEqual(header(world, "panda_king_ammo_strong"), (0x5C, 35210))
        for world,name,oid in [(15,"h_bullet_enemy",37428),(23,"c_rccar_bullet",38587),
                               (15,"rock_throw_ammo",25099)]:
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
