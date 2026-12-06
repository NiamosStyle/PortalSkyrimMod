# Portal Spheres — in-game test script

## Status (2026-10-13 live session, Dragonsreach)

| Step | Result |
|---|---|
| 1 Load | PASS |
| 2 Visual | PASS: persists, colours right, orb centred on the hit zone (after the offset fix). A faint 3.5 s seam remains (accepted). |
| 3 Placement | PASS (surface + open air at 60 m), after fixing the bolt ray hitting the caster. |
| 4 Single sphere | PASS |
| 5.1–5.2, 5.4 Teleport, momentum, cooldown | PASS (momentum held 70–122%). Side-entry behaviour kept by user decision (README). |
| 5.3 Fall damage | PASS: 28 m jump into Blue, 0 damage (control: a 14 m fall beside it did 210). |
| 6 Enemies | PASS: wolf with momentum; follower/paralysed/essential skipped (DevBench two-hop test, below). Scene skip tested (user, 2026-11-28). ⚠ The original "dead skipped" PASS was vacuous: `MoveTo` cannot move a ragdolled corpse, so the corpse never entered the sphere. |
| 7 Projectiles | Firebolt PASS, player arrows PASS (5/5 aimed at the orb centre). 7.3 (enemy archer/mage) SKIPPED by user decision: same code path as the player's projectiles (shooter-agnostic). |
| 8 Lifetime | PASS: save/load, load door, fast travel. |

**All tested** (confirmed by the user 2026-11-28): enemy archer/mage, scripted scenes, mounts and kill-moves, Long Fall Boots (step 9), the Spot powers (step 10), aim mode and portal circles (step 11), Reflection Ward (step 12).

## Settings menu, ragdolls and flight (v1.1, 2026-10-13/14, Whiterun exterior) — all PASS

| Item | Result |
|---|---|
| Menu (SKSE Menu Framework, F1) | PASS: both pages show; checkboxes save at once to the INI in the MO2 mod folder (not overwrite/); Debug toggle takes effect live; Visual size resizes live; Reset rewrites every key to its default. |
| Living ragdoll | PASS: Fus Ro Dah'd bandit, 18 bodies moved, speed kept (793 u/s), got up where he landed. |
| Corpse (Corpses toggle off) | PASS: shouted corpse went Blue → Orange, 293 u/s in and out. |
| Floor compass option | PASS: floor → floor in (−775, 88, −33) → out (−775, 88, +33). Off restores the old rule. |
| Straight-out option | PASS: four entries from different directions all left along the wall's facing at the entry speed. |
| No-bounce (3 s) | PASS: falling back into the exit sphere within 3 s did nothing. |
| Mid-air hover (engine, also in v1) | FIXED: about 1 s after a teleport the controller flips to OnGround without support. It is now caught every time (trace: `[flight] ... false OnGround`). |
| Horizontal speed in flight | FIXED: it was 90% gone in 0.13 s; now held at about 100% of the exit speed (multiplier about 1.43) until landing or a wall. |
| Flat floors for floor → wall (compass on) | PASS: a straight drop into a tilted floor left the wall nearly horizontal (−66 u/s down vs −320 before). |
| Stale-sample fling (v1 bug) | FIXED: no flings back through the other sphere in any v1.1 test. |

**Test recipe for live NPCs:** teach Fus Ro Dah (`player.teachword/unlockword 13e22-13e24`,
`addshout 13e07`, `forceav shoutrecoverymult 0`), spawn a passive bandit (`0x00037C02`,
Aggression 0) about 4 m in front of the player, put a floor sphere behind him, and shout. For a
corpse, `Kill` him first and shout the body.

**Scripted-scene skip, mounts, kill-moves, enemy archer/mage:** tested (confirmed by the user 2026-11-28).

⚠ Test NPCs: a wolf with `EnableAI false` still attacked the player; `PushActorAway` force 0 does
not ragdoll. Use a passive humanoid and the player's own shout instead.

⚠ Don't script drops with `player.setpos`: each console command runs after a delay, so the player
lands before the sideways moves finish. That killed the test character twice. Have the player
jump off a real ledge into the sphere, with a temporary `player.modav health` safety net.

