"""Derive a persistent, looping portal NIF from vanilla meshes\\magic\\SummonTargetFX.nif.

The vanilla NIF is a 3.5 s one-shot (mIdle, cycle CLAMP): the portal opens, fires PlaceActor,
closes. This script rewrites ONLY fixed-size VALUES in place -- no block, size, link or
string-table change -- so the result has exactly the vanilla structure:

  * mIdle cycle type CLAMP -> LOOP (vanilla precedent: mg07labyrinthianlightbeam.nif,
    da09crystallightbeam01.nif are placed persistent effects using IdleOnLoad.hkx + LOOP mIdle)
  * every fade / colour / scale / translation / visibility channel is frozen at its value at
    FREEZE_T (portal fully open), with quadratic tangents zeroed so held values cannot wobble
  * UV-scroll channels (effect-shader controller ids 6/8, lighting-shader id 22) stay linear
    ramps over the full loop, with the end value rounded to a whole number of texture repeats
    so the wrap at 3.5 s -> 0 s is seamless; their controllers are set to LOOP over 0-3.5 s
  * the sound / PlaceActor / EndAnim text keys are re-pointed at an inert string so the
    open/close sounds do not replay every loop
  * optional --tint: re-points the effect gradient textures at same-length tinted copies and
    scales the colour-controller keys (see make_tint_textures.py)

  * optional --hide NODE (repeatable): that node's visibility keys are held at 0 and its scale keys
    at 0, so it never draws (the portal *disc* variant hides the orb, Sphere04, leaving the dark
    disc, swirl lines and wisps of the vanilla summon portal)

Usage: python -I make_loop_nif.py <vanilla.nif> <out.nif> [--freeze 1.5] [--tint blue|orange] [--hide Sphere04]
"""
import argparse, struct, sys

CYCLE_LOOP = 0
FREEZE_T = 1.5
SCROLL_IDS = {('BSEffectShaderPropertyFloatController', '6'),   # U offset
              ('BSEffectShaderPropertyFloatController', '8'),   # V offset
              ('BSLightingShaderPropertyFloatController', '22')}  # V offset
SILENCE_KEYS = {'SoundPlay.MAGConjurePortal', 'SoundPlay.NPCConjurePortalOpen2DSD',
                'SoundPlay.NPCConjurePortalClose2DSD', 'PlaceActor', 'EndAnim'}
INERT_STRING = 'Omni01'   # an existing node name in the string table; not an animation event

# Gradient textures and their same-length tinted replacements (length must match exactly:
# the path is a sized string inside BSEffectShaderProperty, and we never resize blocks).
TINT_TEXTURES = {
    'blue':   {'GradSummonBurst': 'PSBlueSumBurst_', 'GradSummonDepth': 'PSBlueSumDepth_',
               'GradSummonEdge': 'PSBlueSumEdge_', 'GradVioBright': 'PSBlueBright_'},
    'orange': {'GradSummonBurst': 'PSOrngSumBurst_', 'GradSummonDepth': 'PSOrngSumDepth_',
               'GradSummonEdge': 'PSOrngSumEdge_', 'GradVioBright': 'PSOrngBright_'},
}


class Nif:
    def __init__(self, path):
        self.b = bytearray(open(path, 'rb').read())
        b = self.b
        i = b.index(b'\n') + 1
        ver, _endian, self.user, n, self.bsver = struct.unpack_from('<IBIII', b, i); i += 17
        if ver != 0x14020007 or self.bsver != 100:
            sys.exit(f'not an SSE NIF (ver {ver:#x}, bsver {self.bsver})')
        for _ in range(3):
            i += 1 + b[i]
        nt = struct.unpack_from('<H', b, i)[0]; i += 2
        types = []
        for _ in range(nt):
            ln = struct.unpack_from('<I', b, i)[0]; i += 4
            types.append(b[i:i + ln].decode()); i += ln
        tidx = struct.unpack_from(f'<{n}H', b, i); i += 2 * n
        self.sizes = list(struct.unpack_from(f'<{n}I', b, i)); i += 4 * n
        ns, _ = struct.unpack_from('<II', b, i); i += 8
        self.strings = []
        for _ in range(ns):
            ln = struct.unpack_from('<I', b, i)[0]; i += 4
            self.strings.append(b[i:i + ln].decode('cp1252')); i += ln
        ng = struct.unpack_from('<I', b, i)[0]; i += 4 + 4 * ng
        self.type, self.off = {}, {}
        for bi in range(n):
            self.type[bi] = types[tidx[bi]]
            self.off[bi] = i
            i += self.sizes[bi]
        nroots = struct.unpack_from('<I', b, i)[0] if i + 4 <= len(b) else -1   # footer
        if nroots < 0 or i + 4 + 4 * nroots != len(b):
            sys.exit(f'block walk ended at {i}, footer does not account for the remaining '
                     f'{len(b) - i} bytes -- refusing to patch')

    def s(self, k):
        return self.strings[k] if 0 <= k < len(self.strings) else None

    # --- little helpers that only ever overwrite bytes in place ------------------------
    def f(self, off):        return struct.unpack_from('<f', self.b, off)[0]
    def setf(self, off, v):  struct.pack_into('<f', self.b, off, v)
    def u32(self, off):      return struct.unpack_from('<I', self.b, off)[0]
    def setu32(self, off, v): struct.pack_into('<I', self.b, off, v)

    def keygroup(self, j, ncomp):
        """Return (keys, end, interp). key = dict(t, v(list), voff, tan_off or None)."""
        n = self.u32(j); j += 4
        if n == 0:
            return [], j, None
        kt = self.u32(j); j += 4
        keys = []
        for _ in range(n):
            t = self.f(j)
            voff = j + 4
            v = list(struct.unpack_from(f'<{ncomp}f', self.b, voff))
            j = voff + 4 * ncomp
            tan = None
            if kt == 2:
                tan = j; j += 8 * ncomp
            elif kt == 3:
                j += 12
            elif kt not in (1, 5):
                sys.exit(f'unsupported key type {kt}')
            keys.append({'t': t, 'v': v, 'voff': voff, 'tan': tan, 'n': ncomp})
        return keys, j, kt


