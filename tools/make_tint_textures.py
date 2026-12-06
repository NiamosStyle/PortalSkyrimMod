"""Make blue / orange copies of the vanilla summon-portal gradient ramps.

Each source is a 256x64 DXT5 greyscale-to-colour palette (BSEffectShaderProperty "greyscale
texture"). We rotate the HUE of every texel so the dominant purple lands on the target hue,
keeping saturation, value and alpha (so the flame ramp's brightness profile is unchanged), then
write an uncompressed B8G8R8A8 DDS with a full box-filtered mip chain (Skyrim loads it natively;
the files are small, so no compression needed).

Output names are the SAME LENGTH as the vanilla names because make_loop_nif.py patches the
texture paths in place (sized strings, block sizes must not change).

Usage: python -I make_tint_textures.py <dir with vanilla gradients> <out textures root>
"""
import colorsys, os, struct, sys
from PIL import Image

SOURCES = {'GradSummonBurst': 'gradsummonburst.dds', 'GradSummonDepth': 'gradsummondepth.dds',
           'GradSummonEdge': 'gradsummonedge.dds', 'GradVioBright': 'gradviobright.dds'}
TARGETS = {  # target hue in degrees; names must match make_loop_nif.TINT_TEXTURES
    'blue':   (212, {'GradSummonBurst': 'PSBlueSumBurst_', 'GradSummonDepth': 'PSBlueSumDepth_',
                     'GradSummonEdge': 'PSBlueSumEdge_', 'GradVioBright': 'PSBlueBright_'}),
    'orange': (28,  {'GradSummonBurst': 'PSOrngSumBurst_', 'GradSummonDepth': 'PSOrngSumDepth_',
                     'GradSummonEdge': 'PSOrngSumEdge_', 'GradVioBright': 'PSOrngBright_'}),
}


def dominant_hue(img):
    """Saturation*value-weighted circular mean hue (radians-safe), in [0,1)."""
    import math
    sx = sy = 0.0
    for r, g, b, a in img.getdata():
        h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
        w = s * v * (a / 255 + 0.05)
        sx += w * math.cos(2 * math.pi * h); sy += w * math.sin(2 * math.pi * h)
    return (math.atan2(sy, sx) / (2 * math.pi)) % 1.0


def rotate(img, delta):
    out = Image.new('RGBA', img.size)
    px = []
    for r, g, b, a in img.getdata():
        h, s, v = colorsys.rgb_to_hsv(r / 255, g / 255, b / 255)
        r2, g2, b2 = colorsys.hsv_to_rgb((h + delta) % 1.0, s, v)
        px.append((round(r2 * 255), round(g2 * 255), round(b2 * 255), a))
    out.putdata(px)
    return out


def write_bgra_dds(img, path):
    w, h = img.size
    mips = [img]
    while mips[-1].size != (1, 1):
        mw, mh = max(1, mips[-1].size[0] // 2), max(1, mips[-1].size[1] // 2)
        mips.append(mips[-1].resize((mw, mh), Image.BOX))
    DDSD = 0x1 | 0x2 | 0x4 | 0x8 | 0x1000 | 0x20000           # caps|h|w|pitch|pixelformat|mipcount
    hdr = struct.pack('<4sIIIIIII', b'DDS ', 124, DDSD, h, w, w * 4, 0, len(mips))
    hdr += b'\0' * 44
    hdr += struct.pack('<II4sIIIII', 32, 0x41, b'\0\0\0\0', 32,          # DDPF_RGB|ALPHAPIXELS
                       0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)  # B8G8R8A8 masks
    hdr += struct.pack('<IIIII', 0x1000 | 0x8 | 0x400000, 0, 0, 0, 0)  # TEXTURE|COMPLEX|MIPMAP
    body = b''.join(m.tobytes('raw', 'BGRA') for m in mips)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(hdr + body)
    return len(mips)


def main(src_dir, out_root):
    for color, (deg, names) in TARGETS.items():
        for key, fname in SOURCES.items():
            img = Image.open(os.path.join(src_dir, fname)).convert('RGBA')
            src_h = dominant_hue(img)
            delta = (deg / 360.0 - src_h) % 1.0
            out = rotate(img, delta)
            dst = os.path.join(out_root, 'effects', 'gradients', names[key] + '.dds')
            n = write_bgra_dds(out, dst)
            print(f'{color:<6} {fname:<22} hue {src_h * 360:6.1f} -> {deg:3d}  {dst}  ({n} mips)')
            out.resize((256, 16)).save(dst[:-4] + '.preview.png')


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
