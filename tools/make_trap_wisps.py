"""Make the Portal Trap wisp effects from the vanilla rune projectiles: the rune's two ground wisp rings, with its
forming animation (mBegin) played BACKWARDS on repeat, so the wisps fall inward instead of surging outward.

Sources (Skyrim - Meshes0/1.bsa): magic\\runefrostprojectile01.nif, dlc02\\effects\\runeashprojectile.nif.
Measured (research/nif_channels.py, 2026-11-20): mBegin is 2.0 s, CLAMP. On WispsGround / WispsGroundOuter it
animates the node scale (1 -> 4.2 inner, 1 -> 1.58 outer), visibility (off at 2.0 s: why a placed copy vanished), and on
their shaders the emissive colour (bright -> almost black), alpha (variable 5: 0 -> 1 -> 0), V offset (variable 8:
0 -> -0.6, the outward flow) and emissive multiple (variable 0).

What this does, in place (same blocks, same sizes, same key counts):
  * hides every other shape and the particle systems (NiAVObject flags bit 0, at the SHAPE level: the NiVisControllers
    drive the parent NODES, so a hidden node would be switched back on);
  * in mBegin, for every channel on the two wisp rings: key times t -> T - t (T = the sequence's stop time), keys put
    back in ascending order, quadratic tangents swapped and negated (forward' = -backward, backward' = -forward);
    visibility keys all set to visible;
  * mBegin's cycle type -> LOOP;
  * the landing sound text key (SoundPlay.MAGRuneImpact) renamed, same length, so it plays nothing.
Alpha is 0 at both ends of mBegin, so the loop restarts invisibly.

Usage: python -I make_trap_wisps.py <extracted meshes dir> <extracted textures root> <mod data dir> [--keep-graph] [Name.nif ...]
  The behaviour graph path (Magic\\BeginLoopEnd.hkx) is renamed (same length, not a real file) unless --keep-graph: with
  the graph and the sound key in place, the wisps played once and stopped in game (2026-11-20); without both, they loop.
Writes <data>/meshes/PortalSpheres/TrapWispsFrost.nif, TrapWispsAsh.nif and their blue palettes under <data>/textures/effects/gradients/.
"""
import os, struct, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'research'))
from nif_seq import blocks  # noqa: E402

# Tint: the wisps are coloured by a greyscale-to-palette strip (palette-colour flag on, emissive grey). Each gets our own
# palette: every texel keeps its brightness (HSV value) and alpha, takes the trap's hue, and at least SAT_MIN saturation
# (the Ash palette is a near-grey brown, nothing to hue-rotate). New paths are the SAME LENGTH as vanilla's (patched in place).
HUE = {'blue': 212 / 360,    # the Mouth: the blue of the blue portal flame (make_tint_textures.py)
       'orange': 28 / 360}   # the Tail: the orange portal's hue (make_tint_textures.py 'orange')
SAT_MIN = 0.55
# Evening out (user 2026-11-20: "a brief flash of brighter blue, the rest much more muted"; screenshots 177-179: dim =
# slate grey-blue, bright = vivid cornflower). The vanilla emissive colour key is GREY and runs 0.036 (almost black) ->
# 0.7 -> 1.0 -> 0.7 over the loop, so most of the loop is dark and the grey washes the palette's blue out. Every key is set
# to one steady BLUE instead (tangents 0), so the wisps fade in and out by their alpha keys only, in one colour.
PALETTE_GAMMA = 0.55            # palette brightness v -> v ** gamma (needs a game restart to show: textures stay cached)
EMISSIVE_RGB = (0.3, 0.4, 0.5)  # steady glow colour. NOTE: halving it from (0.6, 0.8, 1.0) made NO visible difference after a
                                # restart (screenshot 180): with the palette-colour flag the palette sets the colour.
# Brightness: the wisps blend ADDITIVELY (NiAlphaProperty 0x100D: src alpha, dest ONE), so the 8 layered copies add up and
# saturated to near white (screenshot 180, user: "definitely too bright"). What scales a layer's light is its alpha
# (BSEffectShaderPropertyFloatController variable 5, peak 1.0): every alpha key value and tangent x ALPHA_SCALE.
ALPHA_SCALE = 0.575  # user-tuned in game 2026-11-20: 0.4 very dim, 0.5 then +15%; 1.0 saturated


