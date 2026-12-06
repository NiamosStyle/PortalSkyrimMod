"""Make the Portal Trap particle meshes (TrapMouthFX.nif, TrapTailFX.nif) from the vanilla spiral particles.

Source: meshes\\effects\\ambient\\fxspiralparticles.nif (Skyrim - Meshes0.bsa). It is a funnel: a mesh emitter on a
cylinder (Cylinder02:0, radius ~140..230, height 0..62), a cylindrical bomb (PBomb02, deltaV -162: pulls toward the
axis), planar gravity on Wind02 (axis +Z in a node turned 180 deg about X, so it pulls DOWN), three drags. World-space
particles (the NiParticleSystem's World Space flag is 1), so speeds and forces are world units and do NOT shrink with
the reference's scale; positions (emitter mesh, bomb node) do.

The FX reference is placed with the trap's disc, at the disc's scale (RuneRadius / 32.2, ~1.65 at the default 0.75 m),
and turned like it (local +Z = out of the surface). So this file is laid out in disc units: the disc's radius is 32.2.

  * Mouth (blue): the emitter cylinder shrunk to the disc's rim (radius ~30, height ~22); particles start drifting
    outward a little and are pulled in to the axis and down through the disc: a swirl going into it.
  * Tail (orange): a small ring at the centre, particles launched straight out (+Z), gravity turned to push out, the
    bomb pushing away from the axis: a fountain spreading out of it.

Only values are rewritten (same blocks, same sizes). Usage:
    python -I make_trap_fx_nif.py <fxspiralparticles.nif> <mod data dir>
Writes <data>/meshes/PortalSpheres/TrapMouthFX.nif and TrapTailFX.nif.
"""
import math, os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_rune_nif import blocks  # noqa: E402

DISC_R = 32.2
MOD = 13  # NiPSysModifier base: name (4), order (4), target (4), active (1)

SPECS = {
    # The bomb is OFF (deltaV 0) in both: in game (2026-11-20) the Mouth's bomb at -260 threw its particles 240-300
    # units OUTWARD in ~1.4 s (0.5 * 260 * 1.4^2 = 255), not to the axis. Direction now comes from the emitter alone:
    # speed along the cylinder's normals (0 = USE_NORMALS), negative = inward.
    'TrapMouthFX.nif': dict(
        ring=30.0, height=22.0,            # emitter cylinder radius, disc units (x the disc's scale in game, ~1.63); height unused (the node scale is uniform)
        vel_type=0, speed=(-40.0, 10.0),    # inward from the rim: at the centre in ~1.2 s
        life=(1.2, 0.2), radius=(5.0, 1.0), rate=45.0,
        bomb_at=(0.0, 0.0, -20.0), bomb_dv=0.0,
        gravity_flip=True, gravity=30.0,    # Wind02 left turned over: a slow sink into the disc
        colour=(0.12, 0.38, 0.95), colour_scale=10.0,
    ),
    'TrapTailFX.nif': dict(
        ring=14.0, height=3.0,
        vel_type=0, speed=(20.0, 10.0),     # gently outward from a ring at the centre
        life=(1.2, 0.2), radius=(5.0, 1.0), rate=45.0,
        bomb_at=(0.0, 0.0, 0.0), bomb_dv=0.0,
        gravity_flip=False, gravity=120.0,  # Wind02 upright: lifted out of the disc, ~85 units in 1.2 s
        colour=(0.6313725709915161, 0.26274511218070984, 0.062745101749897), colour_scale=10.0,
    ),
}


def node_transform_offset(d, off):
    n_extra, = struct.unpack_from('<I', d, off + 4)
    return off + 8 + 4 * n_extra + 4 + 4  # name, extra refs, controller, flags -> translation


def by_name(bl, name):
    hits = [b for b in bl if b[3] == name]
    assert len(hits) == 1, (name, len(hits))
    return hits[0]


def by_type(bl, t):
    hits = [b for b in bl if b[0] == t]
    assert len(hits) == 1, (t, len(hits))
    return hits[0]


