"""Make the Hollow Body skin texture: Portal Trap Mouth spots peppered over the body, as the Spot (Spider-Man).

Used by EFSH PS_HollowBodySpotsFXS (the Hollow Body effect's hit shader, a full-body membrane like Oakflesh's).
A membrane shader can't play the trap's wisp animation, so the spots are painted: each is a black disc with a dark
throat at the centre and two soft blue swirl rings (the Mouth's colours: make_trap_nif.py / make_trap_wisps.py, hue 212),
and a faint blue halo. Between the spots the texture is fully transparent (alpha 0).

Alpha comes from the texture itself. Vanilla's flesh shaders take alpha from a palette by brightness
(Membrane Grayscale Alpha + GradLineAlpha), which would make black spots invisible: the EFSH must NOT set that flag.

The tile wraps both ways (FillTextureScaleU/V 1: once across each mesh's UVs; it scrolls, so it must wrap), so spots are placed
with wrap-around and may cross the tile's edges. Spot size on the body is set in the record (FillTextureScale), not here.

Usage: python -I make_spot_skin.py <mod data dir> [preview.png]
Writes <data>/textures/effects/PSSpotSkin.dds (512x512 BGRA with mips).
"""
import os, sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_tint_textures import write_bgra_dds  # noqa: E402

OUT = 1024          # texture size (the EFSH shows the tile once per mesh: FillTextureScale 1)
SS = 2              # supersampling (drawn at OUT*SS, box-filtered down)
SEED = 7
# Mixed sizes (user 2026-11-29: "some spots cover his whole face and some are small as they are now"). One texture and one
# scale serve every mesh, so the head can't be targeted: the tile carries a mix, placed largest first.
# (count, smallest radius, largest radius), radius as a fraction of the tile = of the mesh's UV square.
# Small = the first test's spots on the head (radius 0.085-0.13 of a tile repeated twice = 0.043-0.065).
SIZES = [(1, 0.17, 0.19),     # big: about a face on the head; a large patch of chest or back on the body
         (3, 0.08, 0.10),     # medium
         (16, 0.035, 0.06)]   # small
GAP = 0.015         # minimum space between spots (tile fraction)
BLUE = np.array([0.25, 0.55, 1.0])   # the Mouth's blue
ARMS = 3            # swirl arms
TWIST = 2.2         # turns of the swirl from the centre to the rim
HALO = 1.18         # halo reaches this many radii
HALO_ALPHA = 0.35


def place(rng):
    spots = []
    want = [(lo, hi) for n, lo, hi in SIZES for _ in range(n)]
    tries = 0
    while len(spots) < len(want) and tries < 200000:
        tries += 1
        lo, hi = want[len(spots)]
        r = rng.uniform(lo, hi)
        c = rng.uniform(0, 1, 2)
        ok = True
        for (c2, r2) in spots:
            d = np.abs(c - c2)
            d = np.minimum(d, 1 - d)                  # wrap-around distance
            if np.hypot(*d) < (r + r2) * HALO + GAP:
                ok = False
                break
        if ok:
            spots.append((c, r))
    assert len(spots) == len(want), f'placed {len(spots)} of {len(want)}'
    return spots


def smooth_noise(rng, n=64):
    """A periodic 1D noise function on [0, 1): sum of a few random sine waves (integer frequencies, so it wraps)."""
    freqs = [3, 5, 8, 13]
    amps = [1.0, 0.6, 0.4, 0.25]
    phases = rng.uniform(0, 2 * np.pi, len(freqs))
    def f(t):
        s = sum(a * np.sin(2 * np.pi * k * t + p) for k, a, p in zip(freqs, amps, phases))
        return 0.5 + 0.5 * s / sum(amps)
    return f


def draw_spot(x, y, r, rng):
    """(rgb, alpha) of one spot at offsets (x, y) from its centre, radius r."""
    rho = np.hypot(x, y) / r                         # 0 centre, 1 rim
    ang = (np.arctan2(y, x) / (2 * np.pi) + rng.uniform()) % 1.0
    noise = smooth_noise(rng)
    # swirl coordinate: arms that turn TWIST times from centre to rim
    s = (ARMS * ang + ARMS * TWIST * rho) % 1.0
    arms = 0.55 + 0.45 * np.cos(2 * np.pi * s)
    wisps = noise((ang + 0.35 * rho) % 1.0) * 0.6 + 0.4
    rings = (np.exp(-((rho - 0.47) / 0.12) ** 2) * 0.8 +
             np.exp(-((rho - 0.80) / 0.10) ** 2) * 1.0)
    throat = np.clip((rho - 0.18) / 0.2, 0, 1)       # black at the centre
    lum = np.clip(rings * arms * wisps * throat, 0, 1.2)
    rgb = lum[..., None] * BLUE + (np.clip(lum, 0, 1) ** 4)[..., None] * 0.55   # white-hot cores
    disc_a = np.clip((1.0 - rho) / 0.07, 0, 1)                                   # soft rim
    halo = np.clip((HALO - rho) / (HALO - 1.0), 0, 1) ** 2 * HALO_ALPHA * (rho >= 1.0)
    alpha = np.maximum(disc_a, halo)
    rgb = np.where((rho >= 1.0)[..., None], BLUE * 0.9, rgb)                      # halo colour
    return rgb, alpha


def make():
    rng = np.random.default_rng(SEED)
    n = OUT * SS
    t = (np.arange(n) + 0.5) / n
    xx, yy = np.meshgrid(t, t)
    rgb = np.zeros((n, n, 3))
    alpha = np.zeros((n, n))
    for c, r in place(rng):
        dx = (xx - c[0] + 0.5) % 1.0 - 0.5           # wrapped offsets
        dy = (yy - c[1] + 0.5) % 1.0 - 0.5
        srgb, sa = draw_spot(dx, dy, r, rng)
        rgb = srgb * sa[..., None] + rgb * (1 - sa[..., None])
        alpha = sa + alpha * (1 - sa)
    # premultiplied composite -> straight colour where alpha > 0
    straight = np.where(alpha[..., None] > 1e-4, rgb / np.maximum(alpha, 1e-4)[..., None], 0)
    img = np.concatenate([np.clip(straight, 0, 1), alpha[..., None]], axis=-1)
    img = img.reshape(OUT, SS, OUT, SS, 4).mean(axis=(1, 3))
    return Image.fromarray((img * 255 + 0.5).astype(np.uint8), 'RGBA')


def main(data, preview=None):
    img = make()
    out = os.path.join(data, 'textures', 'effects', 'PSSpotSkin.dds')
    n = write_bgra_dds(img, out)
    print(f'{out}: {OUT}x{OUT}, {n} mips, {sum(s[0] for s in SIZES)} spots')
    if preview:
        # 2x2 tiles over a skin colour, half size, to see the wrap and the look
        bg = Image.new('RGBA', (OUT * 2, OUT * 2), (200, 185, 170, 255))
        for i in range(2):
            for j in range(2):
                bg.alpha_composite(img, (i * OUT, j * OUT))
        bg.convert('RGB').resize((OUT, OUT), Image.LANCZOS).save(preview)
        print('preview:', preview)


if __name__ == '__main__':
    main(*sys.argv[1:])
