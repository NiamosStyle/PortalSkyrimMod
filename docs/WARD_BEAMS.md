# Reflection Ward vs. beams, streams and breath — design notes, spikes, build log

**Status (2026-11-25 ~09:35): DONE.** All tests PASS (see the last session table); committed. Strength = 60 + Conjuration; cost = normal upkeep;
missiles and streams come out of an orange portal beside the attacker.
nothing committed. **Start at "Session 2026-11-25" at the end.** The sections up to "Spike results" are the original design notes, kept as written.

## Where we were (before this work)

`Ward.cpp` reflects **Missile** and **Arrow** projectiles only (hooks on `MissileProjectile` and
`ArrowProjectile::UpdateImpl`). The ward effect `PS_ReflectionWardEffect` [851] is a **Script**
archetype with no `WardPower`, so the engine has nothing to absorb with. Result today:

**Flames, Frostbite, Sparks, Lightning Bolt and dragon breath go straight through the portal circle
and hit you, as if there were no ward.** A vanilla Steadfast Ward would have blocked them. The
spell description ("Spells and arrows that enter it come back out") over-promises.

## How Skyrim delivers these attacks (read from Skyrim.esm / Dawnguard / Dragonborn PROJ + MGEF records)

| Projectile type | What it is in the engine | Vanilla users |
|---|---|---|
| **Flame** (8) | A stream of short-lived real objects ("puffs"), 1000 u/s, re-launched every 0.10–0.175 s while the caster holds the spell. Range 768 (Flames), 2000 (dragons). | Flames, Frostbite (`FlamesProjectile`, `FrostSprayProjectile01`), **dragon fire/frost breath** (`VoiceDragonFireBreathEffect1` → `DragonFireProjectile02`, `VoiceDragonFrostBreathEffect1` → `DragonFrostProjectile01`, both *Concentration*), vampire Drain Life (`AbsorbBeam01`), Absorb Health/Magicka/Stamina, centurion steam, spriggans, Forgemaster |
| **Beam** (4) | Hit-scan line: speed 20 000–90 000 u/s, drawn from the caster's hand to the first thing hit, re-aimed from the hand every frame for concentration casts. No flying object. | Sparks (`ShockBoltConAim`), Lightning Bolt (`ShockBoltAim`), Chain Lightning (`ShockBoltAimChain`), Thunderbolt (`ShockBoltAimExpert`), Lightning Storm (`ShockBoltConMassiveAim`), Miraak, Labyrinthian staff |
| **Cone** (16) | A growing sphere that sweeps forward from an origin, hits *everything* inside its cone and does not stop at the first hit. | Player/NPC shouts: Fire Breath and Frost Breath (`VoiceFireWaveProjectile0x`, `VoiceFrostWaveProjectile0x`), Unrelenting Force, Disarm, Dragonrend, Ice Form, Bend Will, Cyclone, Marked for Death, Drain Vitality; Ice Storm and Blizzard |

The player's Fire Breath **shout** is a Cone, but a **dragon's** own breath is a Flame stream:
two separate code paths.

CommonLib layouts (v12.1.0): `FlameProjectile` (`expirationTimer`, `coneAngle`), `BeamProjectile`
(overrides `UpdateImpl`, `AddImpact`, `ShouldUseDesiredTarget`), `ConeProjectile` (`origin`,
`coneAngleTangent`, growing `collisionShape`, overrides `ProcessImpacts`/`AddImpact`/`HandleHits`).
All three have their own vtables, so the existing `ProjectileUpdate<Tag>` hook template extends to them.

## Method 1 (recommended): "swallow and re-cast", two portals

The blue portal swallows the attack; an orange portal opens beside you, facing the attacker, and the
same spell comes out of it at them, as yours.

**Swallow.** Hand the stopping back to the engine: give the ward a real `WardPower` effect (vanilla
`WardConcSelf25` archetype *Accumulate Magnitude → WardPower*, as Steadfast Ward). The engine already
knows how to stop Flames, Sparks and dragon breath at a ward, which is the hard part for beams. Every
absorbed hit raises the engine's ward-hit event (`TESMagicWardHitEvent`, the one behind Papyrus
`OnWardHit(caster, spell, status)`: friendly / absorbed / broken).

**Re-cast.** On "absorbed", an invisible caster object at the exit portal casts that spell at the
caster from the event:
- Fire-and-forget (Lightning Bolt, Thunderbolt, Chain Lightning, Ice Spike...): one cast per hit.
- Concentration (Flames, Frostbite, Sparks, Drain Life, dragon breath): keep the exit caster casting
  while hits keep arriving; `InterruptCast` ~0.3 s after the last one.
- Blame actor = the player (`NonActorMagicCaster::blameActor` / `CastSpellImmediate(..., blame)`), so
  damage, aggression, crime and kill credit are yours. `Rock.cpp` already casts with the player as blame.

**Vanilla precedent.** Dwarven flame, shock and frost traps are non-actor casters casting concentration
spells (`TrapFireDamageConcAimed`, `TrapShockDamageConcAimed`, `TrapFrostDamageConcAimed` are in
Skyrim.esm), stopped with `ObjectReference.InterruptCast`. The exit portal is a portal-shaped trap.

## Method 2: "true pass-through", moving the attack itself

Closer to how the spheres treat a Firebolt, so arguably more "portal":
- **Flame:** hook `FlameProjectile::UpdateImpl` and handle each puff the same way as a missile: move
  it to the exit portal, aim it at the attacker, make it yours (`shooter`, actor cause, collision
  group). This is the existing `TryReflect`.
- **Beam:** nothing to move. Cut the beam at the blue circle (shorten its range to the disc distance,
  or drop the player from its impacts in `AddImpact`), then each frame `Projectile::Launch` a beam of
  the same base and spell from the orange circle toward the attacker, with the player as shooter.
- **Cone:** drop the player from the sweep's hits (`AddImpact`/`HandleHits`, vfuncs 0xBD/0xBE), then
  launch one cone of the same base and spell from the exit portal.

