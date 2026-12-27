#!/usr/bin/env python3
"""Synthetic Sly 3 inventory checks. Never start the game."""

import os
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

import verify_texture_identity as check


FILES = set(range(40)) - {1}
KEYS = [b"world %2d level            Episode One sector 0x0000AF cb 0x00001000 id 42" % i
        for i in range(40)]
KEYS[1] = b"world  1 sampler_menu     Other       sector 0x000000 cb 0x00000000 id 0 (no file)"
ROW = b"texture-id 24 -7 0 1 4 128x64_0123456789abcdef.png"
ROOT = Path(__file__).parent


class IdentityTests(unittest.TestCase):
    def setUp(self):
        run = patch.object(check.subprocess, "run")
        self.addCleanup(run.stop)
        self.run_game = run.start()

    def output(self, *lines):
        self.run_game.return_value = subprocess.CompletedProcess([], 0, b"\r\n".join(lines), b"")

    def test_world_table(self):
        self.output(b"world parts: 39 worlds", *KEYS, b"movie 0xA1")
        self.assertEqual(check.expected_worlds(None, None, ROOT), FILES)
        self.assertEqual(self.run_game.call_args.args[0][-1], "--list-keys")
        for lines in ([], KEYS[:-1], KEYS + KEYS[:1], KEYS + [KEYS[0].replace(b" 0 ", b"40 ")],
                      [KEYS[0].replace(b"1000", b"XXXX"), *KEYS[1:]], [KEYS[0], KEYS[1][:-10], *KEYS[2:]]):
            with self.assertRaises(ValueError):
                self.output(*lines)
                check.expected_worlds(None, None, ROOT)

    def test_complete_batch_required_even_for_selected_worlds(self):
        # A missing world in --texture-index all cannot reduce the test set.
        for flags in (["--all"], ["--worlds", "24"]):
            self.run_game.reset_mock()
            self.run_game.side_effect = [subprocess.CompletedProcess([], 0, b"\n".join(KEYS), b""),
                                         subprocess.CompletedProcess([], 0, ROW, b"")]
            with patch.object(sys, "argv", ["check", __file__, __file__, *flags]):
                with self.assertRaisesRegex(ValueError, "Missing"):
                    check.main()
            self.assertEqual(self.run_game.call_count, 2)

    def test_empty_or_extra_world(self):
        batch = {i: {"binding": "texture"} for i in FILES}
        check.verify_expected(batch, FILES)
        for invalid in ({**batch, 1: batch[0]}, {**batch, 24: {}}):
            with self.assertRaises(ValueError):
                check.verify_expected(invalid, FILES)

    def test_isolation_and_binding(self):
        overrides = {"SLY3_MOD_PACKAGE": "other", "SLY3_2PTEXPASS1": "1", "SLY3_3DDESAT": "1"}
        self.output(b"some other message", ROW, ROW)
        with patch.dict(os.environ, overrides):
            direct = check.inventory(None, None, 24, ROOT)
        args, kwargs = self.run_game.call_args
        self.assertIn("--no-mod-packages", args[0])
        self.assertFalse(overrides.keys() & kwargs["env"].keys())
        self.assertEqual(direct, {24: {(-7, 0, 1, 4): ROW.split()[-1]}})
        self.assertEqual(check.compare(direct, 24, direct), 1)
        with self.assertRaises(ValueError):
            check.compare({24: {}}, 24, direct)

    def test_malformed_or_empty_inventory(self):
        for bad in (ROW.replace(b"id ", b"id\t"), ROW.replace(b"128x", b"0x"),
                    ROW.replace(b"24 ", b"40 "), ROW[:-1], ROW.replace(b"abcdef", b"abcdef"[::-1])):
            self.output(ROW, bad)
            with self.assertRaises(ValueError):
                check.inventory(None, None, "all", ROOT)
        self.output(b"no records")
        with self.assertRaises(RuntimeError):
            check.inventory(None, None, 24, ROOT)


if __name__ == "__main__":
    unittest.main()
