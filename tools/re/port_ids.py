"""Map AE (1.7.104) Address Library IDs to 1.5.97 IDs, with evidence.

Functions: a candidate SE id (from a pair table, or the callee-matching of port_func.py) is scored by how alike the
two functions' instruction streams are (mnemonics only; difflib ratio), plus their sizes from .pdata.
Data (globals): `data <ae data id> <ae func id> <se func id>` lists, in order, the rip-relative data addresses each of
the two functions touches and aligns them, so the SE address read by the same instruction is found.

  python -I tools/re/port_ids.py func <dump> <ae id>[=<se id>] ...
  python -I tools/re/port_ids.py data <dump> <ae data id> <ae func id> <se func id>

Pair sources, in order: CommonLib's RELOCATION_ID(se, ae), then Riftweaver's 1.5.97 table if present at
$RIFTWEAVER_COMPAT (plugin/Compat1597.cpp of github.com/Realpoison707/Riftweaver-SE-1.5.97, GPL-3.0-or-later).
"""
import difflib
import os
import re
import sys

import pefile
from capstone import CS_ARCH_X86, CS_MODE_64, Cs

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import addrlib  # noqa: E402
import port_func as P  # noqa: E402

md = Cs(CS_ARCH_X86, CS_MODE_64)


class Images:
    def __init__(self, dump):
        _, self.ae = addrlib.load(os.path.join(P.AL, "versionlib-1-7-104-0.bin"))
        _, self.se = addrlib.load(os.path.join(P.AL, "version-1-5-97-0.bin"))
        self.ae_off2id = {v: k for k, v in self.ae.items()}
        self.se_off2id = {v: k for k, v in self.se.items()}
        self.aeimg = pefile.PE(P.AE_EXE, fast_load=True).get_memory_mapped_image()
        self.seimg = open(dump, "rb").read()
        self.ae_funcs = dict(P.pdata_funcs(self.aeimg))
        self.se_funcs = dict(P.pdata_funcs(self.seimg))
        self.pairs = dict(P.commonlib_pairs())
        self.rift = {}
        rp = os.environ.get("RIFTWEAVER_COMPAT")
        if rp and os.path.isfile(rp):
            for ae, se in re.findall(r"case (\d+): return (\d+);", open(rp, encoding="utf-8").read()):
                self.rift[int(ae)] = int(se)

    def insns(self, img, start, end=None):
        """Instructions of [start, end); with no end (a leaf function has no .pdata entry), up to the first ret."""
        if end is not None:
            return list(md.disasm(img[start:end], start))
        out = []
        for i in md.disasm(img[start:start + 0x400], start):
            out.append(i)
            if i.mnemonic in ("ret", "jmp") and not i.op_str.startswith("0x"):
                break
            if i.mnemonic == "ret":
                break
        return out


def mnems(ins):
    return [i.mnemonic for i in ins]


def func_score(im, ae_id, se_id):
    a0 = im.ae[ae_id]
    s0 = im.se.get(se_id)
    if s0 is None:
        return None
    a1, s1 = im.ae_funcs.get(a0), im.se_funcs.get(s0)
    if a1 is None or s1 is None:
        return f"not a function start in .pdata (AE {a1 is not None}, SE {s1 is not None})"
    ai, si = im.insns(im.aeimg, a0, a1), im.insns(im.seimg, s0, s1)
    r = difflib.SequenceMatcher(None, mnems(ai), mnems(si), autojunk=False).ratio()
    return f"sizes AE {a1 - a0:#x} SE {s1 - s0:#x}, instructions {len(ai)}/{len(si)}, similarity {r:.2f}"


def rip_targets(ins):
    out = []
    for i in ins:
        m = re.search(r"\[rip ([+-]) (0x[0-9a-f]+)\]", i.op_str)
        if m:
            d = int(m.group(2), 16) * (1 if m.group(1) == "+" else -1)
            out.append((i, i.address + i.size + d))
    return out