**Two-hop skip-rule test (DevBench, no player input):** `MoveTo` the actor 150 units from the
sphere, wait 1 s, then `MoveTo` it to the sphere centre. A single jump straight into the sphere is
ignored by design. Always run a live control actor the same way.

⚠ Don't fire damaging spells from DevBench (`Spell.Cast` / `RemoteCast`) near the player: in
testing, both hit and killed the player instead of flying to the target.

Runtime: Skyrim SE **1.7.104**, SKSE 2.3.1, launched **through MO2's SKSE entry** (the plain
"Skyrim Special Edition" entry loads no SKSE plugins). Borderless window + `bAlwaysActive=1` are
already set, so DevBench keeps answering while the game is alt-tabbed.

**DevBench is installed (1.28.0).** Once the game is running with a save loaded, tell Claude
"game is up" — steps marked **[DB]** can be driven and read back by Claude through
`tools/devbench-cli.sh`, so you only have to look at the screen and move where asked. Steps
marked **[YOU]** need your eyes or hands.

## 0. Setup (once)

1. Build the DLL (README → *Build*). `ctest` must report the math checks passing.
2. In MO2, create a mod named **Portal Spheres** containing:
   - `PortalSpheres.esp`, `meshes/`, `textures/`, `SKSE/Plugins/PortalSpheres.ini` from `data/`
   - `SKSE/Plugins/PortalSpheres.dll` from the build
   (or configure with `-DPORTALSPHERES_DEPLOY_DIR="<MO2 mods>/Portal Spheres"` and build — it copies all of it).
3. Enable the mod and tick `PortalSpheres.esp` in MO2's plugin list.
4. For testing, set `Debug = true` in the mod's `SKSE/Plugins/PortalSpheres.ini`.
5. Launch via MO2 → **SKSE**, load a save **in an interior with walls** (e.g. Breezehome:
   `coc WhiterunBreezehome` from the main menu also works).

## 1. Load check  [DB]

1. Open `Documents/My Games/Skyrim Special Edition/SKSE/PortalSpheres.log`.
   **Expect:** `loaded on runtime 1.7.104`, `forms loaded; bolt range 4200 units`, and three
   `hooked ...` lines (PlayerCharacter::Update, MissileProjectile::UpdateImpl, ArrowProjectile::UpdateImpl).
2. `skse64.log` lists `PortalSpheres.dll` as loaded with no "rebuild" / version warning.
   **Report:** paste both logs if anything differs.

## 2. Sphere visual  [DB] place, [YOU] look

1. Console: `help PS_PortalSphere 4` → note the two ACTI FormIDs (FE-prefixed, end in `806`/`807`).
2. `player.placeatme <...806>` then `player.placeatme <...807>`.
   **Expect:** a blue and an orange version of the Conjuration summon flame, both visible
   continuously for **at least 30 s** — no fade-out after ~3 s, no repeated portal open/close
   sound, no visible jump or flicker every 3.5 s.
   **Report:** does each persist? colour OK? any seam/jump? size compared to you (target ≈ 1.8 m).
   If the size is wrong, change `VisualScale` (visual only) — no rebuild needed.
3. `prid <ref>` + `disable` + `markfordelete` to remove them (or just reload).

## 3. Spells and placement  [DB] grant, [YOU] cast

1. `player.addspell <Blue Portal SPEL>` and `player.addspell <Orange Portal SPEL>`
   (`help "Blue Portal" 4`, `help "Orange Portal" 4`).
2. Equip Blue Portal; tap cast at a wall ~5 m away.
   **Expect:** fires on release with no charge-up; bolt flies; blue sphere appears against
   the wall, sitting just out from it. Log: `[place] Blue sphere ... (surface, hit normal)`.
3. Cast Orange Portal at the floor. **Expect:** orange sphere on the floor; log `facing (0.0, 0.0, 1.0)`
   (approximately). Log also prints `[pair] live`.
4. Recast Blue at another wall. **Expect:** the old blue sphere disappears, a new one appears.
5. Go outside (or a big hall), aim at the sky and cast. **Expect:** after ~60 m the bolt stops and
   a sphere opens in the air; log `open air at max range, facing caster`.
6. Magicka cost is moderate (30 base, halved by Novice Conjuration perk).

## 4. Single sphere  [YOU]

