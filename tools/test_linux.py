#!/usr/bin/env python3
"""Regression tests for the Linux packaging and Steam save routing."""
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import tempfile
import unittest
import zipfile

from launch_linux import cached_game, game_path, main, save_root


class LinuxTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.game = self.root / 'Other Library' / 'steamapps' / 'common' / 'Balatro' / 'Balatro.exe'
        self.game.parent.mkdir(parents=True)
        self.make_game('first')

    def tearDown(self):
        self.temp.cleanup()

    def make_game(self, marker):
        # Original synthetic data with the minimum accepted archive structure.
        with self.game.open('wb') as file:
            file.write(b'MZ synthetic fused archive\n')
        with zipfile.ZipFile(self.game, 'a') as archive:
            archive.writestr('version.jkr', 'fixture\n1.0.1o\nPROD_PC_Console\n')
            archive.writestr('main.lua', '-- synthetic fixture\n')
            archive.writestr('resources/fixture.txt', marker)
            archive.writestr('localization/fixture.txt', 'fixture')

    def test_steam_paths(self):
        self.assertEqual(game_path([str(self.game)], {}), self.game)
        self.assertEqual(game_path([], {'STEAM_COMPAT_INSTALL_PATH': str(self.game.parent)}), self.game)
        prefix = self.game.parent.parent.parent / 'compatdata' / '2379780'
        expected = prefix / 'pfx/drive_c/users/steamuser/AppData/Roaming'
        self.assertEqual(save_root(self.game, {}), expected)
        self.assertTrue((expected / 'Balatro').is_dir())
        self.assertEqual((expected.parent.parent / 'Application Data').resolve(), expected)
        other = self.root / 'external compatdata'
        self.assertEqual(save_root(self.game, {'STEAM_COMPAT_DATA_PATH': str(other)}),
                         other / 'pfx/drive_c/users/steamuser/AppData/Roaming')

    def test_existing_save_symlink(self):
        roaming = save_root(self.game, {})
        existing = self.root / 'existing'
        existing.mkdir()
        (existing / 'settings.jkr').write_bytes(b'fixture')
        (roaming / 'Balatro').rmdir()
        (roaming / 'Balatro').symlink_to(existing, target_is_directory=True)
        self.assertEqual(save_root(self.game, {}), roaming)
        self.assertEqual((roaming / 'Balatro/settings.jkr').read_bytes(), b'fixture')

    def test_windows_installer_returns_without_launching_game(self):
        main(['run', '--', '/steam/legacycompat/iscriptevaluator.exe', 'legacycompat/evaluator.vdf'])
        with self.assertRaisesRegex(RuntimeError, 'Unsupported Windows executable'):
            main(['run', '--', '/steam/unknown.exe'])

    def test_cache_identity_and_invalidation(self):
        cache = self.root / 'cache'
        original = self.game.read_bytes()
        first = cached_game(self.game, cache)
        self.assertEqual(first.name, 'Balatro.love')
        before = first.stat().st_mtime_ns
        self.assertEqual(first, cached_game(self.game, cache))
        self.assertEqual(before, first.stat().st_mtime_ns)
        self.assertEqual(self.game.read_bytes(), original)
        with zipfile.ZipFile(first) as archive:
            self.assertEqual(archive.read('main.lua').count(b'require "dualscreen.init"'), 1)
            self.assertIn('dualscreen/linux_bridge.lua', archive.namelist())
        self.make_game('second')
        second = cached_game(self.game, cache)
        self.assertNotEqual(first, second)
        self.assertEqual(second.name, 'Balatro.love')
        self.assertTrue(first.is_file())


if __name__ == '__main__':
    unittest.main()
