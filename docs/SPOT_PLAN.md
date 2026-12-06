# "The Spot" plan: portal powers + portal placement mode

Status: BUILT (2026-10-14), merged into `main`, and tested in game (confirmed by the user 2026-11-28). See README
"Spot powers" and docs/TESTING.md step 10. Confidence figures follow CLAUDE.md's scale.

User decisions (2026-10-14): one mod; Focus is a **lesser power** (cast like a shout); keyboard and
mouse; Magicka drain kept, **no cooldown**, time limit kept; powers **1, 2, 3, 4, 8, 10, 11** plus a
new **Map Portal** (open the map, click a spot, a portal opens there); reaching into locks and
taking things **counts as a crime**; **spell tomes**. Not chosen: Trapdoor, Blink, Hole in Me,
Portal Punch, Tier 3.

Goal: play as a portal-powered character in the style of the Spot (Spider-Man). Each power is
explained in game as "open two small portals"; underneath, each one uses whatever engine mechanism
gives that result most reliably (as Reflection Ward does: in-world it's two portals, in code it's a
mirror bounce plus an ownership change).

---------------------------------------------------------------------------------------------------

## Part A: Portal Focus (place portals anywhere in 3D, with slowed time)

### What the player experiences
1. Press the **Focus key** (default: a configurable hotkey; also a lesser power "Portal Focus" for
   anyone who prefers a power). Time slows to about **10 %** with a slow-time sound and screen tint,
   like the Slow Time shout.
2. The player **can't move, attack, jump or open menus**, but **can look around freely**. Sneaking is left alone: switching that control off stands the player up.
   Momentum is kept: if you were falling, you keep falling, slowly.
