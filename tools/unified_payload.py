"""Build a compact payload from verified native packages. Runtime is stored once."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zipfile


def _check_pe64(binary, label):
    if len(binary) < 64 or binary[:2] != b'MZ':
        raise ValueError('Expected real Windows AMD64 PE binary: ' + label)
    offset = struct.unpack_from('<I', binary, 60)[0]
    if offset + 6 > len(binary) or binary[offset:offset+4] != b'PE\0\0' or struct.unpack_from('<H', binary, offset+4)[0] != 0x8664:
        raise ValueError('Expected real Windows AMD64 PE binary: ' + label)


def _pe64_imports(binary):
    pe = struct.unpack_from('<I', binary, 60)[0]
    num_sec = struct.unpack_from('<H', binary, pe + 6)[0]
    opt_sz = struct.unpack_from('<H', binary, pe + 20)[0]
    opt = pe + 24
    imp_rva, _imp_sz = struct.unpack_from('<II', binary, opt + 112 + 8)
    if not imp_rva:
        return {}
    sec_off = opt + opt_sz
    secs = []
    for i in range(num_sec):
        s = sec_off + i * 40
        vsize, vaddr, rsize, rptr = struct.unpack_from('<IIII', binary, s + 8)
        secs.append((vaddr, max(vsize, rsize), rptr))

    def rva2off(rva):
        for va, sz, rp in secs:
            if va <= rva < va + sz:
                return rp + (rva - va)
        return None

    def cstr(off):
        return binary[off:binary.index(b'\0', off)].decode('ascii', 'replace')

    off = rva2off(imp_rva)
    imports = {}
    while off is not None:
        ilt, _ts, _fc, name_rva, iat = struct.unpack_from('<IIIII', binary, off)
        if not name_rva:
            break
        dll = cstr(rva2off(name_rva)).lower()
        fns = []
        t_off = rva2off(ilt or iat)
        while t_off is not None:
            val = struct.unpack_from('<Q', binary, t_off)[0]
            if not val:
                break
            if not (val & (1 << 63)):
                fns.append(cstr(rva2off(val) + 2))
            t_off += 8
        imports[dll] = fns
        off += 20
    return imports


def _verify_plugin_abi(binary, nuke_version):
    _check_pe64(binary, 'IntelOIDNDenoise.dll (' + nuke_version + ')')
    imports = _pe64_imports(binary)
    if any(dll.startswith('openimagedenoise') for dll in imports):
        raise ValueError(f'Nuke {nuke_version} plugin must not link OpenImageDenoise DLL directly')
    msvcp = imports.get('msvcp140.dll', [])
    if '_Mtx_lock' in msvcp and '_Mtx_init_in_situ' not in msvcp:
        raise ValueError(
            f'Nuke {nuke_version} plugin imports _Mtx_lock without _Mtx_init_in_situ '
            '(missing _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR)'
        )


def build(sources, output, override_libs=None, version='0.3.3'):
    repo = Path(__file__).resolve().parents[1]
    icon_file = repo / 'python/IntelOIDN.png'
    menu_bytes = (repo / 'python/menu.py').read_bytes()
    init_bytes = (repo / 'python/init.py').read_bytes()
    icon_bytes = icon_file.read_bytes() if icon_file.is_file() else None
    override_names = {'lib/' + Path(p).name.lower() for p in (override_libs or [])}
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
            _verify_plugin_abi(binary, nuke_version)
            files['plugins/' + nuke_version + '/IntelOIDNDenoise.dll'] = binary
            files['plugins/' + nuke_version + '/menu.py'] = menu_bytes
            if icon_bytes is not None:
                files['plugins/' + nuke_version + '/IntelOIDN.png'] = icon_bytes
            files['plugins/' + nuke_version + '/init.py'] = init_bytes
            for name in manifest['files']:
                lower = name.lower()
                is_worker = (lower == 'lib/inteloidnworker.exe')
                is_runtime_dll = (name.startswith('lib/') and lower.endswith('.dll'))
                is_license = (name.startswith('licenses/') and lower.endswith('.txt')) or name == 'LICENSE'
                if not (is_worker or is_runtime_dll or is_license):
                    continue
                if lower in override_names:
                    continue
                data = archive.read('IntelOIDN/' + name)
                if is_worker:
                    _check_pe64(data, name)
                    if name not in files:
                        files[name] = data
                    continue
                if name in files and files[name] != data:
                    raise ValueError('Shared runtime differs: ' + name)
                files[name] = data
    if not versions:
        raise ValueError('No native packages')
    for lib_path in (override_libs or []):
        lib_path = Path(lib_path)
        if not lib_path.is_file():
            raise ValueError('Missing override library: ' + str(lib_path))
        data = lib_path.read_bytes()
        if lib_path.suffix.lower() in ('.dll', '.exe'):
            _check_pe64(data, lib_path.name)
        files['lib/' + lib_path.name] = data
    if 'lib/IntelOIDNWorker.exe' not in files:
        raise ValueError('Missing lib/IntelOIDNWorker.exe in unified payload')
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
    parser.add_argument('--version', default='0.3.3')
    args = parser.parse_args()
    build(args.sources, args.output, args.override_lib, args.version)
