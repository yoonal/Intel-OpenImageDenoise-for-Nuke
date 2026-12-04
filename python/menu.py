import nuke

_ION_UTILITY_EXACT = {
    'n', 'p', 'pref', 'z', 'pz', 'nn', 'vn', 'ng', 'ns', 'dpdu', 'dpdv',
    'id', 'uv', 'st', 'a', 'alpha', 'mask', 'holdout', 'depth', 'normal',
    'motion', 'velocity', 'forward', 'backward',
}
_ION_UTILITY_SUB = (
    'albedo', 'crypto', 'depth', 'normal', 'variance', 'sample', 'opacity',
    'motion', 'velocity',
)


def _ion_is_utility_layer(name):
    low = name.lower()
    if low in _ION_UTILITY_EXACT:
        return True
    return any(sub in low for sub in _ION_UTILITY_SUB)


def _ion_pick_aovs(node):
    try:
        from PySide6 import QtWidgets, QtCore
    except ImportError:
        from PySide2 import QtWidgets, QtCore

    src = node.input(0) or node
    counts = {}
    order = []
    for ch in src.channels():
        layer = 'rgba' if ch in ('red', 'green', 'blue', 'alpha') else ch.split('.', 1)[0]
        if layer not in counts:
            counts[layer] = 0
            order.append(layer)
        counts[layer] += 1

    layers = [l for l in order if counts[l] >= 3 and not _ion_is_utility_layer(l)]
    if not layers:
        nuke.message('No color AOV layers found on input (utility/data layers are skipped).')
        return

    current = {s.strip().lower() for s in (node['aov_list'].value() or '').replace(';', ',').split(',') if s.strip()}

    dlg = QtWidgets.QDialog()
    dlg.setWindowTitle('AOV(s)')
    dlg.setMinimumSize(280, 340)
    layout = QtWidgets.QVBoxLayout(dlg)

    lst = QtWidgets.QListWidget()
    lst.setSelectionMode(QtWidgets.QAbstractItemView.ExtendedSelection)
    for layer in layers:
        item = QtWidgets.QListWidgetItem(layer)
        lst.addItem(item)
        if layer.lower() in current:
            item.setSelected(True)
    layout.addWidget(lst)

    btns = QtWidgets.QDialogButtonBox(QtWidgets.QDialogButtonBox.Ok | QtWidgets.QDialogButtonBox.Cancel)
    btns.accepted.connect(dlg.accept)
    btns.rejected.connect(dlg.reject)
    layout.addWidget(btns)

    exec_fn = getattr(dlg, 'exec', None) or getattr(dlg, 'exec_')
    if exec_fn():
        selected = [lst.item(i).text() for i in range(lst.count()) if lst.item(i).isSelected()]
        if selected:
            node['aov_list'].setValue(', '.join(selected))
            node['aov_mode'].setValue('Selected AOV(s)')


nuke._intel_oidn_pick_aovs = _ion_pick_aovs
nuke.menu('Nodes').addCommand('Custom/Intel OIDN Denoise', 'nuke.createNode("IntelOIDNDenoise")', icon='IntelOIDN.png')
nuke.menu('Nodes').addCommand('Filter/Intel OIDN Denoise', 'nuke.createNode("IntelOIDNDenoise")', icon='IntelOIDN.png')
