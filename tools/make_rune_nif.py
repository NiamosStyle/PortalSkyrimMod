"""Make the Portal Rune meshes (and the disc texture) from the vanilla test rune.

Source: meshes\\magic\\runetestdark.nif (Skyrim - Meshes1.bsa) and textures\\effects\\darkswirls.dds
(Skyrim - Textures5.bsa). The vanilla mesh is a flat disc (Cylinder02), a rune symbol on top
(RuneSymbol01) and a camera-facing glow (Glow01, an orange halo). For the runes we
  * hide the rune symbol (NiAVObject flags bit 0, "hidden"): the user wants plain black discs;
  * make the disc a solid disc. Cylinder02 is really a RING: vertices at radius 6 (alpha 0), 13
    (alpha 1) and 32 (alpha 0), so only a thin band was visible and the middle was a hole. The inner
    ring is moved to the centre and every vertex gets alpha 1, except the rim at 0.85 (a slightly
    soft edge). Positions are floats at vertex offset 0, colours RGBA bytes at offset 28 (parsed
    from the BSTriShape vertex descriptor, see disc_vertices);
  * make the disc solid black. In game the vanilla disc was "barely more than a ripple": DarkSwirls'
    alpha averages 49/255 (4% of texels over half opaque) and Greyscale-To-Palette-Colour pushes it
    through the fire palette. So the disc gets its own texture, PSRuneDisk.dds: black, alpha raised to
    225..255 (the swirl survives as a slight variation), and the palette flag is cleared, so the
    colour is texture x emissive = black;
  * keep the orange halo for the orange rune, and recolour it blue for the blue rune (the glow's
    BSEffectShaderProperty emissive colour).
Everything is patched in place: no block is added or removed, the new texture path has the same
length as the old one, so block sizes, the header string table and every reference stay exactly as
Bethesda wrote them (see CLAUDE.md: never author a NIF from scratch).

Usage: python -I make_rune_nif.py <runetestdark.nif> <darkswirls.dds> <mod data dir>
Writes <data>/meshes/PortalSpheres/RuneBlue.nif, RuneOrange.nif and <data>/textures/effects/PSRuneDisk.dds.
"""
import os, struct, sys

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_tint_textures import write_bgra_dds  # noqa: E402

VANILLA_GLOW = (0.6313725709915161, 0.26274511218070984, 0.062745101749897)
COLOURS = {
    'RuneOrange.nif': VANILLA_GLOW,
    'RuneBlue.nif': (0.12, 0.38, 0.95),  # the blue of the blue portal flame (hue ~212 deg), bright enough to glow
}
OLD_TEX = b'textures\\effects\\DarkSwirls.dds'
NEW_TEX = b'textures\\effects\\PSRuneDisk.dds'
DISC_FLAGS1 = 0x8C000018                 # VertexAlpha | GreyscaleToPaletteColor | Decal | DynamicDecal | ZBufferTest
DISC_FLAGS1_NEW = DISC_FLAGS1 & ~0x10    # palette colour off
assert len(OLD_TEX) == len(NEW_TEX)


def blocks(d):
    """(type, offset, size, name) for each block, plus the string table."""
    i = d.index(b'\n') + 1
    _ver, _endian, _uver, nblocks = struct.unpack_from('<IBII', d, i); i += 13
    i += 4  # BS stream version
    for _ in range(3):
        i += 1 + d[i]
    ntypes, = struct.unpack_from('<H', d, i); i += 2
    types = []
    for _ in range(ntypes):
        n, = struct.unpack_from('<I', d, i); i += 4
        types.append(d[i:i + n].decode()); i += n
    idx = struct.unpack_from('<%dH' % nblocks, d, i); i += 2 * nblocks
    sizes = struct.unpack_from('<%dI' % nblocks, d, i); i += 4 * nblocks
    nstr, _mx = struct.unpack_from('<II', d, i); i += 8
    strings = []
    for _ in range(nstr):
        n, = struct.unpack_from('<I', d, i); i += 4
        strings.append(d[i:i + n].decode('cp1252')); i += n
    ngroups, = struct.unpack_from('<I', d, i); i += 4 + 4 * ngroups
    out = []
    for b in range(nblocks):
        t = types[idx[b] & 0x7FFF]
        name = ''
        if t in ('BSTriShape', 'NiNode', 'BSFadeNode', 'NiBillboardNode', 'BSEffectShaderProperty'):
            si, = struct.unpack_from('<i', d, i)
            name = strings[si] if 0 <= si < len(strings) else ''
        out.append((t, i, sizes[b], name))
        i += sizes[b]
    return out