# FLOW (2026-11-20, after the user found the layered shrinking copies "blinking", worse with more copies): the standard
# way to make a seamless vortex is to keep the ring FIXED and scroll a tiling texture in polar UV space (V = radius here:
# inner ring V 0 -> 0.19, outer 0.27 -> 0.73, centre to rim). So, overriding the reversed animation on the two wisp rings:
#   node scale 1.0 throughout (the rings then cover the disc together), alpha FLOW_ALPHA throughout, emissive multiple 1.0,
#   V offset 0 -> +1 (one whole texture tile, so the loop seam is invisible; increasing V = flowing inward), over FLOW_LOOP s.
# Nothing starts or stops, so nothing blinks; the copies the DLL layers just offset the same flow.
FLOW = True
FLOW_LOOP = 2.0     # s per texture tile. TEST 2026-11-20: 4.0 (stretching the 2 s sequence) showed NOTHING in game
FLOW_ALPHA = 0.7    # per copy (soft gradients x0.3: almost invisible) (7 copies, additive). Band-only vertices: 0.15 nothing, 0.3 faint, 0.7 OK; full-area vertices x0.7: way too bright
# Vertex colours (user: "you can only see movement directly around those bright rings"). Each ring is three rows of
# vertices; vanilla: inner and outer rows RGBA 0 (invisible), the middle row white (outer ring) or mostly BLACK (inner
# ring; vertex colours multiply, so black hides the glow). So only a thin band showed the flow. Repainted by the row's
# radius (mesh units, before shape scale): every vertex white, alpha below.
FLOW_VERTEX_ALPHA = {
    # Soft gradients: solid rows made a hard polygon edge at the gap between the rings and lobed blotches (screenshot 184).
    'WispsGround:0': {9.4: 0.5, 20.2: 0.8, 51.6: 0.0},          # rows at r 5.6 / 12 / 31 (node scale 2.0); edge 0: at 0.4 it drew an iris line
    'WispsGroundOuter:0': {25.5: 0.0, 51.2: 0.8, 101.8: 0.0},   # rows at r 20 / 41 / 81 (the rim); inner edge 0.2 left a faint line (screenshot 187)
}
# Node scale per ring. At 1.0 the inner ring ended at r 15.5 and the outer began at r 20: a black ring between them
# (user, 2026-11-20). The inner ring at 1.5 reaches r 23 and overlaps the outer ring's start.
FLOW_NODE_SCALE = {'WispsGround': 2.0, 'WispsGroundOuter': 1.0}  # 1.5 left a soft dark band at the hand-over (screenshot 188)


def repaint_vertices(d, off, alphas):
    """BSTriShape at off: every vertex RGB white, alpha from its row's radius (nearest key). In place."""
    import math
    n_extra, = struct.unpack_from('<I', d, off + 4)
    o = off + 8 + 4 * n_extra + 4 + 4 + 12 + 36 + 4 + 4 + 16 + 4 + 4 + 4
    desc, = struct.unpack_from('<Q', d, o); o += 8
    vsize, coff = (desc & 0xF) * 4, ((desc >> 24) & 0xF) * 4
    assert (desc >> 44) & 0x20, 'no vertex colours'
    ntri, nverts, size = struct.unpack_from('<HHI', d, o); o += 8
    assert size == nverts * vsize + ntri * 6, (ntri, nverts, size)
    for k in range(nverts):
        v = o + k * vsize
        x, y = struct.unpack_from('<2f', d, v)
        r = math.hypot(x, y)
        a = alphas[min(alphas, key=lambda rr: abs(rr - r))]
        d[v + coff:v + coff + 4] = bytes([255, 255, 255, int(a * 255 + 0.5)])
    return nverts


def rewrite_keys(d, j, nc, value_at, tscale):
    """KeyGroup<float x nc> at j: key times x tscale, values = value_at(new time), quadratic tangents 0. In place."""
    n, = struct.unpack_from('<I', d, j)
    if n == 0:
        return j + 4
    kt, = struct.unpack_from('<I', d, j + 4)
    stride = 4 + 4 * nc + (8 * nc if kt == 2 else 0)
    for i in range(n):
        o = j + 8 + i * stride
        t = struct.unpack_from('<f', d, o)[0] * tscale
        struct.pack_into('<f', d, o, t)
        struct.pack_into(f'<{nc}f', d, o + 4, *value_at(t))
        if kt == 2:
            struct.pack_into(f'<{2 * nc}f', d, o + 4 + 4 * nc, *([0.0] * (2 * nc)))
    return j + 8 + n * stride


