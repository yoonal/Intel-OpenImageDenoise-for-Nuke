#!/usr/bin/env python3
"""Bundle a prebuilt Nuke plugin and official OIDN distribution; no compilation on users' machines."""
import argparse
import hashlib
import json
import re
from pathlib import Path
import shutil
import tempfile


def bundle(binary, oidn, nuke, system, arch, output, installer=None):
    binary, oidn, output = Path(binary), Path(oidn), Path(output)
    if nuke not in {'15.1', '17.0'} or not re.fullmatch(r'[0-9]+\.[0-9]+', nuke):
        raise ValueError('Supported packaging targets: Nuke 15.1 and 17.0')
    extension = {'Linux': '.so', 'Windows': '.dll', 'Darwin': '.dylib'}[system]
    if binary.name != 'IntelOIDNDenoise' + extension or not binary.is_file():
        raise ValueError('Expected compiled IntelOIDNDenoise' + extension)
    repo = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory() as work:
        stage = Path(work) / 'IntelOIDN'
        stage.mkdir()
        shutil.copy2(binary, stage / binary.name)
        # Copy complete official runtime directory, including backend modules and TBB.
        runtime = oidn / ('bin' if system == 'Windows' else 'lib')
        if not runtime.is_dir():
            raise ValueError('OIDN runtime directory missing')
        shutil.copytree(runtime, stage / 'lib', symlinks=False)
        shutil.copy2(repo / 'python/menu.py', stage / 'menu.py')
        shutil.copy2(repo / 'python/init.py', stage / 'init.py')
        shutil.copy2(repo / 'tools/install.py', stage / 'install.py')
        if installer is not None:
            shutil.copy2(installer, stage / 'Install-IntelOIDN.exe')
        if system == 'Windows':
            shutil.copy2(repo / 'tools/Install-Windows.cmd', stage / 'Install-Windows.cmd')
        shutil.copy2(repo / 'LICENSE', stage / 'LICENSE')
        if not (oidn / 'doc').is_dir():
            raise ValueError('Official OIDN documentation/licenses missing')
        shutil.copytree(oidn / 'doc', stage / 'licenses/oidn')
        files = {str(p.relative_to(stage)).replace('\\', '/'):
                 hashlib.sha256(p.read_bytes()).hexdigest()
                 for p in stage.rglob('*') if p.is_file()}
        (stage / 'manifest.json').write_text(json.dumps(dict(version='0.1.0', oidn='2.5.1',
            nuke=nuke, system=system, arch=arch, files=files), indent=2))
        output.parent.mkdir(parents=True, exist_ok=True)
        return shutil.make_archive(str(output), 'zip', work, 'IntelOIDN')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--binary', required=True)
    p.add_argument('--oidn', required=True)
    p.add_argument('--nuke', required=True)
    p.add_argument('--system', choices=['Linux', 'Windows', 'Darwin'], required=True)
    p.add_argument('--arch', choices=['x86_64', 'arm64'], required=True)
    p.add_argument('--output', required=True)
    p.add_argument('--installer', help='Standalone Windows installer executable')
    a = p.parse_args()
    print(bundle(a.binary, a.oidn, a.nuke, a.system, a.arch, a.output, a.installer))
