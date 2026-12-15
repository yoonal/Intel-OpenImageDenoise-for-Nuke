"""Inspect actual native EXE output; verifies hashes, menu isolation, worker binary, and PE ABI safety."""
import hashlib
import json
from pathlib import Path
import struct
import sys


def pe64_imports(binary):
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


root = Path(sys.argv[1])
manifest = json.loads((root / 'IntelOIDN/manifest.json').read_text())
for name, digest in manifest['files'].items():
    assert hashlib.sha256((root / 'IntelOIDN' / name).read_bytes()).hexdigest() == digest, name
assert (root / 'init.py').read_text().startswith('# user configuration\n')
assert (root / 'init.py').read_text().count('# IntelOIDN managed loader') == 1
assert (root / 'IntelOIDN/lib/IntelOIDNWorker.exe').is_file()
assert (root / 'IntelOIDN/lib/msvcp140.dll').is_file()
assert (root / 'IntelOIDN/lib/vcruntime140.dll').is_file()
for version in manifest['supported_nuke']:
    dll_path = root / 'IntelOIDN/plugins' / version / 'IntelOIDNDenoise.dll'
    assert dll_path.is_file()
    imports = pe64_imports(dll_path.read_bytes())
    assert not any(d.startswith('openimagedenoise') for d in imports), (version, 'links OIDN directly')
    msvcp = imports.get('msvcp140.dll', [])
    if '_Mtx_lock' in msvcp:
        assert '_Mtx_init_in_situ' in msvcp, (version, 'missing _Mtx_init_in_situ')
    menu_text = (root / 'IntelOIDN/plugins' / version / 'menu.py').read_text()
    assert 'ZL_Tools/CG/Intel OIDN Denoise' in menu_text, version
    assert 'Custom/Intel OIDN Denoise' not in menu_text, version
    assert 'Filter/Intel OIDN Denoise' not in menu_text, version
assert not list((root / 'IntelOIDN').rglob('*.ps1'))
assert not list((root / 'IntelOIDN').rglob('python.exe'))
print('Native EXE installation verified:', manifest['supported_nuke'])
