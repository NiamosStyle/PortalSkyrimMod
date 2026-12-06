"""READ-ONLY: list block types, controller sequences (cycle type, timing) and textures of a
Skyrim SE NIF (20.2.0.7, bsver 100). Usage: python -I nif_seq.py <file.nif>"""
import re, struct, sys
from collections import Counter

CYCLE = {0: 'LOOP', 1: 'REVERSE', 2: 'CLAMP(one-shot)'}

def main(path):
    b = open(path, 'rb').read()
    i = b.index(b'\n') + 1
    ver, endian, user, nblocks, user2 = struct.unpack_from('<IBIII', b, i); i += 17
    assert ver == 0x14020007, hex(ver)
    for _ in range(3):  # author, process script, export script (byte-length strings)
        i += 1 + b[i]
    ntypes = struct.unpack_from('<H', b, i)[0]; i += 2
    types = []
    for _ in range(ntypes):
        n = struct.unpack_from('<I', b, i)[0]; i += 4
        types.append(b[i:i + n].decode()); i += n
    tidx = struct.unpack_from(f'<{nblocks}H', b, i); i += 2 * nblocks
    sizes = struct.unpack_from(f'<{nblocks}I', b, i); i += 4 * nblocks
    nstr, _maxlen = struct.unpack_from('<II', b, i); i += 8
    strings = []
    for _ in range(nstr):
        n = struct.unpack_from('<I', b, i)[0]; i += 4
        strings.append(b[i:i + n].decode('cp1252')); i += n
    ngroups = struct.unpack_from('<I', b, i)[0]; i += 4 + 4 * ngroups
    s = lambda k: strings[k] if 0 <= k < len(strings) else None
    print(f'user={user} bsver={user2} blocks={nblocks}')
    print('block types:', dict(Counter(types[t] for t in tidx)))
    off = i
    for bi in range(nblocks):
        t = types[tidx[bi]]
        if t == 'NiControllerSequence':
            j = off
            name, ncb, _grow = struct.unpack_from('<III', b, j); j += 12
            j += 29 * ncb
            weight, _tk, cyc, freq, start, stop = struct.unpack_from('<fiIfff', b, j)
            print(f'  sequence {s(name)!r}: controlled={ncb} cycle={CYCLE.get(cyc, cyc)} '
                  f'freq={freq} start={start:.3f} stop={stop:.3f}')
        if t in ('NiTimeController', 'NiControllerManager'):
            pass
        off += sizes[bi]
    print('strings:', [x for x in strings if x][:60])
    print('textures:', sorted(set(m.decode() for m in re.findall(rb'[\w\\/.-]+\.dds', b, re.I))))

if __name__ == '__main__':
    main(sys.argv[1])

def blocks(path):
    """Yield (index, type, offset, size, strings) -- reusable header walk."""
    b = open(path, 'rb').read()
    i = b.index(b'\n') + 1
    ver, endian, user, nblocks, user2 = struct.unpack_from('<IBIII', b, i); i += 17
    for _ in range(3): i += 1 + b[i]
    ntypes = struct.unpack_from('<H', b, i)[0]; i += 2
    types = []
    for _ in range(ntypes):
        n = struct.unpack_from('<I', b, i)[0]; i += 4
        types.append(b[i:i + n].decode()); i += n
    tidx = struct.unpack_from(f'<{nblocks}H', b, i); i += 2 * nblocks
    sizes = struct.unpack_from(f'<{nblocks}I', b, i); i += 4 * nblocks
    nstr, _ = struct.unpack_from('<II', b, i); i += 8
    strings = []
    for _ in range(nstr):
        n = struct.unpack_from('<I', b, i)[0]; i += 4
        strings.append(b[i:i + n].decode('cp1252')); i += n
    ng = struct.unpack_from('<I', b, i)[0]; i += 4 + 4 * ng
    off = i
    out = []
    for bi in range(nblocks):
        out.append((bi, types[tidx[bi]], off, sizes[bi]))
        off += sizes[bi]
    return b, out, strings
