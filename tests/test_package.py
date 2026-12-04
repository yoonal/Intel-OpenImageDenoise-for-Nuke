"""Packaging contract tests use explicitly synthetic DLLs; they do not validate Nuke."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
import zipfile

TOOLS = Path(__file__).resolve().parents[1] / 'tools'
def load(name):
    spec = importlib.util.spec_from_file_location(name, TOOLS / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module
packager, installer = load('package'), load('install')


class PackageTests(unittest.TestCase):
    def test_windows_both_targets_bundle_and_install(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            dll = root / 'IntelOIDNDenoise.dll'
            dll.write_bytes(b'SYNTHETIC TEST FIXTURE - NOT EXECUTABLE')
            oidn = root / 'oidn'
            (oidn / 'bin').mkdir(parents=True)
            (oidn / 'bin/OpenImageDenoise.dll').write_bytes(b'fixture')
            (oidn / 'doc').mkdir()
            (oidn / 'doc/LICENSE.txt').write_text('fixture notice')
            for version in ('15.1', '17.0'):
                path = packager.bundle(dll, oidn, version, 'Windows', 'x86_64', root / version)
                extracted = root / ('extracted-' + version)
                with zipfile.ZipFile(path) as archive:
                    archive.extractall(extracted)
                package = extracted / 'IntelOIDN'
                self.assertTrue((package / 'Install-Windows.cmd').is_file())
                manifest = json.loads((package / 'manifest.json').read_text())
                for name, digest in manifest['files'].items():
                    self.assertEqual(hashlib.sha256((package / name).read_bytes()).hexdigest(), digest)
                result = installer.install(package, root / 'home', version, 'Windows', 'AMD64')
                self.assertTrue((result / 'lib/OpenImageDenoise.dll').is_file())
                self.assertTrue((result / 'init.py').is_file())
            self.assertTrue((root / 'home/IntelOIDN/15.1').is_dir())
            self.assertTrue((root / 'home/IntelOIDN/17.0').is_dir())
