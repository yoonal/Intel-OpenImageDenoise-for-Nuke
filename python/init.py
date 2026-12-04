"""Keep Windows runtime search scoped to this plugin, without editing global PATH."""
import os
if os.name == 'nt' and hasattr(os, 'add_dll_directory'):
    _ion_dll_directory = os.add_dll_directory(os.path.join(os.path.dirname(__file__), 'lib'))
