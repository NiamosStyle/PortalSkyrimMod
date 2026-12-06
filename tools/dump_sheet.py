"""Turn the see-through capture dumps (build/dumps) into pictures to look at.

  python tools/dump_sheet.py [serial]       (default: the newest serial)

Writes build/dumps/sheet_<serial>/: one PNG per target (colour, and alpha or the second channel beside it) and
contact.png with all of them labelled. .q files are quarter-size samples of every target at frame start; .bin
files are full-size rows of main/raw_water/water_1/water_2 after each pass and after the overlay.
"""
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

DUMPS = Path(__file__).resolve().parent.parent / "build" / "dumps"

# DXGI format -> (numpy dtype per channel, channel count, kind)
FORMATS = {
    10: ("f2", 4, "float"),  # R16G16B16A16_FLOAT
    24: ("1010102", 4, "unorm"),  # R10G10B10A2_UNORM
    26: ("111110", 3, "float"),  # R11G11B10_FLOAT
    28: ("u1", 4, "unorm"),  # R8G8B8A8_UNORM
    34: ("f2", 2, "float"),  # R16G16_FLOAT
    41: ("f4", 1, "float"),  # R32_FLOAT
    44: ("d24s8", 2, "unorm"),  # R24G8_TYPELESS (depth + stencil)
    49: ("u1", 2, "unorm"),  # R8G8_UNORM
    53: ("u2", 1, "unorm"),  # R16_TYPELESS (depth)
    54: ("f2", 1, "float"),  # R16_FLOAT
    61: ("u1", 1, "unorm"),  # R8_UNORM
}


def f11(v, mant_bits):
    e = (v >> mant_bits) & 0x1F
    m = v & ((1 << mant_bits) - 1)
    out = np.where(e == 0, m / (1 << mant_bits) * 2.0**-14, (1 + m / (1 << mant_bits)) * 2.0 ** (e.astype(np.int32) - 15))
    return out.astype(np.float32)


def decode(raw, w, h, fmt, row_bytes):
    """-> float32 array h x w x channels."""
    kind, ch, _ = FORMATS[fmt]
    rows = np.frombuffer(raw, np.uint8)[: row_bytes * h].reshape(h, row_bytes)
    if kind in ("1010102", "111110", "d24s8"):
        v = rows[:, : w * 4].copy().view("<u4").reshape(h, w)
        if kind == "1010102":
            return np.stack([(v & 1023) / 1023, ((v >> 10) & 1023) / 1023, ((v >> 20) & 1023) / 1023, (v >> 30) / 3], -1).astype(np.float32)
        if kind == "111110":
            return np.stack([f11(v & 0x7FF, 6), f11((v >> 11) & 0x7FF, 6), f11((v >> 22) & 0x3FF, 5)], -1)
        return np.stack([(v & 0xFFFFFF) / 0xFFFFFF, (v >> 24) / 255], -1).astype(np.float32)
    size = np.dtype(kind).itemsize
    a = rows[:, : w * ch * size].copy().view("<" + kind).reshape(h, w, ch).astype(np.float32)
    if kind == "u1":
        a /= 255
    elif kind == "u2":
        a /= 65535
    return a


def norm(x):
    x = np.nan_to_num(x, nan=0, posinf=0, neginf=0)
    lo, hi = np.percentile(x, 1), np.percentile(x, 99)
    if hi - lo < 1e-6:
        lo, hi = x.min(), x.max() + 1e-6
    return (np.clip((x - lo) / (hi - lo), 0, 1) * 255).astype(np.uint8)


def to_image(a):
    """colour (or channel 0) beside the last channel, each stretched to its own range."""
    ch = a.shape[2]
    left = np.stack([norm(a[..., 0])] * 3, -1) if ch < 3 else np.stack([norm(a[..., i]) for i in range(3)], -1)
    right = norm(a[..., ch - 1])
    right = np.stack([right] * 3, -1)
    gap = np.full((a.shape[0], 4, 3), 255, np.uint8)
    return Image.fromarray(np.concatenate([left, gap, right], 1) if ch > 1 else left)


def main():
    files = sorted(DUMPS.glob("*.q")) + sorted(DUMPS.glob("*.bin"))
    serials = sorted({int(f.name[:3]) for f in files})
    if not serials:
        sys.exit(f"no dumps in {DUMPS}")
    serial = int(sys.argv[1]) if len(sys.argv) > 1 else serials[-1]
    out = DUMPS / f"sheet_{serial:03}"
    out.mkdir(exist_ok=True)
    tiles = []
    for f in files:
        if int(f.name[:3]) != serial:
            continue
        mq = re.match(r"\d+_(\w+?)_(rt|ds)(\d+)_(\d+)x(\d+)_fmt(\d+)_bpp(\d+)\.q$", f.name)
        mb = re.match(r"\d+_(.+)_(main|raw_water|water_1|water_2)_(\d+)x(\d+)_fmt(\d+)_pitch(\d+)\.bin$", f.name)
        if mq:
            stage, k, i, w, h, fmt, bpp = mq.groups()
            w, h, fmt, row = int(w), int(h), int(fmt), int(w) * int(bpp)
            label = f"{stage} {k}{i} fmt{fmt}"
        elif mb:
            stage, name, w, h, fmt, pitch = mb.groups()
            w, h, fmt, row = int(w), int(h), int(fmt), int(pitch)
            label = f"{stage} {name} fmt{fmt}"
        else:
            continue
        if fmt not in FORMATS:
            print("unknown format", fmt, f.name)
            continue
        img = to_image(decode(f.read_bytes(), w, h, fmt, row))
        img.save(out / (f.stem + ".png"))
        tiles.append((label, img))
    # contact sheet: every tile scaled to 330 px wide
    tw = 330
    scaled = [(l, i.resize((tw, max(1, int(i.height * tw / i.width))))) for l, i in tiles]
    cols = 4
    rows = [scaled[i : i + cols] for i in range(0, len(scaled), cols)]
    H = sum(max(i.height for _, i in r) + 16 for r in rows)
    sheet = Image.new("RGB", (cols * (tw + 6), H), (40, 40, 40))
    d = ImageDraw.Draw(sheet)
    y = 0
    for r in rows:
        for c, (l, i) in enumerate(r):
            x = c * (tw + 6)
            d.text((x + 2, y + 2), l, fill=(255, 255, 0))
            sheet.paste(i, (x, y + 16))
        y += max(i.height for _, i in r) + 16
    sheet.save(out / "contact.png")
    print(f"{len(tiles)} targets -> {out}")


if __name__ == "__main__":
    main()
