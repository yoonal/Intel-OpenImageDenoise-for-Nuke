#!/usr/bin/env python3
"""Install an extracted, platform-specific release. No admin access needed."""
import argparse
import hashlib
import json
import locale
import os
from pathlib import Path
import platform
import re
import shutil
import tempfile


def _read_init(path):
    """Read init.py as UTF-8, falling back to the system ANSI encoding if needed."""
    if not path.exists():
        return '', 'utf-8'
    raw = path.read_bytes()
    candidates = ['utf-8']
    preferred = locale.getpreferredencoding(False)
    if preferred and preferred.lower() != 'utf-8':
        candidates.append(preferred)
    if os.name == 'nt':
        candidates.append('mbcs')
    for enc in candidates:
        try:
            return raw.decode(enc), enc
        except UnicodeDecodeError:
            continue
    raise ValueError('Unable to decode existing init.py as UTF-8 or system encoding')


def install(package, nuke_home, nuke_version, system=None, machine=None):
    package, nuke_home = Path(package).resolve(), Path(nuke_home).expanduser().resolve()
    if not re.fullmatch(r'[0-9]+\.[0-9]+', nuke_version):
        raise ValueError('Nuke version must be major.minor')
    manifest = json.loads((package / 'manifest.json').read_text())
    system, machine = system or platform.system(), machine or platform.machine()
    aliases = {'AMD64': 'x86_64', 'aarch64': 'arm64'}
    machine = aliases.get(machine, machine)
    if (manifest['nuke'], manifest['system'], manifest['arch']) != (nuke_version, system, machine):
        raise ValueError('Package does not match Nuke version / OS / architecture')
    files = manifest['files']
    if not files or 'menu.py' not in files:
        raise ValueError('Incomplete release manifest')
    for name, digest in files.items():
        relative = Path(name)
        if relative.is_absolute() or '..' in relative.parts:
            raise ValueError('Unsafe package path')
        path = (package / relative).resolve()
        if not path.is_relative_to(package) or not path.is_file():
            raise ValueError('Missing or unsafe file: ' + name)
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Checksum mismatch: ' + name)
    root = nuke_home / 'IntelOIDN'
    destination = root / nuke_version
    if root.is_symlink() or destination.is_symlink() or (root / (nuke_version + '.previous')).is_symlink():
        raise ValueError('Installation path must not be a symlink')
    nuke_home.mkdir(parents=True, exist_ok=True)
    init = nuke_home / 'init.py'
    if init.is_symlink():
        raise ValueError('init.py is a symlink; use a real configuration directory')
    existing, init_encoding = _read_init(init)
    marker = '# IntelOIDN managed loader'
    loader = (marker + '\nimport nuke as _ion_nuke\n'
              'import os as _ion_os\n'
              '_ion_path = _ion_os.path.join(_ion_os.path.dirname(__file__), "IntelOIDN", '
              '"%d.%d" % (_ion_nuke.NUKE_VERSION_MAJOR, _ion_nuke.NUKE_VERSION_MINOR))\n'
              'if _ion_os.path.isdir(_ion_path):\n    _ion_nuke.pluginAddPath(_ion_path)\n'
              '# End IntelOIDN managed loader\n')
    if marker in existing and loader not in existing:
        raise ValueError('Existing managed loader differs; review init.py manually')
    if destination.is_dir() and loader in existing:
        installed = destination / 'manifest.json'
        if installed.is_file() and json.loads(installed.read_text()) == manifest:
            if all((destination / name).is_file() and hashlib.sha256((destination / name).read_bytes()).hexdigest() == digest for name, digest in files.items()):
                return destination
    root.mkdir(exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix='.stage-', dir=root))
    backup = root / (nuke_version + '.previous')
    moved_backup = False
    try:
        for name in files:
            target = stage / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(package / name, target)
        shutil.copy2(package / 'manifest.json', stage / 'manifest.json')
        # Never discard an existing rollback installation.
        if destination.exists() and backup.exists():
            raise ValueError('Previous backup exists; move it aside before another upgrade')
        if destination.exists():
            destination.rename(backup)
            moved_backup = True
        try:
            stage.rename(destination)
            if marker not in existing:
                if init.exists():
                    backup_init = nuke_home / 'init.py.before-inteloidn'
                    if backup_init.exists():
                        raise ValueError('init.py backup exists; preserve it before installation')
                    shutil.copy2(init, backup_init)
                updated = nuke_home / 'init.py.inteloidn-new'
                with updated.open('x', encoding=init_encoding, newline='') as stream:
                    stream.write(existing + '\n' + loader)
                os.replace(updated, init)
        except Exception:
            shutil.rmtree(destination)
            if moved_backup:
                backup.rename(destination)
            raise
    finally:
        if stage.exists():
            shutil.rmtree(stage)
    return destination


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package', type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument('--nuke-home', type=Path, default=Path.home() / '.nuke')
    parser.add_argument('--nuke-version', help='Exact major.minor, e.g. 15.1')
    try:
        import nuke
    except ImportError:
        nuke = None
    args = parser.parse_args([] if nuke is not None and nuke.GUI else None)
    try:
        version = args.nuke_version or json.loads((args.package / 'manifest.json').read_text())['nuke']
        if nuke is not None:
            actual = '%d.%d' % (nuke.NUKE_VERSION_MAJOR, nuke.NUKE_VERSION_MINOR)
            if actual != version:
                raise ValueError('This package requires Nuke ' + version + ', running ' + actual)
        print('Installed:', install(args.package, args.nuke_home, version))
        print('Restart Nuke, then select ZL_Tools > CG > Intel OIDN Denoise.')
    except Exception as exc:
        message = 'Installation failed: ' + str(exc)
        if nuke is not None and getattr(nuke, 'GUI', False):
            print(message)
            nuke.message(message)
        else:
            parser.exit(1, message + '\n')