1. Reload, cast only Blue, walk into it.
   **Expect:** HUD message "The other portal is not open." and nothing else. Not repeated more
   than once per ~2 s.

## 5. Player teleport, momentum, fall damage  [YOU] + [DB] log read

1. Blue on a wall, Orange on another wall. Walk into Blue.
   **Expect:** you come out of Orange, a little way out from it, turned to face out of it.
   Log: `[teleport] actor 00000014 ...` and `[velocity] actor ... in ... -> out ...`.
2. Orange on the floor below a ledge, Blue on a wall. Sprint into Blue.
   **Expect:** you are launched up out of the floor sphere. Log line `momentum held (..%)`
   or `momentum NOT held` — **report which**.
3. Fall damage: put Blue on the floor at the bottom of a long drop (≥ 15 m), Orange on a wall at
   floor level elsewhere. Jump down into Blue. **Expect:** you exit Orange **without** fall damage
   from the drop above Blue. **Report:** health before/after.
4. Cooldown: place the two spheres facing each other ~3 m apart and walk into one.
   **Expect:** one teleport, not an endless bounce.

## 6. Enemies  [DB] spawn, [YOU] lure

1. `help EncBandit01Melee 4` → pick any NPC_ FormID from the list, then `player.placeatme <id>`
   (any hostile works). Lure it through Blue.
   **Expect:** it comes out of Orange; log `[teleport] actor <id> '<name>'`.
2. With a follower (e.g. Lydia), walk through: the follower is **not** teleported.
3. Kill an NPC and push/ragdoll it into a sphere: dead bodies are **not** teleported.
4. **Report:** any `momentum NOT held` or `no character controller` warnings for NPCs.

## 7. Projectiles  [YOU] + [DB] log read

1. Shoot an arrow into Blue. **Expect:** it exits Orange travelling out of it.
   Log `[teleport] projectile ...` + `[velocity] projectile ...`.
2. Cast Firebolt (or any bolt spell) into Blue. **Expect:** same.
3. Let an enemy archer/mage shoot through a sphere at you. **Expect:** same.
4. Flames, Sparks (beam), runes and shouts are out of scope — they should be unaffected.

## 8. Lifetime  [YOU] + [DB] log read

1. Place both spheres, go through a load door. **Expect:** spheres gone; log `spheres cleared (loading screen...)`.
2. Place both, fast travel. **Expect:** same.
3. Place both, **save**, load that save. **Expect:** no spheres; log `removed N sphere reference(s) carried in by the save`.

## 9. Long Fall Boots (new 2026-10-14; tested)  [YOU] + [DB] log read

Expected: with the boots, a landing does **25 %** of the damage the same landing does without
them (default `LongFallBootsReduction = 75`). The v1 control fall (14 m, 210 damage) should do about
**52** with the boots. Keep `Debug = true`: every landing of 3 m or more by you or a nearby NPC
logs one line like:

```
[fall] 00000014 'Prisoner' landed: drop 14.2 m below the engine's fall start, apex 14.6 m above landing;
       health 400.0 -> 347.5 (-52.5); Long Fall Boots WORN, engine fall damage factor x0.25
```

`engine fall damage factor` is the value the engine's own entry-point evaluator returns for that
actor (1.0 = no reduction). It is the direct check that the perk is active, separate from the
health numbers.

0. **Load check.** The log shows `Long Fall Boots: boots FExxx80B, perk FExxx808 (Mod Falling Damage, ESP value x0.25)`,
   `engine entry point 58: '...', 1 parameter(s)` and `Long Fall Boots: fall damage x0.25 while worn (75% reduction)`.
   **Report** the quoted entry-point name and the parameter count. If the count isn't 1, the log
   says the debug factor is disabled. The boots still work; only the log line loses its factor.
1. **Get them:** `help "Long Fall" 4` → note the ARMO ID (`FExxx80B`) → `player.additem FExxx80B 1`.
   **Expect:** "Long Fall Boots" in Apparel. Heavy Armor, armor 13, weight 10, and the
   enchantment line "Falling damage is reduced by 75%". Equip them: they look like vanilla Dwarven
   Boots, on both male and female characters (the dropped model is the Dwarven one too). Active Effects lists "Long Fall".
