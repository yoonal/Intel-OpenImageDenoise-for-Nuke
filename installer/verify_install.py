"""Inspect actual native EXE output; does not simulate Nuke or execute the DLL."""
import hashlib
import json
from pathlib import Path
import sys

root = Path(sys.argv[1])
manifest = json.loads((root / 'IntelOIDN/manifest.json').read_text())
for name, digest in manifest['files'].items():
    assert hashlib.sha256((root / 'IntelOIDN' / name).read_bytes()).hexdigest() == digest, name
assert (root / 'init.py').read_text().startswith('# user configuration\n')
assert (root / 'init.py').read_text().count('# IntelOIDN managed loader') == 1
for version in manifest['supported_nuke']:
    assert (root / 'IntelOIDN/plugins' / version / 'IntelOIDNDenoise.dll').is_file()
assert not list((root / 'IntelOIDN').rglob('*.ps1'))
assert not list((root / 'IntelOIDN').rglob('python.exe'))
print('Native EXE installation verified:', manifest['supported_nuke'])
