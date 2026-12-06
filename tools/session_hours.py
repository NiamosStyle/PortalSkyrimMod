import json, glob, os, re, sys
from datetime import datetime
# Claude Code session transcripts: set PS_TRANSCRIPT_DIRS (";"-separated) to the project folders to scan.
roots = [d for d in os.environ.get("PS_TRANSCRIPT_DIRS", "").split(";") if d] or glob.glob(os.path.join(os.path.expanduser("~/.claude/projects"), "*"))
CAP = int(sys.argv[1])*60
allev = []  # (time, project-flag)
for root in roots:
    for f in glob.glob(os.path.join(root, "**", "*.jsonl"), recursive=True):
        ts = []; ps = 0; other = {k: 0 for k in os.environ.get("PS_OTHER_PROJECTS", "Other").split(";")}  # other mods' names, to tell sessions apart
        with open(f, encoding="utf-8", errors="ignore") as fh:
            for line in fh:
                ps += line.count("PortalSpheres") + line.count("Portal Spheres")
                for k in other: other[k] += line.count(k)
                m = re.search(r'"timestamp":"([^"]+)"', line)
                if m:
                    try: ts.append(datetime.fromisoformat(m.group(1).replace("Z","+00:00")))
                    except: pass
        if not ts: continue
        ts.sort()
        act = sum(min((b-a).total_seconds(), CAP) for a,b in zip(ts, ts[1:]))
        top = max(other, key=other.get)
        sub = "subagents" in f.replace("\\","/")
        print(f"{os.path.basename(os.path.dirname(f))[:20]:20} {os.path.basename(f)[:12]} sub={int(sub)} {ts[0]:%Y-%m-%d} -> {ts[-1]:%m-%d} active {act/3600:6.1f}h  PS={ps} {top}={other[top]}")
