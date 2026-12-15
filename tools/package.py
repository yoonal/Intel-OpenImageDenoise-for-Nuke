#!/usr/bin/env python3
"""Bundle a prebuilt Nuke plugin and official OIDN distribution; no compilation on users' machines."""
import argparse
import hashlib
import json
import re
from pathlib import Path
import shutil
import tempfile

VC_CRT_DLLS = ('msvcp140.dll', 'msvcp140_1.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')


def bundle(binary, oidn, nuke, system, arch, output, worker=None, vc_redist=None):
    binary, oidn, output = Path(binary), Path(oidn), Path(output)
    targets = json.loads((Path(__file__).resolve().parents[1] / 'config/nuke-targets.json').read_text())
    if nuke not in targets or not re.fullmatch(r'[0-9]+\.[0-9]+', nuke):
        raise ValueError('Unknown packaging target: ' + nuke)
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
        if worker is not None:
            worker_path = Path(worker)
            if not worker_path.is_file():
                raise ValueError('Worker executable missing: ' + str(worker_path))
            shutil.copy2(worker_path, stage / 'lib' / worker_path.name)
        if vc_redist is not None:
            redist_dir = Path(vc_redist)
            if not redist_dir.is_dir():
                raise ValueError('VC redistributable directory missing: ' + str(redist_dir))
            existing = {p.name.lower(): p for p in redist_dir.iterdir() if p.is_file()}
            for dll_name in VC_CRT_DLLS:
                src = existing.get(dll_name)
                if src is None:
                    raise ValueError('Missing VC runtime DLL: ' + dll_name)
                shutil.copy2(src, stage / 'lib' / dll_name)
        shutil.copy2(repo / 'python/menu.py', stage / 'menu.py')
        shutil.copy2(repo / 'python/init.py', stage / 'init.py')
        icon = repo / 'python/IntelOIDN.png'
        if icon.is_file():
            shutil.copy2(icon, stage / 'IntelOIDN.png')
        shutil.copy2(repo / 'tools/install.py', stage / 'install.py')
        if system == 'Windows':
            shutil.copy2(repo / 'tools/Install-Windows.cmd', stage / 'Install-Windows.cmd')
            shutil.copy2(repo / 'tools/Install-Windows.ps1', stage / 'Install-Windows.ps1')
        shutil.copy2(repo / 'LICENSE', stage / 'LICENSE')
        if not (oidn / 'doc').is_dir():
            raise ValueError('Official OIDN documentation/licenses missing')
        shutil.copytree(oidn / 'doc', stage / 'licenses/oidn')
        files = {str(p.relative_to(stage)).replace('\\', '/'):
                 hashlib.sha256(p.read_bytes()).hexdigest()
                 for p in stage.rglob('*') if p.is_file()}
        (stage / 'manifest.json').write_text(json.dumps(dict(version='0.3.2', oidn='2.5.1',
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
    p.add_argument('--worker', default=None)
    p.add_argument('--vc-redist', default=None)
    a = p.parse_args()
    print(bundle(a.binary, a.oidn, a.nuke, a.system, a.arch, a.output, a.worker, a.vc_redist))
