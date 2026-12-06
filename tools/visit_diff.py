"""Compare two see-through visit traces (SKSE/PortalSpheres_dumps/NNN_visits_pass_*.txt, written on Print Screen with
the cull tests on, docs/CULL-BUG.md "Test tools"). Usage:
    python -I tools/visit_diff.py BAD.txt GOOD.txt
BAD = the orange picture while the bug shows (both pictures every frame); GOOD = the same picture with the same
camera, correct (cull test 1: blue skipped). Prints the FRONTIER: nodes the good cull visited whose parent the bad cull
also visited but which the bad cull did not visit -- where the bad cull starts throwing the nearby world away.
"""
import sys
from collections import Counter


def load(path):
    nodes = {}
    order = []
    for line in open(path, encoding="utf-8", errors="replace"):
        if line.startswith("#") or "|" not in line:
            continue
        head, bound, flags = [s.strip() for s in line.split("|")]
        parts = head.split(" ", 3)
        node, parent, typ = parts[0], parts[1], parts[2]
        name = parts[3] if len(parts) > 3 else "-"
        nodes[node] = (parent, typ, name, bound, flags)
        order.append(node)
    return nodes, order


def main():
    bad, _ = load(sys.argv[1])
    good, good_order = load(sys.argv[2])
    print(f"bad visited {len(bad)}, good visited {len(good)}; only in good {sum(1 for n in good if n not in bad)}, only in bad {sum(1 for n in bad if n not in good)}")
    frontier = [n for n in good_order if n not in bad and good[n][0] in bad]
    orphan = [n for n in good_order if n not in bad and good[n][0] not in bad and good[n][0] not in good]
    print(f"frontier (parent visited in bad, node not): {len(frontier)}; missing with an unvisited parent outside both traces: {len(orphan)}")
    by_parent = Counter((good[n][0], bad[good[n][0]][1], bad[good[n][0]][2]) for n in frontier)
    print("\nparents whose children the bad cull dropped (parent, its type, its name: dropped children):")
    for (p, t, nm), c in by_parent.most_common(25):
        print(f"  {p} {t} {nm}: {c}")
    print("\nfirst 60 frontier nodes (type name | world bound | flags):")
    for n in frontier[:60]:
        parent, typ, name, bound, flags = good[n]
        print(f"  {typ:24s} {name[:40]:40s} | {bound} | {flags}   parent {parent} ({bad[parent][1]} {bad[parent][2][:30]})")
    print("\ntypes of everything only the good cull visited:")
    for (t), c in Counter(good[n][1] for n in good if n not in bad).most_common(15):
        print(f"  {t}: {c}")


if __name__ == "__main__":
    main()
