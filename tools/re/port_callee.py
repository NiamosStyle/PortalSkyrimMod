"""Find a 1.5.97 function from its AE (1.7.104) ID through the functions that CALL it.

For each AE caller of the target that has a known SE pair (CommonLib RELOCATION_ID / VariantID, Riftweaver's table via
$RIFTWEAVER_COMPAT, or extra pairs given on the command line), the two callers' call lists are aligned by their
already-known callees, and the SE call standing where the AE call to the target stands gives the SE candidate.
Agreement between several callers is the evidence.

  python -I tools/re/port_callee.py <dump> <ae target id> [ae=se ...]
"""
import bisect
import collections
import difflib
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import port_func as P  # noqa: E402
import port_ids as I  # noqa: E402


def calls(img, b, e):
    return [(a, t) for a, t in P.calls_in(img, b, e)]


def main():
    dump, target_id = sys.argv[1], int(sys.argv[2])
    im = I.Images(dump)
    pairs = dict(im.pairs)
    pairs.update(im.rift)
    for kv in sys.argv[3:]:
        a, s = kv.split("=")
        pairs[int(a)] = int(s)
    target = im.ae[target_id]
    lo, hi = P.text_range(im.aeimg)
    ae_starts = sorted(im.ae_funcs)
    callers = set()
    i = im.aeimg.find(b"\xe8", lo)
    while 0 <= i < hi - 5:
        if i + 5 + struct.unpack_from("<i", im.aeimg, i + 1)[0] == target:
            k = bisect.bisect_right(ae_starts, i) - 1
            if k >= 0 and i < im.ae_funcs[ae_starts[k]]:
                callers.add(ae_starts[k])
        i = im.aeimg.find(b"\xe8", i + 1)
    print(f"AE {target_id} at {target:#x}: {len(callers)} caller(s)")
    votes = collections.Counter()
    for c in sorted(callers):
        cid = im.ae_off2id.get(c)
        sid = pairs.get(cid)
        if sid not in im.se or im.se[sid] not in im.se_funcs:
            print(f"  caller AE {cid}: no SE pair")
            continue
        s0 = im.se[sid]
        ac = calls(im.aeimg, c, im.ae_funcs[c])
        sc = calls(im.seimg, s0, im.se_funcs[s0])

        # tokens: a known callee's SE offset (translated), else '?'
        def tok_ae(t):
            tid = im.ae_off2id.get(t)
            if t == target:
                return "TARGET"
            s = pairs.get(tid)
            return f"S{im.se[s]:x}" if s in im.se else "?"

        at = [tok_ae(t) for _, t in ac]
        st = [f"S{t:x}" for _, t in sc]
        sm = difflib.SequenceMatcher(None, [x if x != "TARGET" else "?" for x in at], st, autojunk=False)
        amap = {}
        for blk in sm.get_matching_blocks():
            for k in range(blk.size):
                amap[blk.a + k] = blk.b + k
        # a target call that is itself unmatched: place it between its matched neighbours
        for k, tk in enumerate(at):
            if tk != "TARGET":
                continue
            prev = max((j for j in amap if j < k), default=None)
            nxt = min((j for j in amap if j > k), default=None)
            cands = []
            if prev is not None and nxt is not None and amap[nxt] - amap[prev] == nxt - prev:
                cands = [sc[amap[prev] + (k - prev)][1]]
            elif prev is not None and amap[prev] + (k - prev) < len(sc):
                cands = [sc[amap[prev] + (k - prev)][1]]
            for t in cands:
                votes[t] += 1
                print(f"  caller AE {cid} / SE {sid}: call #{k} -> SE {t:#x} id {im.se_off2id.get(t)}")
    print("votes:", [(f"{t:#x}", im.se_off2id.get(t), n) for t, n in votes.most_common()])


if __name__ == "__main__":
    main()