def flow_channel(d, typ, j, ctrl, cid, T, node=None, flow_dir=1):
    k = FLOW_LOOP / T
    if typ == 'NiTransformData':                       # no rotation keys (asserted in reverse_data)
        j += 4
        n, = struct.unpack_from('<I', d, j)            # translation keys: keep values, rescale times
        if n:
            kt, = struct.unpack_from('<I', d, j + 4)
            stride = 16 + (24 if kt == 2 else 0)
            for i in range(n):
                o = j + 8 + i * stride
                struct.pack_into('<f', d, o, struct.unpack_from('<f', d, o)[0] * k)
            j += 8 + n * stride
        else:
            j += 4
        sc = FLOW_NODE_SCALE.get(node, 1.0)
        rewrite_keys(d, j, 1, lambda t: (sc,), k)     # node scale, fixed per ring
    elif typ == 'NiFloatData' and ctrl == 'BSEffectShaderPropertyFloatController':
        value = {'5': lambda t: (FLOW_ALPHA,), '0': lambda t: (1.0,), '8': lambda t: (flow_dir * t / FLOW_LOOP,)}[cid]  # V: +1 inward (Mouth), -1 outward (Tail)
        rewrite_keys(d, j, 1, value, k)               # alpha / emissive multiple / V offset
    elif typ == 'NiPosData':                           # emissive colour: already steady, rescale times only
        rewrite_keys(d, j, 3, lambda t: EMISSIVE_RGB, k)
    elif typ == 'NiBoolData':
        n, _kt = struct.unpack_from('<II', d, j)
        for i in range(n):
            o = j + 8 + i * 5
            struct.pack_into('<f', d, o, struct.unpack_from('<f', d, o)[0] * k)


def scale_floats(d, j, k):
    """Multiply every value (and quadratic tangent) of a NiFloatData KeyGroup<float> by k, in place."""
    n, = struct.unpack_from('<I', d, j)
    if n == 0:
        return
    kt, = struct.unpack_from('<I', d, j + 4)
    stride = 4 + 4 + (8 if kt == 2 else 0)
    for i in range(n):
        o = j + 8 + i * stride + 4
        cnt = 3 if kt == 2 else 1
        struct.pack_into(f'<{cnt}f', d, o, *[x * k for x in struct.unpack_from(f'<{cnt}f', d, o)])


def set_colour(d, j, rgb):
    """Every key of a NiPosData KeyGroup<Vec3> (an emissive colour) -> rgb, quadratic tangents -> 0, in place."""
    n, = struct.unpack_from('<I', d, j)
    if n == 0:
        return
    kt, = struct.unpack_from('<I', d, j + 4)
    stride = 4 + 12 + (24 if kt == 2 else 0)
    for i in range(n):
        o = j + 8 + i * stride + 4
        struct.pack_into('<3f', d, o, *rgb)
        if kt == 2:
            struct.pack_into('<6f', d, o + 12, *([0.0] * 6))

PALETTES = {  # out NIF: (vanilla path in the NIF, vanilla file under the extracted textures root, our path)
    'TrapWispsFrost.nif': (b'textures\\effects\\gradients\\GradFrostRune.dds', 'textures/effects/gradients/gradfrostrune.dds',
                           b'textures\\effects\\gradients\\PSBlueWispFro.dds'),
    'TrapWispsAsh.nif': (b'textures\\dlc02\\effects\\gradients\\SteamThin_ash.dds', 'textures/dlc02/effects/gradients/steamthin_ash.dds',
                         b'textures\\effects\\gradients\\PSBlueWispAshPalett.dds'),
    # The Tail (2026-11-28): the same Frost wisps, orange palette, flowing OUTWARD (V offset 0 -> -1).
    'TrapWispsTail.nif': (b'textures\\effects\\gradients\\GradFrostRune.dds', 'textures/effects/gradients/gradfrostrune.dds',
                          b'textures\\effects\\gradients\\PSOrngWispFro.dds'),
}


def tint_palette(src, dst, hue):
    import colorsys
    from PIL import Image
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from make_tint_textures import write_bgra_dds
    img = Image.open(src).convert('RGBA')
    px = []
    for r, g, b_, a in img.get_flattened_data() if hasattr(img, "get_flattened_data") else img.getdata():
        _h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b_ / 255)
        r2, g2, b2 = colorsys.hsv_to_rgb(hue, max(s, SAT_MIN), v ** PALETTE_GAMMA)
        px.append((round(r2 * 255), round(g2 * 255), round(b2 * 255), a))
    out = Image.new('RGBA', img.size)
    out.putdata(px)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    write_bgra_dds(out, dst)