3. A **ghost sphere** (the existing purple sphere model, translucent) floats where you're looking:
   - **Mouse wheel**: pushes it further or pulls it closer (default 300 units, range 100 to 4200,
     the same as the portal bolt's range).
   - If a wall, floor or ceiling is closer than the chosen distance, the ghost **snaps onto that
     surface** and faces out of it, exactly like a portal bolt hitting it.
   - In open air it faces **you** by default. **R** cycles its facing: toward me, up (a floor
     portal), down (a ceiling portal), or the horizontal direction I'm looking (a wall portal).
     A small arrow or a tilt shows which way you'll come out.
4. **Left click** places the **blue** portal, **right click** the **orange** one (the same keys and
   colours as the spells). Placing one moves it if it already exists.
5. Press the Focus key again, or **Esc**, to leave: time returns to normal. There's an option to
   leave automatically once both portals have been placed this time.

Example: you're falling off a cliff. Focus, look down, put a floor portal (facing up) just under
you and a wall portal on the cliff face, leave Focus. You drop into the floor portal and fly out of
the cliff sideways with your falling speed, using the existing flight code.

### Cost and limits (proposed defaults, all in the F1 menu)
- **Magicka per second** while in Focus (like a concentration spell), plus the normal portal cost
  per placement. Focus ends when Magicka runs out.
- **Cooldown** after leaving Focus, like a shout's recharge (default 10 s; 0 = none).
- **Time factor** (default 0.1 = 10 % speed; vanilla Slow Time ranges from 0.3 to 0.1).
- **Maximum time in Focus**, measured in real seconds (default 15 s), so it can't become a pause
  button.

### How it works (engine mechanisms)
| Piece | Mechanism | Vanilla analogue | Confidence |
|---|---|---|---|
| Slow time | `BSTimer::SetGlobalTimeMultiplier` (in CommonLib) | the Slow Time shout and the console's `sgtm` use the same engine multiplier | 90 % (spike: `sgtm 0.1` through DevBench) |
| Freeze movement, keep looking | `ControlMap::ToggleControls` with movement, fighting, menu and activate off and looking on (not sneaking: that stands you up) | `Game.DisablePlayerControls` (used by every cutscene) | 85 % |
| Read wheel, clicks and R | SKSE `InputEvent` sink; while in Focus the plugin consumes those inputs | ordinary SKSE input mods | 85 %: wheel normally zooms or switches camera view; that control must be blocked too |
| Ghost sphere | a third sphere reference, moved every frame (as the existing spheres are placed now) | Hearthfire / furniture-placement mods move a preview reference | 90 % |
| Surface snap | the same camera ray test the bolt placement already uses (normal, point) | the existing bolt placement | 95 % |
| Place | the existing `Portals::Place()`, which already supports open-air placement ("open air at max range, facing caster") | the existing feature | 95 % |
| Falling while in Focus | physics runs on slowed time, so a fall slows down automatically | the Slow Time shout does the same mid-jump | 85 % |

### Safety (the part that would otherwise go wrong)
- **Always restore** the time multiplier and controls on: leaving Focus, death, any menu opening
  (dialogue, a loading screen, the console), `kPreLoadGame`, and a plugin error. Restore the
  **value that was there before**, not 1.0, so it doesn't cancel a Slow Time shout already running.
- Save: block saving while in Focus (or leave Focus first) so a save is never made in slowed time.
- First live test: in an empty interior, then on a cliff, then in combat with the passive bandit.

### Not in the first version
- (Not wanted, 2026-11-17) Moving or rotating an **existing** portal by grabbing it (possible later: click a placed sphere
  to pick it up).
- Gamepad bindings (keyboard and mouse first; tell me if you play with a controller).
- (Not wanted, 2026-11-17) Fine rotation to any angle (the four facings above cover floor, ceiling, wall and toward me).

---------------------------------------------------------------------------------------------------

## Part B: Spot-style powers

The Spot's signature moves are: reaching through portals into places he shouldn't (the ATM
robbery), punching and kicking people from across the room, letting attacks pass through holes in
his body, dropping people through the floor into somewhere else, and stepping through to anywhere.
Each power below names the comic or film moment, what it does in Skyrim, how it would be built, and
how sure I am.

All of them are **Alteration** spells or powers (portal magic is Alteration, like Telekinesis),
console-only to begin with, each switchable in the F1 menu.

### Tier 1: cheap, mostly records or existing code (best first)

**1. Reach Through (locks).** *He reaches into a locked vault.*
Aim at a locked door or chest within range and cast: a small portal opens on it, you hear the lock
click, and it is unlocked (a chest also opens). Lock difficulty is capped by Alteration skill:
Novice locks at any skill, up to Master at 75+ (configurable). **"Requires key" locks are never
opened** (quest locks stay safe). Opening an **owned** lock counts as the same crime as picking it
if you're seen.
Mechanism: the engine's lock data on the reference (unlock), then activate it for the player.
Vanilla analogue: lockpicking, which sets the same lock state. Confidence 85 %. The crime part is
the uncertain bit (75 %).

**2. Long Reach (activate anything at range).** *He grabs things across the room.*
Aimed spell: activates the target as if you were standing there. Pull levers, press buttons, ring
gongs, open doors, take an item **straight into your inventory**, read a book on a shelf across a
trap room. Taking an owned item is theft, as normal.
Mechanism: `TESObjectREFR::ActivateRef(player)` on the reference under the crosshair.
Vanilla analogue: Telekinesis (items only, and they come to your hand). Confidence 85 %.

**3. Pocket Dimension (portable storage).** *Things he stashes "in the spot".*
A power that opens a private chest anywhere. Its contents are kept in the mod's own chest in a
holding cell.
Mechanism: an owned CONT reference, activated remotely (the standard portable-storage method).
Vanilla analogue: the Hearthfire storage chests. Confidence 90 %.

**4. Disarm Portal.** *He pulls the gun out of someone's hand.*
Aimed spell: the target's weapon is yanked through a portal and lands **at your feet** (or straight
into your inventory, as an option).
Mechanism: the vanilla **Disarm** effect type (records only), plus moving the dropped weapon.
Vanilla analogue: the Disarm shout. Confidence 85 %. Records only, apart from the "to your feet"
move.

**5. Trapdoor.** *He drops people through the floor into somewhere else.*
Aimed at an enemy: a portal opens under their feet and they fall out of one high above (default
about 15 m up, so they take fall damage), or out of your existing orange portal if one is placed.
Big enemies (dragons, giants) are immune, as an option.
Mechanism: the existing actor teleport plus flight code (proven in testing), with a temporary exit
point. Vanilla analogue: none direct. The engine's own fall damage does the hurting. Confidence
85 %.

**6. Blink (short portal step).** *Stepping through to the other side of the room.*
A quick power: you step out at the spot you're looking at (up to about 15 m), keeping your momentum.
Mechanism: the existing player teleport with a temporary pair of portals. Vanilla analogue:
Whirlwind Sprint (movement shout). Confidence 90 %.

### Tier 2: moderate engineering