def value_at(keys, t):
    """Piecewise-linear evaluation (good enough to pick a held 'look')."""
    if t <= keys[0]['t']:
        return keys[0]['v']
    for a, c in zip(keys, keys[1:]):
        if a['t'] <= t <= c['t']:
            w = 0 if c['t'] == a['t'] else (t - a['t']) / (c['t'] - a['t'])
            return [x + (y - x) * w for x, y in zip(a['v'], c['v'])]
    return keys[-1]['v']


def hold(nif, keys, value, log, label):
    for k in keys:
        for c in range(k['n']):
            nif.setf(k['voff'] + 4 * c, value[c])
        if k['tan'] is not None:
            for c in range(2 * k['n']):
                nif.setf(k['tan'] + 4 * c, 0.0)
    log.append(f'  hold   {label:<52} = {[round(x, 3) for x in value]} ({len(keys)} keys)')


def linear_ramp(nif, keys, t0, t1, v0, v1, log, label):
    span = t1 - t0
    slope = (v1 - v0) / span
    for i, k in enumerate(keys):
        nif.setf(k['voff'], v0 + slope * (k['t'] - t0))
        if k['tan'] is not None:
            # Gamebryo quadratic tangents are per-segment (normalised): derivative * segment length
            fwd = slope * ((keys[i + 1]['t'] - k['t']) if i + 1 < len(keys) else (k['t'] - keys[i - 1]['t']))
            bwd = slope * ((k['t'] - keys[i - 1]['t']) if i > 0 else (keys[1]['t'] - k['t']))
            nif.setf(k['tan'], fwd)
            nif.setf(k['tan'] + 4, bwd)
    log.append(f'  scroll {label:<52} {v0:+.3f} -> {v1:+.3f} over {span:.3f}s')


def loop_controller(nif, ctl, start, stop, log, label):
    """The controller has its OWN cycle type and time range on top of the sequence's. Vanilla
    SummonTargetFX scroll controllers are CLAMP 0-3.333 s, so inside a 3.5 s LOOP sequence they
    freeze for the last 0.167 s and then snap back (seen in game as a pause-and-reverse). The
    vanilla looping beams (mg07labyrinthianlightbeam, da09crystallightbeam01) use flags 0x68
    (cycle LOOP) with start/stop equal to the sequence span. Layout: next(i32) flags(u16)
    frequency phase start stop (f32)."""
    o = nif.off[ctl]
    flags = struct.unpack_from('<H', nif.b, o + 4)[0]
    new_flags = flags & ~0x6   # cycle-type bits 1-2 -> 0 (LOOP)
    struct.pack_into('<H', nif.b, o + 4, new_flags)
    old = (nif.f(o + 14), nif.f(o + 18))
    nif.setf(o + 14, start)
    nif.setf(o + 18, stop)
    log.append(f'  ctlr   {label:<52} flags {flags:#x}->{new_flags:#x}, range {old[0]:.3f}-{old[1]:.3f} -> {start:.3f}-{stop:.3f}')


