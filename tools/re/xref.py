import sys
from scan import *
from capstone import *
import pickle, os, re
# full linear disassembly per function is slow; instead brute-force: for every position p in .text, check rel32 at p such that p+4+k+rel == target for k in 0..2 (imm bytes after disp)
def xrefs(target):
    out = []
    mv = memoryview(IMG)
    import numpy as np
    a = np.frombuffer(IMG, dtype=np.uint8, count=TEXT_END)
    # candidates: rel32 little endian; compute for all p
    v = (a[0x1000:TEXT_END-3].astype(np.int64) | (a[0x1001:TEXT_END-2].astype(np.int64) << 8) | (a[0x1002:TEXT_END-1].astype(np.int64) << 16) | (a[0x1003:TEXT_END].astype(np.int64) << 24))
    v = np.where(v >= 2**31, v - 2**32, v)
    p = np.arange(0x1000, TEXT_END-3, dtype=np.int64)
    for k in (0, 1, 2, 4):
        hits = p[(p + 4 + k + v) == target]
        for h in hits: out.append((int(h), k))
    return sorted(out)
if __name__ == "__main__":
    for t in sys.argv[1:]:
        t = int(t, 16)
        print(f"xrefs to {t:#x} {name(t)}")
        for h, k in xrefs(t):
            f = func_of(h)
            # decode the instruction: try starts h-1..h-6
            txt = ""
            for back in range(1, 8):
                ins = next(md.disasm(IMG[h-back:h-back+16], BASE+h-back), None)
                if ins and ins.size == back + 4 + k and "rip" in ins.op_str:
                    txt = f"{ins.mnemonic} {ins.op_str}"; break
            if txt: print(f"  {h:#x} func~{f:#x} {name(f)}: {txt}")
