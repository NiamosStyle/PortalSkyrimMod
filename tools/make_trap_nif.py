"""Make the Portal Trap discs (TrapMouth.nif, TrapTail.nif) and their spiral textures from the rune discs.

Source: RuneBlue.nif / RuneOrange.nif (tools/make_rune_nif.py, itself from vanilla meshes\\magic\\runetestdark.nif).
Measured on that disc (Cylinder02, 2026-11-20):
  * its UVs are POLAR: U = angle (u = 0.75 + degrees / 360, one turn = 1.0), V = radius (0 at the centre, 0.083 at
    r 12.6, 0.376 at the rim r 32.2). The texture wraps both ways (clamp mode 3).
  * vanilla's BSEffectShaderPropertyFloatController drives V Offset (variable 8) from 0 to -1 over 3.33 s, looping:
    the texture FLOWS OUTWARD from the centre. A spiral drawn in (U, V) therefore turns and flows.
  * the shader's emissive colour is black (the rune discs are black whatever the texture); vertex colours are on
    (flags2 0x20), so vertex RGB multiplies the texture.
So, patched in place (no block added or removed; the texture path keeps its length):
  * texture -> PSTrapBlue.dds / PSTrapOrng.dds: N spiral arms, brightness from frac(N*u + K*v) (integers, so it
    tiles), coloured arms on black;
  * emissive colour -> white, emissive multiple EMISSIVE;
  * controller keys: Mouth 0 -> +1 (flows IN), Tail 0 -> -1 (flows OUT, vanilla's direction), over PERIOD seconds;
  * vertex RGB by radius: Mouth dark at the centre (a throat), Tail bright at the centre (a source).
The glow halo (Glow01) keeps the rune's colour.

Usage: python -I make_trap_nif.py <mod data dir> [preview dir]
Writes <data>/meshes/PortalSpheres/TrapMouth.nif, TrapTail.nif, <data>/textures/effects/PSTrapBlue.dds, PSTrapOrng.dds,
and with a preview dir an animated GIF of each disc as the shader would draw it (same UV formula).
"""
import math, os, struct, sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_rune_nif import blocks  # noqa: E402
from make_tint_textures import write_bgra_dds  # noqa: E402

ARMS = 3          # N: spiral arms
TWIST = 6         # K: phase cycles per V repeat; across the disc (V span 0.376) an arm turns K*0.376/N of a circle (~270 deg)
PERIOD = 5.0      # seconds per V repeat: the spiral turns K/N = 2 times per PERIOD (0.4 turns a second)
EMISSIVE = 1.6    # emissive multiple (texture x vertex colour x this)
ARM_WIDTH = 0.42  # fraction of each arm cycle that is lit
TEX = 256

SPECS = {
    'TrapMouth.nif': dict(src='RuneBlue.nif', tex=b'textures\\effects\\PSTrapBlue.dds', colour=(0.25, 0.55, 1.0),
                          direction=+1.0, centre=0.0, rim=1.0),
    'TrapTail.nif': dict(src='RuneOrange.nif', tex=b'textures\\effects\\PSTrapOrng.dds', colour=(1.0, 0.55, 0.15),
                         direction=-1.0, centre=1.0, rim=0.55),
}
OLD_TEX = b'textures\\effects\\PSRuneDisk.dds'


def spiral_texture(colour):
    """RGBA, rows = V, columns = U. Soft-edged arms, black between them, opaque everywhere."""
    u = (np.arange(TEX) + 0.5) / TEX
    v = (np.arange(TEX) + 0.5) / TEX
    uu, vv = np.meshgrid(u, v)
    phase = np.mod(ARMS * uu + TWIST * vv, 1.0)
    # a smooth bump of width ARM_WIDTH centred in the cycle, brightest in the middle
    x = np.clip(1.0 - np.abs(phase - 0.5) / (ARM_WIDTH / 2), 0.0, 1.0)
    lum = x * x * (3 - 2 * x)
    rgb = np.stack([lum * c for c in colour], axis=-1)
    rgb = rgb + (lum ** 4)[..., None] * 0.6          # white-hot core of each arm
    img = np.concatenate([np.clip(rgb, 0, 1), np.ones((TEX, TEX, 1))], axis=-1)
    return (img * 255 + 0.5).astype(np.uint8)


def shader_offsets(d, off):
    """Offsets of the texture string, emissive colour and emissive multiple in a BSEffectShaderProperty."""
    _name, nx = struct.unpack_from('<iI', d, off)
    o = off + 8 + 4 * nx + 4 + 8 + 16                  # extra data, controller, flags1/2, uv offset/scale
    tex_off = o
    n, = struct.unpack_from('<I', d, o)
    o += 4 + n + 4 + 16                               # texture, clamp/lighting/lod/pad, falloff
    return tex_off, o, o + 16


def tri_vertices(d, off):
    """(first vertex offset, vertex size, colour offset, count) of a BSTriShape (as make_rune_nif.disc_vertices)."""
    n_extra, = struct.unpack_from('<I', d, off + 4)
    o = off + 8 + 4 * n_extra + 4 + 4 + 12 + 36 + 4 + 4 + 16 + 4 + 4 + 4
    desc, = struct.unpack_from('<Q', d, o); o += 8
    vsize, color_off, uv_off = (desc & 0xF) * 4, ((desc >> 24) & 0xF) * 4, ((desc >> 8) & 0xF) * 4
    ntri, nverts, size = struct.unpack_from('<HHI', d, o); o += 8
    assert size == nverts * vsize + ntri * 6 and color_off == 28 and uv_off == 16, (hex(desc), nverts, ntri, size)
    return o, vsize, color_off, nverts


