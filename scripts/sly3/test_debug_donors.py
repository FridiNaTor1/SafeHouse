"""Check the debug roster against a local extraction. No disc data is copied."""
import json
import os
import re
import struct
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[2] / "Sly3-Release"

# Independent group names catch an otherwise valid object ID paired with the wrong label.
PROP_GROUPS = {
    "Wooden crate": "crate_small", "Tool chest": "h_tool_chest", "Mug": "h_mug",
    "Street lamp": "h_lamp_post", "Rock": "throw_rock", "Vase": "c_fb_vase",
    "Lantern": "c_lamp_post", "Banner pole": "c_climb_banner_pole",
    "Cart": "c_powder_keg_cart", "Fishing boat": "c_boat",
    "Barrel": "barrel", "Bench": "h_bench", "Cafe table": "table_cafe", "Chair": "chair",
    "Potted plant": "h_potted_plant", "Firewood": "h_wood_bundle", "Sofa": "h_couch",
    "Scarecrow": "h_scarecrow", "Headstone": "c_grave_headstone", "Wooden fence": "c_fence_wood",
    "Dragon statue": "c_statue_dragon", "Sandwich board": "v_sign_sandwichboard",
    "Market cart": "v_cart_vending", "Chimney pipe": "v_chimney_pipe", "Planter": "v_potted_plant",
    "Antenna": "antenna", "Bottle": "o_bottle", "Metal fence": "o_fence_metal",
    "Fence post": "m_fence_post", "Pot": "p_pot", "Stool": "p_stool", "Tent": "p_pup_tent",
    "Warning sign": "p_sign_danger", "Keg rack": "p_keg_rack",
}


class Roster(unittest.TestCase):
    def setUp(self):
        self.cast = (SRC / "debug_cast.inc").read_text(encoding="utf-8")
        self.ride = (SRC / "debug_ride.h").read_text(encoding="utf-8")
        self.encounters = (SRC / "debug_encounters.cpp").read_text(encoding="utf-8")
        self.patrols = re.findall(r'\{"FK\$X(\w+)", "[^"]+", (\d+)(?:, 0x([A-F0-9]+))?\}',
                                  self.encounters)
        self.roles = re.findall(r',\s*(\d+),\s*"[^"]+",\s*"FK\$X(\w+)"',
                                (SRC / "debug_cast.h").read_text(encoding="utf-8"))
        models = (SRC / "debug_props.h").read_text(encoding="utf-8").split("Model models[] = {", 1)[1]
        rows = re.findall(r'\{"([^"]+)",\s*([^}]+)\}', models.split("};", 1)[0])
        self.props = [(name, *[field.strip() for field in fields.split(",")])
                      for name, fields in rows[4:]]  # FirstProp follows the four vehicles.

    def test_props(self):
        self.assertCountEqual([row[0] for row in self.props], PROP_GROUPS.keys())
        self.assertEqual(len({(r[1], r[2]) for r in self.props}), len(self.props))
        for name, world, oid, cid, radius in self.props:
            with self.subTest(prop=name):
                self.assertIn(cid, ("CID_ALO", "0x6f"))
                self.assertGreater(float(radius), 0)

    def check_prop(self, data, cid, oid):
        count, mode, actual_cid, actual_oid, _, size = struct.unpack_from("<hBhihi", data)
        self.assertEqual((count, mode, actual_cid, actual_oid), (1, 0, cid, oid))
        self.assertLessEqual(15 + size, len(data))
        body = memoryview(data)[15:15 + size]
        # LoadAloXfsFromBrx. Only plain, local transforms with a 3x4 matrix and no jobs.
        n, = struct.unpack_from("<h", body)
        self.assertGreaterEqual(n, 3)
        xf = struct.Struct("<hhiB12f")
        for index in range(n):
            parent, kind, _, flags, *_ = xf.unpack_from(body, 2 + index * xf.size)
            self.assertIn(parent, range(-1, index))
            self.assertNotIn(kind, (8, 14))
            self.assertEqual(flags, 0)
        offset = 2 + n * xf.size
        # No pairs, links or chains. Position, rotation and object must all resolve locally.
        self.assertEqual(struct.unpack_from("<3B3h", body, offset), (0, 0, 0, 1, 2, 2))
        # Skip uMeta and check LoadGlobsetFromBrx for a directly drawable, unfiltered model.
        hidden, radius, anims, ids, globs, filters, conditions = struct.unpack_from(
            "<B12xfBBhBB", body, offset + 13)
        self.assertEqual((hidden, anims, ids, filters, conditions), (0, 0, 0, 0, 0))
        self.assertGreater(radius, 0)
        self.assertGreater(globs, 0)

    def test_roster(self):
        self.assertEqual(len(self.roles), 8)
        self.assertEqual(len({n for n, _, _ in self.patrols}), len(self.patrols))
        self.assertGreaterEqual(len(self.patrols), 27)
        self.assertEqual({int(c,16) for _,_,c in self.patrols if c and int(c,16)>=62},
                         set(range(62,68)))

    def test_temporary_rider(self):
        riding = self.cast.split("bool riding(", 1)[1].split("bool canSwitch(", 1)[0]
        self.assertIn("CID_GURU", riding)
        self.assertIn("PloLinkRider3(PloRideLink3(PguardFromLo(current))) == s.guest", riding)
        self.assertIn("return guru && guru->ploRide;", riding)
        step = self.cast.split("std::string step(", 1)[1]
        # A guard temporarily owning the pad is not a mission taking control.
        before_takeover = step.split("s.guest && s.guest != current", 1)[0]
        self.assertRegex(before_takeover, r"if \(riding\(s, current\)\)\s*\{\s*"
                         r"if \(!debugEnabled && canHandOff\(world, current\)\) "
                         r"sly3::GuruJumpOff3\(s.guest\);\s+return \{\};")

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

        def objects(world, name, prop=False):
            level = levels[world]
            folder = base / level
            groups = json.loads((folder / (level + ".world.json")).read_bytes())["groups"]
            match, = [g for g in groups if g["name"] == "FK$X" + name]
            if prop:
                self.assertFalse(match.get("level"))  # ReadWorldReduced excludes these groups.
            return folder / match["folder"] / "Objects.bin"

        ids = (SRC / "regionids.cpp").read_text(encoding="utf-8")
        table = ids.split("s_aoidEurope[] = {", 1)[1].split("};", 1)[0]
        ranges = [(int(first), int(delta)) for first, delta in re.findall(r"\{(\d+),\s*(-?\d+)\}", table)]
        for name, world, oid, cid, _ in self.props:
            with self.subTest(prop=name):
                data = objects(int(world), PROP_GROUPS[name], prop=True).read_bytes()
                oid = int(oid)
                if region == "pal":
                    oid += next((d for start, d in reversed(ranges) if start <= oid), 0)
                self.check_prop(data, 0x2f if cid == "CID_ALO" else int(cid, 16), oid)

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
