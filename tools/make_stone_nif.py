"""Makes data/meshes/PortalSpheres/FallingStone.nif from the vanilla falling-rock trap mesh.

The only intended change is the Havok collision layer: vanilla TrapFallingRockLg01 is on layer 14 (kTrap),
which the engine's TESTrapListener tracks. Deleting a stone that was still touching an actor left a dangling
trap entry and crashed the game ~20 s later (2026-10-19). Layer 4 (kClutter) keeps the physics (mass 70,
same shape, friction, restitution) and keeps the trap system out of it.

Usage: python -I make_stone_nif.py <toolkit_root> <TrapFallingRockLg01.nif extracted from Skyrim - Meshes0.bsa> <out.nif>
Byte-diff of the result against the original shows: the header creator string, the two layer bytes, one
padding byte and a recomputed bounding sphere. Everything else is identical.
"""
import os, sys

root, src, dst = sys.argv[1:4]
sys.path.insert(0, os.path.join(root, 'tools', 'pynifly', 'io_scene_nifly'))
from pyn import pynifly  # noqa: E402
pynifly.NifFile.Load(os.path.join(root, 'tools', 'pynifly', 'io_scene_nifly', 'pyn', 'NiflyDLL.dll'))

nf = pynifly.NifFile(src)
body = nf.nodes['TrapFallingRockLg01'].collision_object.body
p = body.properties
assert p.collisionFilter_layer == 14, p.collisionFilter_layer
p.collisionFilter_layer = 4
p.collisionFilterCopy_layer = 4
body.properties = p
nf.filepath = dst
nf.save()
print('saved', dst, os.path.getsize(dst))
