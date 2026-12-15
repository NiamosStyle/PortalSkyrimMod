# Portal Spheres

Two Novice Conjuration spells, **Blue Portal** and **Orange Portal**. Each fires a fast bolt that
opens a floating, non-solid sphere where it lands (you enter it within 1.63 m of its centre). When both are open, the
player, enemies, arrows and magic projectiles that enter one come out of the other, with their
velocity rotated from the entry sphere's frame into the exit sphere's frame. The spheres use the
vanilla Conjuration summon flame, re-coloured blue and orange.

Also: **Long Fall Boots**, a pair of heavy armor boots (Dwarven Boots stats) that cut fall damage by 99 % while worn (player
and NPCs), portal flights included. See [Long Fall Boots](#long-fall-boots).

And the **Spot powers** (as in the Spider-Man villain): Portal Focus (slowed time while you place
portals anywhere by hand), Reach Through, Long Reach, Portal Cache, Disarm Portal, Hollow Body,
Exile, Portal Anchor + Return to Anchor, Exile Mark and Map Portal, all with spell tomes. See
[Spot powers](#spot-powers).

SKSE plugin (CommonLibSSE-NG) + a small light plugin (ESL-flagged ESP). **No Papyrus.**

**See-through portals:** look into an open sphere and you see what is on the other side, live, rendered by
the game's own renderer from the other sphere. Things in front of a sphere still hide it. Details:
`docs/SEE-THROUGH.md`. Can be switched off (F1 menu or `SeeThrough = false`).

## For players

**Requirements**

- Skyrim Special Edition / Anniversary Edition (see the versions below)
- [SKSE64](https://skse.silverlock.org/) for your game version
- [Address Library for SKSE Plugins](https://www.nexusmods.com/skyrimspecialedition/mods/32444)
- Optional: [SKSE Menu Framework](https://www.nexusmods.com/skyrimspecialedition/mods/120352) 3.18+ and its
  requirement ImGui Icons, for the in-game settings menu (F1 > Portal Spheres). Without it, settings come from
  `Data/SKSE/Plugins/PortalSpheres.ini`.
- Optional: Community Shaders. With it, the see-through pictures get the same fog and haze as the real view;
  without it they are drawn without fog. See Limitations for one Community Shaders setting to turn off.

**Game versions**

| Version | Status |
|---|---|
| 1.7.104 | Developed and fully tested here |
| 1.6.1170 | Tested: everything works |
| Other 1.6 (AE) versions | Not tested. Should work; see-through portals and Hollow Body check the game code before hooking and switch themselves off (with a log line) if it differs |
| 1.5.97 (SE) | Tested: everything works (from 1.0.1). Use SKSE 2.0.20 and the SE (1.5.97) Address Library |
| Skyrim VR | Not supported |

**Install** with your mod manager. The log is `Documents/My Games/Skyrim Special Edition/SKSE/PortalSpheres.log`;
please attach it to bug reports.

**Spell tomes** are not sold and not in random loot: Ohniel, a wizard who falls from the sky (a nod to Morrowind's
falling wizard), carries every one of them.

## For developers

| | |
|---|---|
| Developed on | Skyrim Special Edition **1.7.104** (AE runtime line), SKSE64 2.3.1, Address Library v13 |
| Library | [alandtse/CommonLibSSE-NG](https://github.com/alandtse/CommonLibSSE-NG) **v12.1.0** (vendored in `extern/`) |
| Toolchain | VS 2022 Build Tools (MSVC x64), CMake ≥ 3.21, Ninja (bundled with VS), vcpkg |
| Language | Plugin compiles as **C++23** (CommonLib requires it); `src/portal/math.h` + tests are C++20 |

## Layout

```
PortalSpheres/
  CMakeLists.txt  CMakePresets.json  vcpkg.json  LICENSE
  src/
    main.cpp              plugin entry, SKSE messages, loading-screen watcher
    Hooks.cpp/.h          vtable hooks: PlayerCharacter::Update, Missile/ArrowProjectile::UpdateImpl
    Portals.cpp/.h        placement, pairing, teleport, momentum, fall reset, cooldowns, cleanup
    Boots.cpp/.h          Long Fall Boots: INI value -> perk entry, debug fall log
    Focus.cpp/.h          Portal Focus: slowed time, control lock, ghost sphere, click placement
    Spot.cpp/.h           the other Spot powers, tome distribution, Hollow Body hit hook
    Ray.cpp/.h            havok ray that also returns the hit reference; camera position/direction
    Settings.cpp/.h       INI read/write
    Menu.cpp/.h           SKSE Menu Framework pages (optional dependency)
    portal/math.h         facing basis, basis-to-basis rotation, speed clamp, segment-vs-sphere
    PCH.h
  tests/
    math_tests.cpp        C++ unit checks (ctest, 60 checks)
  data/                   everything that goes into the MO2 mod folder (except the DLL)
    PortalSpheres.esp     built from esp-yaml/ by Spriggit
    SKSE/Plugins/PortalSpheres.ini
    meshes/PortalSpheres/PortalSphere{Blue,Orange,Purple}.nif
    textures/effects/gradients/PS{Blue,Orng}*.dds
    Sound/FX/PortalSpheres/OhnielScream.xwm   NOT in the repo (a vanilla voice line): tools/make_scream.py
  esp-yaml/               SOURCE of the ESP (Spriggit 0.41 YAML)
  tools/                  NIF/texture generators + validators, ESP verifier
  research/               vanilla SummonTargetFX.nif, BSA reader, NIF parsers, tint previews
  extern/CommonLibSSE-NG  pinned v12.1.0 (+ openvr submodule)
  extern/SKSEMenuFramework  menu API header 3.18 (LGPL-2.1, see SOURCE.txt)
  docs/TESTING.md         in-game test script
```

## Build

From a **"Developer PowerShell for VS 2022"** (so `cl`/`ninja` are on PATH), with `VCPKG_ROOT` set:

```powershell
cd PortalSkyrimMod
cmake --preset release
cmake --build --preset release
ctest --preset release            # math unit checks
```

Output: `build/release/PortalSpheres.dll`. Add
`-DPORTALSPHERES_DEPLOY_DIR="C:/Users/<you>/AppData/Local/ModOrganizer/Skyrim Special Edition/mods/Portal Spheres"`
to the configure step to copy the DLL and `data/` into an MO2 mod folder after each build.

CommonLib is **built from source** (`COMMONLIB_PREBUILT=OFF`): the v12.1.0 prebuilt bundle was
compiled with MSVC 19.51, newer than VS 2022's 19.44, so it can't be linked. The first build compiles
~520 CommonLib files (a few minutes); later builds only recompile the plugin. Its source-build
dependencies (rapidcsv, simpleini, toml11, xbyak, nlohmann-json) are listed in `vcpkg.json`.

vcpkg uses the **`x64-windows-static-md`** triplet so spdlog/fmt are linked into the DLL. With the
default `x64-windows` triplet the plugin would need `spdlog.dll`/`fmt.dll` next to it and fail to load.

Verified 2026-10-13: VS 2022 Build Tools 17.14 (MSVC 19.44), CMake 4.4.4, vcpkg 2026-09-26 — builds
with no warnings, `ctest` 60/60 checks pass (re-verified 2026-10-14 with the boots), DLL exports `SKSEPlugin_Load/Query/Version` and
depends only on the system C++ runtime.

### Rebuilding the data

```bash
# ESP (edit esp-yaml/, then):
bash "<game>/tools/spriggit-cli.sh" deserialize --InputPath esp-yaml --OutputPath esp-build/PortalSpheres.esp
node tools/verify-esp.js <sandbox dir with Data/Skyrim.esm + Data/PortalSpheres.esp>   # 144 expectations
# Ohniel's scream (a vanilla voice line, extracted from your own game; byte-identical to the released file):
python -I tools/make_scream.py "<game>/Data/Skyrim - Voices_en0.bsa" data/Sound/FX/PortalSpheres/OhnielScream.xwm
# Sphere NIFs + tinted gradients:
python -I tools/make_tint_textures.py <dir with vanilla gradient DDS> data/textures
python -I tools/make_loop_nif.py research/summontargetfx.vanilla.nif data/meshes/PortalSpheres/PortalSphereBlue.nif --tint blue
python -I tools/validate_nif.py "<game root>" research/summontargetfx.vanilla.nif data/meshes/PortalSpheres/PortalSphereBlue.nif
```

## Settings

### In game: SKSE Menu Framework (F1 → Portal Spheres)

Optional dependency: [SKSE Menu Framework](https://www.nexusmods.com/skyrimspecialedition/mods/120352)
3.18+ (1.7 support since 3.14) and its requirement **ImGui Icons**. SkyUI is not needed. Without the
framework the plugin works normally, with settings read from the INI only.

- **Behaviour:** who uses the spheres (NPCs and projectiles master switches), the NPC skip rules,
  and the optional exit behaviours.
- **Tuning:** the sliders below, a Debug toggle, and "Reset all settings to defaults".

Changes apply immediately. Checkboxes save at once; sliders save when you let go. The menu draws on
the render thread, so it edits a copy and hands each change to the main thread as an SKSE task.
Registration happens at `kPostLoad`, because the framework header caches its DLL lookups and SKSE
loads PortalSpheres.dll before SKSEMenuFramework.dll. Header vendored from
QTR-Modding/SKSE-Menu-Framework-3-Example (LGPL-2.1) in `extern/SKSEMenuFramework/`.

### `Data/SKSE/Plugins/PortalSpheres.ini`

| Key | Default | Meaning |
|---|---|---|
| `MaxExitSpeed` | 60 | m/s cap on exit speed (player, NPCs **and** projectiles) |
| `ReentryCooldown` | 0.5 | s before the same actor/projectile can use a sphere again |
| `MaxRange` | 60 | m the bolt flies before opening a sphere in open air (overrides the ESP) |
| `SphereRadius` | 1.63 | m, entry-detection radius |
| `VisualScale` | 0.5 | size of the flame visual only |
| `Debug` | false | log placement, pairing, every teleport and velocity transform (info level) |
| `AffectNPCs` / `AffectProjectiles` | true | master switches; the player is always affected |
| `PhotoMode` | false | `[Who]` section. For screenshots: nothing goes through the spheres (walk into one and stay inside it); portals still open and show the other side |
| `SkipEssential`, `SkipFollowers`, `SkipInScene`, `SkipMounted` | true | NPC skip rules (`SkipDead` and `SkipParalyzed` default to false: corpses and paralysed actors go through). Kill-moves are always skipped. `SkipMounted` also covers you on a horse |
| `ExitStraightOut` | false | leave straight out of the exit sphere at the entry speed, whatever the entry direction |
| `FloorKeepsCompass` | true | floor and ceiling spheres keep your compass heading and are treated as flat (see *Momentum rule*); false = the v1 rule |
| `MinOutwardSpeed` | 0 | m/s minimum speed away from the exit sphere (0 = off) |
| `NoBounceTime` | 0 | s during which re-entering the sphere you just left does nothing (0 = off) |
| `LongFallBootsReduction` | 99 | `[Boots]` section. % of fall damage the Long Fall Boots remove while worn (0–100; 100 = none taken). Also a slider on the menu's Tuning page |

With `ExitStraightOut`, `MinOutwardSpeed` and `NoBounceTime` at their defaults, behaviour is the
flat-portal rule below. Either outward option also turns you to face out of a wall exit. The exit maths is
`portal::ExitVelocity` in `src/portal/math.h`, with unit tests.

Log: `Documents/My Games/Skyrim Special Edition/SKSE/PortalSpheres.log` (warnings only when `Debug=false`).

## How it works

**Records** (all in `PortalSpheres.esp`, ESL range 0x800–0x80B):

| ID | Type | EditorID | Notes |
|---|---|---|---|
| 800/801 | SPEL | PS_BluePortal / PS_OrangePortal | Fire-and-forget, aimed, **charge time 0.05 s** (0 made the Magic menu show the cost "per second"), base cost 30 (manual), half-cost perk ConjurationNovice00 |
| 802/803 | MGEF | PS_*PortalEffect | Conjuration, Novice (0), **Script archetype, no script**, no damage; casting art/sounds from vanilla Magelight |
| 804/805 | PROJ | PS_*PortalProjectile | Missile, speed 5000 (~71 m/s), **gravity 0**, range 4200 (60 m), no explosion; Magelight / Firebolt models |
| 806/807 | ACTI | PS_PortalSphere* | No name (no activation prompt), no collision, looping summon-flame NIF |
| 808 | PERK | PS_LongFallBootsPerk | Entry point **Mod Falling Damage**, Multiply Value **0.01** (the INI value overrides it at load) |
| 809 | MGEF | PS_LongFallBootsEffect | "Long Fall": constant effect, self, Script archetype with no script, **Perk to Apply** = 808 |
| 80A | ENCH | PS_LongFallBootsEnchantment | Constant armor enchantment, effect 809 at magnitude 99 (shown as "reduced by 99%") |
| 80B | ARMO | PS_LongFallBoots | "Long Fall Boots": vanilla Dwarven Boots mesh + armature, **heavy armor**, armor 13, weight 10, value 85 (as vanilla Dwarven Boots) |
| 810–830 | SPEL/MGEF/BOOK | PS_PortalFocus … PS_MapPortal | The Spot powers: one spell or lesser power, one Script-archetype effect (no script) and one tome each. See [Spot powers](#spot-powers) |
| 831–832 | BOOK | PS_SpellTomeBluePortal / Orange | Tomes for the two portal spells |
| 833 | ACTI | PS_PortalSphereGhost | Portal Focus's ghost (the purple sphere NIF) |
| 834–836 | ACTI | PS_PortalDisc{Blue,Orange,Purple} | Portal circles (summon portal without its orb) for power visuals, the ward, and `PortalCircles` |
| 850–852 | SPEL/MGEF/BOOK | PS_ReflectionWard(Effect), tome | Reflection Ward (concentration, Conjuration 25); the effect has no dome art |
| 840 | CELL | PS_HoldingCell | Interior holding cell. Only **persistent** refs (see the ESL note in Limitations) |
| 841–842 | CONT/REFR | PS_PocketChest(Ref) | The Portal Cache chest (persistent, in the holding cell) |
| 845–846 | REFR | PS_GateOriginRef / PS_GateDestRef | Map Portal's two-way link: where you stand on coming out of each end (persistent XMarkers) |
| 843–844 | REFR | PS_RecallAnchorRef / PS_ExileAnchorRef | Persistent XMarkers; setting an anchor moves one to you, and the game saves its position |

**Placement.** Each frame the bolt's movement step is ray-cast (`bhkWorld::PickObject`, line-of-sight
layer). On a hit, the sphere is placed one radius out from the surface along the **hit normal**; at
max range in open air it is placed where the bolt is, **facing the caster**; if the bolt dies
without a surface hit (e.g. it struck an actor), it is placed at its last position facing the caster.
The ray carries the caster's collision group, and hits inside the caster's own capsule are stepped
past. Without this, the first frame's ray (starting at the hand) hit the caster, and every sphere
opened in the caster's hand.

**Momentum rule** (`portal/math.h`). Entering A means moving against A's facing, so A's entry frame
is `FacingBasis(-facingA)`; B's exit frame is `FacingBasis(facingB)`. The velocity is re-expressed
from one frame to the other (a pure rotation, so speed is unchanged), then clamped to
`MaxExitSpeed`, and the entity is placed just outside B along B's facing.

With `FloorKeepsCompass` (default on), floor and ceiling spheres (|facing.z| > 0.7) are treated as
flat, and their sideways axes are fixed to the compass rather than taken from the floor's tilt.
Without it, the turn between two near-flat floors is arbitrary: in game a bandit came out ~90°
off. Floor → floor is a half turn about the horizontal travel direction (heading kept, down
becomes up; a proper rotation, so it can turn a ragdoll too). Floor → ceiling is the identity.
Floor ↔ wall uses a fixed frame whose "up" is north, so a straight drop leaves a wall exactly
horizontally. Wall ↔ wall is unchanged. All in `portal::ExitRotation`, with unit tests.

**Flight after an exit** (`UpdateFlights`). Two engine behaviours fight a launched actor, both
measured with a per-frame trace of the player's character controller:
- In-air steering damps any horizontal speed the actor isn't steering into: 90% of a 680 u/s
  sideways exit was gone 0.13 s later.
- About 1 s after the teleport, the controller flips from InAir to OnGround with **no support
  flag**, and its "stick to ground" push holds the actor in the air, sinking at 11.3 u/s, for about
  5.5 s. The v1 logs show it too, mid-rise at 3281 u/s.

So until the actor really lands (`kSupport`): the horizontal exit velocity is re-applied every
frame, with a multiplier adapted from the measured position change so the *actual* speed matches
(it settles at about 1.4×). A support-less OnGround is put back to InAir, continuing the arc with
the flight's own vertical speed. `fallStartHeight` follows the highest point, so fall damage counts
from the apex. The hold is released when the measured speed drops below half (a wall or hillside).
On landing you stop, as after any vanilla jump: Skyrim has no ground momentum to carry into.

**Actors.** Only actors within ~7.3 m of a sphere are checked (`TES::ForEachReferenceInRange`
around each sphere, not the whole cell). Entry = the body centre's path since last frame crosses
the sphere. Skipped (each switchable): dead, essential, paralysed, in a scripted scene, player
teammates/followers, mounted/mounts. Kill-moves are always skipped. The last position is
updated every frame, including during the re-entry cooldown, and dropped on the teleport frame.
(v1 froze it during the cooldown, so when the cooldown ended the A→B jump read as a crossing of B,
and the actor was flung back at the speed cap.)

**Ragdolls** (knocked down, e.g. by Unrelenting Force, and corpses). A ragdolled actor's reference
follows its physics bodies, so moving the reference does nothing: in game a corpse didn't move at
all. Such an actor is tracked by the mean position of its dynamic `bhkRigidBody`s, and a transit
moves every body as one rigid group, under the world write lock. The group is rotated through the
portal and placed just outside B; each body's linear and angular velocity is rotated, then shifted
so the group's mean follows the exit options and speed cap; the bodies are activated. Verified: a
shouted bandit (18 bodies) and a corpse came out of the exit, and the bandit got up where he landed. Actors are turned with the portal (yaw) and their exit velocity is set
on the character controller for two frames, then read back and logged as *held* / *NOT held*.
An actor that appears *inside* a sphere (spawned, `MoveTo`, a sphere cast on top of it) isn't
teleported: it must be seen just outside the sphere the frame before.

**Projectiles.** Missile and arrow projectiles are checked from a hook on their per-frame update
(`UpdateImpl`). The engine doesn't take its next position from the reference: it re-sweeps the
projectile's Havok collision phantom. So a transit moves the reference, its 3D node **and the
phantom** (`unk0E0`), and sets `linearVelocity` (speed vector) plus `velocity` (unit direction).
Without the phantom move, projectiles flew straight back out of the sphere they entered.
Stuck arrows (zero movement) are never teleported.

**Visual.** The vanilla summon flame is `ARTO SummonTargetFX [0003F811]` → `Magic\SummonTargetFX.nif`
(used by every vanilla summon MGEF as Hit Effect Art; no effect shader involved). That NIF is a
3.5 s one-shot, so `tools/make_loop_nif.py` derives a looping copy by changing values only (same
144 blocks, same sizes): cycle CLAMP→LOOP, fades held at the fully-open look, scroll channels
wrapped by whole texture repeats, open/close sound keys silenced. Blue/orange come from hue-rotated
copies of its four gradient ramps. The NIF's origin is at its base (the orb is about 84 units up at
scale 1), so the object is lowered by 84 × `VisualScale` to centre the orb on the logical sphere,
and kept upright (yaw only).

## Long Fall Boots

Boots that reduce **fall damage by 99 %** while worn, for the player and for NPCs. Console
only for now: no leveled lists, vendors, crafting or world placement.

**Getting them.** `PortalSpheres.esp` is a light (ESL) plugin, so its form IDs are
`FE` + a 3-digit light slot + the local ID (`80B` for the boots), and the slot depends on your load
order. Look the ID up in game rather than guessing:

```
help "Long Fall" 4
```

This lists `ARMO: (FExxx80B) 'Long Fall Boots'` (also the ENCH and MGEF "Long Fall"). Then:

```
player.additem FExxx80B 1
```

(On 2026-10-13 the plugin sat in light slot 003, which would make it `FE00380B`, but check with
`help`.) To give them to an NPC: click the NPC with the console open (or `prid <ref id>`), then
`additem FExxx80B 1` and `equipitem FExxx80B`.

**How it works: records only, the vanilla way.** Skyrim already has a perk entry point for this:
**Mod Falling Damage** (#58). The Heavy Armor perk **Cushioned** uses it ("half damage from falling
if wearing all Heavy Armor": Multiply Value 0.5). The boots carry a constant-effect enchantment
whose magic effect applies a perk through its **Perk to Apply** field. Vanilla gives items perks the
same way: the Hunter quest amulet `dunHunterQstEnchAmulet` → `dunHunterQSTAmuletEffect` →
`dunHunterQstPerk`, and NPC ghosts get `ghostHalfDamagePerk` through `ghostHalfDamageEffect`. That
perk multiplies fall damage by 0.01. The engine applies it on every landing, from its own fall
calculation, so it composes with the portals without special code. A portal transit resets the fall
start to the exit, and a flight's fall start follows its apex (see *Fall damage* below). Whatever
damage that landing does, the boots take 99 % off. Taking the boots off removes the effect and the
perk with it.

The plugin is only needed for the setting. At load (and on every menu change) it writes
`LongFallBootsReduction` into the perk entry's multiplier (`1 − %/100`) and into the enchantment's
magnitude, so the item card shows the right number. Without the DLL, the ESP's own 99 % still
works. With `Debug = true` it also logs every landing of 3 m or more by the player and nearby
NPCs (see `docs/TESTING.md`, step 9).

**Why not the plugin hooking the fall damage code:** it isn't needed. A hook would need an
unverified Address Library ID for 1.7.104 and its own NPC handling, while the perk entry is engine
behaviour that vanilla already relies on.

## Spot powers

All **Conjuration** (since 2026-10-15; Alteration before), all learned from spell tomes with the
Conjuration tome look. Each spell keeps its tier (Novice .. Master) and the matching Conjuration
perk halves its cost. The tomes are **not** sold or in random loot: they will be found on one body,
a callback to Morrowind's falling wizard outside Seyda Neen: Ohniel (see docs/HANDOFF-HISTORY.md).

| Power | Kind / tier | What it does | Engine mechanism |
|---|---|---|---|
| **Portal Focus** | lesser power, Adept tome | Time slows to 10 %. You can only look around while a purple ghost sphere follows the crosshair and snaps onto surfaces. Left click places blue, right click orange (normal portal cost each), holding W / S (or the wheel) moves it further or nearer, R sets the open-air facing (toward you / floor / ceiling / wall). The shout key or Esc closes it. Drains 10 Magicka per real second and closes after 15 real seconds | `BSTimer::SetGlobalTimeMultiplier` (the Slow Time shout's multiplier) and the Slow Time screen effects; `ControlMap::ToggleControls` (the cutscene lock) with looking left on; an input sink for clicks |
| **Reach Through** | spell 60, Apprentice | Unlocks a locked door or chest under the crosshair up to 30 m away, then opens it (chests open their loot; load doors only unlock). Novice locks need no skill; Apprentice 15, Adept 30, Expert 50, Master 75 Conjuration. "Requires key" locks never open | `REFR_LOCK::SetLocked` + the lock change flag. **Crime:** an owned lock raises the engine's trespass alarm (the vanilla lockpicking crime, 5 gold), only if someone detects you (the engine's own check, `RequestHighestDetectionLevelAgainstActor` > 0; fixed 2026-11-30, it used to fire unseen) and at the chance the Quick Hands entry point gives |
| **Long Reach** | spell 40, Apprentice | Uses whatever the crosshair is on up to 30 m away: levers, doors, containers, corpses, flora; loose items go straight into your inventory. While sneaking, pickpockets a living NPC who is not hostile and not fighting (the engine's own pickpocket menu; works at range). Casts silently. Refuses load doors and locked things (and refunds) | `TESObjectREFR::ActivateRef` by the player, so theft and its detection are the engine's own |
| **Portal Cache** | lesser power, Apprentice tome | Opens a private chest from anywhere | A persistent chest in the mod's holding cell, activated remotely (vanilla's own pattern for confiscated gear) |
| **Disarm Portal** | spell 120, Adept | The target's weapon drops at your feet (targets up to level 40, 88 dual cast) | The vanilla **Disarm** effect archetype (Power Affects Magnitude, so dual casting x2.2 the level cap) and its immunity keyword condition; the dropped weapon is moved to you |
| **Hollow Body** | spell 150, Expert, 60 s | Each melee hit has a 50 % chance (100 % dual cast) to pass through you and hurt the attacker instead. Trains Conjuration only when a hit passes through (`HollowBodySkillXP`, default 10), not on casting | The chance is the effect's magnitude (50; Power Affects Magnitude, so dual casting x2.2); the effect's skill usage is 0 and the plugin calls `AddSkillExperience` per pass-through, like vanilla armor spells training when struck. Hook on the physical-hit call (Address Library 38627 +0x4A8 on AE, 37673 +0x3C0 on 1.5.97, bytes verified before patching; tested on 1.7.104, 1.6.1170 and 1.5.97): the hit's damage is zeroed and the attacker takes what you would have taken (the hit's damage times your difficulty's damage-to-player multiplier, e.g. x3 on Legendary) |
| **Exile** | spell 200, Expert | Sends a target (up to level 50, 110 dual cast) to your Exile Mark. Refuses essential, protected and quest-alias NPCs, followers and actors in a scene | `MoveTo` to a persistent marker. Dual cast: the plugin reads the dual-cast state when the effect lands and multiplies the cap by `fMagicDualCastingEffectivenessBase` |
| **Portal Anchor / Return to Anchor** (was "Recall", renamed 2026-12-01: many mods add a "Recall") | lesser power / spell 100, Adept | Anchor marks this spot; Return to Anchor takes you back | Persistent marker `MoveTo` player / player `MoveTo` marker (Morrowind's Mark and Recall) |
| **Exile Mark** | lesser power, Expert tome | Sets where Exile sends its targets | As Anchor |
| **Map Portal** | lesser power, Master tome | Opens the map. Click where you want to go: placing the custom marker closes the map and a blue gate opens in front of you; walk in and you arrive at the marker (on the ground) with an orange sphere behind you. Clicking a place's icon (the map enlarges it near the cursor, and its fast-travel box offers to move the marker) takes you where fast travel to that place would (an undiscovered walled city: its carriage stop). A marker inside a walled city's walls (the outline of the city's doors) takes you where fast travel would: inside the city, at its nearest discovered map marker, with no time passing. If you have never been there, you arrive at the city's carriage stop instead. **The link stays open both ways**: walk into the orange sphere to go back, out of the blue one, and back again, until you use Map Portal again (it survives loading screens and saves). A portal you place yourself takes that colour back | `UIMessageQueue` opens the map; `PlayerCharacter::playerMapMarker` is the destination; player `MoveTo`; a ray from 2000 units above stands you on the highest surface there (never inside a rock) |
| **Falling Stone** | spell 60, Apprentice | A bolt that, on hitting someone, opens a small blue portal above them and drops a stone for 40 damage, x2.2 (88) when dual cast (a target that moves away is missed). Counts as an attack on them. A bolt that hits nothing refunds the Magicka | `Actor.SendAssaultAlarm` (assault crime), then a hidden hostile health-damage spell cast on the target (dual cast: the plugin reads the dual-cast state in the cast event and overrides its magnitude with 40 x `fMagicDualCastingEffectivenessBase`); vanilla rock mesh on a clutter Havok layer |
| **Close Portals** | lesser power | Closes every portal you have open: Blue and Orange, both runes, and the Map Portal link (its two markers go back to the holding cell so it can't reopen) | `Portals::ClearAll` plus `ParkMarker` on both link markers |

**Aiming portal spells (Steady Hand style):** holding a charged Blue or Orange Portal spell slows
time (x0.3, `AimTimeScale`) and shows a purple sphere where the bolt will open; let go to fire. The
vanilla analogue is the Archery perk Steady Hand (BowSpeedBonus slows time while a bow is zoomed).
Switch off with `AimSlowTime`.

**Portal visuals:** every power opens small portal circles where it acts (orange where things come
from, blue where they go; purple for marks and the pocket). The circle is the vanilla summon-portal
mesh with its glowing orb hidden (`tools/make_loop_nif.py --hide Sphere04`): a dark swirling disc
on a billboard, so it always faces you. `PortalCircles = true` gives the main portals that look too.

**Reflection Ward** (folded in from the standalone ReflectionWard mod, 2026-10-14; an
**Conjuration** Apprentice spell since 2026-10-15, skill uses go to Conjuration): Steadfast Ward's cost and armor, and
a blue portal circle in front of you instead of the vanilla dome. What hits its front comes back as yours (damage,
aggression, crime and kill credit), out of an **orange portal beside whoever sent it** (2026-11-25):
- **Missiles and arrows** (Firebolt, Ice Spike...) enter the blue circle and fly out of the orange portal at the
  shooter's chest. Shooter within ~1.6 m, or not a person (a trap): straight back off the blue circle instead.
- **Streams, beams and breath** (Flames, Frostbite, Sparks, Lightning Bolt, Chain Lightning, dragon breath) are
  absorbed by the ward and re-cast at the caster from an invisible marker in the orange portal, which follows the
  attacker; a stream is re-aimed as it moves. Nothing is sent back while the attacker is within ~1.6 m (a spell cast
  from a marker breaks your own ward if it crosses it). Sent-back spells do **not** train Destruction, nor sent-back
  arrows Archery (user, 2026-11-28); the hit still counts as yours (damage, kill credit). See Skill XP.
- **Shouts** are blocked, never sent back.
- **Strength** = `StrengthBase` + `StrengthPerSkill` x Conjuration (default 60 + skill): the biggest single spell hit
  it stops. A stronger hit breaks it, exactly as a vanilla ward breaks (Lesser/Steadfast/Greater = 40/60/80). Small
  repeated hits (Sparks, breath) never wear it out while held. Set in the spell record while no ward is up, so it
  applies from the next cast and the magic menu shows it.
- **Cost:** only the ward's normal upkeep (Steadfast Ward's), the same at any strength; nothing per blocked spell.
  `MagickaCostMult` scales it.

Settings under `[Ward]` and F1 -> Powers. Design notes, measurements and test log: `docs/WARD_BEAMS.md`.

Return to Anchor and Map Portal refuse only while a quest has switched fast travel off (they ask Papyrus's own
`Game.IsFastTravelControlsEnabled()`; `IsFastTravelEnabled()` is also false in every interior and in combat,
so they work there). Spells that find nothing to act on give their Magicka back, and give no skill XP for that cast.

**Survival Mode** (Creation Club) keeps fast travel switched off the same way a quest does. With
`SurvivalAllowsTravel` on (F1 > Other powers, INI `[Powers]`, default on), Return to Anchor and Map Portal work while
Survival Mode is on, and then also ignore quests that lock fast travel: switch it off during such a quest. Without
Survival Mode the setting does nothing.

### Immersive Roleplay (F1 > Other powers; INI `[Powers] ImmersiveRoleplay`, default off)

For players who roleplay slowly turning into the Spot. While it is on:
- **Hollow Body's spots stay on you all the time** (a hidden ability, `PS_ImmersiveSpots` 0x88E, with its own copy of the
  spots shader 0x88C). Hollow Body itself works as before; its own spots are switched off in memory while this is on, so
  casting it adds no second layer.
- **People say you look sick** now and then: vanilla's own voiced greetings ("You look sick. I hope it's not
  contagious.", quest `WICommentDiseased`, with its random chance and cooldown; Windhelm guards have their own line). A
  hidden disease with no effect (`PS_ImmersiveSickness` 0x890) makes the game count you as diseased. Shrines, potions
  and spells still cure real diseases; the plugin gives back only its own, a frame later, silently.
- Other full-body effects (Oakflesh and the other armor spells, the cloak spells, a shrine's blessing flash) cover the
  spots while they last: the engine shows one body effect shader at a time. The spots come back when they end.
  Deliberately not "fixed": keeping the spots on top would hide those spells' own look.
- **Reach Through opens any lock and leaves it locked**: every lock level, keyed locks too (quests may break; that is
  the point of the option), no Conjuration needed, and no Conjuration XP for casting it. Chests open their loot menu
  and stay locked (locked again right after opening and when the menu opens/closes). Load doors take you through by
  the engine's own door activation and are locked again after the loading screen. Other doors unlock and open as
  before. The crime is unchanged.
Unticking it removes both and restores normal Reach Through. Tested in game 2026-11-30.

## Skill XP

Everything trains **Conjuration**. "Points" are skill uses before Conjuration's own x2.1, so 1 point is about
2 XP. The rule throughout: no cheap levelling, XP when the magic actually does something. Powers give none.

| Source | Points | Where it comes from | Status |
|---|---|---|---|
| Blue / Orange Portal, Blue / Orange Rune | ~0 per cast | effect skill usage 0.15 x base cost 1 (the user's choice: portals can't be spammed for levels) | measured |
| Long Reach | 1 per cast that works; 0 when it is refused (from 1.0.2) | engine, from the effect | measured |
| Reach Through | 2 per cast | engine | measured |
| Return to Anchor | 1 per cast that works; 0 when it is refused (from 1.0.2) | engine | measured 2026-12-10 |
| Exile | ~74 on a hit, 0 on a miss | engine formula | not measured |
| Disarm Portal | on a hit only (effect skill usage 1.0, aimed at an actor) | engine | not measured |
| Hollow Body | 0 for casting; **10 per hit passed through** (`HollowBodySkillXP`) | plugin (`Spot.cpp`) | measured |
| Falling Stone | 0 for casting or missing; **41 when the stone lands** (`FallingStoneSkillXP`) | plugin (`Rock.cpp`) | tested |
| Reflection Ward | 0 for holding it (effect skill usage 0; a vanilla ward trains Restoration every frame it is held, ~13 XP/s: not copied, user 2026-11-28); **5 per projectile sent back** and per second of a sent-back stream (`SkillXPPerReflect`); **no Destruction or Archery XP** from anything it sends back | plugin (`Ward.cpp`) | measured 2026-11-28 (15.75 XP per bolt at Conjuration 43) |
| Fall kills | **41 + 2 x victim level** (`FallKillXP`, `FallKillXPPerLevel`) | plugin (`FallKills.cpp`) | works |

**Reflection Ward and Destruction:** the player is the caster of everything the ward sends back (for kill credit), so
the engine would pay Destruction XP for each hit. Streams and beams re-cast from the marker never pay it (engine). For
missiles the hit's XP cannot be traced back to the projectile (tried: a scope around its update, explosion hooks), but
each grant names its spell: every Destruction missile sent back books one grant of that spell, and the next matching
grant within 3 s is dropped in the skill-XP hooks (`PlayerCharacter::UseSkill` vfunc 0xF7 and `AddSkillExperience`).
Tested: 39 Firebolts sent back -> 37 grants dropped (2 missed), Destruction meter unchanged; the player's own Firebolts
still train it. Edge: your own hit with the same spell within 3 s of a sent-back one that missed pays nothing.
Arrows the same (measured: 9 sent back = +502 Archery XP before the fix): each books one Archery grant, matching any
(the grant names no item, and you can't hold the ward and loose a bow at once). Tested: 7 sent back, 6 dropped, Archery
meter unchanged.
`XPTrace = 1` in `PortalSpheres_Test.ini` logs every magic XP grant and skill-meter change.

**Fall kills:** an NPC that comes out of any portal sphere or rune is marked for 30 s. If it dies in that time
with no killer (nothing else credited, so an arrow, spell or blade in the air pays nothing), while still in the
air or within 6 s of landing (the game reported a troll's death 2 s after it landed), and it isn't a follower, you
get the points. A level 22 victim = 85 points, about 180 XP. Each death of a marked NPC logs a `[fallkill] ... ->
AWARDED / no award` line with the reasons. Details and untested cases: `docs/FALL_KILLS.md`.

Open question: Reflection Ward also carries vanilla Steadfast Ward's armor effect (`ShieldConcSelf`, Restoration,
skill usage 1.0), so holding the ward may train Restoration too. Unchecked.

All plugin amounts are F1-menu sliders and INI keys; 0 turns one off.

**Leave skills alone (`NoSkills = true`, INI `[General]`, or F1 > Tuning; needs a restart):** for anyone whose skill
or levelling mod clashes with Portal Spheres. The plugin then installs **no** skill-experience hooks
(`PlayerCharacter::UseSkill`, `AddSkillExperience`) and pays none of the plugin XP in the table above (Hollow Body,
Falling Stone, Reflection Ward, fall kills). The log says `NoSkills = true: skill XP hooks NOT installed`. What stays,
because it is the game's own or needs those hooks to stop: casting the spells trains Conjuration like any spell; a
cast that is refused keeps its XP; missiles and arrows the ward sends back can train Destruction or Archery. Ward
strength and Reach Through's lock limits still read Conjuration (reading a skill can't clash with anything).
"Reset all settings to defaults" keeps this choice.

## Limitations

- **Community Shaders: turn off its water reflections** (Dynamic Cubemaps > "Enable Screen Space Reflections"),
  or each see-through ball shows a faint reflection of itself on water inside its own picture (blue in blue,
  orange in orange), sliding as you move. Screen-space reflections copy what is on the main screen, and the ball is
  on it. Everything else tested fine with Community Shaders 2.0.0 (2026-11-30). No code fix on purpose: Community
  Shaders has no API for this and a fix in its internals would break when it updates (user's call).
- **Long Fall Boots and the Spot powers: tested in game** (confirmed by the user 2026-11-28), including the boots on
  NPCs, heavy-armor counting with Cushioned, and the powers' edge cases. Test plans: `docs/TESTING.md` steps 9-10.
- **Leaving jail by portal counts as escaping** (verified in game 2026-11-23). If Return to Anchor, Map Portal or
  a Map Portal link takes you out of a jail (from the cell or after you've stepped out), the escape
  completes the way the jail's exit door does it: the hold's escape bounty (+100 in Eastmarch), the
  escape message, your quest items showing again (the game hides them while you're jailed) and the
  guards' pursuit ending. Your gear and gold stay in the evidence chest, as with any escape. A sphere hop
  inside the jail's own cell doesn't count. A hold whose escape bounty is 0 (The Reach, so Cidhna Mine)
  gets no bounty and no escape message, but you are still let out and your quest items show again
  (verified in Cidhna Mine, with its quest not running). Without this, guards across Skyrim kept attacking you as a
  fleeing prisoner, even in holds where you had no bounty.
- **Don't teleport out of quest areas, Cidhna Mine above all.** Markarth's prison is run by the quest
  "No One Escapes Cidhna Mine", and teleporting out of it (or out of any area a quest expects you to
  leave its own way) skips that quest's scripts and will likely break your game. Portal Spheres
  deliberately does not stop you: it can't know every quest's rules. Return to Anchor and Map Portal do refuse
  while a quest has switched fast travel off (see Spot powers). Untested while that quest is running.
- **Light plugin + new cell:** a known engine bug loses *temporary* references in a new cell of
  an ESL-flagged plugin once another plugin overrides that cell. The holding cell holds only
  persistent references and nothing else should ever edit it, so it doesn't apply here.
- **Hollow Body** works on 1.5.97, 1.6.1170 and 1.7.104 (tested on all three; on 1.5.97 from 1.0.1). Damage it sends
  back is not counted as your kill (no XP or bounty for that blow).
- **Long Fall Boots, by design:** they are **heavy armor** with vanilla Dwarven Boots stats
  (armor 13, weight 10; ArmorHeavy, ArmorMaterialDwarven, ArmorBoots), so they train Heavy Armor
  and count for heavy armor perks, Cushioned included (the two reductions multiply).
  No crafting or tempering recipe, and not learnable at an Arcane Enchanter
  (`MagicDisallowEnchanting`, as on vanilla unique items). Changing the
  reduction in game updates the damage at once. The figure under Active Effects only refreshes
  when the boots are re-equipped. The value is global: every wearer gets the same reduction.

- **No save persistence.** Spheres are removed on any loading screen (door, fast travel, load).
  Sphere references that a save carries in are deleted after load.
- **Fall damage: verified.** On teleport the actor's `fallStartHeight` (game units on 1.7.104,
  confirmed: it read exactly the jump height) is reset to the exit height and `fallTime` to 0. In
  game, a 28 m jump into a floor sphere did **zero** damage (a 14 m fall beside it did 210). Since
  v1.1 the fall start then follows the top of the flight, so a high launch hurts on the way down.
- **Enemy/player momentum:** set through the character controller and held through the flight
  (see *Flight after an exit*). Verified in game: the player (full horizontal speed until a hillside
  stopped it) and a running wolf. If the engine ever
  overrides it, the actor is still teleported and the log says `momentum NOT held`. An actor with
  no character controller is teleported without momentum (`no character controller`).
- **Skip rules verified in game** for follower (teammate), paralysed and essential actors, against
  a live control. The original "dead" result proved nothing: `MoveTo` cannot move a ragdoll. Corpses
  were verified properly in v1.1 with the toggle off (the corpse went through). Scripted scenes, mounts, kill-moves,
  giants/mammoths and enemy archers/mages shooting through: tested (confirmed by the user 2026-11-28).
- **Any NPC can wander through.** Guards and townsfolk walking their routes use spheres like
  anyone else (a Whiterun Guard did during testing). Only the skip rules above exclude actors.
- **MaxExitSpeed also caps projectiles.** Fast arrows/spells above 60 m/s leave slower than they
  entered (spec rule applied to everything).
- **Projectile scope:** only **Missile** projectiles (e.g. Firebolt, Fireball) and
  **Arrow** projectiles (arrows, bolts) are redirected. Out of scope: **Beam** (Sparks, Lightning
  Bolt), **Flame** (Flames, Frostbite), **Cone** (shouts, dragon breath), **Barrier**,
  **Grenade/Lobber** (runes, thrown potions), hitscan projectiles, and havok-thrown objects.
- **Side entries exit sideways (by design).** Each sphere's front is its facing (out of its wall
  or floor). Moving *toward* the surface (falling into a floor sphere, running at a wall sphere)
  launches you straight out of the exit's front. Moving *across* a sphere (walking over a floor
  sphere) brings you out moving along the exit's surface, not away from it. Floor-to-floor
  pairs can bounce you back and forth (seen: 5 teleports in 1.5 s) until you move out of line;
  fall damage stays reset throughout. Alternatives considered and rejected on 2026-10-13:
  always exiting straight out, a minimum outward push, and a 3 s no-re-entry guard.
- **Faint loop seam:** the swirl still shows a slight hitch every 3.5 s (both spheres together).
  The main pause-and-reverse was fixed by looping the scroll controllers over the full span (see
  `tools/make_loop_nif.py`); what remains was judged acceptable in game on 2026-10-13. Likely
  remaining sources: the quadratic-key scroll channels (`Sphere04` U offset, `RefractMeshBan`
  V offset) or the clamped colour/alpha controllers.
- **Visual fallback not used:** the persistent visual is a derived copy of the vanilla summon NIF,
  not a custom sphere. It is billboarded, so the sphere's facing is logical (used for momentum)
  rather than visible.
- With `FloorKeepsCompass` off, floor/ceiling sphere turns come from each floor's slight tilt
  and can look random (that is why the option exists and is on by default).
- **Rarely, one portal's picture loses the nearby world for a moment** (mostly with both spheres on screen). The cause is not found yet. The release carries test tools for it, off unless you create a test file: see `docs/CULL-BUG.md` "Test tools". Reports with a capture are welcome.

## License

- **Code** (the SKSE plugin's source, the build tools and the plugin they generate): Copyright (C) 2026 NiamosStyle,
  licensed under the GNU General Public License version 3 or later (GPL-3.0-or-later), because it is built on
  CommonLibSSE-NG, which is GPL-3.0. You may use, change and share it under that licence; anything you share that is
  built from it must also be GPL and come with its source. It comes WITHOUT ANY WARRANTY. The full licence is
  `LICENSE`, or https://www.gnu.org/licenses/gpl-3.0.txt.
- **Art** (meshes and textures in `data/`): please **ask first** before using them in another mod. Ask through Nexus.
  They are made from Skyrim's own files (vanilla meshes and textures, re-coloured and reshaped), and those parts
  remain Bethesda's: for use with a legal copy of the game.
- **Ohniel's scream** is a vanilla voice line and is not in this repo; `tools/make_scream.py` extracts it from your game.
- `extern/SKSEMenuFramework/` is the SKSE Menu Framework API header, LGPL-2.1 (see its `LICENSE` and `SOURCE.txt`).
- Translations and patches are welcome. Please tell me and credit Portal Spheres.

**Credits:** the SKSE team; CommonLibSSE-NG (alandtse and contributors, GPL-3.0); meh321's Address Library;
SKSE Menu Framework (QTR-Modding / Thiago099); see-through portals follow the technique of Riftweaver by Geotide
(GPL-3.0), and their 1.5.97 port started from the Address Library table of Realpoison707's Riftweaver 1.5.97 patch
(GPL-3.0; each entry re-checked here); MinHook (Tsuda Kageyu, BSD-2), spdlog and fmt (MIT), DirectXTK (Microsoft, MIT). Skyrim, its meshes,
textures and voice files belong to Bethesda Softworks. Made with Claude (Anthropic) as a coding assistant.