2. **Control (no boots).** Safety net first: `player.setav health 1000` (undo later with
   `player.setav health <old>`). Find a ledge of about 12–20 m (the 14 m drop from step 5.3 works).
   Take the boots off and jump. Log: `health ... (-N)`, factor `x1.00`, `not worn`.
3. **Same jump with the boots on.** **Expect:** the damage is about 0.25 × N (within a few points:
   the landing spot and regeneration differ slightly), factor `x0.25`, `WORN`. Do each jump twice
   if the numbers look off.
4. **Setting is live:** F1 → Portal Spheres → Tuning → *Long Fall Boots*: set 100 %, jump again.
   **Expect:** no damage, factor `x0.00`. Set 0 % → full damage, `x1.00`. Back to 75. (The Active
   Effects text only updates after re-equipping. That is expected.)
5. **NPC.** Spawn two passive bandits (`player.placeatme 00037C02` twice, `setav aggression 0`
   on each, `setav health 1000` so they survive). Give **one** the boots: click it, then
   `additem FExxx80B 1` and `equipitem FExxx80B`. Throw both off the same ledge with Unrelenting Force
   (recipe in the v1.1 section above), or lure them.
   **Expect:** two `[fall]` lines. The bandit with the boots has `WORN, x0.25` and about a quarter
   of the other's damage. ⚠ A ragdolled landing can also take physics-impact damage; compare like
   with like, and also report the factor.
   **If the booted NPC shows `x1.00`:** the perk isn't reaching NPCs through an equipped
   enchantment. Report it; that is the main open risk (see README *Limitations*).
6. **Portal flight.** Boots on. Floor sphere at the bottom of a drop, the other sphere high on a
   wall or in the open air (cast at the sky) so the exit launches you and you fall a long way
   after it. **Expect:** `[flight] ... landed after X s; Long Fall Boots WORN, engine fall damage factor x0.25`,
   then `[fall] ... landed after a portal exit: ...` whose drop counts from the flight's apex. The damage
   is a quarter of the same flight without the boots (repeat with them off for the control).
   Before v1.1 such a flight did no damage at all (fall start reset on exit). Now it counts from
   the apex.
7. **Unequip check:** take the boots off. "Long Fall" leaves Active Effects, and the next jump
   logs `not worn, x1.00`.

## 10. Spot powers (new 2026-10-14; tested)  [DB] grant + log read, [YOU] play

Built, unit tests 60/60, and xEdit's parser meets all 144 ESP expectations, but nothing has run in
game yet. The order below puts the **riskiest assumptions first**, so a wrong one is found
before the steps that depend on it. Keep `Debug = true`.

**Grant everything** (DevBench, or the console; `help "Portal" 4` gives the FExxx prefix):
`player.addspell FExxx810` (Focus), `813` (Reach Through), `816` (Long Reach), `819` (Pocket),
`81C` (Disarm Portal), `81F` (Hollow Body), `822` (Exile), `825` (Anchor), `828` (Recall),
`82B` (Exile Mark), `82E` (Map Portal), plus `800`/`801` (Blue/Orange Portal).

0. **Load check.** The log shows `[focus] forms: ghost true, spells true/true, slow-time screen effects true/true/true`,
   `[spot] powers loaded; holding cell FExxx840 ...`, `[reach] engine entry point 86: ..., N parameter(s)`,
   `[tomes] 13 spell tomes added ...` and **`[hollow] hit hook installed at 0x...`**. If it says
   `unexpected bytes at the hit call`, Hollow Body is off (no patch was written); everything else still works.

1. **Portal Focus: time and controls** (most new engine calls in one place). Shout key with Portal
   Focus equipped. **Expect:** the Slow Time shout's blue screen effect, the world at a tenth of
   normal speed, and the log line `time multiplier now 0.100`. ⚠ If it reads 1.000 the
   multiplier call's second argument is wrong: tell me, it's a one-line change. You can look around
   but not move, attack, jump or open the journal. The purple ghost sphere follows the
   crosshair and snaps onto walls and floors.
   - Wheel up/down: the ghost moves further/nearer, in open air.
   - Hold W / S: the ghost glides further/nearer for as long as the key is held; the player doesn't move.
   - R: the HUD says which way open-air portals face.
   - Left click → blue sphere at the ghost, right click → orange. Each costs a normal portal's Magicka.
   - Shout key **or** Esc closes it: time and every control come back. ⚠ Check that Esc does
     **not** also open the journal.
   - Let it run out: it closes itself after 15 real seconds, or when Magicka runs out.
   - **Falling:** jump off something high, Focus mid-fall: you fall very slowly. Put a floor
     portal under you and the exit on a wall, close Focus, and fly out sideways.
