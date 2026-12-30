"""Check both Kaine RC recordings without running the game or loading disc data."""

import hashlib
from pathlib import Path
import runpy
import unittest
from unittest.mock import Mock, patch


HERE = Path(__file__).resolve().parent
REPLAY = runpy.run_path(str(HERE.parent / "sly3-pal" / "replay.py"))
JUMP = runpy.run_path(str(HERE / "verify-bump-jump.py"))
NAME = "bump-charge-jump"


class BumpRoutes(unittest.TestCase):
    def test_controller_recordings(self):
        # Pin the tested inputs, independent of the platform's line endings.
        for usa, digest in (
            (False, "11337bd5f4efff0a537b47342232b0c3b7183b34a1d50159eecba09e8773fd27"),
            (True, "2f28304fea4012cc21ed34d39905e7a2ae61dce450f9a850815a164cc349b937"),
        ):
            with self.subTest(usa=usa):
                route = JUMP["controller_route"](usa=usa)
                self.assertEqual(hashlib.sha256(route.encode("ascii")).hexdigest(), digest)
                REPLAY["check_inputs"](route, rc_controls=True)
                with self.assertRaises(ValueError):
                    REPLAY["check_inputs"](route)
                with self.assertRaises(ValueError):
                    REPLAY["check_inputs"](route + "taskforce 4434 2\n", rc_controls=True)

    def test_region_selection(self):
        def inspect(root, scenarios, verify, description, **options):
            self.assertEqual(set(scenarios), {NAME})
            self.assertEqual(scenarios[NAME][:2], ("35:1844", 23500))
            for key in ("usa_routes", "usa_scenarios", "rc_scenarios"):
                self.assertEqual(set(options[key]), {NAME})
            for suffix in ("", "-usa"):
                tape = (root / f"{NAME}{suffix}.route").read_text(encoding="ascii")
                self.assertEqual(tape, JUMP["controller_route"](usa=bool(suffix)))

        runner = Mock(side_effect=inspect)
        with patch("runpy.run_path", return_value={"run": runner}):
            JUMP["main"]()
        runner.assert_called_once()


if __name__ == "__main__":
    unittest.main()
