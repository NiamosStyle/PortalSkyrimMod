"""Measure a NIF's world-space extent per shape (bind pose + held animation scale where known).
Usage: python -I measure_nif.py <toolkit_root> <nif>"""
import os, sys
root, path = sys.argv[1:3]
sys.path.insert(0, os.path.join(root, 'tools', 'pynifly', 'io_scene_nifly'))
from pyn import pynifly  # noqa: E402
pynifly.NifFile.Load(os.path.join(root, 'tools', 'pynifly', 'io_scene_nifly', 'pyn', 'NiflyDLL.dll'))

nf = pynifly.NifFile(path)
allmin, allmax = [1e9] * 3, [-1e9] * 3
for s in nf.shapes:
    xf = s.global_transform if hasattr(s, 'global_transform') else s.transform
    m = xf.as_matrix() if hasattr(xf, 'as_matrix') else None
    pts = []
    for v in s.verts:
        if m is not None:
            p = [sum(m[r][c] * (list(v) + [1])[c] for c in range(4)) for r in range(3)]
        else:
            p = list(v)
        pts.append(p)
    mn = [min(p[k] for p in pts) for k in range(3)]
    mx = [max(p[k] for p in pts) for k in range(3)]
    for k in range(3):
        allmin[k] = min(allmin[k], mn[k]); allmax[k] = max(allmax[k], mx[k])
    print(f'{s.name:<18} verts={len(pts):<5} min={[round(x,1) for x in mn]} max={[round(x,1) for x in mx]} '
          f'size={[round(b-a,1) for a,b in zip(mn,mx)]}')
print('ALL size (game units):', [round(b - a, 1) for a, b in zip(allmin, allmax)],
      ' -> metres:', [round((b - a) / 70.0, 2) for a, b in zip(allmin, allmax)])
