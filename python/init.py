"""Keep Windows runtime search scoped to this Nuke process, without editing global system PATH."""
import os

if os.name == 'nt':
    _ion_lib = os.path.abspath(os.path.join(os.path.dirname(__file__), 'lib'))
    if os.path.isdir(_ion_lib):
        _ion_paths = [p for p in os.environ.get('PATH', '').split(os.pathsep) if p]
        if not any(os.path.normcase(p) == os.path.normcase(_ion_lib) for p in _ion_paths):
            os.environ['PATH'] = os.pathsep.join([_ion_lib] + _ion_paths)
        if hasattr(os, 'add_dll_directory'):
            _ion_dll_directory = os.add_dll_directory(_ion_lib)
