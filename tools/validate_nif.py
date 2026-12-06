"""Independent parse gate (PyNifly / nifly -- NOT the parser that wrote the file).

Reads a reference NIF and a derived NIF and checks that:
  * both parse, with identical node names, shape names, and controlled-block lists
  * mIdle is LOOP in the derived file (CLAMP in vanilla)
  * no sound/summon text keys survive in the derived file
  * every float channel's key times are unchanged (only values may differ)
Exit 0 = pass, 1 = fail.

Usage: python -I validate_nif.py <toolkit_root> <reference.nif> <derived.nif>
"""
import os, sys

root, ref_path, out_path = sys.argv[1:4]
sys.path.insert(0, os.path.join(root, 'tools', 'pynifly', 'io_scene_nifly'))
from pyn import pynifly  # noqa: E402
pynifly.NifFile.Load(os.path.join(root, 'tools', 'pynifly', 'io_scene_nifly', 'pyn', 'NiflyDLL.dll'))

fails = []

def summary(path):
    nf = pynifly.NifFile(path)
    root_node = nf.rootNode
    cm = root_node.controller
    seqs = cm.sequences
    out = {'nodes': sorted(nf.nodes.keys()), 'shapes': sorted(s.name for s in nf.shapes), 'seq': {}}
    for name, sq in seqs.items():
        blocks = []
        for cb in sq.controlled_blocks:
            ip = cb.interpolator
            times = None
            data = getattr(ip, 'data', None) if ip is not None else None
            if data is not None and type(data).__name__ == 'NiFloatData':
                times = [round(k.time, 4) for k in data.keys]
                vals = [round(k.value, 4) for k in data.keys]
            else:
                vals = None
            blocks.append((cb.node_name, cb.controller_type, type(ip).__name__ if ip else None, times, vals))
        tk = sq.text_key_data.keys if sq.properties.textKeyID != pynifly.NODEID_NONE else []
        out['seq'][name] = {'cycle': sq.properties.cycleType, 'start': sq.properties.startTime,
                            'stop': sq.properties.stopTime, 'blocks': blocks, 'textkeys': tk}
    return out

ref, out = summary(ref_path), summary(out_path)
print(f'reference: {len(ref["nodes"])} nodes, {len(ref["shapes"])} shapes, sequences {list(ref["seq"])}')
print(f'derived  : {len(out["nodes"])} nodes, {len(out["shapes"])} shapes, sequences {list(out["seq"])}')

if ref['nodes'] != out['nodes']: fails.append('node list differs')
if ref['shapes'] != out['shapes']: fails.append('shape list differs')
if list(ref['seq']) != list(out['seq']): fails.append('sequence list differs')

rs, os_ = ref['seq'].get('mIdle'), out['seq'].get('mIdle')
if not os_:
    fails.append('derived file has no mIdle')
else:
    print(f'mIdle cycle: reference={rs["cycle"]} derived={os_["cycle"]} (0=LOOP, 2=CLAMP); '
          f'span {os_["start"]}-{os_["stop"]}s')
    if os_['cycle'] != 0: fails.append('derived mIdle is not LOOP')
    if len(rs['blocks']) != len(os_['blocks']): fails.append('controlled block count differs')
    changed = 0
    for a, b in zip(rs['blocks'], os_['blocks']):
        if a[:3] != b[:3]: fails.append(f'controlled block identity differs: {a[:3]} vs {b[:3]}')
        if a[3] != b[3]: fails.append(f'key times differ on {a[0]}/{a[1]}')
        if a[4] != b[4]: changed += 1
    print(f'float channels with changed values: {changed} (key times identical on all)')
    print('derived text keys:', os_['textkeys'])
    bad = [v for _, v in os_['textkeys'] if v.startswith('SoundPlay') or v in ('PlaceActor', 'EndAnim')]
    if bad: fails.append(f'sound/summon text keys survive: {bad}')

# Texture references: anything that is not a vanilla path must ship in this mod's data/textures.
import re  # noqa: E402
data_root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(out_path))))  # .../data
raw = open(out_path, 'rb').read()
for t in sorted(set(m.decode() for m in re.findall(rb'textures[\w\\/.-]+\.dds', raw, re.I))):
    rel = t.replace(chr(92), '/').split('/', 1)[1]
    shipped = os.path.exists(os.path.join(data_root, 'textures', rel))
    ours = re.search(r'PS(Blue|Orng)', t) is not None
    print(f'  texture {"SHIPPED" if shipped else ("vanilla" if not ours else "MISSING")}: {t}')
    if ours and not shipped:
        fails.append(f'tinted texture not shipped: {t}')

if fails:
    print('FAIL:\n  ' + '\n  '.join(fails)); sys.exit(1)
print('PASS: derived NIF parses independently and matches the reference structure')