def avobject_flags_offset(d, off):
    """NiAVObject: name (4), extra data count (4) + refs, controller (4), then flags (u32)."""
    n_extra, = struct.unpack_from('<I', d, off + 4)
    return off + 8 + 4 * n_extra + 4


RIM_ALPHA = 230  # 0.90 (was 0.85; the user asked for a hair darker)


def disc_vertices(d, off):
    """Close Cylinder02's hole and make it opaque. off = the BSTriShape block's offset. Returns a log line."""
    n_extra, = struct.unpack_from('<I', d, off + 4)
    o = off + 8 + 4 * n_extra + 4                   # NiAVObject flags
    o += 4 + 12 + 36 + 4 + 4                        # flags, translation, rotation, scale, collision ref
    o += 16 + 4 + 4 + 4                             # bounding sphere, skin, shader, alpha property refs
    desc, = struct.unpack_from('<Q', d, o); o += 8
    vsize = (desc & 0xF) * 4
    color_off = ((desc >> 24) & 0xF) * 4
    attrs = desc >> 44
    assert attrs & 0x1 and attrs & 0x20 and vsize == 32 and color_off == 28, (hex(desc), vsize, color_off)
    ntri, nverts, size = struct.unpack_from('<HHI', d, o); o += 8
    assert size == nverts * vsize + ntri * 6, (ntri, nverts, size)
    moved = rim = 0
    for k in range(nverts):
        v = o + k * vsize
        x, y, z = struct.unpack_from('<3f', d, v)
        r = (x * x + y * y) ** 0.5
        if r < 9.0:                                  # the inner ring: to the centre
            struct.pack_into('<2f', d, v, 0.0, 0.0)
            moved += 1
        a = RIM_ALPHA if r > 25.0 else 255
        rim += a == RIM_ALPHA
        d[v + color_off + 3] = a
    return f'{moved} inner vertices to the centre, {nverts - rim} opaque, {rim} rim at alpha {RIM_ALPHA}'


ALPHA_MIN = 225  # texture alpha floor, 0.88 (was 205 = 0.80; a hair darker)


def disc_texture(src, dst):
    im = Image.open(src).convert('RGBA').resize((256, 256), Image.LANCZOS)
    out = Image.new('RGBA', im.size)
    out.putdata([(0, 0, 0, ALPHA_MIN + a * (255 - ALPHA_MIN) // 255) for _r, _g, _b, a in im.getdata()])
    n = write_bgra_dds(out, dst)
    print(f'{os.path.basename(dst)}: 256x256 black, alpha {ALPHA_MIN}..255 from DarkSwirls, {n} mips')


def main(src, swirls, data):
    base = open(src, 'rb').read()
    bl = blocks(base)
    symbol = [b for b in bl if b[0] == 'BSTriShape' and b[3] == 'RuneSymbol01']
    disc = [b for b in bl if b[0] == 'BSTriShape' and b[3] == 'Cylinder02']
    assert len(symbol) == 1 and len(disc) == 1, (symbol, disc)
    glow_key = struct.pack('<3f', *VANILLA_GLOW)
    flags_key = struct.pack('<I', DISC_FLAGS1)
    assert base.count(glow_key) == 1, base.count(glow_key)
    assert base.count(OLD_TEX) == 1, base.count(OLD_TEX)
    assert base.count(flags_key) == 1, base.count(flags_key)
    outdir = os.path.join(data, 'meshes', 'PortalSpheres')
    os.makedirs(outdir, exist_ok=True)
    for name, rgb in COLOURS.items():
        d = bytearray(base)
        fo = avobject_flags_offset(d, symbol[0][1])
        flags, = struct.unpack_from('<I', d, fo)
        struct.pack_into('<I', d, fo, flags | 1)
        struct.pack_into('<3f', d, d.find(glow_key), *rgb)
        t = d.find(OLD_TEX)
        d[t:t + len(NEW_TEX)] = NEW_TEX
        struct.pack_into('<I', d, d.find(flags_key), DISC_FLAGS1_NEW)
        verts = disc_vertices(d, disc[0][1])
        assert len(d) == len(base)
        open(os.path.join(outdir, name), 'wb').write(d)
        print(f'{name}: symbol hidden; disc texture -> PSRuneDisk.dds, palette colour off ({DISC_FLAGS1:#x} -> {DISC_FLAGS1_NEW:#x}); {verts}; glow {rgb}')
    disc_texture(swirls, os.path.join(data, 'textures', 'effects', 'PSRuneDisk.dds'))


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], sys.argv[3])
