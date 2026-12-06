import sys, struct, bisect
from sk import *
# function starts from .pdata
pd = [s for s in pe.sections if s.Name.startswith(b".pdata")][0]
raw = IMG[pd.VirtualAddress: pd.VirtualAddress + pd.Misc_VirtualSize]
FUNCS = sorted(set(struct.unpack_from("<I", raw, i)[0] for i in range(0, len(raw) - 11, 12)) - {0})
def func_of(off):
    i = bisect.bisect_right(FUNCS, off) - 1
    return FUNCS[i]
TEXT_END = 0x17c7000
def calls_to(target):
    out = []
    i = IMG.find(b"\xe8", 0x1000)
    while 0 <= i < TEXT_END:
        rel, = struct.unpack_from("<i", IMG, i + 1)
        if i + 5 + rel == target: out.append(i)
        i = IMG.find(b"\xe8", i + 1)
    return out
if __name__ == "__main__":
    setrt = ID2OFF[77453]
    cs = calls_to(setrt)
    print("SetRT calls", len(cs))
    want = [int(x, 0) for x in sys.argv[1:]]
    for c in cs:
        win = IMG[c - 0x30: c]
        for w in want:
            pats = [b"\x41\xb8" + struct.pack("<I", w)]
            if any(p in win for p in pats):
                f = func_of(c)
                print(f"target {w}: call at {c:#x} in func {f:#x} {name(f)}")
