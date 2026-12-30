"""Regression tests for the Windows release manifest. Run with python -m unittest discover -s scripts/windows."""
import hashlib
from pathlib import Path
import tempfile
import unittest

from check_sly3_release import INSTALLER, STUDIO, own_releases, verify_checksums


class LauncherDownloads(unittest.TestCase):
    def test_players_get_the_launcher_from_this_repository(self):
        ours = "https://github.com/FridiNaTor1/SafeHouse/releases/latest"
        tools = "https://github.com/Mr-Shakos/SafeHouse/releases/download/sly3-slyforge-v1/"
        own_releases({"README.md": f"[SafeHouse]({ours}) [Studio]({tools}{STUDIO})"})
        for bad in (tools + INSTALLER, "https://github.com/Mr-Shakos/SafeHouse/releases/tag/sly3-pal-usa-1234567"):
            with self.subTest(bad=bad), self.assertRaises(SystemExit):
                own_releases({"README.md": f"[SafeHouse]({ours}) [other]({bad})"})


class ReleaseChecksums(unittest.TestCase):
    def test_write_check_and_reject_corrupt_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            files = {name: directory / name for name in ("b.zip", "a.zip")}
            files["a.zip"].write_bytes(b"")  # SHA-256 starts with e3
            files["b.zip"].write_bytes(b"a")  # SHA-256 starts with ca
            manifest = directory / "SHA256SUMS.txt"
            verify_checksums(files, manifest, write=True)
            rows = manifest.read_text(encoding="utf-8").splitlines()
            self.assertEqual(rows, [f"{hashlib.sha256(files[n].read_bytes()).hexdigest()}  {n}"
                                    for n in sorted(files)])
            manifest.write_text("\n".join(reversed(rows)), encoding="utf-8")
            verify_checksums(files, manifest)
            for broken in (rows[:1], rows + rows[:1], [rows[1], rows[1]], ["f" * 64 + "  a.zip", rows[1]]):
                with self.subTest(rows=broken):
                    manifest.write_text("\n".join(broken), encoding="utf-8")
                    with self.assertRaisesRegex(SystemExit, "SHA256SUMS"):
                        verify_checksums(files, manifest)
            manifest.write_text("\n".join(rows), encoding="utf-8")
            files["b.zip"].write_bytes(b"modified")
            with self.assertRaisesRegex(SystemExit, "SHA256SUMS"):
                verify_checksums(files, manifest)


if __name__ == "__main__":
    unittest.main()