**7. Hole in Me (pass-through).** *Punches and bullets go through holes in his body.*
While it's held (concentration, like a ward), projectiles that would hit you **pass straight
through**: they continue out of your back. Reflection Ward's sibling, using the same detection, but
the projectile carries on and isn't sent back. Combined with Reflection Ward you'd choose dodge or
return.
Confidence 80 % (shares Reflection Ward's untested assumptions).

**8. Melee pass-through.** *A sword swing goes in one hole and comes out at the attacker.*
A chance (default 25 %) that an incoming melee hit is negated and the attacker takes the damage
instead.
Mechanism: a perk with the **Mod Incoming Damage** entry, plus the engine's **ReflectDamage**
actor value (the vanilla mechanism for "damage goes back to the attacker"; I still need to confirm
which vanilla items use it). Confidence 70 %: research first.

**9. Portal Punch (long-range melee).** *He punches someone from across the room.*
Mark an enemy with the spell. For the next few seconds, your melee swings **also hit them** wherever
they are within about 20 m, with a small portal flash beside them.
Mechanism: listen for the player's weapon-swing animation event, then apply a real weapon hit to the
marked target. The real hit is the hard part: it has to count as a normal attack for skill XP,
crime, enchantments and perks. Confidence 65 %: needs a research spike (how existing "ranged
melee" mods deliver the hit).

**10. Exile.** *He dumps someone in another dimension, or another city.*
Mark a spot (a power, "Anchor"). Later, Exile sends a target there: an enemy is dumped at your
anchor (say, the middle of a lake, or a jail cell you found). It works across cells, and AI may walk
back.
Mechanism: a persistent marker in the mod's ESP, moved to the anchor point; the target is moved to
it with `MoveTo` (handles other cells). Confidence 80 %. Essential and quest NPCs are excluded.

**11. Anchor and Recall (personal travel).** *Stepping between places.*
Using the same anchor: Recall steps **you** back to it through a portal, from anywhere outside a
locked area. A Morrowind-style Mark and Recall. Confidence 90 % (`player.MoveTo` on a persistent
marker is a standard method).

### Tier 3: spectacle, higher risk (later, if you want them)

**12. Spy Hole.** NOT WANTED (2026-11-17): the see-through portals do this. Look through a distant portal: the camera moves to the far portal while your body
stays put, using the free camera. Confidence 60 %.

**13. Pickpocket at range.** Reach into an NPC's pocket from a distance. The pickpocket menu
expects you to be close and sneaking; confidence 50 %.

**14. Portal Barrage.** NOT WANTED (2026-11-17). Several small portals in front of you each throw back a stored projectile
(projectiles Hole in Me catches are stored, then released). Confidence 60 %.

### Also free with what exists
- **Infinite fall**: a floor portal under a ceiling portal already loops you, gaining speed (with
  Long Fall Boots for the landing). Nothing new to build.
- Reflection Ward's description can be reworded as portals ("opens a pair of portals that send
  attacks back"), with portal-coloured ward visuals later.

---------------------------------------------------------------------------------------------------

## Packaging (recommendation)

Put **everything into Portal Spheres**, as modules each switched on or off in the F1 menu, including
folding Reflection Ward in. It's for personal use, so one DLL and one ESL avoids the versioned API we
agreed would be needed for a dependent mod, and the projectile code that is currently duplicated
merges naturally. The ESL has room: we use 12 of 2048 FormIDs.

Build order (each one built, unit-tested and live-tested before the next):
1. **Portal Focus** (Part A), the foundation; Blink and Trapdoor reuse its temporary-portal code.
2. Tier 1 records-and-small-code powers: Reach Through, Long Reach, Pocket Dimension, Disarm Portal.
3. Trapdoor and Blink.
4. Hole in Me, after Reflection Ward passes its own in-game test.
5. Exile and Anchor/Recall.
6. Research spikes for Portal Punch and melee pass-through; then build if they work.

## Decisions for the user
1. One mod (recommended) or separate mods?
2. Focus trigger: hotkey, power, or both? Which key? Keyboard only, or a controller too?
3. Focus cost: Magicka per second, cooldown, maximum time: keep the defaults above?
4. Which powers, from the list, and in what order?
5. Crime: should Reach Through and Long Reach count as crimes like lockpicking and theft
   (recommended), or never?
6. How to get the spells: console only for now, or spell tomes / a vendor?

---------------------------------------------------------------------------------------------------

## Requested changes from live testing (open)

- **Map Portal: keep the blue gate open so you can walk back** (user, 2026-10-14). **BUILT** (persistent
  markers 0x845/0x846 + per-colour gates; untested in game). Today the blue
  gate closes when you travel: the loading screen clears all spheres, and a pair only works while
  both spheres are loaded. Needed: a long-distance pair. The blue sphere stays at the origin and the
  orange at the destination; walking into either one when the other is in an unloaded area moves you
  there (`MoveTo` + loading screen, as now) and you come out of the far sphere. The spheres must
  survive cell changes: remember each one's cell/worldspace + position and recreate the sphere
  reference when its area loads, instead of clearing on every loading screen. Likely needs both
  spheres to persist in the save (co-save, or persistent refs/markers in the holding cell). Decide
  together with "Recall leaves a portal behind" if wanted.
