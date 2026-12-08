"""Read an Address Library .bin (formats 1 and 2 = packed list, SE 1.5.x / AE up to 1.6.x; format 5 = dense array,
1.7.99+). Same rules as CommonLibSSE-NG's REL/IDDB.cpp (unpack_file, header_v2_t, header_v5_t).

  load(path) -> (version tuple, {id: offset})
  python -I tools/re/addrlib.py <bin> [id ...]      prints the version, the count and each id's offset
"""
import struct
import sys


def load(path):
    d = open(path, "rb").read()
    fmt = struct.unpack_from("<i", d, 0)[0]
    if fmt == 5:
        ver = struct.unpack_from("<4I", d, 4)
        ptr, _data_format, count = struct.unpack_from("<iii", d, 4 + 16 + 64)
        arr = struct.unpack_from(f"<{count}I", d, 4 + 16 + 64 + 12)
        return ver, {i: o for i, o in enumerate(arr) if o}
    if fmt not in (1, 2):
        raise ValueError(f"{path}: unknown format {fmt}")
    ver = struct.unpack_from("<4i", d, 4)
    name_len = struct.unpack_from("<i", d, 20)[0]
    p = 24 + name_len
    ptr, count = struct.unpack_from("<ii", d, p)
    p += 8
    out = {}
    prev_id = prev_off = 0

    def take(fmtc):
        nonlocal p
        v = struct.unpack_from(fmtc, d, p)[0]
        p += struct.calcsize(fmtc)
        return v

    for _ in range(count):
        t = d[p]
        p += 1
        lo, hi = t & 0xF, t >> 4
        if lo == 0: i = take("<Q")
        elif lo == 1: i = prev_id + 1
        elif lo == 2: i = prev_id + take("<B")
        elif lo == 3: i = prev_id - take("<B")
        elif lo == 4: i = prev_id + take("<H")
        elif lo == 5: i = prev_id - take("<H")
        elif lo == 6: i = take("<H")
        elif lo == 7: i = take("<I")
        else: raise ValueError(f"bad id type {lo} at {p - 1:#x}")
        tmp = prev_off // ptr if hi & 8 else prev_off
        h = hi & 7
        if h == 0: o = take("<Q")
        elif h == 1: o = tmp + 1
        elif h == 2: o = tmp + take("<B")
        elif h == 3: o = tmp - take("<B")
        elif h == 4: o = tmp + take("<H")
        elif h == 5: o = tmp - take("<H")
        elif h == 6: o = take("<H")
        else: o = take("<I")
        if hi & 8:
            o *= ptr
        out[i] = o
        prev_id, prev_off = i, o
    return ver, out


if __name__ == "__main__":
    ver, ids = load(sys.argv[1])
    print("version", ".".join(map(str, ver)), "ids", len(ids))
    for a in sys.argv[2:]:
        print(a, hex(ids.get(int(a), 0)))
