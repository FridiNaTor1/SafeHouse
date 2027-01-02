"""Check the debug roster against a local extraction. No disc data is copied."""
import json
import os
import re
import struct
import unittest
from functools import lru_cache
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
    "Apartment door": "v_door_apt", "Divan": "v_divan", "Police boat": "v_canal_boat_police_art",
    "Police helicopter": "v_chopper_carmelita", "Valve": "v_tar_valve", "Keypad": "keypad",
    "Ornate door": "v_door_apt_fancy", "Double apartment door": "v_door_apt_double",
    "Coffee roaster": "v_coffee_roaster", "Venetian tree": "v_tree",
    "Round chimney": "v_chimney_round", "Opera doors": "v_door_opera", "Covered table": "v_hide_table",
    "Steering wheel": "v_steering_wheel", "Skylight": "v_skylight_murray",
    "Cellar doors": "v_door_cellar", "Tall chimney": "v_chimney_long",
    "Coffee display": "v_coffee_display", "Coffee station": "v_coffee_station",
    "Tablecloth": "table_tablecloth", "Blueprint": "v_blueprint", "Tar pipe": "v_tar_pipe",
    "Cupid fountain": "v_fountain_cupid", "Iron gate": "v_door_iron_bar", "Office desk": "v_cop_desk",
    "Glass bottle": "o_fragile_bottle", "Wind pump": "o_windmill", "Drill cart": "o_drill_cart",
    "Climbing tree": "climb_tree", "Mine cart": "o_minecart_hide", "Bar doors": "o_door_bar",
    "Oil drum": "o_oil_drum", "Cave door": "o_door_cave", "Brick chimney": "o_chimney",
    "Log bench": "o_log_bench", "Wrecked truck": "o_truck_broken",
    "Factory chimney": "o_chimeny_factory", "Hangar doors": "h_hangar_doors",
    "Room door": "h_door_room_int", "Hotel entrance": "h_door_hotel",
    "Airship terminal": "h_blimp_terminal", "Manhole cover": "h_manhole_cover", "Dutch tree": "h_tree",
    "Haystack": "h_crawl_heystack", "Stack of cans": "h_can_column", "Bar stool": "h_bar_stool",
    "Lobby table": "h_table_lobby", "Hotel chair": "h_chair_hotel", "Luggage cart": "h_luggage_cart",
    "House of cards": "h_house_of_cards", "Dresser": "h_dresser", "Television": "h_tv",
    "Mountain door": "c_door_mountain", "Hollow tree": "c_crawl_tree", "Double doors": "c_door_double",
    "Palace doors": "c_door_double_palace", "Crypt": "c_grave_crypt",
    "Firework bundle": "c_fireworks_bundle", "Van": "c_van_suv", "Bamboo": "c_bamboo_tree_high_res",
    "Rickshaw": "c_rickshaw_hide", "Temple bell": "c_bell", "Powder keg": "c_powder_keg",
    "Speed bump": "c_rccar_bump", "Chest freezer": "c_chest_freezer", "Hatch": "c_door_hatch",
    "Tall headstone": "c_grave_headstone_tall", "Square door": "c_door_square",
    "Wooden post": "c_fence_post", "Gateway arch": "c_rail_arch", "Square table": "c_table_square",
    "Square chair": "c_chair_square", "Pinwheel": "c_pinwheel", "Palace window": "c_window_hall",
    "Weapon rack": "c_weaponsrack", "Pig statue": "c_pig_statue_medium", "Hall door": "c_door_hall",
    "Candle": "c_candle", "Room divider": "c_partition", "Paper door": "c_door_paper",
    "Banquet table": "c_table_fancy", "Baboon statue": "c_baboon_statue",
    "Dragon head": "c_dragon_head", "Palace fence": "c_fence_hall_b", "Incense bowl": "c_incense_bowl",
    "Tall vase": "c_security_vase", "Plank table": "p_table_planks",
    "Palm tree": "p_palm_tree_climbable", "Small cannon": "p_dive_collectible_cannon",
    "Boiler chimney": "p_chimney_boiler", "Tavern table": "p_hide_table", "Fort stone": "p_stone_fort",
    "Ship cannon": "p_boat_cannon", "Stone spike": "p_stone_tooth",
    "Boiler controls": "p_boiler_control", "Skull door": "p_door_skull_back",
    "Strongbox": "p_strong_box", "Eye patch": "p_eye_patch", "Pirate hat": "p_pirate_hat",
    "Treasure chest": "p_treasure_chest", "Tiki torch": "p_torch_tiki",
    "Track switch": "m_track_switch", "Pump": "m_pump_big", "Pebble": "m_rock_bit",
    "Bush": "m_bush_whack", "Sea mushroom": "m_sea_mushroom", "Starfish": "m_sea_star",
    "Money bag": "m_money_bag",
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
        self.assertEqual(len({r[2] for r in self.props}), len(self.props))
        groups = (SRC / "debug_prop_groups.h").read_text(encoding="utf-8")
        allowed = [(world, group) for world, checks in re.findall(r"case (\d+):\s*return ([^;]+);", groups)
                   for group in re.findall(r'group == "FK\$X(\w+)"', checks)]
        self.assertCountEqual(allowed, [(row[1], PROP_GROUPS[row[0]]) for row in self.props])
        for name, world, oid, cid, radius, kind in self.props:
            with self.subTest(prop=name):
                self.assertIn(cid, ("CID_ALO", "0x6f"))
                self.assertGreater(float(radius), 0)
                self.assertRegex(kind, r"^Kind::[A-Za-z]+$")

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
        # The first unfiltered draw record has no hidden bit (LoadGlobsetFromBrx).
        self.assertEqual(body[offset + 50] & 1, 0)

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

    def test_direct_guard_control(self):
        guard = (SRC / "debug_guardplay.inc").read_text(encoding="utf-8")
        # A patrol must be playable even if the Guru's donor is unavailable.
        self.assertNotIn("CID_GURU", guard)
        self.assertNotIn("ArriveRideLink3", guard)
        self.assertNotIn("debugcast::select(", guard)
        self.assertIn("FDebugHandoff3(world,body)", guard)
        self.assertIn("FDebugHandoff3(world,r.previous)", guard)
        self.assertIn("FGuardFloor(guard)", guard)
        self.assertIn("ParkDebugGuardPad3(r.body)", guard)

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

        @lru_cache(maxsize=None)
        def world_groups(world):
            level = levels[world]
            folder = base / level
            groups = json.loads((folder / (level + ".world.json")).read_bytes())["groups"]
            return folder, groups

        def objects(world, name, prop=False):
            folder, groups = world_groups(world)
            match, = [g for g in groups if g["name"] == "FK$X" + name]
            if prop:
                self.assertFalse(match.get("level"))  # ReadWorldReduced excludes these groups.
            return folder / match["folder"] / "Objects.bin"

        ids = (SRC / "regionids.cpp").read_text(encoding="utf-8")
        table = ids.split("s_aoidEurope[] = {", 1)[1].split("};", 1)[0]
        ranges = [(int(first), int(delta)) for first, delta in re.findall(r"\{(\d+),\s*(-?\d+)\}", table)]
        for name, world, oid, cid, _, _kind in self.props:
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
        # Appearance borrows only animation tracks. Both donor worlds must
        # supply a local strike, even when the host never uses that weapon.
        for world in (primary_world, land):
            for name, definition, animation in (("panda_king", 35173, 35368),
                                                 ("penelope", 35019, 35132),
                                                 ("shaman", 34973, 34995)):
                with self.subTest(appearance=name, world=world):
                    data = objects(world, name).read_bytes()
                    action = clip(data, 0x94, definition)
                    self.assertIn(struct.pack("<hi", 1673, animation), action)
                    self.assertTrue(clip(data, 0x82, animation))
                    # Parse the actor's transform table, not a byte search
                    # that might pick up a child skeleton or an animation.
                    offset = 17
                    rotations = {}
                    for index in range(struct.unpack_from("<h", data, 15)[0]):
                        parent, kind, tag, flags = struct.unpack_from("<hhiB", data, offset)
                        self.assertIn(parent, range(-1, index))
                        if kind == 6:
                            rotations[tag] = index
                        offset += 9 + (2 if kind in (8, 14) else 48)
                        offset += sum(size for bit, size in enumerate((4, 8, 1, 51, 9, 12))
                                      if flags & (1 << bit))
                    wrists = (37, 36) if name == "penelope" else (6962, 6961)
                    for tag in (52, 53, 54, 55, *wrists):
                        self.assertIn(tag, rotations)
        # 7913 normally uses a bound script to hide its three particle streams.
        # Debug copies discard scripts but need the native show/hide events.
        self.assertEqual(header(primary_world, "pe_npc_whack_trail"), (0x2d, 7913))
        for world, name in [(primary_world, "carmelita"), (fox, "carmelita"),
                            (23, "npc_prince"), (3, "ecto_swarmer")]:
            with self.subTest(daze=name, world=world):
                data = objects(world, name).read_bytes()
                for oid, size, binds, show, hide in [(7913, 78, 1, 10, 50),
                                                    (8777, 80, 1, 20, 95),
                                                    (8792, 66, 0, 20, 95)]:
                    proxy = struct.pack("<hihiib", 8, oid, -1, size, oid, -1)
                    offset = data.index(proxy)
                    self.assertEqual(data[offset + len(proxy) + 2 + 48 + 4], binds)
                    if name == "npc_prince":
                        self.assertIn(struct.pack("<Bhi", 7, show, oid), data)
                        self.assertIn(struct.pack("<Bhi", 8, hide, oid), data)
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