def radial(r, centre, rim):
    t = min(r / 32.2, 1.0)
    return centre + (rim - centre) * (t * t * (3 - 2 * t) if centre < rim else t)


def build(data, name, spec):
    d = bytearray(open(os.path.join(data, 'meshes', 'PortalSpheres', spec['src']), 'rb').read())
    bl = blocks(d)
    bl = bl[0] if isinstance(bl, tuple) else bl
    byname = {n: (t, o, s) for t, o, s, n in bl}
    disc_off = byname['Cylinder02'][1]
    shaders = [o for t, o, s, n in bl if t == 'BSEffectShaderProperty']
    disc_shader = next(o for o in shaders if o > disc_off)     # the one right after Cylinder02
    tex_off, em_off, mult_off = shader_offsets(d, disc_shader)
    n, = struct.unpack_from('<I', d, tex_off)
    assert bytes(d[tex_off + 4:tex_off + 4 + n]) == OLD_TEX and len(spec['tex']) == n, d[tex_off + 4:tex_off + 4 + n]
    d[tex_off + 4:tex_off + 4 + n] = spec['tex']
    struct.pack_into('<3f', d, em_off, 1.0, 1.0, 1.0)          # alpha (0.98) kept
    struct.pack_into('<f', d, mult_off, EMISSIVE)

    (ctrl,) = [o for t, o, s, n in bl if t == 'BSEffectShaderPropertyFloatController']
    _nxt, _fl, _fr, _ph, _st, _sp, _tg, _ip, var = struct.unpack_from('<iHffffiiI', d, ctrl)
    assert var == 8, var                                         # V Offset
    struct.pack_into('<f', d, ctrl + 2 + 4 + 4 + 4 + 4, PERIOD)  # stop time
    (fdata,) = [o for t, o, s, n in bl if t == 'NiFloatData']
    nk, kt = struct.unpack_from('<II', d, fdata)
    assert nk == 2 and kt == 1, (nk, kt)
    struct.pack_into('<4f', d, fdata + 8, 0.0, 0.0, PERIOD, spec['direction'])

    o, vsize, coff, nverts = tri_vertices(d, disc_off)
    for k in range(nverts):
        v = o + k * vsize
        x, y, _z = struct.unpack_from('<3f', d, v)
        g = radial(math.hypot(x, y), spec['centre'], spec['rim'])
        d[v + coff:v + coff + 3] = bytes([int(g * 255 + 0.5)] * 3)

    out = os.path.join(data, 'meshes', 'PortalSpheres', name)
    open(out, 'wb').write(d)
    tex = spiral_texture(spec['colour'])
    write_bgra_dds(Image.fromarray(tex, 'RGBA'), os.path.join(data, spec['tex'].decode().replace('\\', os.sep)))
    print(f'{name}: from {spec["src"]}, {nverts} vertices shaded {spec["centre"]}->{spec["rim"]}, '
          f'V offset 0 -> {spec["direction"]:+} over {PERIOD} s, emissive white x{EMISSIVE}, texture {spec["tex"].decode()}')
    return tex


def preview(tex, spec, path, frames=20, size=200):
    """The disc as the shader samples it: u = 0.75 + angle/360, v from the radius (mesh V), + the animated offset."""
    tex = tex.astype(np.float32) / 255
    ys, xs = np.mgrid[0:size, 0:size]
    px = (xs - size / 2 + 0.5) / (size / 2) * 32.2
    py = -(ys - size / 2 + 0.5) / (size / 2) * 32.2
    r = np.hypot(px, py)
    u = 0.75 + np.degrees(np.arctan2(py, px)) / 360
    vmesh = np.interp(r, [0, 12.6, 32.2], [0.0, 0.083, 0.376])
    shade = np.vectorize(lambda rr: radial(rr, spec['centre'], spec['rim']))(r)
    imgs = []
    for f in range(frames):
        off = spec['direction'] * (f / frames)          # one PERIOD per loop
        tu = (np.mod(u, 1.0) * TEX).astype(int) % TEX
        tv = (np.mod(vmesh + off, 1.0) * TEX).astype(int) % TEX
        rgb = tex[tv, tu, :3] * shade[..., None] * EMISSIVE
        rgb[r > 32.2] = (0.35, 0.35, 0.35)              # stand-in for the ground
        imgs.append(Image.fromarray((np.clip(rgb, 0, 1) * 255).astype(np.uint8), 'RGB'))
    imgs[0].save(path, save_all=True, append_images=imgs[1:], duration=int(PERIOD * 1000 / frames), loop=0)


def main(data, prev=None):
    for name, spec in SPECS.items():
        tex = build(data, name, spec)
        if prev:
            os.makedirs(prev, exist_ok=True)
            preview(tex, spec, os.path.join(prev, name.replace('.nif', '.gif')))


if __name__ == '__main__':
    main(*sys.argv[1:])
