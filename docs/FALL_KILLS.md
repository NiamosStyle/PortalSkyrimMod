# Fall kills -> Conjuration XP (added 2026-10-17)

Status: **WORKS in game (2026-10-17).** Deployed with the 6 s landing window; the user saw `[fallkill] ... AWARDED` after a portal fall kill. Still untested: the negative cases below (bow kill, 30 s expiry, follower) and whether the Conjuration bar/level-up looked right.

## What it does
An NPC that goes through a portal sphere or rune and then dies from the fall gives the player
Conjuration skill XP, the way Destruction levels from damage and kills. Fall damage has no attacker,
so vanilla credits nobody; the portals are the player's doing, so the player gets it.

XP = `FallKillXP` (default 41) + victim level x `FallKillXPPerLevel` (default 2.0), through
`PlayerCharacter::AddSkillExperience(kConjuration, xp)`, the same call Hollow Body and the Ward use
(so the HUD skill bar and level-ups behave normally). INI section `[FallKills]`; two sliders on the
menu's "Other powers" block. 0 + 0 turns it off.

## How (src/FallKills.h / .cpp)
1. `Boots::NotifyTeleport` (already called from the three exit paths: `Portals.cpp` x2, `Runes.cpp`)
   now also calls `FallKills::Mark(actor)`. Player and already-dead actors are ignored. A marked actor
   is "portal-linked" for 30 s (`kLinkWindow`).
2. `FallKills::OnFrame()` (called from `Portals` right after `Boots::OnFrame()`) watches ONLY the marked
   actors: airborne = character controller without `kSupport` (same test as the Boots debug watch),
   remembering the last airborne time. Independent of the Debug setting.
3. A `TESDeathEvent` sink (`FallKills::Install`, registered at kDataLoaded, no records needed). For a
   linked, non-player actor with `dead == true` it awards XP when ALL hold:
   no killer (`actorKiller` null) AND linked within 30 s AND (airborne now, or last airborne <= 6 s
   ago) AND not a player teammate AND xp > 0.
4. `FallKills::Reset()` on kPreLoadGame.
Every death of a linked actor logs one `[fallkill] ... -> AWARDED / no award` line with the reasons
(Debug on, or warn level otherwise: the line is `info`, so turn Debug on to see it).

## Decisions
- Player-credit rule: "no killer + was airborne/just landed + came through a portal". Arrows, spells and
  blades never pay (they have a killer). Allies (`IsPlayerTeammate`) never pay.
- Exploit risk: user said not to worry (2026-10-17: "it's actually a lot harder than you'd think").
  No cooldown or cap was added.
- Fits the earlier rule: no cheap levelling, XP only when the mechanic actually does something.

## To verify in game (the first thing next session)
1. Debug on. Put a portal pair so a hostile/neutral NPC walks into one and exits high over a drop
   (a ledge or a ceiling pair). Let it fall.
2. Read `SKSE/PortalSpheres.log` for `[fallkill]`. Expect `noKiller true, linked true, fell true -> AWARDED`
   and the Conjuration bar moving.
3. Unknowns, in order of risk: (a) `TESDeathEvent::dead` is true on the real death (if no `[fallkill]`
   line ever appears, try dropping the `!dead` check); (b) the death event may arrive before the actor's
   controller reads "supported", which the landing window covers. FIRST TEST (2026-10-17, Frost Troll, 63 m): death event arrived 2.0 s AFTER landing, so the original 1 s window gave `fell false -> no award`; window widened to 6 s (the log line proved the sink, linking and no-killer detection all work); (c) a DoT (bleed/burn) death with
   no caster would also pay if the actor was just in the air, which is acceptable.
4. Negative tests: kill a linked NPC with a bow in the air (no pay); let a linked NPC walk away and die
   30+ s later (no pay); a follower (no pay).

## Files touched
New: `src/FallKills.h`, `src/FallKills.cpp`. Edited: `CMakeLists.txt` (source list), `src/Boots.cpp`
(Mark call + include), `src/Portals.cpp` (OnFrame call + include), `src/main.cpp` (Install, Reset),
`src/Settings.h/.cpp` (`fallKillXP`, `fallKillXPPerLevel`, `[FallKills]`), `src/Menu.cpp` (2 sliders).

## Calibration (2026-10-17)
Defaults were first 15 + 1/level (a guess). Changed to **41 + 2/level**: 41 = skill points of one vanilla Firebolt
hit (read from Skyrim.esm: Firebolt cost 41, effect skill-use mult 1.0). `AddSkillExperience` takes points; the skill's
AVIF Use Mult is applied after (Destruction 1.35, Conjuration 2.1). A level 22 victim = 85 points ~ 180 Conjuration XP,
~45% of a level at skill 15, ~4% at 50. A vanilla Firebolt kill of that 460-HP troll would be ~18 hits ~ 750 points, so
this is deliberately far smaller. Other options considered: 15 + 1/level (minor bonus) and ~1.6 points per HP of
the victim (vanilla-faithful, very generous). Full numbers: KNOWLEDGEBASE.local.md "Vanilla Destruction skill XP".
Destruction pays on HIT, not on cast (Value Modifier archetype; user was ~90% sure, the disassembly notes agree).
An existing INI without a `[FallKills]` section just takes the new defaults; one saved from the menu keeps its old values.