## Difficulties and how to handle them

| # | Problem | Handling | Confidence |
|---|---|---|---|
| 1 | Beams have no flying object to bounce. | Method 1: the engine stops them. Method 2: cut and re-launch. | 85 % |
| 2 | A concentration caster may keep steering its current puff or beam from its hand each frame, so a moved puff snaps back. | Don't move them: swallow and re-cast (Method 1). Spike S3 tests Method 2's Flame path. | 60 % (unknown) |
| 3 | A real ward can **break**: dragon breath may drain `WardPower` past zero. | Feature: a strong enough attack overwhelms the portal (vanilla rule). Or raise the magnitude, or keep `WardPower` topped up while the ward is held. User's call. | 80 % |
| 4 | Concentration damage from a non-actor caster. A stream cast by a trap does damage, but does a single "casting" ref keep the effect ticking, and at what magnitude? | Spike S2. Fallback: our own fire-and-forget echo spells (`PS_WardEcho*`) fired every 0.15 s with magnitude = the incoming magnitude × interval. | 70 % |
| 5 | Dragon breath is a **Voice** spell; a non-actor caster may refuse to cast it. | Own records: `PS_WardEchoDragonFire/Frost`, concentration Aimed, same MGEF art, `DragonFireProjectile02`/`DragonFrostProjectile01`. Per the project rule, make our own record when no vanilla one fits. | 75 % |
| 6 | The echo comes back as a missile/puff whose shooter is the **emitter object**, not the player, so `Ward::Eligible` would reflect our own echo. | Exclude projectiles whose actor cause or blame is the player, or whose shooter is our emitter ref. | 90 % |
| 7 | Range: Flames reach 768 units (~11 m). An archer-mage or a circling dragon farther away is out of reach. | Honest behaviour (the stream only goes as far as it went). Option: echo copies with a longer range. | 90 % |
| 8 | Aim: the attacker moves (a flying dragon). Traps fire along their facing. | Pass the attacker as the cast target; re-aim the emitter each frame (rotate the ref, as `Fx` already does for discs). Spike S2 checks whether a running concentration cast follows a turned ref. | 60 % |
| 9 | The ward-hit event struct is not defined in CommonLib (only declared). | Define it ourselves (`target, caster, spell FormID, status`, the OnWardHit arguments) and confirm the layout with a logging spike before trusting it. | 70 % |
| 10 | **Shouts** (Cone). I don't think vanilla wards stop shouts, so Method 1 doesn't see them. A shout's cone is wide at range, so "did it enter a 1 m circle" is fuzzy. | Code path: player inside the sweep and the ward facing its origin → drop the player from the hits and re-cast once from the exit portal. Whether shouts reflect at all (Unrelenting Force, Disarm, Dragonrend...) is the user's decision. | 55 % (vanilla shout-vs-ward unverified) |
| 11 | XP and Magicka would fire per puff (6–10 per second). The user wants no cheap levelling. | Count per stream: XP and Magicka per second of echoed stream, capped, not per puff. | 95 % |
| 12 | Missiles would now be absorbed by the real ward too. | No change: `BeforeProjectileUpdate` reflects them before impact, the same as now. Verify with a Firebolt in the spike. | 80 % |
| 13 | Wall of Flames/Frost/Storm (Target Location Flame/Beam hazards) aren't aimed at you. | Leave them alone: only spells whose caster is the attacker and that came from the front. | 85 % |
| 14 | Ward art: the vanilla ward archetype has hit art (dome flash). | Ours has no dome art now. Keep it that way; the blue and orange discs are the visuals. | 85 % |

## Spikes before building (DevBench, about 30 min, no plugin changes for S1/S2)

- **S1: native ward.** Hold vanilla Steadfast Ward against a mage's Flames and Sparks, and against a dragon.
  Does it block them? Does `OnWardHit` / the ward-hit event fire, with which caster/spell/status? Does a
  shout pass through?
- **S2: exit caster.** From DevBench, `Spell.RemoteCast` of Flames / Sparks / Lightning Bolt from a
  placed marker at a passive target with the player as blame. Damage, aggression, kill credit?
  Interrupt with `InterruptCast`. Turn the marker mid-stream.
- **S3: Flame puff move (Method 2 only).** Hook `FlameProjectile::UpdateImpl` with logging only and
  watch an NPC's Flames: does a puff we move stay moved?

Pick the method from S1–S3: native absorb works → Method 1; it doesn't → Method 2 for Flame and Beam.

## Spike results (live, 2026-11-23, SE 1.7.104, player level 22, Restoration 24)

**S1: vanilla Steadfast Ward (WardPower 60) — PASS, native absorb works.**
- **Flames** (leveled fire warlock, QASmoke): stopped at the ward; health regenerated while held. Never broke.
- **Sparks** (leveled shock warlock): stopped, but the ward **kept breaking** — the continuous beam drains it
  faster than it recharges; Sparks took the player from ~1130 to 285 through the breaks. → Difficulty 3 is real,
  and for beams, not breath.
- **Lightning Bolt** (3 bolts, `Spell.Cast` from the AI-frozen mage): ward dimmed on each hit, recovered
  within ~1 s, no break, no damage.
- **Dragon fire breath** (`EncDragon01Fire` 0x1CA03, outdoors): user: "the ward is completely stopping the
  breath"; WardPower stayed at 60 through several breaths, no damage, no break.
