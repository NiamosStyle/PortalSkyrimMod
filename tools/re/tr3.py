import sys
from tr import parse
D = "C:/Modding/PortalSpheres/build/dumps/"
ser = sys.argv[1]
P = parse(D + f"{ser}_trace_pass_blue.txt")[0]; Rs = parse(D + f"{ser}_trace_real.txt"); R = Rs[-1]
print(P["head"]); print(R["head"])
def ps(d): return next(l for l in d["lines"] if "shaders" in l).split("ps ")[1]
def tg(d): return next(l for l in d["lines"] if "targets" in l).strip()
def water(ds): return [d for d in ds if tg(d).startswith("targets: rt1 - - -") or tg(d).startswith("targets: rt88")]
pw, rw = water(P["draws"]), water(R["draws"])
print("water draws pass", len(pw), "real", len(rw))
from collections import Counter
print("pass ps", Counter(ps(d) for d in pw)); print("real ps", Counter(ps(d) for d in rw))
common = [s for s in Counter(ps(d) for d in pw) if s in Counter(ps(d) for d in rw)]
for shader in common[:2]:
    p = [d for d in pw if ps(d) == shader][0]; r = [d for d in rw if ps(d) == shader][0]
    print("=====", shader, p["head"], "|", r["head"])
    for a, b in zip(p["lines"], r["lines"]):
        if a != b: print("  PASS", a.strip()[:300]); print("  REAL", b.strip()[:300])
    for cb in sorted(set(p["cb"]) | set(r["cb"])):
        a = p["cb"].get(cb); b = r["cb"].get(cb)
        if a is None or b is None: print(cb, "only one side"); continue
        nd = sum(1 for x, y in zip(a, b) if x != y)
        print(cb, "rows", len(a), "differing rows", nd)
        if cb in ("ps0", "ps1", "ps2", "vs1", "vs2", "vs0") or nd < 12:
            for i, (x, y) in enumerate(zip(a, b)):
                if x != y: print(f"   [{i}] pass {' '.join(x)}   | real {' '.join(y)}")