SOURCES = {'TrapWispsFrost.nif': 'magic/runefrostprojectile01.nif', 'TrapWispsAsh.nif': 'dlc02/effects/runeashprojectile.nif',
           'TrapWispsTail.nif': 'magic/runefrostprojectile01.nif'}
HUE_OF = {'TrapWispsTail.nif': 'orange'}   # default blue
FLOW_DIR = {'TrapWispsTail.nif': -1}       # default +1 (inward)
WISP_NODES = {'WispsGround', 'WispsGroundOuter'}
WISP_SHAPES = {'WispsGround:0', 'WispsGroundOuter:0'}
GRAPH, NO_GRAPH = b'Magic\\BeginLoopEnd.hkx', b'Magic\\BeginLoopEnd.off'
SOUND, NO_SOUND = b'SoundPlay.MAGRuneImpact', b'NoSoundXX.MAGRuneImpact'  # the landing sound: a text key at mBegin's start
SHAPE_TYPES = ('BSTriShape', 'NiParticleSystem', 'BSStripParticleSystem')
LEAVE = ('EditorMarker', 'C_RuneTrigger:0')


def avflags_off(d, off):
    n_extra, = struct.unpack_from('<I', d, off + 4)
    return off + 8 + 4 * n_extra + 4


def reverse_keygroup(d, j, nc, T):
    """Reverse a KeyGroup<float x nc> at j in place. Returns (end offset, key count)."""
    n, = struct.unpack_from('<I', d, j); j += 4
    if n == 0:
        return j, 0
    kt, = struct.unpack_from('<I', d, j); j += 4
    assert kt in (1, 2, 5), f'key type {kt} not handled'
    stride = 4 + 4 * nc + (8 * nc if kt == 2 else 0)
    keys = []
    for i in range(n):
        o = j + i * stride
        t, = struct.unpack_from('<f', d, o)
        v = struct.unpack_from(f'<{nc}f', d, o + 4)
        fw = struct.unpack_from(f'<{nc}f', d, o + 4 + 4 * nc) if kt == 2 else None
        bw = struct.unpack_from(f'<{nc}f', d, o + 4 + 8 * nc) if kt == 2 else None
        keys.append((t, v, fw, bw))
    for i, (t, v, fw, bw) in enumerate(reversed(keys)):
        o = j + i * stride
        struct.pack_into('<f', d, o, T - t)
        struct.pack_into(f'<{nc}f', d, o + 4, *v)
        if kt == 2:
            struct.pack_into(f'<{nc}f', d, o + 4 + 4 * nc, *[-x for x in bw])
            struct.pack_into(f'<{nc}f', d, o + 4 + 8 * nc, *[-x for x in fw])
    return j + n * stride, n


def reverse_data(d, typ, j, T):
    if typ == 'NiFloatData':
        return reverse_keygroup(d, j, 1, T)[1]
    if typ == 'NiPosData':
        return reverse_keygroup(d, j, 3, T)[1]
    if typ == 'NiBoolData':
        n, _kt = struct.unpack_from('<II', d, j); j += 8
        for i in range(n):
            d[j + i * 5 + 4] = 1                      # visible throughout
        return n
    if typ == 'NiTransformData':
        nrot, = struct.unpack_from('<I', d, j)
        assert nrot == 0, 'rotation keys not handled'
        j += 4
        j, a = reverse_keygroup(d, j, 3, T)          # translation
        j, b_ = reverse_keygroup(d, j, 1, T)         # scale
        return a + b_
    raise AssertionError(typ)


def data_ref(d, typ, off):
    if typ == 'NiFloatInterpolator':
        return struct.unpack_from('<i', d, off + 4)[0]
    if typ == 'NiPoint3Interpolator':
        return struct.unpack_from('<i', d, off + 12)[0]
    if typ == 'NiBoolInterpolator':
        return struct.unpack_from('<i', d, off + 1)[0]
    if typ == 'NiTransformInterpolator':
        return struct.unpack_from('<i', d, off + 32)[0]
    return -1