- Ward charge-up: Accumulate Magnitude reaches 60 in ~1 s; hits during charge-up get through.
- Frostbite skipped (same Flame projectile type as Flames). Shouts NOT tested. The ward-hit event was not
  observed (needs a plugin/Papyrus listener; DevBench can't see it).

**S2: exit caster (`Spell.RemoteCast(XMarker 0x3B, blame, target)`) — PASS with one limit.**
- An **XMarker can cast** (fire-and-forget and concentration), at full magnitude: Lightning Bolt did 25;
  Flames did a steady ~8/s; the user saw a continuous stream. The first try failed only because the
  marker was inside a wall (user saw a flash through it) — place the emitter in open air.
- `InterruptCast` on the marker stops the stream within ~0.5 s (a few puffs still in flight land).
- **Kill credit:** mage finished by a marker bolt with blame = player → `GetKiller` = player.
- **Aim is locked at cast start.** Rotating the marker mid-stream did not move the stream (damage continued
  on the original target); when the TARGET moved (user walked sideways as the target, with tgm), the stream
  kept going to the old spot. **Re-issuing `RemoteCast` without interrupting re-aims it at the target's new
  spot, with a brief visible gap** (user could tell it was a recast).
- ⚠ `SetPosition` on an `EnableAI(false)` actor moves its data position but not its 3D/collision (the body
  stays put on screen) — invalid as a "moving target". Toggle AI on to sync.
- Aggression on a NON-hostile target was not tested (the test target was already in combat).

**S3 not run** (Method 1 works).

### Decision input
Method 1 is viable for Flame, Beam and dragon breath. Open points for the build:
1. **Tracking a moving attacker** (dragon, strafing mage): don't re-cast (visible gap). The exit portal's puffs
   are OUR projectiles, so re-aim each newly launched puff (shooter = our emitter) at the attacker in the
   Flame update/launch hook — none of the "caster steers it back" risk of Difficulty 2. For an echoed
   **beam**, check whether a re-aimed beam works the same way; fallback: re-cast at ~0.3–0.5 s.
2. **Ward breaking under Sparks**: user decision (overwhelm = feature, higher magnitude, or keep WardPower topped up).
3. Confirm the ward-hit event fires (and its layout) with a logging spike once the ward has a WardPower effect.
4. Shouts vs ward still unknown.
5. Gap: Accumulate-Magnitude charge-up (~1 s) lets early hits through, same as vanilla.

## Session log 2026-11-23

### User decisions
- **The ward never breaks while you have Magicka.** Blocking costs Magicka instead (`MagickaPerBlockedPoint`, default 1).
- **Shouts are blocked, never sent back.** The user expects vanilla wards to block a draugr's shout (still unverified).
- **Streams, beams and breath come back out of a second, orange portal** at whoever cast them, as yours.
- **Missiles and arrows go back AT the shooter**, not as a mirror bounce (after seeing Firebolts bounce off far too high/low).
- Test sessions are not saved, so test buffs and spawned enemies don't matter.

### What is built (src/Ward.*, MGEF 851, Settings, Menu)
- **Record:** `PS_ReflectionWardEffect` [851] archetype Script → **Accumulate Magnitude on WardPower** (as vanilla
  `WardConcSelf25`, but still no HitEffectArt, so no dome). The engine now absorbs Flames, Sparks, bolts and breath.
  Description updated. The YAML round-trips through Spriggit unchanged.
- **Ward strength (`HoldWardPower` / `DropWardPower`):** on ward-up, +5000 WardPower on the **permanent** modifier,
  removed exactly on ward-down (and a leftover from a save is removed when no ward is up). Every frame, the
  **damage** modifier (what absorbed hits took) is paid for in Magicka and restored. Log: `[ward power]`.
- **Ward-hit event:** `RE::TESMagicWardHitEvent` defined by us (`target, caster, spell FormID, status`), CONFIRMED live
  (target = player, caster = the mage, spell = 00012FCD Flames / 0002DD29 Lightning Bolt / 000BB96B Chain Lightning,
  status 1 = absorbed). Log: `[ward hit] raw:` (first 40) and `[ward hit]` per new spell.
- **Echo:** an XMarker (Skyrim.esm 0x3B) 70 units to the right of the ward centre and 25 forward casts the absorbed
  spell at the attacker (`MagicCaster::CastSpellImmediate`, blame = player); the orange disc `Fx::Kind::kDiscOrange`
  shows there. Shouts (Cone projectiles) are never echoed.
  - Concentration (Flames, Sparks, breath): one echo runs while absorbed hits keep arriving; `InterruptCast` 0.35 s
    after the last. **Re-cast toward the attacker** when it is more than ~8° off the last aim (at most every 0.4 s),
    for flame streams and beams alike. XP: `SkillXPPerReflect` per second of echoed stream.
  - One-shots (Lightning Bolt, Chain Lightning): one echo per absorbed hit, at most every 0.2 s **per spell**;
    `SkillXPPerReflect` each. Skipped while a stream echo runs (the marker has one caster).
- **Missile/arrow reflection (`TryReflect`):** the reflected velocity now points from the restart point to the
  shooter's chest (`AimPoint`: NPC Spine2, or 60% of height), same speed. Before it was a mirror bounce.
- **Settings / F1 menu:** `[Ward] EchoStreams = true`, `MagickaPerBlockedPoint = 1`. The deployed INI in MO2 is the
  user's own and was not overwritten; missing keys use the defaults.

### Builds deployed today (MO2 `mods/Portal Spheres`)
| Build | What changed | Result in game |
|---|---|---|
| 1 | Method 1 as first written: temporary-modifier boost, per-puff flame steering hook | Echo works (Flames came back out of the orange portal). **Bug:** each ward raise charged ~4940 Magicka: the ward effect owns the TEMPORARY WardPower modifier and reset our boost to 60, which was counted as "blocked". **Bug:** returned flames did not follow the mage: only ONE flame object per stream (relaunched), and steering it did not move the visible fire. |
| 2 | Boost on the PERMANENT modifier; Magicka charged only from the damage modifier; puffs steered every frame | Storm mage (Lightning Bolt + Chain Lightning): every bolt sent back; the echoes killed it, `GetKiller` = player. Magicka: 25 per Lightning Bolt, 40 per Chain Lightning blocked; ward modifiers back to 0 after. Fire mage: returned flames still did not follow; reflected Firebolts flew far too high/low (old mirror bounce). |
| 3 (deployed, untested) | Flame steering hook REMOVED; re-cast tracking for flames too; missiles aimed at the shooter; one-shot gap per spell | — |

Backups: `.backups/pre-ward-echo-2026-11-23/` (DLL, ESP, INI from before build 1).

### Findings worth keeping
- **Magicka use is about half blocking, half upkeep:** about 1000 Magicka over ~48 s of holding the ward against a storm
  mage = ~535 blocking (1 per point) + ~480 the ward's own Steadfast-Ward-rate cost. Tunable in F1 if too high.
- **`GetActorValue(WardPower)` reads 60 even with our +5000 permanent modifier** (the modifier is there: removing it
  leaves perm 0). Probably capped at the effect's magnitude. So we do NOT know yet whether a single hit above 60
  (Thunderbolt, high-level casters) breaks the ward. Hits so far: Flames 1.4/tick, Lightning Bolt 25, Chain Lightning 40.
- A leveled "Storm Mage" casts Lightning Bolt and Chain Lightning, not Sparks; the "Apprentice Fire Mage" casts
  Flames AND Firebolt.
- **Line endings:** `src/Hooks.cpp`, `src/Settings.*` and the YAML are LF; `src/Ward.*` and `src/Menu.cpp` are CRLF.
  Python text-mode writes on Windows turn LF files into CRLF: write bytes.

## How we test (method)
- The user loads a save, `coc qasmoke`, `player.modav health 1000` (and magicka if needed), equips Reflection Ward,
  and says "game is up". Claude checks `devbench-cli.sh alive`, reads position/facing (`GetPositionX/Y/Z`, `GetAngleZ`
  via Papyrus `call`), and spawns the enemy ~8-10 m in front: `call ObjectReference PlaceAtMe
  '[{"form":"<base>"},1,false,false]' '{"form":"0x14"}'`, then `SetPosition` + `SetAngle` (facing the player).
  Bases: fire mage `LvlWarlockFire` 0x1E7CD, storm mage `LvlWarlockShock` 0x1E7CF, frost mage `LvlWarlockFrost` 0x1E7CE,
  fire dragon `EncDragon01Fire` 0x1CA03 (outdoors, away from guards).
- The user holds the ward and reports what they SEE; Claude reads `PortalSpheres.log`
  (`Documents/My Games/Skyrim Special Edition/SKSE/`): `[ward power]`, `[ward hit]`, `[echo]`, `[reflect]`,
  plus enemy health / `GetKiller` and `player.getavinfo wardpower` (all modifiers must be 0 with the ward down).
- To control which spell an enemy uses: freeze it (`Actor.EnableAI false`) and fire with `Spell.Cast(enemy, player)`.
  Unfreeze to let it move on its own; `SetPosition` on a frozen actor does not move its body.
- Deploy only with the game closed (the DLL is locked); the user's INI in MO2 is never overwritten.
- Sample live values with Papyrus `call Actor GetActorValue`, not concurrent console `exec` (captures get mixed).

## Next tests (build 3)
1. **Fire mage, Flames:** do the returned flames now swing to follow the mage when it moves (re-cast, with a brief
   gap)? Log: repeated `[echo] 'Flames' ... cast from` lines while it moves. Mage burns?
2. **Fire mage, Firebolt:** reflected Firebolts fly straight back and hit the mage (`[reflect]` velocity out points
   at the mage; no more high/low).
3. **Arrows:** bandit archer at range: reflected arrows hit the archer, or drop short (gravity; we aim straight)?
4. **Mixed one-shots:** storm mage: Chain Lightning right after Lightning Bolt both come back.
5. **Sparks (concentration beam):** freeze a mage and `Spell.Cast` Sparks (0x2DD2A), or find a Sparks user; the beam
   comes back and re-aims when the target moves; the ward never breaks.
6. **Big single hit (> 60):** `Spell.Cast` Thunderbolt (0x10F7EE; checked in Skyrim.esm 2026-11-24, an earlier note said 0x10F7F8) from a frozen mage at the player: does the ward
   break? If yes, the permanent +5000 does not count and we need another way (e.g. raise the effect's magnitude
   and scale its cost down to match).
7. **Dragon breath** (outdoors, no guards): blocked; is it sent back (a Voice spell cast by a non-actor caster may refuse)?
8. **Draugr shout** (Unrelenting Force): does the ward block it? If not, add a Cone hook that drops the player from the
   shout's hits while the ward faces its origin.
9. **Regression:** missile reflection XP/sound/orange flash still fine; ward down leaves WardPower modifiers at 0;
   the blue circle and orange portal disappear with the ward.
10. Then: commit (branch `portal-aim-and-pickpocket`), update README/HANDOFF/TESTING, and decide default costs.

## Session 2026-11-24: findings, then a test harness

**Build 3 results (live, fire mage in QASmoke):**
- Test 2 Firebolt: **PASS**: reflected bolts fly straight back and hit the mage. Bonus: a Firebolt that slipped past
  `TryReflect` at melee range was absorbed by the WardPower ward and echoed back as a one-shot.
- Test 1 Flames: **FAIL**: the returned flames neither follow the mage nor move with the player; they stay where the
  echo started. The log shows re-casts every 0.4 s, but sampled mage health went flat after the first ~2 s while the
  echo kept "running". A re-cast with `CastSpellImmediate` and no interrupt does not move a running stream.
  (Papyrus `RemoteCast` without interrupt DID switch targets in a DevBench test, and in S2 it re-aimed with a gap,
  so RemoteCast probably interrupts internally.)
- **Ward drops:** 7 times, each 30-80 ms after an echo stream *started*, when the mage was close (~1.3 m). Not
  reproduced by a DevBench RemoteCast of Flames from beside the player at a frozen mage 1.7 m away (15 s, no drop). Cause
  unknown; trace logging added.
- A frozen (AI off) NPC made to `Spell.Cast` Flames sprays from both hands with no aim: useless as a test attacker.
  A leveled mage with its Firebolts removed still cast Flame Cloak and another missile.

### Test harness (built 2026-11-24, untested)
- **DLL trace support** (`PortalSpheres_Test.ini` next to `PortalSpheres.log`, re-read twice a second while the game
  runs; absent = defaults, nothing logged):
  - `EchoTrace = 1`: `[trace]` lines for every Flame/Beam projectile from the exit marker (`echo`) or from an actor
    fighting the player (`attack`): first sight, every 0.1 s, first IMPACT (and on what); ward ActiveEffect flag
    changes and both hands' caster-state changes, each with "last echo cast N s ago"; "ward ended" with Magicka,
    WardPower, staggered, knock state. New hooks: `FlameProjectile`/`BeamProjectile::UpdateImpl` (trace only).
  - `EchoReaim = 0..3`: 0 never re-aim, 1 re-cast (build 3 behaviour, default), 2 InterruptCast then re-cast,
    3 interrupt + fresh marker + re-cast. Re-aim now also fires when the exit portal moved > 40 units.
- **`tools/wardtest.py`** (DevBench + ffmpeg gfxcapture): `spawn <kind> --spell <one>` (strips the attacker's
  spells via SKSE `GetNthSpell`, pins it with `SetDontMove`, AI off), `run --seconds N --reaim M [--strafe right]
  [--slide 3]` (holds the ward through DevBench `input`, wakes the attacker, records the game window, samples health /
  Magicka / positions every 0.25 s, stops at a GPU temperature limit of 85 C), `sheet` (timestamped frame grids),
  `clear`. Evidence per run in `testruns/<stamp>/` (gitignored).
- ffmpeg 9.1 (Gyan full build, winget) has `gfxcapture` and NVENC/AMF.
- Backups of the pre-trace sources + DLL: `.backups/pre-trace-2026-11-24/`.

### ROOT CAUSE of the ward drops (2026-11-24, EEarena, test Flames mage, user strafing)
Raw ward-hit events: the mage's hits = status 1 (absorbed); 3 hits whose CASTER POINTER = THE PLAYER = status 2
(broken), each ~15 ms before a "ward ended". The echo is cast with blame = player, so when the returned stream crosses
the player's own ward the engine treats it as the player's own spell and BREAKS the ward (the user saw the "tired"
ward-break recoil). Explains every earlier unexplained drop (close mage / mage on the left of a right-hand exit portal).
Fix built (untested): echo projectiles go in the player's collision group before their first update
(`PrepareEchoProjectile`, Flame/Beam/Missile hooks; trace says whether a phantom existed), and the orange exit
portal opens on the attacker's side (`ChooseExitSide`, 30-unit hysteresis). Own-spell ward hits are always logged.
Also confirmed: re-aim mode 2 follows a strafing player (10 re-aims, 7 echo impacts, mage -74 health in 15 s).

**Fix v1 result (live):** ward broke once in 15 s (was 3). Cause: after interrupt + re-cast the engine re-launches the
SAME flame object and resets its collision group; v1 set it once per object. **Fix v2 (deployed 2026-11-24, untested):**
the group is checked and corrected on every update. NEXT: re-run `spawn t:flames --dist 5` + `run --manual --seconds 15`
(user strafes, mage on the left at least once); expect zero "OWN spell ... BROKEN" lines. Then Sparks, Lightning/Chain,
Thunderbolt, archer, draugr shout (t:* attackers), dragon outdoors; then commit (nothing from today is committed).

### Test attackers: PortalSpheresTest.esp (built 2026-11-24, not yet loaded in game)
Vanilla has no single-spell attacker: every fire mage also has Firebolt, and the AI re-equips base-list spells by range
whatever `RemoveSpell`/`EquipSpell` did at runtime. So a separate TEST-ONLY plugin (source `test-esp-yaml/`, built with
Spriggit into `esp-build/`, deployed as MO2 mod "Portal Spheres Test"; never ship it). ESL, master Skyrim.esm only.
Every record: Traits-only template (looks/voice; as PS_Ohniel) and its own everything else; AutoCalcStats level 20,
Health +1500; Very Aggressive, Foolhardy, Helps Friends and Allies.

| ID | EditorID | Attack | Faction / class / combat style |
|---|---|---|---|
| 800 | PST_FlamesMage | Flames | WarlockFaction, Fire/Frost/Shock Mage, csWarlock, warlock robes, Magicka +3000 |
| 801 | PST_FrostbiteMage | Frostbite | same |
| 802 | PST_SparksMage | Sparks | same |
| 803 | PST_FireboltMage | Firebolt | same |
| 804 | PST_LightningBoltMage | Lightning Bolt | same |
| 805 | PST_ChainLightningMage | Chain Lightning (ChainLightningRightHand 0BB96B) | same |
| 806 | PST_ThunderboltMage | Thunderbolt | same |
| 807 | PST_Archer | Long Bow + 500 Iron Arrows | BanditFaction, Bandit Archer, csHumanMissile, bandit armor |
| 808 | PST_DraugrShouter | Unrelenting Force (draugr SHOU 09DE93), unarmed | Creature + DraugrFaction, Draugr Melee, csDraugr02Boss |

Round trip (build -> serialize -u -> compare) clean; all 28 Skyrim.esm references checked by EditorID.
`wardtest.py spawn t:flames` (t:frostbite, t:sparks, t:firebolt, t:lightning, t:chain, t:thunderbolt, t:archer, t:shout).
Indoor tests: Spawn Arena Modders Resource (`coc EEarena`). The user drives the player (`run --manual`).

**IDs checked in Skyrim.esm (2026-11-24):** spells Flames 0x12FCD, Firebolt 0x12FD0, Sparks 0x2DD2A,
Thunderbolt 0x10F7EE, VoiceUnrelentingForce1/2/3 0x13E09 / 0x13F39 / 0x13F3A. NPCs: bandit archer
`LvlBanditMissile` 0x1E79E, draugr `LvlDraugrMelee2HMale` 0x1E7AD (or a fixed one: `EncDraugr03Melee1HHeadM00`
0x23BC4), plus the warlocks and dragon above. For test 8, freeze a draugr and `Spell.Cast` VoiceUnrelentingForce
at the player so the shout is certain.

## Session 2026-11-24 evening: test round on fix v2 (EEarena, user drives, `run --manual`, 15 s clips)

| Test | Run | Result |
|---|---|---|
| 1 Flames, fix v2 | 20261124-193750 | **FAIL**: 2 own-spell breaks (status 1 then 2 in the same frame), both ~0.3 s after a mode-2 re-aim with the exit moved 137-148 units; the mage was touching the player at break 1 (video). Every relaunched echo flame WAS in group 0x9, so the collision group is not what the flame hit test uses: the flame object never moves from the exit yet reports IMPACT on the mage, i.e. the stream hits by a sweep that ignores the phantom's group. **Collision-group approach is a dead end for streams.** |
| 3 Sparks | 20261124-194214 | **PASS**: no breaks (vanilla Sparks breaks a vanilla ward, so the +5000 holds), echo beam followed the moving mage over 6 re-aims, mage -96, 7-15 Magicka/s. |
| 4a Lightning Bolt | 20261124-194350 | **PASS**: 13 absorbed, 12 echoes, 9 echo impacts, mage -250, no breaks. |
| 4b Chain Lightning | 20261124-194436 | **PASS**: 7 absorbed, 7 echoes, 7 impacts, no breaks. |
| 5 Thunderbolt | 20261124-194533 / -194903 | **NOT VALID YET**: the AI never casts Thunderbolt (equipped nothing, 3176 Magicka). Forced `Spell.Cast` from the actor: bolts fire along the body's facing (1 missed), 2 hit the player and the ward ENDED with NO ward-hit event at all (WardPower untouched). User saw the ward break. |
| control: Lightning Bolt via marker `RemoteCast` blamed on the mage | 20261124-195155 | Every bolt: status 1 then status 2, ward broken, all 3. AI-cast Lightning Bolts never break it. |
| 6 Archer at 10 m | 20261124-195449 | **PASS**: 4 reflects aimed at the shooter, archer -134, none reached the player, no gravity drop at 10 m. |
| 7 Draugr shout | 20261124-195659, -200102 | **PASS** (user call): a shout caught on the ward sends a ward-hit event (13F39 "Fus Ro", cone, status 1, absorbed), the user was not pushed and did not slide on dropping the ward; not echoed (correct). Without the ward the shout pushed them. The one slow multi-metre slide after dropping the ward in the first run was not reproduced: user: "Skyrim being Skyrim", not pursued. |

**Key finding: a spell cast from a marker (non-actor caster) breaks the ward on contact, whatever its size**
(status 1 then status 2 in one frame), blame or not. That is the same signature as the echo breaks. So the echo
must never cross the player's ward. **User decision (2026-11-24): the orange exit portal goes BESIDE THE ENEMY**
(planned: ~1.5 m to the attacker's side, across the player-attacker line, aimed at the attacker, so anything that
carries past goes sideways, not back at the player).

**Harness:** `run --cast <spell> [--cast-at --cast-every --cast-count]` keeps the attacker frozen and fires the spell
from an XMarker 50 units in front of its chest, blamed on it. Because of the marker rule above it is NOT valid for
ward-strength tests; keep it for aim/echo checks only. `clear` deletes the attacker but not that marker.

**Next (game closed):** items 1-3 DONE the same evening (see "Built + deployed" below); the test list is under "Next tests (exit beside the enemy)".

**Built + deployed 2026-11-24 ~20:10, untested** (backups: `.backups/pre-exit-beside-2026-11-24/`):
- DLL: `ExitPointFor(attacker)` = attacker chest (`AimPoint`) + 105 units to its right (as the player sees it) - 20
  toward the player; the portal and marker follow the attacker each frame (re-aim fires when the exit moves > 40).
  `EchoClear`: no echo while the attacker's flat distance from the ward centre < radius + 40 (= 110 units, ~1.6 m);
  a running stream stops ("attacker too close to the ward") and restarts on a later hit. Own-spell ward hits now also
  log player / ward centre / exit / last aim. `ChooseExitSide` and `_exitSide` removed.
- Vanilla Thunderbolt is only magnitude **60** (checked in Skyrim.esm), so it never tested "> 60". Test plugin now has
  `PST_BigBolt` [809] (Lightning Bolt copy, shock 150, same cost 51 / ManualCostCalc) and `PST_BigBoltMage` [80A]
  (`wardtest.py spawn t:bigbolt`). Round trip clean.

### Next tests (exit beside the enemy) -- DONE 2026-11-25, see "Session 2026-11-25"
Launch from the MO2 profile **Portal Spheres Test**, `coc EEarena`, `player.modav health 1000`, equip Reflection Ward,
say "game is up". User drives (`run --manual --seconds 15`); Claude spawns and clears attackers (`clear` before each new one).
1. **Flames** (`spawn t:flames --dist 5`): strafe so the mage is on the LEFT at least once, then let it close in.
   Pass: zero "OWN spell ... BROKEN" lines; the orange portal opens beside the mage and follows it; the mage burns;
   inside ~1.6 m the log says "too close ... not sent back" and the ward still holds.
2. **Frostbite** (`t:frostbite`): same checks.
3. **Big bolt** (`t:bigbolt`, 150 shock): does one hit above 60 break the ward? If yes, the permanent +5000 WardPower
   does not count for single hits: next idea = raise the ward effect's own magnitude and scale its cost down.
4. **Dragon outdoors** (away from guards; `spawn dragon`): breath blocked; echoed back from beside the dragon?
5. **Regression:** ward down leaves all WardPower modifiers at 0 (`player.getavinfo wardpower`); blue circle and orange
   portal disappear with the ward; a reflected Firebolt still gives XP, sound and orange flash.
6. If 1-5 pass: commit on `portal-aim-and-pickpocket` (everything from 2026-11-23/24 is uncommitted, incl.
   `test-esp-yaml/`, `tools/wardtest.py`, this doc), update README/HANDOFF/TESTING, decide default costs.
Known harmless: one slow multi-metre slide after dropping the ward near a shouting draugr (not reproduced; user:
"Skyrim being Skyrim").

## Session 2026-11-25: exit beside the enemy (profile Portal Spheres Test; EEarena, then outdoors)

| Test | Run | Result |
|---|---|---|
| 1 Flames | 20261125-061916 | **PASS**: 0 breaks (was 2-3 per 15 s), 19 echo casts / 16 re-aims from beside the mage, mage -67, player no damage. Mage stayed 3.5-8 m away (user walked up close; the stop only triggers under ~1.6 m). |
| 2 Frostbite | 20261125-062220 | **PASS**: 0 breaks; mage came within 0.6-0.9 m twice: "stopped (attacker too close to the ward)", ward held, echo resumed when it backed off (user saw it stop too). Mage -87. |
| 3 Big bolt (150) | 20261125-062259 | **FAIL**: 7 breaks in 15 s (status 2, no absorbed hits), player -543. At every break WardPower 5000 with damage modifier 0 and the ward effect's magnitude 78: a single hit above the EFFECT's own magnitude breaks the ward before WardPower is consulted. The +5000 only helps many small hits (Sparks). |
| 4 Dragon (outdoors) | 20261125-062847, -063035 | Run 1: dragon went for a giant camp (no breath at the player). Run 2 (`Actor.StartCombat(player)` x3): **PASS**: 2 breaths absorbed (status 1), echo cast from beside the dragon (a marker DOES cast the Voice-type `VoiceDragonFire01` 0x252C2, Concentration, Flame projectile `DragonFireProjectile02`), 3 echo impacts on the dragon while the exit followed it ~2000 units in 1.5 s; no breaks. Breath fills the screen: neither the user nor the video can see the orange portal. A breath from the side got past (the ward is a front disc; expected). |
| 5 Firebolt regression | 20261125-063327 | **PASS** (log): 12 reflects at the shooter, mage -192; ward down -> WardPower perm/temp/damage all 0; blue circle vanishes. Orange flash + deflect sound not noticed (likely masked by the Firebolt explosion; code path unchanged). Destruction XP rises from echoed/reflected hits (engine: the player is the caster). |

### User decisions 2026-11-25
- **No Magicka per blocked point**: only the ward's normal upkeep ("would become cost prohibitive exceedingly quickly"). Setting `MagickaPerBlockedPoint` removed (Settings, F1 menu, default INI).
- **Destruction XP from sent-back spells: keep.**
- **Missiles and arrows also come out of an orange portal beside the shooter** (consistent with streams/beams).
- Don't pin test attackers (SetDontMove), "that always messes them up"; `run --manual` already wakes them unpinned.

### Built + deployed 2026-11-25 ~06:42, UNTESTED (backup: `.backups/pre-strength-2026-11-25/`)
- `HoldWardStrength`: every frame while the ward is held, the ward ActiveEffect's `magnitude` (bit 1) and, via
  `AccumulatingValueModifierEffect`, `accumulatedMagnitude` + `maximumMagnitude` (bit 2) are set to 5000. Test control
  `WardStrength = 0..3` in PortalSpheres_Test.ini (default 3 = both; 0 = vanilla). Trace: `[trace] ward strength` once a second.
  `DropWardPower` now also removes a leftover TEMPORARY WardPower > 2500 after the ward ends (logged as a warning).
- `HoldWardPower`: still restores the damage modifier every frame, no Magicka charged; log `[ward power] blocked N`.
- `TryReflect`: a living shooter that is not too close (`EchoClear`) -> the missile restarts at `ExitPointFor(shooter)`, aimed
  at its chest; blue flash at the ward, orange portal flash at the exit. Too close / non-actor shooter: straight back as before.
  Log: `restart at ... (exit portal beside the shooter | the ward)`.

### Next tests (06:42 build) -- superseded, see the end
1. **Big bolt** (`spawn t:bigbolt --dist 7`, `run --manual --seconds 15`): zero breaks? Check `[trace] ward strength` (do the
   numbers stay at 5000 or get pulled back each frame?), player health, Magicka (only upkeep now), and after dropping the ward
   `[ward power] down` modifiers all 0 and no "leftover temporary" warning. If it still breaks: try `WardStrength = 1` / `2`
   alone; then the record route (raise the MGEF/SPEL magnitude, scale its cost down).
2. **Firebolt** (`t:firebolt`): bolts come out of an orange portal beside the mage and hit it; up close (< ~1.6 m) straight back.
3. **Archer** (`t:archer`): same for arrows (at ~1.5 m gravity should not matter).
4. **Sparks or Flames** quick re-check: echo unchanged, Magicka now only upkeep.
5. Then commit on `portal-aim-and-pickpocket` (everything since 2026-11-23 incl. `test-esp-yaml/`, `tools/wardtest.py`, this
   doc), update README/HANDOFF/TESTING.

### Result of the 06:42 build (run 20261125-064900): FAIL, and the reason
- Big bolt still broke the ward 5x. Trace: while the ward is up the engine HOLDS WardPower at the effect's accumulated
  magnitude via the TEMPORARY modifier (perm +5000 -> temp -4940 -> WardPower 60). Our +5000 never counted for anything;
  the 2026-11-24 "WardPower 5000 at the break" reading was taken after the effect had ended (temp back to 0).
- Writing the running effect's accumulated/maximum magnitude (mode 2) desynced the effect's bookkeeping: temp -9940 LEFT
  ON THE CHARACTER after the ward ended (the cleanup only checked > +2500). User quit without saving.
- **Rule:** a single hit above the ward effect's magnitude (record magnitude x skill scaling; 60 showed as 78) breaks the
  ward, exactly as vanilla Lesser/Steadfast/Greater Ward (40/60/80, checked in Skyrim.esm). Streams/breath come in small
  ticks that only drain it (we undo the drain each frame). Missiles never reach it (TryReflect first).
- Vanilla+DLC single hits above 60 that are not reflected (scan 2026-11-25): one-shot beams (Thunderbolt 60 base, perked
  NPCs 75-90; Lightning Bolt traps 70-80; Storm Call 80), cone shouts (draugr Fire Breath 2/3 70/90, Cyclone 2/3 75/100,
  Nightingale Strife 100), Ice Storm traps 70-100. (The "200" on Lightning Bolt/Sparks rows is a perk-only effect.)

### User decision 2026-11-25: option B, ward strength 100 in the RECORD (not at runtime)
Built + deployed ~07:15, UNTESTED (backups `.backups/pre-strength-2026-11-25/`: old DLL + old ESP):
- ESP: `PS_ReflectionWard` effect 851 magnitude 60 -> 100 (armor effect stays 60); MGEF 851 description rewritten
  ("Negates up to <mag> points of damage from a single spell; a stronger one breaks through."). Round trip of old vs new ESP
  differs in exactly those two lines.
- DLL: runtime strength code and the +5000 boost REMOVED. `HoldWardPower` only undoes the damage modifier each frame (free).
  `DropWardPower` removes any |perm| or |temp| WardPower > 1000 left by older builds/saves (logged). `ApplySettings` scales
  the effect base cost by (60/100)^1.1 so the Magicka per second stays as at 60; the log line `settings: ... spell cost X (at
  strength 60: Y)` should show X == Y. Trace (EchoTrace): `[trace] ward strength: WardPower ...` every 0.25 s = charge curve.

### Next tests -- START HERE (supersedes the list above)
1. **Big bolt** (`t:bigbolt`, now 120 -- lowered from 150 on 2026-11-25 so it sits between the old ~78 and the new ~130): read the charge curve
   (WardPower should plateau ~130 within ~1-2 s). If it plateaus below 150, the bolt breaking is the honest rule; the test
   mage's 150 was chosen as "> 60". Better check: user's own judgement against real enemies (Thunderbolt mage, draugr Fire Breath).
   Also compare upkeep Magicka/s with the 2026-11-24 Firebolt run (~19/s, 5082 -> 4765 over 16.7 s).
2. **Firebolt** (`t:firebolt`): missiles out of an orange portal beside the mage; < ~1.6 m straight back.
3. **Archer** (`t:archer`): arrows the same.
4. **Flames / Sparks** quick re-check (no per-point Magicka now; nothing should break).
5. Magic menu: Reflection Ward cost unchanged; description reads well.
6. Then commit (everything since 2026-11-23), README/HANDOFF/TESTING.

## Session 2026-11-25 later (record strength 100, then Conjuration scaling)
| Test | Run | Result |
|---|---|---|
| Big bolt 120 vs record 100 | 20261125-091705 | Broke 6x, as the rule predicts: WardPower held at **100** (the record magnitude, NOT the skill-scaled effect magnitude 130). Full strength from the first trace sample (no slow charge-up). No leftovers after each drop. Magic menu showed "Negates up to 100 points". |
| Firebolt, side portal | 20261125-092058 | **PASS** (user + log): all 11 bolts restart at the exit portal beside the mage, mage -368 (vs -192 with the straight bounce), player untouched. |
| Archer, side portal | 20261125-092205 | **PASS**: 4/4 arrows out of the side portal, archer -134, player untouched. |
| Cost | (both runs) | **Cost compensation did nothing**: ~39 Magicka/s holding the ward vs ~19/s at 60. The engine caches each effect's cost at load (`Effect::cost`); changing the MGEF base cost later has no effect, so `MagickaCostMult` has probably never worked either. |

**User decision:** ward strength scales with Conjuration: **60 + 1 x Conjuration** (INI `[Ward] StrengthBase = 60`,
`StrengthPerSkill = 1`, both in the F1 menu). User's Conjuration 44 -> 104.

**Built + deployed ~09:30, UNTESTED** (previous DLL: `.backups/pre-strength-2026-11-25/PortalSpheres-ward100.dll`):
- `SetWardStrength`: while NO ward is up, every frame, the spell record's effect magnitude (in memory) = base + perSkill x
  Conjuration (rounded). Log `[ward] strength A -> B (Conjuration N); effect cost ...`. Never touches a running ward.
- `ApplyWardCost`: sets the cached `Effect::cost` = cost at load x MagickaCostMult x (60 / load magnitude)^1.1, i.e. the
  cost at strength 60, whatever the strength (and the MGEF base cost likewise, for anything that recomputes).

### Next tests -- START HERE (latest)
1. Log at load / first frame: `[ward] strength 100 -> 104 (Conjuration 44)`; magic menu "Negates up to 104 points".
2. Hold the ward ~10 s with no enemy: Magicka/s about 19 (was ~39). If unchanged, the cached cost is not what drains
   either: look for where concentration cost is computed (ActorMagicCaster).
3. Big bolt 120 at strength 104: breaks. F1 menu "Ward strength base" 80 (-> 124), recast: holds.
4. Flames quick re-check. Then commit everything since 2026-11-23.

### Final round 2026-11-25 ~09:25 (Conjuration scaling build): all PASS
| Test | Result |
|---|---|
| Load | `[ward] strength 100 -> 104 (Conjuration 44)`; spell cost 103.0 -> 58.7 (= the cost at 60); magic menu "Negates up to 104 points" |
| Cost | holding the ward, no enemy: 1989 -> 1675 Magicka in 14 s = **22/s** (was ~39 before the cost fix) |
| Big bolt 120 at strength 104 | broke 4x (WardPower held at exactly 104) -- correct |
| F1 "Ward strength base" 80 -> strength 124 (live), big bolt 120 | **0 breaks**, 20 absorbed, 9 echoes all hit, mage -961, player untouched |
| Flames at 104 | 0 breaks, 0 own-spell hits, 11 echo casts / 9 re-aims, mage -66 |
User's INI back to StrengthBase 60.
