"""Find a 1.5.97 function from its AE (1.7.104) Address Library ID, by what it calls.

1. Disassemble the AE function (1.7.104 exe on disk; its .text is not encrypted) and list its direct call targets.
2. Translate each target to 1.5.97 through the SE/AE ID pairs CommonLibSSE-NG carries (RELOCATION_ID(se, ae)).
3. Find the 1.5.97 functions (.pdata bounds, from a memory dump: tools/re/procdump.py) that call those targets,
   and rank them by how many they share. Prints the best candidates with their 1.5.97 IDs.

  python -I tools/re/port_func.py <ae id> <1.5.97 image dump>
"""
import bisect
import collections
import glob
import os
import re
import struct
import sys

import pefile
from capstone import CS_ARCH_X86, CS_MODE_64, Cs

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import addrlib  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
AL = os.path.expandvars(r"%LOCALAPPDATA%\ModOrganizer\Skyrim Special Edition\mods\Address Library All in One\SKSE\Plugins")
AE_EXE = r"C:\Games\steamapps\common\Skyrim Special Edition\SkyrimSE.exe"
md = Cs(CS_ARCH_X86, CS_MODE_64)


def commonlib_pairs():
    """{ae id: se id} from RELOCATION_ID(se, ae) / RelocationID(se, ae) in CommonLib's sources."""
    pairs = {}
    # RELOCATION_ID(se, ae) / RelocationID(se, ae) / VariantID(se, ae, vr): the first two numbers are SE, AE
    pat = re.compile(r"(?:Relocation_?ID|VariantID)\(\s*(\d+)\s*,\s*(\d+)", re.I)
    for f in glob.glob(os.path.join(ROOT, "extern", "CommonLibSSE-NG", "**", "*.*"), recursive=True):
        if f.endswith((".h", ".cpp", ".hpp", ".inl")):
            for se, ae in pat.findall(open(f, encoding="utf-8", errors="replace").read()):
                pairs[int(ae)] = int(se)
    return pairs


def pdata_funcs(img):
    """[(begin, end)] sorted, from the image's .pdata (RUNTIME_FUNCTION entries)."""
    pe = struct.unpack_from("<I", img, 0x3C)[0]
    n = struct.unpack_from("<H", img, pe + 6)[0]
    opt = struct.unpack_from("<H", img, pe + 20)[0]
    s = pe + 24 + opt
    for i in range(n):
        name = img[s + 40 * i:s + 40 * i + 8].rstrip(b"\0")
        va, vs = struct.unpack_from("<II", img, s + 40 * i + 12)[::-1][::-1]
        if name == b".pdata":
            vsize, vaddr = struct.unpack_from("<II", img, s + 40 * i + 8)
            raw = img[vaddr:vaddr + vsize]
            return sorted({struct.unpack_from("<II", raw, k) for k in range(0, len(raw) - 11, 12)} - {(0, 0)})
    raise ValueError("no .pdata")


def calls_in(img, begin, end):
    """[(offset of the call, target)] for direct E8 calls, by disassembly."""
    out = []
    for ins in md.disasm(img[begin:end], begin):
        if ins.mnemonic == "call" and ins.op_str.startswith("0x"):
            out.append((ins.address, int(ins.op_str, 16)))
    return out


def text_range(img):
    pe = struct.unpack_from("<I", img, 0x3C)[0]
    opt = struct.unpack_from("<H", img, pe + 20)[0]
    s = pe + 24 + opt
    vsize, vaddr = struct.unpack_from("<II", img, s + 8)
    return vaddr, vaddr + vsize


def callers_of(img, targets, lo, hi):
    """{target: [call offsets]} scanning E8 rel32 in [lo, hi)."""
    want = set(targets)
    out = collections.defaultdict(list)
    i = img.find(b"\xe8", lo)
    while 0 <= i < hi - 5:
        t = i + 5 + struct.unpack_from("<i", img, i + 1)[0]
        if t in want:
            out[t].append(i)
        i = img.find(b"\xe8", i + 1)
    return out


def main():
    ae_id, dump = int(sys.argv[1]), sys.argv[2]
    _, ae = addrlib.load(os.path.join(AL, "versionlib-1-7-104-0.bin"))
    _, se = addrlib.load(os.path.join(AL, "version-1-5-97-0.bin"))
    ae_off2id = {v: k for k, v in ae.items()}
    se_off2id = {v: k for k, v in se.items()}
    pairs = commonlib_pairs()
    aeimg = pefile.PE(AE_EXE, fast_load=True).get_memory_mapped_image()
    seimg = open(dump, "rb").read()
    ae_funcs = pdata_funcs(aeimg)
    se_funcs = pdata_funcs(seimg)
    se_begins = [b for b, _ in se_funcs]

    start = ae[ae_id]
    end = next(e for b, e in ae_funcs if b == start)
    print(f"AE id {ae_id}: {start:#x}-{end:#x} ({end - start:#x} bytes); CommonLib pairs: {len(pairs)}")
    calls = calls_in(aeimg, start, end)
    mapped = {}
    for at, t in calls:
        tid = ae_off2id.get(t)
        sid = pairs.get(tid) if tid else None
        print(f"  +{at - start:#05x} call {t:#x} AE id {tid}  -> SE id {sid}" + (f" ({se[sid]:#x})" if sid in se else ""))
        if sid in se:
            mapped[se[sid]] = at - start
    if not mapped:
        sys.exit("no callee could be translated: no anchor")
    lo, hi = text_range(seimg)
    hits = callers_of(seimg, mapped, lo, hi)
    score = collections.Counter()
    for t, sites in hits.items():
        for s in sites:
            i = bisect.bisect_right(se_begins, s) - 1
            if i >= 0 and se_funcs[i][0] <= s < se_funcs[i][1]:
                score[se_funcs[i]] += 1
    print(f"\n1.5.97 functions calling the translated callees ({len(mapped)} anchors):")
    for (b, e), n in score.most_common(8):
        print(f"  {n} anchor(s): {b:#x}-{e:#x} ({e - b:#x} bytes) SE id {se_off2id.get(b)}")


if __name__ == "__main__":
    main()