def data_map(im, ae_data, ae_func, se_func):
    target = im.ae[ae_data]
    a0, s0 = im.ae[ae_func], im.se[se_func]
    ai = im.insns(im.aeimg, a0, im.ae_funcs.get(a0))
    si = im.insns(im.seimg, s0, im.se_funcs.get(s0))
    sm = difflib.SequenceMatcher(None, mnems(ai), mnems(si), autojunk=False)
    amap = {}
    for blk in sm.get_matching_blocks():
        for k in range(blk.size):
            amap[blk.a + k] = blk.b + k
    found = []
    for k, ins in enumerate(ai):
        for i, t in rip_targets([ins]):
            if t == target:
                sk = amap.get(k)
                if sk is None:
                    found.append((ins, None, None))
                    continue
                # the compiler may have moved the read a few instructions: nearest SE instruction with the same
                # mnemonic and a rip operand
                best = None
                for d in sorted(range(-4, 5), key=abs):
                    j = sk + d
                    if 0 <= j < len(si) and si[j].mnemonic == ins.mnemonic and rip_targets([si[j]]):
                        best = si[j]
                        break
                sins = best or si[sk]
                st = [x for _, x in rip_targets([sins])]
                found.append((ins, sins, st[0] if st else None))
    print(f"AE data id {ae_data} at {target:#x}: {len(found)} use(s) in AE {ae_func}; similarity {sm.ratio():.2f}")
    for ins, sins, st in found:
        line = f"  AE +{ins.address - a0:#x} {ins.mnemonic} {ins.op_str}"
        if sins is None:
            print(line + "   -> no aligned SE instruction")
        else:
            print(line + f"   -> SE +{sins.address - s0:#x} {sins.mnemonic} {sins.op_str} -> {st:#x} SE id {im.se_off2id.get(st)}"
                  if st is not None else line + f"   -> SE +{sins.address - s0:#x} {sins.mnemonic} {sins.op_str} (no rip operand)")


def main():
    mode, dump = sys.argv[1], sys.argv[2]
    im = Images(dump)
    if mode == "func":
        for a in sys.argv[3:]:
            ae_id, _, forced = a.partition("=")
            ae_id = int(ae_id)
            cands = []
            if forced:
                cands.append(("given", int(forced)))
            if ae_id in im.pairs:
                cands.append(("CommonLib", im.pairs[ae_id]))
            if ae_id in im.rift:
                cands.append(("Riftweaver", im.rift[ae_id]))
            if not cands:
                print(f"{ae_id}: no pair known (use port_func.py)")
            seen = set()
            for src, se_id in cands:
                if se_id in seen:
                    continue
                seen.add(se_id)
                print(f"{ae_id} -> SE {se_id} ({src}): {func_score(im, ae_id, se_id)}")
    elif mode == "data":
        data_map(im, *map(int, sys.argv[3:6]))
    elif mode == "near":
        # IDs keep their order between versions, so nearby known pairs predict the SE id; score the ids around it.
        known = dict(im.pairs)
        known.update(im.rift)
        for a in sys.argv[3:]:
            if "=" in a:
                k, v = a.split("=")
                known[int(k)] = int(v)
        for a in sys.argv[3:]:
            if "=" in a:
                continue
            ae_id = int(a)
            below = max((k for k in known if k < ae_id), default=None)
            above = min((k for k in known if k > ae_id), default=None)
            preds = sorted({ae_id - (known[k] and k - known[k]) for k in (below, above) if k is not None})
            print(f"{ae_id}: neighbours {below}->{known.get(below)}, {above}->{known.get(above)}; predicted {preds}")
            scored = []
            for p in preds:
                for se_id in range(p - 12, p + 13):
                    s0 = im.se.get(se_id)
                    if s0 is None:
                        continue
                    a0 = im.ae[ae_id]
                    ai = im.insns(im.aeimg, a0, im.ae_funcs.get(a0))
                    si = im.insns(im.seimg, s0, im.se_funcs.get(s0))
                    r = difflib.SequenceMatcher(None, mnems(ai), mnems(si), autojunk=False).ratio()
                    scored.append((r, se_id, len(ai), len(si)))
            for r, se_id, na, ns in sorted(set(scored), reverse=True)[:3]:
                print(f"   SE {se_id}: similarity {r:.2f} (instructions {na}/{ns})")


if __name__ == "__main__":
    main()
