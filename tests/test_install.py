import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
import runpy
import sys
from types import SimpleNamespace
from unittest import mock
import shutil

spec = importlib.util.spec_from_file_location('installer', Path(__file__).resolve().parents[1] / 'tools/install.py')
installer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(installer)


class InstallerTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.package = self.root / 'package'
        self.package.mkdir()
        (self.package / 'menu.py').write_text('# fixture, not a plugin')
        self.manifest = dict(nuke='15.1', system='Linux', arch='x86_64', files={
            'menu.py': hashlib.sha256((self.package / 'menu.py').read_bytes()).hexdigest()})
        self.save()
        self.home = self.root / '.nuke'
        self.home.mkdir()
        (self.home / 'init.py').write_text('# user settings\n')

    def save(self):
        (self.package / 'manifest.json').write_text(json.dumps(self.manifest))

    def install(self):
        return installer.install(self.package, self.home, '15.1', 'Linux', 'x86_64')

    def test_install_preserves_settings_and_upgrade_backup(self):
        destination = self.install()
        self.assertTrue(destination.is_dir())
        self.install()
        self.assertFalse((destination.parent / '15.1.previous').exists())
        (self.package / 'menu.py').write_text('# updated fixture')
        self.manifest['files']['menu.py'] = hashlib.sha256((self.package / 'menu.py').read_bytes()).hexdigest()
        self.save()
        self.install()
        self.assertTrue((destination.parent / '15.1.previous').is_dir())
        init = (self.home / 'init.py').read_text()
        self.assertTrue(init.startswith('# user settings\n'))
        self.assertEqual(init.count('# IntelOIDN managed loader'), 1)
        self.assertEqual((self.home / 'init.py.before-inteloidn').read_text(), '# user settings\n')

    def test_versions_install_side_by_side(self):
        first = self.install()
        self.manifest['nuke'] = '17.0'
        self.save()
        second = installer.install(self.package, self.home, '17.0', 'Linux', 'x86_64')
        self.assertTrue(first.is_dir() and second.is_dir())
        self.assertEqual((self.home / 'init.py').read_text().count('# IntelOIDN managed loader'), 1)

    def test_stale_backup_not_consumed_on_failed_new_install(self):
        old = self.home / 'IntelOIDN/15.1.previous'
        old.mkdir(parents=True)
        (old / 'keep').write_text('original')
        (self.home / 'init.py.before-inteloidn').write_text('user backup')
        with self.assertRaises(ValueError):
            self.install()
        self.assertTrue((old / 'keep').is_file())
        self.assertFalse((old.parent / '15.1').exists())

    def test_unsafe_version_rejected(self):
        with self.assertRaisesRegex(ValueError, 'major.minor'):
            installer.install(self.package, self.home, '../outside')

    def test_nuke_gui_installs_using_embedded_host_version(self):
        script = self.package / 'install.py'
        shutil.copy2(Path(installer.__file__), script)
        host = SimpleNamespace(GUI=True, NUKE_VERSION_MAJOR=15, NUKE_VERSION_MINOR=1)
        with mock.patch.dict(sys.modules, {'nuke': host}), mock.patch('pathlib.Path.home', return_value=self.root), mock.patch('platform.system', return_value='Linux'), mock.patch('platform.machine', return_value='x86_64'):
            runpy.run_path(str(script), run_name='__main__')
        self.assertTrue((self.home / 'IntelOIDN/15.1/menu.py').is_file())

    def test_nuke_gui_rejects_wrong_host_version(self):
        script = self.package / 'install.py'
        shutil.copy2(Path(installer.__file__), script)
        host = SimpleNamespace(GUI=True, NUKE_VERSION_MAJOR=17, NUKE_VERSION_MINOR=1, message=mock.Mock())
        with mock.patch.dict(sys.modules, {'nuke': host}), mock.patch('pathlib.Path.home', return_value=self.root):
            runpy.run_path(str(script), run_name='__main__')
        host.message.assert_called_once()
        self.assertIn('running 17.1', host.message.call_args[0][0])
        self.assertFalse((self.home / 'IntelOIDN').exists())

    def test_checksum_rejected_before_mutation(self):
        (self.package / 'menu.py').write_text('tampered')
        with self.assertRaisesRegex(ValueError, 'Checksum'):
            self.install()
        self.assertFalse((self.home / 'IntelOIDN').exists())

    def test_wrong_nuke_rejected(self):
        self.manifest['nuke'] = '16.0'
        self.save()
        with self.assertRaisesRegex(ValueError, 'match'):
            self.install()

    def test_traversal_rejected(self):
        self.manifest['files']['../outside'] = 'bad'
        self.save()
        with self.assertRaisesRegex(ValueError, 'Unsafe'):
            self.install()

    def test_rollback_on_init_backup_conflict(self):
        (self.home / 'init.py.before-inteloidn').write_text('keep')
        with self.assertRaises(ValueError):
            self.install()
        self.assertFalse((self.home / 'IntelOIDN/15.1').exists())
        self.assertEqual((self.home / 'init.py').read_text(), '# user settings\n')

    def test_non_utf8_init_py_preserved(self):
        gbk_bytes = '# \u627e\u5230\n'.encode('gbk')
        (self.home / 'init.py').write_bytes(gbk_bytes)
        with mock.patch('locale.getpreferredencoding', return_value='gbk'):
            self.install()
        raw = (self.home / 'init.py').read_bytes()
        self.assertTrue(raw.startswith(gbk_bytes))
        self.assertIn(b'# IntelOIDN managed loader', raw)


if __name__ == '__main__':
    unittest.main()
