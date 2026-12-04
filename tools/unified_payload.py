"""Build a compact payload from verified native packages. Runtime is stored once."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zipfile


def build(sources, output, override_libs=None, version='0.1.9'):
    repo = Path(__file__).resolve().parents[1]
    icon_file = repo / 'python/IntelOIDN.png'
    menu_bytes = (repo / 'python/menu.py').read_bytes()
    icon_bytes = icon_file.read_bytes() if icon_file.is_file() else None
    files, versions, origins = {}, [], {}
    for source in sources:
        source = Path(source)
        with zipfile.ZipFile(source) as archive:
            manifest = json.loads(archive.read('IntelOIDN/manifest.json'))
            if manifest['system'] != 'Windows' or manifest['arch'] != 'x86_64' or manifest['oidn'] != '2.5.1':
                raise ValueError('Incompatible native package')
            for name, digest in manifest['files'].items():
                data = archive.read('IntelOIDN/' + name)
                if hashlib.sha256(data).hexdigest() != digest:
                    raise ValueError('Corrupt source package: ' + name)
            nuke_version = manifest['nuke']
            if nuke_version in versions:
                raise ValueError('Duplicate Nuke version')
            versions.append(nuke_version)
            origins[nuke_version] = hashlib.sha256(source.read_bytes()).hexdigest()
            binary = archive.read('IntelOIDN/IntelOIDNDenoise.dll')
            offset = struct.unpack_from('<I', binary, 60)[0]
            if binary[:2] != b'MZ' or binary[offset:offset+4] != b'PE\0\0' or struct.unpack_from('<H', binary, offset+4)[0] != 0x8664:
                raise ValueError('Expected real Windows AMD64 plugin')
            files['plugins/' + nuke_version + '/IntelOIDNDenoise.dll'] = binary
            files['plugins/' + nuke_version + '/menu.py'] = menu_bytes
            if icon_bytes is not None:
                files['plugins/' + nuke_version + '/IntelOIDN.png'] = icon_bytes
            files['plugins/' + nuke_version + '/init.py'] = (
                'import os\n'
                'if os.name == "nt":\n'
                '    _ion_lib = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", "lib"))\n'
                '    if os.path.isdir(_ion_lib):\n'
                '        _ion_paths = [p for p in os.environ.get("PATH", "").split(os.pathsep) if p]\n'
                '        if not any(os.path.normcase(p) == os.path.normcase(_ion_lib) for p in _ion_paths):\n'
                '            os.environ["PATH"] = os.pathsep.join([_ion_lib] + _ion_paths)\n'
                '        if hasattr(os, "add_dll_directory"):\n'
                '            _ion_runtime = os.add_dll_directory(_ion_lib)\n'
            ).encode()
            for name in manifest['files']:
                if (name.startswith('lib/') and name.lower().endswith('.dll')) or (name.startswith('licenses/') and name.lower().endswith('.txt')) or name == 'LICENSE':
                    data = archive.read('IntelOIDN/' + name)
                    if name in files and files[name] != data:
                        raise ValueError('Shared runtime differs: ' + name)
                    files[name] = data
    if not versions:
        raise ValueError('No native packages')
    for lib_path in (override_libs or []):
        lib_path = Path(lib_path)
        if not lib_path.is_file():
            raise ValueError('Missing override library: ' + str(lib_path))
        files['lib/' + lib_path.name] = lib_path.read_bytes()
    metadata = dict(version=version, oidn='2.5.1', system='Windows', arch='x86_64',
                    supported_nuke=sorted(versions), sources=origins,
                    files={name: hashlib.sha256(data).hexdigest() for name, data in files.items()})
    output = Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, data in files.items():
            archive.writestr(name, data)
        archive.writestr('manifest.json', json.dumps(metadata, indent=2))
    print('Payload:', output.stat().st_size, 'bytes; Nuke:', ', '.join(sorted(versions)))
    return metadata


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sources', nargs='+')
    parser.add_argument('--output', required=True)
    parser.add_argument('--override-lib', action='append', default=[])
    parser.add_argument('--version', default='0.1.8')
    args = parser.parse_args()
    build(args.sources, args.output, args.override_lib, args.version)
