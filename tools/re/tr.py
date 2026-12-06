import re, sys
def parse(path):
    stages = []; cur = None; d = None
    for line in open(path):
        line = line.rstrip("\n")
        if line.startswith("==== water stage"):
            cur = {"head": line, "draws": []}; stages.append(cur)
        elif line.startswith("draw "):
            d = {"head": line, "lines": [], "cb": {}}; cur["draws"].append(d); cb = None
        elif line.startswith("==== end"): pass
        elif d is not None:
            m = re.match(r"  (ps|vs) cb(\d+) \((\d+) bytes\):", line)
            if m: cb = m.group(1) + m.group(2); d["cb"][cb] = []
            elif line.startswith("    [") and cb: d["cb"][cb].append([x for x in line.split("]")[1].split()])
            else: d["lines"].append(line); 
    return stages
if __name__ == "__main__":
    for path in sys.argv[1:]:
        for st in parse(path):
            print(path, st["head"], len(st["draws"]))
            from collections import Counter
            c = Counter()
            for d in st["draws"]:
                key = (next(l for l in d["lines"] if "targets" in l).strip(), next(l for l in d["lines"] if "ps textures" in l).strip()[:150], next(l for l in d["lines"] if "shaders" in l).split("ps ")[1])
                c[key] += 1
            for k, v in c.items(): print("   ", v, "x", k)