2. **Hollow Body** — **PASS 2026-10-14** (100 %, sword bandit 109 hp: 9 hits of 10.6/21.3 returned, player
   stayed at 2100, the bandit died to his own power attack). First try failed: NPC melee hits reach
   the hook with **flags 00000000** (no kMeleeAttack; a power attack has only 0x10000), so melee is now
   "melee weapon and no projectile". 0 % PASS (hits land normally; 10 swings = 10 log lines, no doubles). Players take ~3x the logged
   damage on Legendary (difficulty is applied after the hook): the returned damage now includes that
   multiplier (user's choice). Retest: the log shows `(x3.00 difficulty)` on Legendary. (relies on the hit hook). Cast it, set the chance to 100 % on the F1 Powers
   page, and let the passive bandit hit you (`setav aggression 2` on him, then back to 0 afterwards).
   **Expect:** your health doesn't drop, his does by the same amount, and the log shows `[hollow] 23.0 melee damage passed through the player into ...`.
   Then 0 %: hits land normally.
3. **Reach Through** (lock API and crime). Find a locked chest your skill allows
   (`player.setav conjuration 100` for testing).
   - **Expect:** it opens straight into the loot menu. A locked interior door opens; a locked
     *load* door only unlocks ("The lock clicks open.").
   - Too-hard lock: a refusal message and your Magicka back. A "requires key" lock is always refused.
   - **Crime:** do it on an **owned** chest in sight of the owner. **Expect:** a 5-gold trespass bounty,
     the same as being caught picking the lock (`player.getcrimegold`, or the hold's bounty in the
     journal). ⚠ This is the least-certain call: tell me what bounty you get, if any.
4. **Map Portal** (map message, custom marker, cross-cell move).
   - PASS 2026-10-14 (marker 290 m away, landed on the ground, orange sphere behind). Since then: the
     map closes by itself when you place the marker. Retest that, and the ground check retrying
     (log `[map] arrival z ... ground ...` should now give a number, not "not found").
   - Cast it: the map opens. Click an empty spot outdoors: the map closes by itself.
   - **Expect:** a blue gate sphere in front of you. Walk into it: a loading screen, then you
     stand at the marker on the ground (log: `[map] arrival z ... -> ground ...`), with an orange
     sphere just behind you.
   - Close the map without a marker: "No custom marker was placed".
   - **Two-way link (new):** after arriving, walk into the orange sphere behind you: you're back where
     you cast it, stepping out of the blue sphere. Walk into the blue: back at the marker. Save and
     load at either end: the sphere is still there (log `[link] ... end open`). Cast Map Portal
     again: the old link closes.
5. **Portal Cache.** Cast it: a chest called "Portal Cache" opens. Put an item in, save, load
   and cast it again: the item is still there. Repeat from a different city.
   **Ledger (2026-11-23, detect and report only):** after closing the chest,
   `PortalSpheres_PortalCache.txt` (next to `PortalSpheres.log`) lists what is inside. Loss test:
   put in 3 of one item and close; then from the DevBench console remove one without opening the
   menu (`exec "FE0xx842.removeitem <item> 1"`, with the ESL's real load index), save, load: a message
   box names the item, `PortalSpheres_PocketLosses.txt` has a line, the log has `[pocket] ... MISSING`.
   Load again: it reports again. Open and close the chest: the next load is quiet (`all ... present`).
   **PASS 2026-11-28** (Steel Plate Armor moved out by DevBench `RemoveItem` to the player: box + losses-file line +
   `MISSING` on two loads and on opening; after closing the chest, `all 315 kinds of item present`).
6. **Long Reach.** From about 20 m: a lever, a closed door, a sack, a loose item (it goes into your
   inventory), a corpse (opens its loot).
   - Refusals: a living NPC, a load door, a locked chest. Each gives a message and your Magicka back.
   - Take an owned item in sight of its owner: normal theft.
7. **Disarm Portal.** On a bandit holding a weapon, raised or not: it lands at your feet (log `[disarm] ... moved to the player`; if the
   engine ignored it you also see `engine did not disarm ... dropped ... itself`). Repeat on a bandit who just drew a second weapon.
   Details and history: `docs/DISARM_PORTAL.md`.
8. **Anchor and Recall.** Use Portal Anchor in Whiterun, walk away, cast Recall: you're back.
   Recall before any anchor is set refuses and refunds.
9. **Exile Mark + Exile.** Use Exile Mark somewhere remote. Exile the bandit: he vanishes ("... falls through a portal").
   Fast-travel to the mark: he's there. Refusals: a follower, an essential NPC, or an NPC above level 50.
10. **Tomes.** `help "Spell Tome" 4` lists all 13. Read one you don't know: you learn it. Wait 48
    h by a court wizard (e.g. Farengar) and check that NONE of these tomes is for sale (they are only on the falling body).

## 11. Aim mode, portal circles, power visuals (new 2026-10-14; tested)  [YOU] + [DB] log read

1. **Aim mode (Steady Hand style).** Equip Blue Portal, hold the cast button. After ~0.2 s time
   slows (x0.3) and a **purple sphere** shows where the bolt will open (first surface along the
   crosshair, else open air at 60 m). Turning stays at normal speed. Release: the bolt fires and
   time returns. A quick click fires without slowing. Log: `[aim] Blue portal held: time x0.30`,
   `[aim] ended (released)`. With Debug on, the first test also logs `[aim] hand N caster state S`:
   ⚠ send me those lines if aiming never starts (the hold states are guessed from CommonLib).
   Off switch: F1 → Powers → "Slow time while aiming".
2. **Portal Focus ghost:** it now follows the crosshair (before: stuck around you).
3. **Power visuals (small portal circles):** Reach Through and Long Reach (orange at your hand,
   blue at the target), Disarm Portal (blue at their hand, orange at your feet), Hollow Body
   (blue on you, orange on the attacker, per pass-through), Exile (orange under the target),
   Anchor / Exile Mark / Portal Cache (purple), Return to Anchor (blue on leaving, orange behind you on
   arrival). Check each circle is **centred** where described (the disc mesh is the summon portal
   without its orb; its centre is assumed to be the orb's).
4. **Portal circles for the main portals:** F1 → Tuning → "Portals look like circles", restart,
   cast both portals: dark swirling circles instead of glowing spheres; teleports unchanged.

## 12. Reflection Ward (folded in from the ReflectionWard mod; tested, see docs/WARD_BEAMS.md)

Same mechanics as the standalone mod's plan (C:/Modding/ReflectionWard/docs/TESTING.md, steps
2-7), now inside Portal Spheres: spell `FExxx850` (Conjuration Apprentice, concentration; reflections train Conjuration),
settings under `[Ward]` in PortalSpheres.ini and on F1 → Powers, log lines `[ward]` / `[reflect]`
in PortalSpheres.log. ⚠ Never fire damaging spells from DevBench near the player; use real
hostile NPCs (bandit archer `0x37C00` far away, mage `0x39D37` at 10+ m), in the wild.

1. Load: `[ward] forms: spell FExxx850 'Reflection Ward', effect FExxx851`.
2. Hold it: **no vanilla dome**; a **blue portal circle** hangs in front of your chest (size:
   `WardPortalScale`). Hand glow, hum and +60 armor as vanilla Steadfast Ward.
3. Archer head-on: arrows enter the circle and fly back (a small orange circle flashes where each
   one comes back out); log `[reflect] arrow ... predicted`. Some hit the archer and hurt him.
4. Mage: Firebolts / Ice Spikes come back the same way. Beams and flames are out of scope.
5. From behind (> 90 degrees off your aim): not reflected.
6. ⚠ First person: say whether the circle blocks too much of the view. It can be made smaller
   (`WardPortalScale`) or moved lower.

### 12b. Ward vs streams, beams and breath (2026-11-25: all PASS)

Run with `tools/wardtest.py` (see `docs/WARD_BEAMS.md` "How we test"): profile **Portal Spheres Test**, `coc EEarena`,
`python tools/wardtest.py spawn t:<kind>` then `run --manual --no-pin --seconds 15` (you drive, hold the ward).
Kinds: flames, frostbite, sparks, lightning, chain, firebolt, archer, shout, bigbolt (120). Dragon outdoors: `spawn dragon`.

| Check | Expect | 2026-11-25 |
|---|---|---|
| Flames / Frostbite / Sparks / Lightning / Chain | absorbed; sent back from an orange portal beside the mage, which follows it; 0 `status 2` | PASS |
| Attacker within ~1.6 m | log "too close"; nothing sent back; ward holds | PASS (Frostbite) |
| Dragon breath (outdoors) | blocked from the front, sent back beside the dragon | PASS |
| Firebolt / archer | out of the side portal at the shooter | PASS |
| Draugr shout | blocked, not sent back | PASS (11-24) |
| Strength | log `[ward] strength 60 -> 60+Conjuration`; magic menu shows it; big bolt 120 breaks below 120, holds above | PASS |
| Cost | ~20 Magicka/s holding the ward at any strength | PASS (22/s) |
| Ward down | no `leftover` warnings; all WardPower modifiers 0 | PASS |

## What to send back

- `PortalSpheres.log` (with Debug on) and `skse64.log`
- For each numbered step: pass / fail + one line of what you saw
- Screenshot of step 2 (both colours) if the look is off

## Recall in dungeons (2026-10-17)
Cause: Recall asked `Game.IsFastTravelEnabled()`, which is false in EVERY interior and during combat (UESP), not only
under a quest lock. Fix: Recall now asks `Game.IsFastTravelControlsEnabled()` ("false if EnableFastTravel(false) has
been called" -- Game.psc), i.e. the quest lock only. Map Portal still uses the strict check (unchanged, untested in
interiors). Each check logs `[spot] Game.<fn> -> true/false`.
To verify: set Portal Anchor in a dungeon (log shows `[anchor] ... set`), walk away inside it, cast Recall: expect
`[spot] Game.IsFastTravelControlsEnabled -> true` then `[recall] player -> ...` and you arrive at the anchor. Then
also try: anchor outside, Recall from inside a dungeon (cell change, tested), and anchor inside a dungeon, Recall
from outside (cell change into an interior, tested). Anchor itself already worked in dungeons (two `[anchor]` lines
in cell 000270AB in the 2026-10-17 log).

## Jail escape by portal (src/Jail.*, PASS in game 2026-11-23: step 1b from the Windhelm cell)
Vanilla, watched 2026-11-23: out of the cell -> `escaping jail true`; activating the jail's exit door ->
`escaping false, jail sentence 0, bounty +100` (Eastmarch 240 -> 340), then the loading screen. No items move
at the door: quest items stay on you but the menu hides them while jailed and shows them again;
gear and gold stay in the evidence chest.
1. Get jailed in Windhelm, pick the cell lock, step out (log: `[pursuit] changed: ... escaping jail true`).
1b. 12:07 run: a Map Portal straight from the CELL (escaping still false, sentence 1) did nothing with the
   first build; now the trigger is "prison faction set and (escaping or sentence > 0)". Test both: from the
   cell, and after stepping out. Quest items (hidden in the menu while jailed) must show again.
2. A sphere hop inside the jail's cell: log `[jail] ... within the same cell ...: still in jail` (untested).
3. Map Portal (or Recall) out: log `[jail] Map Portal out of jail: completing the escape ...` then
   `[jail] after: escaping false, prison faction 00000000 ..., jail sentence 0; 000267E3 bounty now <before+100>`;
   the escape notification shows; Riften guards leave you alone (no bounty there).
4. Cidhna Mine, quest NOT running (MS02 stage 0): PASS 2026-11-23 12:27. The Reach's escape bounty is 0, so
   the engine only clears the flag (prison record kept, items hidden). Fallback: we clear prison faction + sentence
   ourselves (`[jail] the engine left the prison record ...`); quest items showed again, Reach bounty unchanged (65),
   no message (by design, user's choice). With the quest RUNNING: untested; the README warns it will likely break it.
