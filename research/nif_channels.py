"""READ-ONLY: map every controlled block of the NiControllerSequence to its target and dump its
keyframe data, recording the absolute file offset of every key VALUE (so a later in-place patch
knows exactly which bytes it may touch). Usage: python -I nif_channels.py <nif> <research_dir> [--json out.json]"""
import json, struct, sys
sys.path.insert(0, sys.argv[2])
from nif_seq import blocks

b, BL, S = blocks(sys.argv[1])
TYPE = {bi: t for bi, t, _, _ in BL}
OFF = {bi: o for bi, _, o, _ in BL}
SIZE = {bi: s for bi, _, _, s in BL}
s = lambda k: S[k] if 0 <= k < len(S) else None

def keygroup(j, ncomp):
    """KeyGroup<T>; returns (keys, end). keys: list of dict(time, value(s), value_off, interp)."""
    n = struct.unpack_from('<I', b, j)[0]; j += 4
    keys = []
    if n == 0:
        return keys, j
    kt = struct.unpack_from('<I', b, j)[0]; j += 4
    for _ in range(n):
        t = struct.unpack_from('<f', b, j)[0]
        voff = j + 4
        v = struct.unpack_from(f'<{ncomp}f', b, voff)
        j = voff + 4 * ncomp
        if kt == 2:   j += 8 * ncomp          # quadratic: forward + backward tangents
        elif kt == 3: j += 12                 # TBC
        keys.append({'t': round(t, 4), 'v': [round(x, 4) for x in v], 'off': voff, 'interp': kt})
    return keys, j

def data_block(bi):
    t, j = TYPE[bi], OFF[bi]
    if t == 'NiFloatData':
        k, end = keygroup(j, 1); return {'float': k, 'end': end}
    if t == 'NiPosData':
        k, end = keygroup(j, 3); return {'pos': k, 'end': end}
    if t == 'NiBoolData':
        n, kt = struct.unpack_from('<II', b, j); j += 8
        ks = []
        for _ in range(n):
            tm = struct.unpack_from('<f', b, j)[0]
            ks.append({'t': round(tm, 4), 'v': [b[j + 4]], 'off': j + 4, 'interp': kt}); j += 5
        return {'bool': ks, 'end': j}
    if t == 'NiTransformData':
        out = {}
        nrot = struct.unpack_from('<I', b, j)[0]; j += 4
        if nrot:
            rt = struct.unpack_from('<I', b, j)[0]; j += 4
            if rt == 4:  # XYZ rotation: three float keygroups
                j += 0
                out['rotXYZ'] = []
                for _ in range(3):
                    k, j = keygroup(j, 1); out['rotXYZ'].append(k)
            else:
                ks = []
                for _ in range(nrot):
                    tm = struct.unpack_from('<f', b, j)[0]
                    q = struct.unpack_from('<4f', b, j + 4)
                    ks.append({'t': round(tm, 4), 'v': [round(x, 4) for x in q], 'off': j + 4, 'interp': rt})
                    j += 20 + (12 if rt == 3 else 0)
                out['rotQ'] = ks
        out['trans'], j = keygroup(j, 3)
        out['scale'], j = keygroup(j, 1)
        out['end'] = j
        return out
    return {'?': t}

def interp(bi):
    t, j = TYPE[bi], OFF[bi]
    if t == 'NiFloatInterpolator':     v, d = struct.unpack_from('<fi', b, j); return t, d
    if t == 'NiPoint3Interpolator':    d = struct.unpack_from('<i', b, j + 12)[0]; return t, d
    if t == 'NiBoolInterpolator':      d = struct.unpack_from('<i', b, j + 1)[0]; return t, d
    if t == 'NiTransformInterpolator': d = struct.unpack_from('<i', b, j + 32)[0]; return t, d
    return t, -1

report = []
for bi, t, off, size in BL:
    if t != 'NiControllerSequence':
        continue
    j = off
    name, ncb, _ = struct.unpack_from('<III', b, j); j += 12
    seq_hdr = j + 29 * ncb
    report.append({'sequence': s(name), 'cycle_off': seq_hdr + 8, 'start_off': seq_hdr + 16,
                   'stop_off': seq_hdr + 20, 'textkey_ref': struct.unpack_from('<i', b, seq_hdr + 4)[0]})
    for _ in range(ncb):
        ip, ctl, pri, node, prop, ctype, cid, iid = struct.unpack_from('<iiBIIIII', b, j); j += 29
        it, dref = interp(ip) if ip >= 0 else ('none', -1)
        ent = {'node': s(node), 'prop': s(prop), 'ctrl': s(ctype), 'ctrlID': s(cid), 'interpID': s(iid),
               'interp': f'{it}#{ip}', 'data': f'{TYPE.get(dref)}#{dref}' if dref >= 0 else None}
        if dref >= 0:
            ent['keys'] = data_block(dref)
        report.append(ent)

for e in report:
    if 'sequence' in e:
        print('SEQUENCE', e); continue
    head = f"{e['node']:<16} {str(e['prop']):<26} {str(e['ctrl']):<40} id={e['ctrlID']!s:<4} {e['interp']:<28} {e['data']}"
    print(head)
    k = e.get('keys') or {}
    for kind in ('float', 'pos', 'bool', 'rotQ', 'trans', 'scale'):
        if k.get(kind):
            print(f"      {kind}: " + ', '.join(f"{x['t']}:{x['v'] if len(x['v'])>1 else x['v'][0]}" for x in k[kind]) + f"  (interp {k[kind][0]['interp']})")
    if k.get('rotXYZ'):
        for ax, kk in zip('XYZ', k['rotXYZ']):
            if kk: print(f"      rot{ax}: " + ', '.join(f"{x['t']}:{x['v'][0]}" for x in kk))
if '--json' in sys.argv:
    json.dump(report, open(sys.argv[sys.argv.index('--json') + 1], 'w'), indent=1)
