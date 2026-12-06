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


def _ion_find_upstream_read_file(node, max_hops=16):
    cur = node.input(0)
    hops = 0
    while cur is not None and hops < max_hops:
        if cur.Class() == 'Read' and 'file' in cur.knobs():
            val = cur['file'].value()
            if val:
                return val
        cur = cur.input(0)
        hops += 1
    return ''


def _ion_suggest_exr_path(src_path):
    import os
    import re
    if not src_path:
        return ''
    norm = src_path.replace('\\', '/')
    directory, filename = os.path.split(norm)
    stem, _ext = os.path.splitext(filename)
    m = re.search(r'([._-])(#+|%\d*d)$', stem)
    if m:
        base = stem[:m.start()]
        sep = m.group(1)
        pad = m.group(2)
        out_name = f'{base}_denoised{sep}{pad}.exr'
    else:
        out_name = f'{stem}_denoised.####.exr'
    return f'{directory}/{out_name}' if directory else out_name


def _ion_set_enum(knob, candidates):
    if knob is None:
        return
    vals = knob.values() if hasattr(knob, 'values') else []
    for c in candidates:
        if c in vals:
            knob.setValue(c)
            return


def _ion_create_write(node):
    for n in nuke.selectedNodes():
        n.setSelected(False)

    w = nuke.nodes.Write()
    w.setInput(0, node)
    w.setXYpos(node.xpos(), node.ypos() + 80)
    w.setSelected(True)

    w['channels'].setValue('all')
    w['file_type'].setValue('exr')
    _ion_set_enum(w.knob('datatype'), ['32 bit float', '16 bit half'])
    _ion_set_enum(w.knob('compression'), ['Zip (16 scanlines)', 'Zip (1 scanline)', 'ZIPS', 'ZIP'])
    _ion_set_enum(w.knob('metadata'), ['all metadata', 'default metadata and exr/*'])

    suggested = _ion_suggest_exr_path(_ion_find_upstream_read_file(node))
    if suggested:
        w['file'].setValue(suggested)

    nuke.show(w)
    return w


nuke._intel_oidn_pick_aovs = _ion_pick_aovs
nuke._intel_oidn_create_write = _ion_create_write
nuke.menu('Nodes').addCommand('Custom/Intel OIDN Denoise', 'nuke.createNode("IntelOIDNDenoise")', icon='IntelOIDN.png')
nuke.menu('Nodes').addCommand('Filter/Intel OIDN Denoise', 'nuke.createNode("IntelOIDNDenoise")', icon='IntelOIDN.png')