def interp_data(nif, ip):
    t, j = nif.type[ip], nif.off[ip]
    return {'NiFloatInterpolator': lambda: struct.unpack_from('<i', nif.b, j + 4)[0],
            'NiPoint3Interpolator': lambda: struct.unpack_from('<i', nif.b, j + 12)[0],
            'NiBoolInterpolator': lambda: struct.unpack_from('<i', nif.b, j + 1)[0],
            'NiTransformInterpolator': lambda: struct.unpack_from('<i', nif.b, j + 32)[0],
            }.get(t, lambda: -1)()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('src'); ap.add_argument('dst')
    ap.add_argument('--freeze', type=float, default=FREEZE_T)
    ap.add_argument('--tint', choices=sorted(TINT_TEXTURES))
    ap.add_argument('--hide', action='append', default=[], metavar='NODE')
    a = ap.parse_args()

    nif = Nif(a.src)
    size0, sizes0 = len(nif.b), list(nif.sizes)
    log = []
    seqs = [bi for bi, t in nif.type.items() if t == 'NiControllerSequence']
    if len(seqs) != 1:
        sys.exit(f'expected exactly one NiControllerSequence, found {len(seqs)}')
    sq = nif.off[seqs[0]]
    name, ncb, _ = struct.unpack_from('<III', nif.b, sq)
    hdr = sq + 12 + 29 * ncb
    tk_ref = struct.unpack_from('<i', nif.b, hdr + 4)[0]
    start, stop = nif.f(hdr + 16), nif.f(hdr + 20)
    if nif.s(name) != 'mIdle':
        sys.exit(f'sequence is {nif.s(name)!r}, expected mIdle')
    log.append(f'sequence mIdle: cycle {nif.u32(hdr + 8)} -> {CYCLE_LOOP}, span {start}-{stop}s, freeze at {a.freeze}s')
    nif.setu32(hdr + 8, CYCLE_LOOP)

    j = sq + 12
    for _ in range(ncb):
        ip, _ctl, _pri, node, _prop, ctype, cid, _iid = struct.unpack_from('<iiBIIIII', nif.b, j); j += 29
        if ip < 0:
            continue
        d = interp_data(nif, ip)
        label = f"{nif.s(node)}/{nif.s(ctype)}#{nif.s(cid)}"
        dt, do = nif.type[d], nif.off[d]
        hidden = nif.s(node) in a.hide
        if dt == 'NiBoolData':
            n = nif.u32(do)
            for k in range(n):
                nif.b[do + 8 + k * 5 + 4] = 0 if hidden else 1
            log.append(f'  vis    {label:<52} = {"never" if hidden else "always"} visible ({n} keys)')
        elif dt in ('NiFloatData', 'NiPosData'):
            keys, _, _ = nif.keygroup(do, 1 if dt == 'NiFloatData' else 3)
            if (nif.s(ctype), nif.s(cid)) in SCROLL_IDS:
                v0 = keys[0]['v'][0]
                end = keys[-1]['v'][0] - v0
                whole = float(round(end)) or (1.0 if end > 0 else -1.0)
                linear_ramp(nif, keys, start, stop, v0, v0 + whole, log, label)
                loop_controller(nif, _ctl, start, stop, log, label)
            else:
                hold(nif, keys, value_at(keys, a.freeze), log, label)
        elif dt == 'NiTransformData':
            p = do
            nrot = nif.u32(p); p += 4
            if nrot:
                sys.exit(f'{label}: rotation keys present -- not handled, refusing to guess')
            tr, p, _ = nif.keygroup(p, 3)
            sc, p, _ = nif.keygroup(p, 1)
            if tr: hold(nif, tr, value_at(tr, a.freeze), log, label + ' translation')
            if sc: hold(nif, sc, [0.0] if hidden else value_at(sc, a.freeze), log, label + ' scale')
        else:
            sys.exit(f'{label}: unhandled data block {dt}')

    # Text keys: silence sounds / summon events (re-point the string index; size unchanged).
    inert = nif.strings.index(INERT_STRING)
    tko = nif.off[tk_ref]
    n = nif.u32(tko + 4)
    for k in range(n):
        so = tko + 8 + k * 8 + 4
        if nif.s(nif.u32(so)) in SILENCE_KEYS:
            log.append(f'  textkey t={nif.f(so - 4):.3f} {nif.s(nif.u32(so))!r} -> {INERT_STRING!r}')
            nif.setu32(so, inert)

    if a.tint:
        for old, new in TINT_TEXTURES[a.tint].items():
            assert len(old) == len(new), (old, new)
            cnt = nif.b.count(old.encode())
            nif.b[:] = nif.b.replace(old.encode(), new.encode())
            log.append(f'  tint   texture {old} -> {new} ({cnt} refs)')

    missing = [h for h in a.hide if h not in nif.strings]
    if missing:
        sys.exit(f'--hide: no node named {missing}')

    if len(nif.b) != size0:
        sys.exit('INTERNAL: file size changed -- not writing')
    check = Nif.__new__(Nif)
    open(a.dst, 'wb').write(nif.b)
    check.__init__(a.dst)
    if check.sizes != sizes0:
        sys.exit('INTERNAL: block sizes changed after write')
    print('\n'.join(log))
    print(f'wrote {a.dst} ({len(nif.b)} bytes, {len(sizes0)} blocks, structure identical to source)')


if __name__ == '__main__':
    main()
