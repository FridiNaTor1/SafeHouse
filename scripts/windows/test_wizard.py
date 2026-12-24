"""Regression checks for the native Windows setup themes and Studio ownership lists."""
import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

import package_setup
import package_studio as studio


class WizardTests(unittest.TestCase):
    def test_resource_only_windows_template(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            self.assertTrue((studio.ROOT / 'scripts/windows/wizard/harbor.bmp').read_bytes().startswith(b'BM'))
            tools = {'i686-w64-mingw32-windres': 'i686-w64-mingw32-windres.exe', 'ld.lld': 'ld.lld.exe'}
            with patch('shutil.which', side_effect=tools.get), patch('subprocess.run') as run:
                defines = package_setup.wizard_defines(studio.ROOT, base)
                self.assertEqual({'WIZARD_LAYOUT', 'WIZARD_ART'}, set(defines))
                self.assertIn('/noentry', run.call_args.args[0])
                self.assertEqual(2, run.call_count)
            with patch('shutil.which', return_value=None):
                self.assertEqual({}, package_setup.wizard_defines(studio.ROOT, base))

    def test_ownership_list_preserves_user_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            names = ['Toolchain/bin/compiler.exe', 'Samples/Vehicle Demo/car.slyn', 'SlySdk.exe']
            limit = studio.write_lists(base, names, base)
            self.assertEqual(limit, 248 - max(map(len, names)))
            self.assertIn('!insertmacro Sample "Samples\\Vehicle Demo" "car.slyn"', (base / 'payload.nsh').read_text())
            remove = (base / 'remove.nsh').read_text()
            self.assertIn('!insertmacro RemoveSample', remove)
            self.assertIn('Delete "$INSTDIR\\Toolchain\\bin\\compiler.exe"', remove)
            self.assertNotIn('RMDir /r', remove)
            self.assertNotIn('*', remove)
            self.assertNotIn('Delete "$INSTDIR\\Samples', remove)

    def test_reject_unsafe_paths(self):
        for name in ('../test', 'bad/../project', 'C:/place', 'A\\B', 'a//b', 'a/./b', '$INSTDIR/test',
                     '.slyforge-studio.ini', 'key.pfx', 'Uninstall.exe', 'file"'):
            with self.subTest(name=name), self.assertRaises(ValueError):
                studio.verify_name(name)

    def test_compiler_zip_must_match_the_reviewed_inventory(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp).resolve()
            data = b'payload'
            app = ['SlySdk.exe', 'SlySdk.dll', 'SlyForge.Project.ico', 'SlyForge.Cli.exe',
                   'WorldEditor/Sly3-Release.exe', 'GuestRuntime/Sly3-Release.exe']
            files = {k: hashlib.sha256(data).hexdigest() for k in (*app, *studio.TOOLS)}
            archive = base / 'tools.zip'
            for rel in app:
                (base / rel).parent.mkdir(exist_ok=True, parents=True)
                (base / rel).write_bytes(data)
            with ZipFile(archive, 'w') as z:
                for name in studio.TOOLS:
                    z.writestr(name, data)
            self.assertEqual(studio.verify_payload(base, archive, files),
                             (len(files) * len(data), len(studio.TOOLS) * len(data)))
            with ZipFile(archive, 'a') as z:
                z.writestr('Toolchain/extra.dll', data)
            with self.assertRaises(ValueError):
                studio.verify_payload(base, archive, files)


if __name__ == '__main__':
    unittest.main()