def build(src, dst, no_graph, palette=None, flow_dir=1):
    b, BL, S = blocks(src)
    d = bytearray(b)
    TYPE = {bi: t for bi, t, _, _ in BL}
    OFF = {bi: o for bi, _, o, _ in BL}
    s = lambda k: S[k] if 0 <= k < len(S) else None
    hidden = []
    for bi, t, off, _ in BL:
        if t not in SHAPE_TYPES:
            continue
        name = s(struct.unpack_from('<i', d, off)[0])
        if name in WISP_SHAPES or name in LEAVE:
            continue
        fo = avflags_off(d, off)
        struct.pack_into('<I', d, fo, struct.unpack_from('<I', d, fo)[0] | 1)
        hidden.append(name or t)
    done = 0
    for bi, t, off, _ in BL:
        if t != 'NiControllerSequence' or s(struct.unpack_from('<I', d, off)[0]) != 'mBegin':
            continue
        name, ncb, _ = struct.unpack_from('<III', d, off)
        j = off + 12
        hdr = j + 29 * ncb
        T, = struct.unpack_from('<f', d, hdr + 20)
        for _ in range(ncb):
            ip, _ctl, _pri, node, prop, _ct, _cid, _iid = struct.unpack_from('<iiBIIIII', d, j); j += 29
            if s(node) not in WISP_NODES | WISP_SHAPES or ip < 0:
                continue
            dr = data_ref(d, TYPE[ip], OFF[ip])
            if dr >= 0:
                done += reverse_data(d, TYPE[dr], OFF[dr], T)
                if s(_ct) == 'BSEffectShaderPropertyColorController' and TYPE[dr] == 'NiPosData':
                    set_colour(d, OFF[dr], EMISSIVE_RGB)
                if s(_ct) == 'BSEffectShaderPropertyFloatController' and s(_cid) == '5' and TYPE[dr] == 'NiFloatData':
                    scale_floats(d, OFF[dr], ALPHA_SCALE)  # variable 5 = alpha (the controller ID string)
                if FLOW:
                    flow_channel(d, TYPE[dr], OFF[dr], s(_ct), s(_cid), T, s(node), flow_dir)
        struct.pack_into('<I', d, hdr + 8, 0)          # cycle type LOOP
        if FLOW:
            struct.pack_into('<f', d, hdr + 20, FLOW_LOOP)  # stop time: every wisp channel's key times were scaled to it
    if FLOW:
        for bi, t, off, _ in BL:
            if t == 'BSTriShape' and s(struct.unpack_from('<i', d, off)[0]) in FLOW_VERTEX_ALPHA:
                repaint_vertices(d, off, FLOW_VERTEX_ALPHA[s(struct.unpack_from('<i', d, off)[0])])
    i = d.find(SOUND)                                  # every loop would replay it (user: "an extra sound")
    assert i > 0 and len(SOUND) == len(NO_SOUND)
    d[i:i + len(SOUND)] = NO_SOUND
    graph = 'kept'
    if no_graph:
        i = d.find(GRAPH)
        assert i > 0 and len(GRAPH) == len(NO_GRAPH)
        d[i:i + len(GRAPH)] = NO_GRAPH
        graph = 'renamed'
    if palette:
        old, new = palette
        assert len(old) == len(new) and d.count(old) >= 2, (old, d.count(old))  # each ring's shader (hidden parts may share it)
        d[:] = d.replace(old, new)
    open(dst, 'wb').write(d)
    print(f'{os.path.basename(dst)}: {done} keys reversed in mBegin (LOOP), landing sound key renamed, behaviour graph {graph}; hidden {hidden}')


def main(src_dir, tex_src_root, data_dir, *flags):
    """src_dir: extracted vanilla meshes; tex_src_root: extracted vanilla textures root; data_dir: the mod's data folder."""
    mesh_out = os.path.join(data_dir, 'meshes', 'PortalSpheres')
    os.makedirs(mesh_out, exist_ok=True)
    only = [f for f in flags if f.endswith('.nif')]   # e.g. TrapWispsTail.nif: build just these
    for out, rel in SOURCES.items():
        if only and out not in only:
            continue
        old, src_tex, new = PALETTES[out]
        hue, fdir = HUE[HUE_OF.get(out, 'blue')], FLOW_DIR.get(out, 1)
        tint_palette(os.path.join(tex_src_root, src_tex), os.path.join(data_dir, new.decode().replace('\\', os.sep)), hue)
        build(os.path.join(src_dir, rel), os.path.join(mesh_out, out), '--keep-graph' not in flags, (old, new), fdir)
        print(f'  palette -> {new.decode()} (hue {hue * 360:.0f}, saturation >= {SAT_MIN}), flow {"outward" if fdir < 0 else "inward"}')


if __name__ == '__main__':
    main(*sys.argv[1:])