def make(src, spec):
    d = bytearray(src)
    bl = blocks(d)
    log = []

    # Emitter cylinder: rescale its vertices to ring x height (positions are full floats at vertex offset 0).
    _t, o, _sz, _n = by_name(bl, 'Cylinder02:0')
    p = node_transform_offset(d, o) + 12 + 36 + 4 + 4 + 16 + 12  # trans, rot, scale, collision, bound sphere, skin/shader/alpha
    desc, = struct.unpack_from('<Q', d, p)
    vs = (desc & 0xF) * 4
    ntri, nv, size = struct.unpack_from('<HHI', d, p + 8)
    assert size == nv * vs + ntri * 6, (ntri, nv, size)
    v0 = p + 16
    pts = [struct.unpack_from('<3f', d, v0 + i * vs) for i in range(nv)]
    rmax = max(math.hypot(x, y) for x, y, _ in pts)
    zmax = max(z for _, _, z in pts)
    # The vertices are NOT what the emitter uses: measured in game (DevFx, 2026-11-20), particles still came off a
    # ring of ~190-200 (the vanilla cylinder) after the vertices were shrunk to 30, while the node's scale DID act
    # (x1.63 gave ~310). So the vertices stay vanilla and the node (Cylinder02) is scaled; uniform, so the height
    # follows (62 x k). The DLL multiplies this by the disc's scale (Runes::SizeParticles).
    k = spec['ring'] / rmax
    _t, on, _sz, _n = by_name(bl, 'Cylinder02')
    struct.pack_into('<f', d, node_transform_offset(d, on) + 12 + 36, k)
    log.append(f'emitter cylinder r {rmax:.0f} h {zmax:.0f}, node scale {k:.3f} -> r {spec["ring"]} h {zmax * k:.1f}')

    # Emitter: speed, life, particle radius, velocity type (+ axis).
    _t, o, _sz, _n = by_type(bl, 'NiPSysMeshEmitter')
    m = o + MOD
    struct.pack_into('<2f', d, m, *spec['speed'])
    struct.pack_into('<2f', d, m + 40, *spec['radius'])
    struct.pack_into('<2f', d, m + 48, *spec['life'])
    n, = struct.unpack_from('<I', d, m + 56)
    q = m + 60 + 4 * n
    struct.pack_into('<I', d, q, spec['vel_type'])
    if 'axis' in spec:
        struct.pack_into('<3f', d, q + 8, *spec['axis'])

    # Birth rate: the emitter controller's only float interpolator (30/s in vanilla).
    _t, o, _sz, _n = by_type(bl, 'NiFloatInterpolator')
    old, = struct.unpack_from('<f', d, o)
    assert abs(old - 30.0) < 0.01, old
    struct.pack_into('<f', d, o, spec['rate'])

    # Bomb: where, and how hard (negative pulls to the axis, positive pushes away).
    _t, o, _sz, _n = by_name(bl, 'PBomb02')
    struct.pack_into('<3f', d, node_transform_offset(d, o), *spec['bomb_at'])
    _t, o, _sz, _n = by_type(bl, 'NiPSysBombModifier')
    struct.pack_into('<f', d, o + MOD + 20, spec['bomb_dv'])

    # Gravity: Wind02 turned over (vanilla, pulls down) or upright (pushes up), and its strength.
    _t, o, _sz, _n = by_name(bl, 'Wind02')
    r = node_transform_offset(d, o) + 12
    struct.pack_into('<9f', d, r, *((1, 0, 0, 0, -1, 0, 0, 0, -1) if spec['gravity_flip'] else (1, 0, 0, 0, 1, 0, 0, 0, 1)))
    struct.pack_into('<3f', d, node_transform_offset(d, o), 0.0, 0.0, 0.0)
    _t, o, _sz, _n = by_type(bl, 'NiPSysGravityModifier')
    struct.pack_into('<f', d, o + MOD + 20, spec['gravity'])

    # Colour: the particle shader's base colour (vanilla white x20, the shader with the snowflake texture).
    shaders = [b for b in bl if b[0] == 'BSEffectShaderProperty' and b'fxSnowFlakesBlur01' in d[b[1]:b[1] + b[2]]]
    assert len(shaders) == 1
    _t, o, sz, _n = shaders[0]
    c = o + sz - 24
    assert struct.unpack_from('<5f', d, c) == (1.0, 1.0, 1.0, 1.0, 20.0), struct.unpack_from('<5f', d, c)
    struct.pack_into('<5f', d, c, *spec['colour'], 1.0, spec['colour_scale'])
    log.append(f'speed {spec["speed"]}, life {spec["life"]}, rate {spec["rate"]}/s, bomb {spec["bomb_dv"]}, gravity {spec["gravity"]} '
               f'{"down" if spec["gravity_flip"] else "up"}')
    assert len(d) == len(src)
    return bytes(d), log


def main():
    src = open(sys.argv[1], 'rb').read()
    out_dir = os.path.join(sys.argv[2], 'meshes', 'PortalSpheres')
    os.makedirs(out_dir, exist_ok=True)
    for name, spec in SPECS.items():
        data, log = make(src, spec)
        open(os.path.join(out_dir, name), 'wb').write(data)
        print(f'wrote {name}: ' + '; '.join(log))


if __name__ == '__main__':
    main()
