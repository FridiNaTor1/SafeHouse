"""Test key selection without opening certificates or running a signing tool."""
from pathlib import Path
import os
import tempfile
import unittest
from unittest.mock import patch

import package_setup
import sign


class StoreSigning(unittest.TestCase):
    def setUp(self):
        env = patch.dict(os.environ, {}, clear=True)
        env.start()
        self.addCleanup(env.stop)

    def test_default_is_unsigned(self):
        self.assertFalse(sign.configured())
        with patch('subprocess.run') as run:
            self.assertEqual(sign.sign(['example.exe']), 0)
            run.assert_not_called()

    def test_sign_with_specific_key_and_timestamp(self):
        thumbprint = 'AC' * 20
        os.environ['SAFEHOUSE_WINDOWS_SIGN_THUMBPRINT'] = thumbprint
        os.environ['SAFEHOUSE_WINDOWS_SIGN_NAME'] = 'SlyForge Studio Setup'
        self.assertTrue(sign.configured())
        with patch('shutil.which', return_value='signtool.exe'), patch('subprocess.run') as run:
            self.assertEqual(sign.sign(['Installer One.exe', 'Installer Two.exe']), 0)
            self.assertEqual(run.call_count, 2)
            args = run.call_args.args[0]
            self.assertEqual(args[args.index('/sha1') + 1], thumbprint)
            self.assertEqual(args[args.index('/fd') + 1], 'sha256')
            self.assertEqual(args[args.index('/td') + 1], 'sha256')
            self.assertIn('/tr', args)
            self.assertEqual(args[args.index('/d') + 1], 'SlyForge Studio Setup')
            self.assertEqual(args[-1], 'Installer Two.exe')
            self.assertNotIn('/p', args)
            self.assertNotIn('/a', args)
            self.assertTrue(run.call_args.kwargs['check'])

    def test_installer_signing_hook_only_when_configured(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'CMakeCache.txt').write_text('SAFEHOUSE_VERSION:STRING=0.4.0\n', encoding='utf-8')
            payload = root / 'payload'
            payload.mkdir()
            (payload / 'SafeHouse.exe').touch()
            output = root / 'SafeHouse-Launcher-Windows-x86_64-Setup.exe.building'
            for key, value in [('', ''), ('THUMBPRINT', 'AC' * 20), ('PFX', 'key.pfx')]:
                env = {'SAFEHOUSE_WINDOWS_SIGN_' + key: value} if key else {}
                with self.subTest(key=key), patch.dict(os.environ, env), patch('subprocess.run') as run:
                    run.side_effect = lambda *args, **kwargs: output.touch()
                    package_setup.build_setup(root, payload, root, root, compiler='makensis')
                    defines = [arg for arg in run.call_args.args[0] if 'DSIGN_COMMAND=' in arg]
                    self.assertEqual(len(defines), int(bool(key)))
                    if key:
                        self.assertIn('sign.py', defines[0])
                        self.assertNotIn(value, defines[0])

    def test_fail_closed_for_bad_key_selection_or_missing_tool(self):
        for thumb, path in [('bad', ''), (' ', ''), ('AC' * 20, 'key.pfx'), ('AC' * 20, '')]:
            with self.subTest(thumb=thumb, path=path), patch('shutil.which', return_value=None):
                os.environ['SAFEHOUSE_WINDOWS_SIGN_THUMBPRINT'] = thumb
                os.environ['SAFEHOUSE_WINDOWS_SIGN_PFX'] = path
                with self.assertRaises(SystemExit):
                    sign.sign(['setup.exe'])
