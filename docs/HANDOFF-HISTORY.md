# Portal Spheres — handoff history (moved from HANDOFF.md on 2026-10-19)

Past fixes, measurements and test results. Not needed at every startup. Read the section that
matches the task. The current status and rules are in `docs/HANDOFF.md`.

## Aim preview vanishing indoors (open, detail)

- Measured: the preview never hid itself. Its 3D was filed under the room node of the spot it SPAWNED
  at. Spawned through a doorway into the next room, it stayed filed there, and the engine stopped
  drawing it once swept back. Works outdoors (no rooms) and when it spawns in the player's room or
  under `Portal Shared Geometry`.
- Tried and failed (reverted): `Fx::KeepDrawn` re-parenting the 3D under `Portal Shared Geometry` by hand
  (DetachChild/AttachChild). The preview was never drawn anywhere afterwards: a hand attach does not
  register with the engine's room/portal draw lists.

## Ohniel, detail

- Face and voice come through Use Traits from vanilla `TreasCorpseCommonerWoodElfMale` (0457FC). That
  avoids the dark-face bug without generating FaceGen.
- Wears the Circlet of Conjuration (0FC00D), Fine Clothes (0F8713) and Footwraps (03CA00). Carries 17
  tomes (checked in the ESP 2026-10-19; the 2026-10-16 tests covered 14, before the rune and Close
  Portals tomes), Long Fall Boots and his journal (the user's own text).
- Falls under the portal flight code; the fall kills him. Scream is his voice type's vanilla flee line
  ("Aaaiiee!"). A body-fall thud plays on impact. An orange portal circle flashes before the drop.
- Both positions were picked by the user standing there in game. That method works well.
- Mid-fall saves are finished on load (he is killed where he is).
- **Corpse fling (fixed, PASS 2026-10-15):** dying on the impact frame flung the ragdoll (measured
  861–941 u/s; once it ended 62 m away). For 4 s after death every ragdoll body is capped at 350 u/s,
  then the body is moved back if it lies more than ~7 m from the spot. Last test: settled 0.6 m away.
- Test results (2026-10-16 and before): trigger, portal circle, fall, scream, thud, body, outfit, all
  14 tomes, boots, journal and corpse staying put all PASS.

## Test results, 2026-10-16

**Measured skill XP per cast (before Conjuration's x2.1):** Long Reach 1 (even when it fails), Reach
Through 2, Recall 1, portal bolt 0, Hollow Body 150 (old build).

**Reach Through crime:** the lockpick crime failed at first. Cause: `TrespassAlarm`'s last argument is a
crime ID, -1 = new crime (the engine passes -1); we had passed kTrespass (2). Fixed; PASS in game
(commit 570bc4c): 5 gold Whiterun bounty with Lucan watching.

**Long Reach theft:** PASS (warning for a wooden plate).

**Hollow Body (PASS, commit 570bc4c):** the log reads chance 50% single cast, 100% dual cast
(Conjuration Dual Casting perk added for the test, then removed). Casting gives 0 XP. Exactly 10 points
per pass-through: 3 single-cast pass-throughs = +63.0 XP at x2.1; 2 dual-cast = +42.0, a level-up.
The old `HollowBodyChance` INI key is gone from the code (the deployed INI still has it; see below).

**Portal Focus (PASS):** the wheel pushes the ghost through thin barriers (≤ 64 units, e.g. the Bleak
Falls Barrow portcullis). Thick walls still stop it. Log: `[focus] ghost past N barrier(s)`.

**Long Reach / Reach Through fallback (PASS):** if the ray misses, they take the nearest usable object in
a ~2.6° cone that the camera can see (checks 5 points, so it works between bars). Triggers (no model) are
skipped. Every miss is logged (`[longreach] nothing usable: ...`).

**The BFB lever (PASS):** the wall plate STATIC and thin ANIMSTATIC handle were never found by the ray.
The cone fallback did not fix it: the ray DID hit it (000AA8C3), but it is FURNITURE
(`LeverPushAnimatingNoPlayer`), which was not on the Reachable list. Fix: furniture with keyword
ActivatorLever (06DEAD; 5 lever/pull-chain bases in Skyrim.esm) is reachable. Long Reach sends a
TESActivateEvent (player as activator) instead of ActivateRef (which would make the player use the
furniture), plus graph event `LeverPushStart`. PASS on darts and gate.

**Focus barrier pass:** PASS in game 2026-10-16.

## Blue / Orange Rune, detail (PASS 2026-10-16, `src/Runes.cpp`)

- Floor, wall, ceiling, high wall drop with the boots (3.2 m, no damage), and a draugr sent floor to wall.
  Arvel not tried (he ran off).
- The bolt lays a flat disc on the floor, wall or ceiling it hits. A miss (open air, or it hits someone)
  fails with "A rune needs a surface to rest on." and refunds the Magicka.
- Wall and ceiling exits stand you on the ground if it's close under the exit point. You must step off a
  rune before one sends you again.
- **Orientation:** `SetAngle({acos(n.z), 0, atan2(n.x, n.y)})` was WRONG (measured: +Z always tipped toward
  north and the yaw was ignored; wall runes faced into the wall). `KeepOriented` now writes the 3D's
  rotation directly (columns = local axes, column Z = normal) and checks it every frame. The dot product
  is logged before and after.
- **Mesh:** vanilla `meshes\magic\runetestdark.nif` (Meshes1.bsa). Its 'disc' was really a faint ring with
  a hole ("barely a ripple" in game). Now: centre closed, alpha 1 (rim 0.90), own texture PSRuneDisk.dds
  (alpha 0.88..1), palette flag off, symbol hidden, glow recoloured blue.
  Rebuild: `python -I tools/make_rune_nif.py <runetestdark.nif> <darkswirls.dds (Textures5.bsa)> data`.
  F1 slider "Rune radius" (`RuneRadius`, 0.75 m).
- The user learned both spells by console (`player.addspell FE003859` / `FE00385A`); Ohniel was looted before.
- XP: same as the portal bolts (~0 per cast), the user's choice.
- **Fall damage (PASS):** a 4 m wall-rune drop counted as 23 m and killed the player. Cause: the old
  game-vs-Havok unit guess for `fallStartHeight` picked Havok from a stale value. Fixed everywhere
  (spheres, ragdolls, flights too): always game units (the README's measured fact).

## Not yet tested (detail)

- Exile Mark / Exile XP: ~58 / ~74 points on a hit, 0 on a miss, by the engine formula.
- Portal circles: the Reflection Ward circle in first person uses `WardPortalScale`.

## Open-item history

- The deployed INI's stale `TomesInLeveledLists` key was harmless; dropped the next time settings are
  saved from F1.
- The `HollowBodyChance` key was removed from the code; the deployed INI still has it at 0.
