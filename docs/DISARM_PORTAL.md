# Disarm Portal: reliability work (2026-10-18)

Status: **tested in game 2026-10-18 on Saints Bandits (several casts, incl. a second weapon): weapon lands at the player's feet.**
Not yet tested: mages/staves, dual wielders, bound weapons, other races.

## The problem
The spell used the vanilla Disarm archetype with no projectile, so it only landed if the crosshair was exactly on the
actor. When it did land, the engine's Disarm often did nothing: weapon held but not raised (never works), and now and then
on a raised one. A "landed but nothing dropped" cast gave no feedback at all.

## What changed
1. **Projectile.** New `PS_DisarmPortalProjectile` (`000863`): a copy of the vanilla `VoiceDisarmProjectile01` (08CA70) cone
   (type Cone, spread 15 deg, radius 16, same model/light) with range 2100 instead of 256. `PS_DisarmPortalEffect` points at it.
   verify-esp.js: 287 expectations (was 283).
2. **Watch armed at landing** (`src/Spot.cpp`). The cast event (`TESSpellCastEvent`) arrives AFTER the effect lands now that
   there is a projectile, so the "move the dropped weapon to the player" watch is also armed from `ApplySink`. A landing
   snapshot can already contain the drop, so then only runtime-created refs (FormID >= 0xFF000000) count, and a set of
   already-moved drops prevents picking one up twice.
3. **Fallback force-disarm.** If, 0.5 s after landing and once the engine effect is gone (`AsMagicTarget()->HasMagicEffect`),
   the target still holds a right-hand weapon (not bound, not dead), the mod unequips it and drops it at the player's feet
   (`ForceDisarm`). This also covers a weapon held but not raised (user's choice, 2026-10-18).
4. **Logging.** `[disarm] effect landed ...`, `a frame later ...`, `watch armed at landing`, `engine did not disarm ... dropped
   ... itself`, `moved to the player`, `watch expired ... (N weapon refs within 400, ...)`.

## Findings worth keeping
- "Weapon state" (`GetWeaponState`) reads 0 for NPCs even mid-fight; useless as a drawn test. `IsInCombat` did not separate
  success from failure either. The reliable signal is the right hand a frame after landing: `-` means the engine disarmed.
- The engine's Disarm effect is already gone 0.5 s after landing.
- UESP: Disarm ignores a weapon that is not in hand; bound weapons are unaffected; levels 12/20/30 for the three shout words.
  All test targets were level 3.

## Crashes found on the way (all mine; CrashLogger dumps 2026-10-18)
- `a->GetActiveEffectList()` on an Actor jumps through an EMPTY vtable slot on 1.7.104 (RIP = 0). Use
  `a->AsMagicTarget()->HasMagicEffect(fx)`, as Boots/Ward already do.
- Looking up the weapon's worn `ExtraDataList`, unequipping, then passing that list to `DropObject` produced a heap
  corruption that crashed a NIF loader thread (`PortalDiscOrange.nif`, NiFloatData) on the SECOND force-drop on a target.
  Fixed by calling `UnequipObject(..., nullptr, ...)` and `DropObject(..., nullptr, ...)` like Papyrus does. Cause is the best
  guess (about 60 %), but five consecutive test runs crashed before it (13:57-14:17) and the tests since have not.
- No CrashLogger plugin loaded = no dump. It must be enabled in the MO2 profile to see anything.
