# Portal Spheres — handoff (updated 2026-11-28)

Read this first. SKSE plugin + ESL. This repo is PRIVATE: the working copy and off-site backup. The user
plans a Nexus release later, with a separate, new, public and anonymised source repo. Assets in `data/` are
Bethesda-derived (edited vanilla meshes and tinted textures, a vanilla voice line): fine in a Nexus mod, but in
the public repo they must not fall under the MIT licence. Either add a notice that they're Skyrim-only, or leave
them out and ship the `tools/make_*.py` scripts that rebuild them from the game. The user decides at release time.

Past fixes, measurements and test results are in `docs/HANDOFF-HISTORY.md`. Read it only when a
task touches one of those areas.

## START HERE (updated 2026-11-28, end of the long session)

### START HERE (2026-12-15): 1.0.3 RELEASED on Nexus (tag v1.0.3, 75275b5). Next = 1.0.4

**1.0.4 plan (user decisions, carried over):** (1) Cones, Flame streams AND Beams through portals, each tested in game
(see "Ice Storm" below; Method 1 = swallow at entry, re-cast from exit); (2) the clearer see-through refusal message
(name the mod holding the hook, drop the "on <version>" wording). Do NOT add the "turn off Reverse Z" hint: disproven
under Bottled Shaders (below). Release baseline: dist/release-1.0.3/. Doc files in the zip are now "README Portal.md",
"CHANGELOG Portal.md", "LICENSE Portal.txt" (tools/make_release.py).
**User's install state:** MO2 "Portal Spheres" holds the pre-revert test DLL + INI with NoSkills = true, Debug = true
(the user may have installed the 1.0.3 zip since: check before deploying). Test profile: Community Shaders was left unticked.

### 1.0.3 = the NoSkills switch ONLY (user, 2026-12-15). Version plan shifts: cones/streams/beams + the clearer refusal message -> 1.0.4

**Shader-mod chaining (cb0b298) is OUT: reverted on main (3e92c67), kept on branch `see-through-chain`.** It does not
work: (a) the 1.5.97 reporter (plain Community Shaders) tried v1.0.2-test-cs and got the see-through ball drawn OFFSET
from the real portal (the real portal's flame wisps in one place, an empty "literally see-through" ball elsewhere,
lining up only up close); (b) reproduced 2026-12-15 on 1.7.104 with **Bottled Shaders 2.0.14** (Nexus 192816, a CS fork,
test profile only) + Reverse Z-Buffer ON: hook chained, "ready", but orange ball = no picture (plain see-through),
blue up close = black unlit shapes; (c) Reverse Z-Buffer OFF: Bottled Shaders no longer hooks BuildCameraStateData
(no clash, our hook plain), yet the SAME offset + dark picture. So the community "turn off Reverse Z" hint is NOT
enough under Bottled Shaders, and must NOT go into the refusal message as a fix. Suspects (untested): its Upscaling
feature (DLSS: lower render size + jitter -> picture placed wrong) and its main-camera-only lighting (Radiance
Cascades, Skylighting, IBL -> unlit picture). Next step if ever: Bottled Shaders, one feature off at a time, Upscaling
first. Screenshots: game folder ScreenShot291-293.png.
Note: Bottled Shaders recompiles all shaders when Reverse Z is toggled (~20+ min on this laptop, CPU 100%).

### NoSkills switch (2026-12-15; PASS in game on 1.7.104)

User: offer a version with NO skill interaction, as a switch. Scope chosen by the user: only (1) the two skill-XP
hooks and (2) the XP the plugin grants; ward strength / lock limits reading Conjuration and the records' Conjuration
school stay ("nothing else could cause a problem with someone else's mod"). `NoSkills = true` ([General], F1 > Tuning
"Leave skills alone (restart)"): Hooks::Install skips UseSkill + AddSkillExperience (warn line `NoSkills = true: skill
XP hooks NOT installed`), CheckSkillHooks stays quiet, grants in FallKills/Rock/Spot(Hollow Body)/Ward x3 skipped;
Reset to defaults keeps it. Known with it on: refused casts keep engine XP; ward-sent-back missiles/arrows can train
Destruction/Archery. Old DLL + INI: C:/Modding/PortalSpheres/.backups/pre-noskills-2026-12-15.
Tested 2026-12-15 (Spawn Arena, NoSkills = true, XPTrace meter watch on all skills): 5 Hollow Body pass-throughs + 17
Firebolts sent back by the ward -> NO Conjuration meter change; Destruction +~59 per Firebolt sent back (expected).
Note: ActorValueInfo form 0x459 is NOT Conjuration (read a constant); trust the [xp] meter lines.

### 1.0.2 (release in progress, 2026-12-10) and 1.0.3

- **Crash report (2026-12-10, waiting on log + mod name):** "when a mod calls its skill advancement system and tries
  to level me up a skill, this mod crashes the game; 100% repeatable, any skill". Our XP hooks (since 1.0.0):
  PlayerCharacter::UseSkill vtable 0xF7 and a MinHook on AddSkillExperience (39413/40488) with NO prologue check.
  **Not reproduced with vanilla calls** (1.7.104, DevBench, 1.0.2 DLL 9907dd5b): Game.AdvanceSkill Conjuration 1500
  (53 -> 54, both hooks logged it, on a Papyrus thread), Destruction/OneHanded 3000, IncrementSkill Alchemy,
  IncrementSkillBy Smithing 2: no crash. So most likely a clash with that mod's OWN hook on the same function
  (it patching after us and copying our jump, or vtable chaining). **Built (a8ed003c):** no refusal (a check at
  install can't see a mod that patches AFTER us); instead owner logging: a jump already on AddSkillExperience is
  named (`hooking on top of it`), and after the first load `Hooks::CheckSkillHooks` re-reads AddSkillExperience's
  first bytes and the UseSkill vtable entry and names whoever replaced them. Seen on 1.7.104: `skill XP hooks are
  still ours after loading`. The 'patched AFTER' branch is untested (needs a mod that does it).
  **Second report (2026-12-13, no log):** reporter uses Beyond Skills (Nexus 200686). Its source (read 2026-12-13) adds
  CHARACTER XP by writing PlayerSkills::Data::xp directly; it never calls UseSkill/AddSkillExperience, so our ward XP
  filter never runs for it. Its one patch (jmp at id 51652) is not a function we hook. Ruled out as the clash partner.
  Exact words: crash on skill level-up + "can't invest point if open my skill tree menu normally", gone after disabling
  "the mod". Id 51652 = HUDNotifications vfunc on AE (1.6.1170) but lands INSIDE StatsMenu code on 1.5.97 (+0x8C20C0), and
  its replacement never calls the original -> Beyond Skills breaks the skills menu on 1.5.97 by itself. Reporter's game
  version unknown (the one thing to ask).
- **1.0.2 = Survival + no XP for refused casts + owner logging + on-screen notice** (user, 2026-12-10: ship it so
  reports come with better logs). Version bumped, CHANGELOG + README written. **Cones/streams/beams -> 1.0.3.**
  Chaining over another mod's hook: later, once a reporter's log names a mod worth chaining onto. No README line
  about Riftweaver (user: unnecessary).
- **Third CS-hook report (2026-12-13, Nexus comment, 1.0.2, AE 1.6.1179 + Bottled Shaders):** the same refusal,
  `State::BuildCameraStateData ... in CommunityShaders.dll (+0xdbbaf0)`, 1 of 3 hooks refused. Another commenter: see-through
  breaks when **Reverse Z-Buffer** is on in Bottled Shaders / Open Shaders. **COMMUNITY-REPORTED FIX** (found by a
  Nexus commenter, not by us; untested here, it fits, see KB 2026-12-13): turn Reverse Z-Buffer off. Credit the
  community if it goes into the README, changelog or a reply. If
  that's true, the trigger is a feature toggle, not the game version, and the d23f9981 chaining plan needs a Reverse-Z
  render test before it ships: our oblique near plane and depth-equal colour pass assume standard depth. Also the
  refusal text "can't be installed on 1-6-1179-0" reads as "your game version isn't supported" (the reporter
  read it that way). Reword it to name the clash, not the version.
  **DECIDED (user, 2026-12-13): the message fix goes in 1.0.3.** Log line (View.cpp:3519) AND the on-screen
  message box: name the mod that holds the hook (HookOwner already knows it) and drop the "on <version>" wording.
  For a CommunityShaders.dll owner, add the community-reported hint: "try turning off Reverse Z-Buffer in your
  shader mod". Test with ForceSeeThroughFail / SimulateForeignBuildHook (PortalSpheres_Test.ini).
- **On-screen notice BUILT (f2a3c0d3, not yet seen in game):** View::Failed() on any start failure except
  SeeThrough = false (and on the two-exceptions shutdown) -> one HUD message per session after the first load
  (`View::OnGameLoaded` from kPostLoadGame/kNewGame). SEEN in game on 1.7.104 (first as a HUD note: too small,
  user -> now RE::DebugMessageBox). Test switch `ForceSeeThroughFail = true` in PortalSpheres_Test.ini forces the
  refused path (for the 1.5.97 / 1.6.1170 checks). **Release review 2026-12-10** (baseline = Nexus zip 1.0.1):
  D1 Map Portal removed from the changelog XP line (powers give no XP); D2 commit before zip; D3 date set; D4 keep
  the owner self-check lines; D5 keep the test switch. S1: refused Reach Through (no lock) and Exile (Balgruuf,
  essential) both `refused: its cast XP is dropped`, no grant, no meter change: PASS.
  S2 (1.5 s XP wait vs a slow Papyrus answer for the quest-lock check): LEFT by the user (rare, no worse than 1.0.1).
  PRE-EXISTING (left by the user for 1.0.2): the zip puts README.md, CHANGELOG.md and LICENSE.txt in Data's root, so
  MO2 flags a harmless conflict with Protean (same three names). Fix some day: unique names in tools/make_release.py
  (and Protean's), licence as SKSE/Plugins/PortalSpheres-LICENSE.txt.
  Zip built 2026-12-10 from 9769c3b: dist/PortalSpheres-1.0.2.zip, 38 files; vs the Nexus 1.0.1 zip only DLL
  (a8ed003c), INI, README, CHANGELOG differ.
  **1.5.97 PASS (zip installed through the copy's MO2 as mod `PortalSpheres`; the old hand-made `Portal Spheres`
  1.0.1 folder unticked, kept for rollback):** ForceSeeThroughFail -> message box seen + `TEST:` and refusal lines;
  without it -> see-through works (by eye: Debug = false logs warnings/errors only, so no 'ready' line).
  **1.6.1170 PASS** (same: zip as `PortalSpheres`, old hand-made `Portal Spheres` e90ca1a8 unticked): see-through
  works, log clean (only the CullTests warning from the user's test INI). All three versions tested.

- **Ice Storm doesn't go through portals (user report, 2026-12-10).** Not a bug in transit: an unsupported projectile
  type. Ice Storm is a **Cone** projectile (type 16; docs/WARD_BEAMS.md table, read from Skyrim.esm), and transit is
  hooked only on `MissileProjectile` and `ArrowProjectile` (src/Hooks.cpp:131-132; Flame/Beam get a trace hook for the
  ward only, Cone nothing). Same class, also not carried: Blizzard and every Cone shout (Unrelenting Force, Fire/Frost
  Breath, Disarm, ...), Flame streams (Flames, Frostbite, Drain Life) and Beams (Sparks, Lightning Bolt, Chain
  Lightning). A Cone is a growing sphere from a fixed origin (`ConeProjectile`: origin, coneAngleTangent, growing
  collisionShape), so "move it" doesn't fit; the likely way is WARD_BEAMS.md Method 1 (swallow at the entry portal,
  re-cast the same spell from the exit portal, as the original caster). Check the README/description wording
  ("missile spells") so it doesn't promise every spell. **DECIDED (user, 2026-12-10): 1.0.3 (moved from 1.0.2) carries Cones, Flame
  streams AND Beams; every one of them gets tested in game.** Also in 1.0.3 (user, 2026-12-13): the clearer
  see-through refusal message (see "Third CS-hook report" above).

- **Map Portal refuses under Survival Mode (user report, 2026-12-10).** Cause (read from code, not yet reproduced):
  `IfFastTravelAllowed` (src/Spot.cpp) asks `Game.IsFastTravelControlsEnabled`, which is false after any script's
  `EnableFastTravel(false)`. Survival Mode (ccQDRSSE001-SurvivalMode.esl, CC/AE content: installed on 1.7.104 here)
  switches fast travel off that way, so it looks exactly like a quest lock -> "Something here keeps your portals from
  opening." + refund. **Return to Anchor (Recall) uses the same check, so it is almost certainly hit too.** Fix idea:
  when Survival is on (its "mode enabled" global; look up the record, don't guess the FormID; the ESL may be absent,
  so the lookup must handle none), don't treat the fast-travel lock as a quest lock... but then real quest locks
  under Survival get through. Find how to tell them apart (e.g. does Survival only lock when its own fast-travel
  option is off? read its scripts) before building. Repro first on 1.7.104 with Survival on.
  **Survival's scripts read (2026-12-10, decompiled from ccQDRSSE001-SurvivalMode.bsa):** quest
  Survival_PlayerInfoQuest (ESL local 0x897, script Survival_PlayerInfo) runs while Survival is on and every 5 s calls
  `Game.EnableFastTravel(false)` (exceptions: within 650 u of an Apocrypha Black Book, or riding a dragon); turning
  Survival off calls `EnableFastTravel(true)`. So while Survival is on the engine flag is ALWAYS false and a quest lock
  cannot be seen through it. "Survival is on" = GLOB `Survival_ModeEnabled`, ESL local **0x826**
  (`TESDataHandler::LookupForm(0x826, "ccQDRSSE001-SurvivalMode.esl")`; null when the ESL is absent, e.g. 1.5.97).
  The ESL is CC content listed in Skyrim.ccc, so it loads in every 1.7.104 profile.
  **REPRODUCED 2026-12-10 on 1.7.104** (Portal Spheres Test profile, Survival switched on from the menu; DevBench:
  Survival_ModeEnabled = 1, Game.IsFastTravelControlsEnabled = false, outdoors, not in combat): Map Portal AND Return
  to Anchor both refused (log `[spot] Game.IsFastTravelControlsEnabled -> false`, 07:10:20 and 07:10:31).
  **Side bug found:** the refused Return to Anchor still granted Conjuration XP (ONE grant: the engine's UseSkill +1;
  the AddSkillExperience line at PortalSpheres.dll+5FB4D is our UseSkill hook calling through, not a second grant)
  while Refund gave the magicka back: free XP by recasting under any fast-travel lock.
  **BUILT 2026-12-10 (DLL 8159a6a4, uncommitted, NOT yet deployed/tested):** `SurvivalAllowsTravel` (INI [Powers],
  default true; F1 "Survival Mode: allow Map Portal and Return to Anchor"): with Survival on, IfFastTravelAllowed
  skips the check (quest locks too: user decision). Cast XP of Reach Through, Long Reach, Exile, Return to Anchor
  and Map Portal is held 1.5 s in the UseSkill hook (Spot::HoldCastXP); any Refund of that spell drops it, else it is
  paid then (log `[xp] ... refused` / `not refused: paying`). Falling Stone not included: casting it gives no XP.
  **TESTED 2026-12-10 on 1.7.104 (8159a6a4 deployed, Survival_ModeEnabled = 1): PASS** -- Map Portal under Survival
  works (bypass line, travelled); Return to Anchor works, XP held then paid 1.5 s later (+1.00, meter 2604.52 ->
  2607.67); F1 switch off -> Return to Anchor refused, `[xp] ... refused: its cast XP is dropped`, no grant, no meter
  change. Not yet: Recall with no anchor; Reach Through success; 1.5.97 (no Survival ESL: lookup must return null).
  **DECIDED (user, 2026-12-10): Map Portal and Return to Anchor ALWAYS work under Survival Mode** ("if someone is
  downloading our mod, they want to use it"). REVISED same day: they also ignore quest locks under Survival, and an
  INI/F1 switch (default: allowed) lets a player turn that off during a quest that locks fast travel.
  (Also decided: no "how to find your logs" line in the README.)

- **Tell the player when see-through fails to start (user-approved 2026-12-10).** Today `View::Install` only writes
  to the log when it returns false (a hook refused at its prologue check, `SeeThrough = false`, MH_Initialize failed),
  and the pass's "exception twice" shutdown is log-only too, so players just see plain balls and file a bug with no
  log. Add a one-time HUD message on the first load, e.g. "Portal Spheres: see-through portals are off, see
  PortalSpheres.log". Not for `SeeThrough = false` (the player chose that). Test: force a refused hook on 1.7.104.
- **Open report behind it (2026-12-10):** a 1.5.97 user on 1.0.1 gets plain balls, no picture, both portals, vanilla
  Riverwood too (screenshot: swirl + dark throat only). Waiting on their PortalSpheres.log + skse64.log. Leading
  guess: another plugin already patched the frame function (36559), Main::RenderWorld (107142) or
  BuildCameraStateData (77520), so the prologue check refused. If so, consider chaining over a leading jmp instead of
  refusing, tested with that mod in the 1.5.97 copy. Other candidates: a stale 1.0.0 DLL winning in their MO2, or
  `SeeThrough = false`. The Mesh Replacer Summon Effects mod they mentioned is ruled out (it only replaces
  meshes/magic/summon*targetfx.nif; our balls use meshes/PortalSpheres/, and the picture is drawn by the DLL).
  Their setup = wskeever's BSDiff downgrader from 1.7.104: exact 1.5.97 exe, but it KEEPS the 1.7.104 masters + AE
  content (so BEES installed) and puts in the **1.6.1170 `Skyrim - Shaders.bsa`** (md5 b8e44602...). Our 1.5.97 test
  copy (Steam depots) has its own 1.5.97 Shaders.bsa (c71dd1d9...), no BEES, 1.5.97 masters: none of that was tested.
  If their log says "see-through portals ready" with no pass errors, repro by giving the 1.5.97 copy the 1.6.1170
  Shaders.bsa as an MO2 test mod.
  **LOG RECEIVED 2026-12-10 -- cause CONFIRMED: hook clash.** `State::BuildCameraStateData (id 75711) at
  0x7ff7f049d130: unexpected first bytes E9 C3 3D 4C BF CC CC 48 89 68 10 48 89 70 18 48 -- not hooked`, then
  "see-through portals are off". Another plugin already put a 5-byte `jmp` (to 0x7ff7af960ef8, ~1 GB below the exe:
  a hook relay page) over the first two instructions (`48 8B C4` + `48 89 58 08`, 7 bytes; the 2 spare bytes padded
  with CC). Bytes 7..15 match ours exactly, so it IS the right function. Shaders/BEES/downgrade ruled out. Which mod:
  unknown (needs their skse64.log). Fix for 1.0.2: in `InstallHook`'s prologue check, accept a leading E9 jmp (or
  FF 25 abs jmp) when the REST of the expected bytes match, log "already hooked by <module> -- chaining"
  (GetModuleHandleExW FROM_ADDRESS on the jmp target, following a relay page's FF 25 once), and let MinHook hook over
  it (its trampoline turns a leading rel32 jmp into an absolute one). Apply to all four hooks. Test with that mod in
  the 1.5.97 copy before shipping.
  **skse64.log received (same session: imagebase 7FF7EF720000).** SKSE 2.0.20, ~90 plugins, German game. The log
  can't name the hooker (relay page). Suspects, best first: **RealisticReflectionsMirrors.dll** (+
  MirrorsOfSkyrimDependencyGuard.dll): a mirror mod renders a second, reflected view, the same job as our see-through,
  which is exactly what needs BuildCameraStateData; then TrueDirectionalMovement.dll (camera; never tested with us);
  then render mods FasterShadows, SkyrimPrecombines, GroundFog. Community Shaders 2.0.0 is on in our "Portal Spheres
  Test" profile and see-through works there on 1.7.104, so it is cleared on AE (its SE path not proven).
  **Mirror mod RULED OUT (reporter switched it off: still no see-through).** Only skee64 (RaceMenu) took memory from
  SKSE's own branch pool ("plugin 72 allocated 512 bytes"), a weak lead. Next: a diagnostic build that names the
  module owning the jump target (the 1.0.2 logging, without the chaining), instead of the reporter bisecting ~90 DLLs.
  **BUILT 2026-12-10 (DLL 6378afb1, deployed to the main MO2, uncommitted):** `src/HookOwner.{h,cpp}`:
  `HookOwner::Describe(addr)` follows E9/E8/EB, FF 25 [rip] and mov rax/r11 imm64 + jmp (each read checked with
  VirtualQuery, max 5 jumps) and names the DLL the code ends in (GetModuleHandleExW). Logged after every refused
  see-through hook (`[view] <name>: found ...`) and every Hollow Body call-site mismatch (`[hollow] at the ...`).
  Self-check each launch: `[view] owner check on our own hook: ...` must name PortalSpheres.dll (our MinHook
  patch has the same shape as another mod's). **Self-check PASSED 2026-12-10 on 1.7.104:** all 5 hooks read as
  `a jump to <relay> -> <addr>, in PortalSpheres.dll (+0x94...)` (E9 to a MinHook relay no DLL owns, then FF 25 into
  our DLL: the same shape as the reporter's patch). Wording then changed (text only: no "that mod patched it first" in
  Describe; the callers say "already patched by another mod?"). Not tested yet against a real foreign hook.
  **Riftweaver 0.1.0 alongside us (1.7.104, 2026-12-10, test only):** both hook at kDataLoaded; we load first
  (alphabetical), so OUR 5 hooks went in and see-through worked, while Riftweaver refused 5 of its own (frame fn,
  RenderWorld, BuildCameraStateData = ours; shadow maps 108492 + SetupAndDrawPass 107644 = some OTHER mod in that
  profile, E9 ... CC patches): its init says `frame hook ok=false ... view hook ok=false`. So the two see-through
  mods exclude each other: whichever hooks first wins. Next: load Riftweaver first (rename its DLL with a leading
  '!') to see OUR refusal name Riftweaver.dll.
  **DONE: owner logging PASSED on a real foreign hook (DLL bcdaf1b2, !Riftweaver.dll loading first):**
  `[view] State::BuildCameraStateData: already patched by another mod? found a jump to 0x7ff734a70f15 ->
  0x7ffeea98c1a0, in !Riftweaver.dll (+0x8c1a0)`, then see-through off. Riftweaver's own view hooks all went in, and
  it gave its two spells this time (HasSpell true; missing in the first run, when it lost the hooks to us).
  Gap: InstallHook stops at the FIRST refused hook (Build is checked first), so RenderWorld and the frame function,
  also taken by Riftweaver, were never reported. Better: check all prologues first and log every clash.
  **Then casting Riftweaver's portals CRASHED (crash-2026-12-10-07-48-03.log):** EXCEPTION_ACCESS_VIOLATION executing
  heap memory 0x022589E9E680, called from SetupAndDrawPass (107644+0x8D) in the shadow-map pass (108489), under
  Community Shaders' LightLimitFix and !Riftweaver.dll's frame hook. PortalSpheres.dll is NOT in the call stack.
  SetupAndDrawPass's start was already patched by a third mod (Riftweaver couldn't hook it: `shadow hooks:
  SetupAndDrawPass false`). Reading: a Riftweaver + Community Shaders problem (~75%), not ours; A/B with Portal
  Spheres off would settle it -> SETTLED by the user: Riftweaver crashed the same way with Portal Spheres DISABLED.
  Not ours; no fix (the two mods already exclude each other's see-through). Untidy on our side: when the required hooks are refused, the two OPTIONAL hooks
  installed before them (water stage; NiNode::OnVisible with CullTests) stay in place. They pass straight through
  while see-through is off, but 1.0.2 should check every prologue first and install nothing unless all are free.
  **BUILT (DLL 762f86cd, not deployed yet):** View::Install now runs CheckHook on all 3 required hooks first (each
  refusal logged with its owner), installs NOTHING if any is refused (optional water-stage / OnVisible too, cull tests
  off), and if a MinHook call fails midway takes our applied hooks out again (MH_DisableHook each; never
  MH_ALL_HOOKS: Hooks.cpp's XP hook is MinHook too). Test: with !Riftweaver first -> 3 refusals naming it, no
  `[view] hooked` lines; without Riftweaver -> all hooked, see-through works.
  **Test 1 PASSED 2026-12-10 (762f86cd deployed, !Riftweaver first):** 3 refusals, each `in !Riftweaver.dll (+...)`
  (Build +0x8c1a0, RenderWorld +0x3b480, frame +0x3aff0), then `3 of 3 engine hooks can't be installed ... none of
  their hooks was installed`; no `[view] hooked` line. **Test 2 (Riftweaver off, regression):** all 5 hooks in, each
  self-check names PortalSpheres.dll, `see-through portals ready` (PASS: the user saw the picture in game).

### 2026-12-05: v1.0.0 RELEASED to this public repo (tag v1.0.0). This repo is now where all work happens.

- The old private repo (`PortalSpheres-private-archive`) is frozen. Its untracked `research/cull-bug-*` captures stay there.
- Commits and tags: as NiamosStyle, with `TZ=UTC`; check `git log --date=raw` shows `+0000` before every push.
- Cull-bug test tools ship behind a hidden switch: `CullTests = true` in `SKSE/PortalSpheres_Test.ini` (docs/CULL-BUG.md
  "Test tools"). Verified in game 2026-12-05: off = no extra hook, no keys, no files; on = Home modes + Print Screen capture.
- Ohniel's scream is not in the repo: `tools/make_scream.py` rebuilds it byte-identical from the game's voice archive.
- Next: the Nexus upload (zip = build/release DLL + data/ + the scream), then 1.5.97 testers.

### 2026-12-03: 1.6.1170 tested + fixes -- VERIFIED on 1.7.104 and COMMITTED (9b9bc18, 788df75)

- **Afternoon results (1.7.104):** Z closes Focus; Map Portal landed clean 3x (not on the original rock: user counted it a pass);
  sun glint follows the sun, none in storm / at night / indoors; glint default raised to 1.2 measured vs SkyrimClear glare 191
  (user: "more like 1.2"); fog with CS matches the haze, without CS off + crisp; F1 fog option greyed "(needs Community Shaders)"
  without CS (built, NOT yet installed: game was running). Ohniel journal text edited by the user (17th of Last Seed, Guild Hall).
- Commits were split by hunk: the cull-test tools + Photo Mode are STILL UNCOMMITTED in View.cpp, Menu.cpp, Settings, Portals,
  Ward (build/release DLL = full working tree). Weather forcing lesson: KNOWLEDGEBASE.local.md "Forcing weather through DevBench".


- **1.6.1170 works** (isolated copy `C:/Games/Skyrim-1.6.1170`, portable MO2; method + results in `C:/Modding/VersionTesting/README.md`):
  every hook installed incl. see-through + Hollow Body; passed in play: Ohniel, see-through, Hollow Body, ward vs arrows, XP,
  transit (player + arrow), Map Portal (trip), jail escape. Not yet: a spell against the ward; archery-target arrow check.
- **Fix 1, Map Portal landed half inside a rock** (plains W of Whiterun, marker (-19542,-18158,-6244), all versions): `Ray::Cast`
  skipped the rock top as "inside the player's body" 4 times -> "ground not found". New `a_bodyZone` arg, false for the arrival rays.
- **Fix 2, the shout key (Z) never closed Portal Focus** (all versions; Esc did): now also matched by the key bound to Shout
  (`ShoutKey()`, ControlMap). Log line `[focus] shout key ... close` shows which event name arrives.
- **Fix 3, Focus description** (MGEF 811): "R: which way it faces" dropped (R still works), "W/S or mouse wheel" added.
- **Found, not fixed:** see-through FOG darkens the picture badly without Community Shaders (rain, 1.6.1170 copy has no CS;
  fog off = much brighter). Formula copied from CS vanilla path; check 1.7.104 with CS off in rain first. Cull bug seen on 1.6.1170
  ~25 min into a fresh session: `research/cull-bug-2026-12-03-1.6.1170/`.
- **Glass glint (user choice "option 2", 2026-12-03):** the ball shader's painted highlight (fixed direction, not the sun) was
  1.2 and read as sun glare under clouds; now `SeeThroughGlint` (default 0.25, live, F1 "Glass glint"). Option 1 (real sun
  direction/colour) offered for later. User then chose painted glint 0 (default now 0).
- **Real-sun glint (user chose option 1, 2026-12-03; BUILT + DEPLOYED both MO2s, unseen):** `SunGlint()` in View.cpp: direction =
  sun->sunBaseNode minus sky->root (world), strength = `SeeThroughSunGlint` (default 1.0, F1 "Sun glint") x weather DATA sunGlare/255
  (blended last->current by currentWeatherPct) x horizon fade; 0 unless Sky mode kFull. Debug log `[view-sun]` every 5 s (also prints
  engine Sun::glareScale for a later occlusion idea). User worried about bugs: watch for glint at night/indoors/in storms.
- **Fog needs Community Shaders (user OK, 2026-12-03):** `CommunityShadersLoaded()` (GetModuleHandle CommunityShaders.dll, logged once
  `[view-fog] Community Shaders ...`); without CS the picture is never fogged. With CS, fog verified matching the real haze
  (research/fog-2026-12-03/). Proper vanilla fog = later.
- Old DLL/ESP: `.backups/pre-fixes-2026-12-03/`. The DLL still contains the uncommitted cull-test/Photo Mode code (as before).

**The mod is feature-complete and fully tested on 1.7.104** (user, 2026-11-28: everything in the old "untested" lists
was tested; the docs had been stale). The goal now is a **public release**. All work is on `main` = `portal-aim-and-pickpocket`
(both at cb132d6, pushed). Working tree clean.

### WATCH: hands locked in "drawing" (2026-12-02, once)

Neither hand could cast; R did nothing. DevBench showed `weaponState` stuck at `drawing`, `weaponDrawn` false, both
casters `none`, Hollow Body left / Blue Portal right. Papyrus `SheatheWeapon` then `DrawWeapon` on the player cleared
it (manual R did not). The user had just cast Exile, then maybe equipped a weapon and picked spells in the magic menu
mid-draw. The PortalSpheres log shows nothing of ours between the Exile cast (21:54:39) and the next hits (21:57);
no code of ours touches weapon state. A scripted repro (dagger, draw, EquipSpell mid-draw) did NOT lock; a 12-minute
state watcher during normal play saw no lock. If it comes back: read `inspect player` BEFORE clearing, ask what was
just done; if tied to our spells, a guard that finishes a draw stuck > 2 s is the fallback.

### OPEN BUG (2026-11-29, seen again 2026-11-30 in a forest: NOT water): read `docs/CULL-BUG.md` first

With both balls on screen near a big lake, the second picture loses everything above the water plane. Not
reproducible on demand; a TEST build (uncommitted `src/View.cpp`: Home-key cull tests + `NNN_state.txt` state dump on
Print Screen) is deployed and the user is playing until it shows again. Everything about it, including how to read the
captures, is in `docs/CULL-BUG.md`. Do not commit the TEST code; remove it with the fix.

**2026-12-02: the take-turns workaround (`SeeThroughAlternate`) is COMMITTED on its own**, without the TEST code. The full
test working tree (View.cpp with cull modes, dumps, visit/draw traces; Photo Mode; the uncommitted Ward changes) is in
`.backups/cull-test-worktree-2026-12-02/` and is restored in `src/` after the commit, so the deployed test DLL still matches `src/`.

### Pocket Dimension renamed to Portal Cache (2026-12-02, PASS in game, committed with Return to Anchor)

Player-visible text only: SPEL 819, MGEF 81A (+ description), BOOK 81B (name + page), CONT 841, PocketLedger messages, the
contents file (now `PortalSpheres_PortalCache.txt`), README, TESTING. EditorIDs (`PS_PocketDimension*`, `PS_PocketChest`),
FormIDs and the append-only `PortalSpheres_PocketLosses.txt` keep their old names on purpose. verify-esp: FULL expectations
added for 819/81A, all met. Old ESP: `.backups/pre-photomode-2026-12-02/PortalSpheres.esp`.

### TEMPORARY Photo Mode (2026-12-02, built + deployed, UNCOMMITTED, not yet tried in game)

For thumbnail shots. INI `[Who] PhotoMode` / F1 Behaviour > "Photo mode (nothing goes through)", live. Gates `ScanActors`,
`SendThrough`, `HandleTransit` and `SphereEntryDistance` in `src/Portals.cpp`; placement and see-through are untouched. Runes
and Rock are NOT gated. Remove before release (or keep as a documented option: user decides). Rollback DLL:
`.backups/pre-photomode-2026-12-02/`.

### Immersive Roleplay (2026-11-30, DONE, tested in game, committed)

Records 88C (EFSH copy of the spots) / 88D+88E (hidden ability) / 88F+890 (hidden Disease: GetDisease -> vanilla
`WICommentDiseased` "You look sick" greetings); `src/Roleplay.*`; INI `[Powers] ImmersiveRoleplay`; F1 "Immersive
Roleplay". All PASS: spots on, hidden from Active Effects, GetDisease 1, greetings heard, Hollow Body no double layer and
spots survive its end, shrine cure -> "restarted" (the cure leaves the disease SPELL listed but ends its effect), untick
removes both. User decision: other body shaders (Oakflesh, cloaks, shrine flash) may cover the spots (engine shows one
body EFSH at a time); no "spots always win". Finding: console AddSpell / Spell.Cast of vanilla diseases (Touch type,
e.g. Rockjoint b8782) does NOT start their effect on 1.7.104 here (HasSpell 1, GetDisease 0); ours is Self type.
**Immersive Reach Through (2026-11-30, DONE, tested, committed):** any lock incl. keyed (user: "let them break it"), no
skill, no XP (MGEF 814 skillUsageMult -> 0 in memory), lock kept. Chests: unlock -> ActivateRef -> relock, AND relock on
ContainerMenu open/close (relocking right after ActivateRef alone was NOT enough: the chest ended up unlocked). Load doors:
unlock -> ActivateRef (engine's door transition) -> relock after the loading screen (DoorRelock in Spot.cpp, 600-frame
fallback, also on kPreLoadGame). An EMPTY container shows "Empty" instead of its lock level (vanilla display, not a bug).
Crime fix for BOTH modes: LockCrime now requires RequestHighestDetectionLevelAgainstActor > 0, like the engine's own
lockpick crime (+0x950476); before it gave a bounty even when hidden. All PASS in game (hidden: no crime; watched: 5 gold).
User wants MORE Immersive Roleplay spell changes; ask which next.

### Hollow Body riders (2026-11-30, DONE, PASS in game, committed)

Enchantments, weapon poisons and perk on-hit spells used to reach the player through Hollow Body. Cause: the engine
applies a melee hit's riders in id 38748 (perk entry 51 Apply Combat Hit Spell, e.g. Falmer Poison SPEL 109D7B from PERK
crFalmerPoison01 109D7A; weapon enchantment + charge; weapon poison + dose), called at id 38627 +0x194, BEFORE the hit
hook at +0x4A8. Fix (src/Spot.cpp RidersHook): Hollow Body rolls at +0x194 (thread_local: hits run on worker threads),
skips the riders call on a pass, and HitHook reuses that roll, so riders and damage always agree. Also kept: +0x517
(entry 52, bash spell) skipped on a pass; +0x522 clears the per-thread state; player AddTarget filter (never fired in
tests; a safety net). PASS: Falmer poison (14 hits, no poison), bandit with Iron Sword of Scorching (no burn).
Lessons: an effect cast by the victim's own instant caster has caster == victim, so filters keyed on the attacker miss
it; read the active effects (DevBench inspect effects) and the record (perk entry point) BEFORE hooking.

### CLOSED (2026-11-30): Hollow Body redirects but the player STILL takes the damage

Solved by the riders fix above: the damage was the ENCHANTMENT of the Iron Sword of Scorching (user: the very weapon that
hurt them before; after the fix their health did not drop). Not Engine Fixes. Original report kept below for history.

User, live, Portal Spheres Test profile (Engine Fixes 7.0.21 beta + Community Shaders loaded): vs three Hired Thugs,
Hollow Body active (110%); log shows every melee hit "passed through the player into" the attacker (hook at id 38627
+0x4A8 installed), and the thugs' health drops, but the user's health drops at the same moment by the same amount.
Claude's 2 s DevBench health samples suggested drops not aligned with the hits; the user's eyes say they were aligned:
trust the user. PASS in Oct/Nov (before Engine Fixes). Suspects: Engine Fixes (bWeaponBlockScaling,
bInitializeHitDataNullPtrCrash), or damage now applied before our hook. Next: A/B with EngineFixes disabled; a
per-frame health log + TESHitEvent log to attribute each drop.

### NEXT STEPS (user marked all three, 2026-11-28)

1. **Other game versions (1.6.1170, then 1.5.97)** — plan in `docs/VERSIONS.md`. Already done: see-through portals and
   Hollow Body gated to AE (1.6+), so 1.5.97 can't hit a missing-ID crash. The user is WARY of downgrading (fears for their
   playthroughs, MO2, Documents INIs). Two options were offered, user hasn't chosen:
   (a) an isolated copy for 1.6.1170 only: separate game folder outside steamapps, separate PORTABLE MO2 instance, profile
   with its own INIs + saves (LocalSettings/LocalSaves), never run the launcher (registry "Installed Path"), and a
   before/after fingerprint (SkyrimSE.exe hash, Documents INIs, save list, registry value, MO2 instance) plus a backup of
   INIs/saves first; (b) community beta testers (Protean commenters ask for these versions), who send PortalSpheres.log.
   Recommended: (a) for 1.6.1170, (b) for 1.5.97. Ask which.
2. **Shader mods** — the user uses none (no ENB/ReShade/Community Shaders). Only see-through portals are exposed
   (they re-render the world through the engine). Existing nets: hook prologue checks, the 2-exception guard in
   `GuardedPass`, the F1 "See-through portals" switch. To do: (i) log at startup which shader mods are present
   (ENB d3d11.dll proxy / ENBGetSDKVersion export, Community Shaders SKSE plugin, ReShade, upscalers) — ~90%, small;
   (ii) test Community Shaders in the MO2 "Portal Spheres Test" profile only (an ordinary MO2 mod, never in the main
   profile); (iii) ENB/ReShade install into the game root (not per-profile): leave to community testers; (iv) a
   compatibility note on the mod page.
   **2026-11-30: Community Shaders 2.0.0 tested** in the "Portal Spheres Test" profile (with Engine Fixes 7.0.21 beta,
   no root files needed on 1.7.104). See-through balls fine, incl. its Unified Water, EXCEPT water SSR (Dynamic
   Cubemaps > Enable Screen Space Reflections): each ball shows its own glow reflected on water in its picture. User
   decision: NO code fix (CS internals change between updates), just the note (README Limitations; put it on the mod
   page). Orange tint on trees in the orange ball = its own rim glow, not a bug (user checked SSR on/off).
3. **Public release** — DECIDED 2026-11-28 (user, after pushing back on every point to understand it):
   - **Public GitHub repo: https://github.com/NiamosStyle/PortalSkyrimMod** (created by the user, PUBLIC, still EMPTY).
     Nothing goes there until the anonymized export has been reviewed by the user. This repo was renamed
     `PortalSpheres-private-archive` (private); local `origin` updated to that name.
   - **Licence: GPL-3.0-or-later** for the code (not MIT). Reason: CommonLibSSE-NG switched to GPL-3.0-or-later; its
     notice says a plugin that statically links it "must itself be licensed under the GPL-3.0-or-later (or a
     GPL-compatible license)" (the Modding Exception covers only Skyrim and GPU SDKs). Same thing happened to Protean.
     See-through also follows Riftweaver's (GPL-3) technique. Obligation: publish the matching source for each released
     DLL; the public repo does that (tag each release). Dropping CommonLib to avoid the GPL: rejected (impractical).
   - **Assets notice:** files derived from Skyrim (16 meshes, 14 textures, Ohniel's scream in `data/`) stay
     Bethesda's; the GPL can't cover them. Recommended (awaiting the user's confirmation): include them in the repo with
     a notice ("MIT/GPL covers code and scripts; data/meshes, data/textures, data/Sound are derived from Skyrim, for use
     with a legal copy"); alternative: leave them out and ship only the tools/make_*.py scripts.
   - **Player requirements:** SKSE, Address Library. SKSE Menu Framework 3.18+ (+ ImGui Icons) OPTIONAL (F1 menu;
     without it settings come from the INI; `SKSEMenuFramework::IsInstalled()` already guards it). CommonLib is never
     a player requirement (compiled in).
   - **Export work (Claude):** fresh single-commit history under the no-reply address; scan for the user's name, the
     personal names, user-folder paths and emails; `LICENSE` -> GPL-3.0 text; `CMakeLists.txt` AUTHOR, both YAML
     author fields and the ESP header -> NiamosStyle (DONE 2026-12-05); leave out
     test-esp-yaml/, tools/wardtest.py, testruns/, research/, .backups/, build/, session/test docs as the user decides;
     write a user-facing README (requirements, versions table, see-through portals described: they are missing from
     the current README). Screenshots/GIFs: the user records with Xbox Game Bar (Win+Alt+R, Videos\Captures, filmed
     with a camera-orbit plugin); Claude cuts GIF/WebM with ffmpeg.

### Also done later on 2026-11-28
- Docs refreshed (0834f51). See-through cleanup per `docs/WATER-CLEANUP.md` + the water fix made always-on (toggle and
  both water settings removed), version guards (0018d65). **Shimmer** in the see-through balls (cb132d6, user-approved
  defaults; `docs/SEE-THROUGH.md` "Shimmer"). Reflection Ward: no Archery XP from sent-back arrows; Pocket ledger PASS
  (60f521e).
- Stale INI keys in the deployed INI (`SeeThroughWater`, `SeeThroughWaterCut`, older ones) only log "unknown key";
  they drop the next time F1 saves.

**Done 2026-11-28 (committed + pushed):** `main` = the working branch (fast-forwarded, GitHub's .gitignore commit merged,
36ba19f); Falling Stone is inside it (GitHub refuses a separate `feature/rock-spell` branch: old real-email author).
**Portal Trap Tail look DONE, user-approved** ("looks perfect"; d9175aa + 20d2f56): ACTI **88A** `PS_PortalTrapWispsTail`
-> `TrapWispsTail.nif` (`make_trap_wisps.py <meshes> <textures> <data> TrapWispsTail.nif`: Frost wisps, palette
`PSOrngWispFro.dds` hue 28, V offset 0 -> -1 = outward) on disc **860** `PS_RuneOrange` (87B spiral now unused).
verify-esp: 380 expectations met.

**DONE + tested 2026-11-28: no Destruction XP from Reflection Ward.** User decisions (reversing 2026-11-25): the
player stays caster/blame (kill credit); sent-back spells give NO Destruction XP; Conjuration = option 1, only when the
ward sends something back, flat `SkillXPPerReflect` 5 (no record change). README "Skill XP" has the rule and numbers.
How: every Destruction missile `TryReflect` sends back books one grant of its spell (3 s); `Ward::FilterSkillXP` (hooks:
`PlayerCharacter::UseSkill` vfunc 0xF7 + `AddSkillExperience` via MinHook, in `Hooks.cpp`) drops the next matching grant.
Result: 39 Firebolts sent back -> 37 BLOCKED (2 missed), Destruction meter unchanged, mage still damaged; the player's own
Firebolts still train Destruction (3/3). Flames echoes never paid Destruction XP (engine). Holding Reflection Ward pays 0;
a vanilla ward pays Restoration every frame held (~13 XP/s), deliberately not copied.
Failed attempts, don't retry: a scope around our projectiles' `UpdateImpl`; `Explosion::Initialize/Update/FindTargets`
hooks (0 explosions matched). The hit XP keeps no link to the projectile; only the spell FormID ties them.
Test tools: `XPTrace = 1` in `PortalSpheres_Test.ini` (logs grants + every skill-meter change, the independent check;
now 0), `wardtest.py` keeps it. Test gotcha: a mage frozen (EnableAI false) after moving in a fight can lose his hit box
(your bolts pass through him): blink his AI on ~0.3 s, StopCombat, off again.
Arrows too: measured +502 Archery XP from 9 sent back (player = shooter); now each books one Archery grant (any object:
arrow grants carry none). Tested: 7 sent back, 6 BLOCKED, Archery meter unchanged. XPTrace now covers all 18 skills.

**Lesson (cost a fix commit):** Python `open(p,'w')` on Windows writes CRLF, and Git Bash `sed -i` can strip CR. This repo
mixes LF (Runes.cpp, Hooks.cpp, make_trap_wisps.py, verify-esp.js, wardtest.py) and CRLF (Ward.cpp, Ward.h, HANDOFF.md).
Edit with the Edit tool, or Python in binary mode keeping the file's own line endings; check `git diff --stat` for
whole-file churn before committing.

**Pocket Dimension ledger PASS 2026-11-28** (TESTING.md step 5): missing-item box, losses file, repeats each load,
quiet after the chest is opened and closed. No open items from this session.

## Sessions 2026-11-23..25: Reflection Ward vs streams, beams and breath (DONE, tested, committed)

Full log, measurements and decisions: `docs/WARD_BEAMS.md`. Summary in README "Reflection Ward".
- Ward effect 851 is now Accumulate Magnitude on WardPower (as Steadfast Ward): the engine absorbs streams/beams/breath.
  The ward-hit event (`RE::TESMagicWardHitEvent`, defined in `Ward.cpp`) drives the echo from an XMarker beside the
  attacker (`ExitPointFor`, `EchoClear`, re-aim = interrupt + re-cast). Missiles restart at the same exit (`TryReflect`).
- Engine rules measured: WardPower is pinned to the record magnitude while a ward is up; a single hit above it breaks
  the ward; a spell from a non-actor caster breaks the player's ward on contact; Effect::cost is cached at load
  (KNOWLEDGEBASE.local.md "Ward strength"). Never write a running ward effect's magnitudes.
- Strength = 60 + Conjuration, written into the spell record in memory while no ward is up (`SetWardStrength`);
  `ApplyWardCost` keeps the cost at the strength-60 value. Record magnitude 100 is only the fallback.
- Test tooling: TEST-ONLY plugin `test-esp-yaml/` (PortalSpheresTest.esp, MO2 mod "Portal Spheres Test", profile
  "Portal Spheres Test"; never ship) and `tools/wardtest.py` (DevBench spawn/run/record; output in `testruns/`,
  gitignored). DLL test controls in `PortalSpheres_Test.ini` next to the log (EchoTrace, EchoReaim).
- User decisions: no Magicka per blocked point; keep Destruction XP from sent-back spells; shouts blocked only;
  don't pin test attackers.
- Open: ward XP (`SkillXPPerReflect`) not measured; Restoration training from the armor effect unchecked.

## Session 2026-11-23: Pocket Dimension ledger (BUILT + DEPLOYED, UNCOMMITTED, UNTESTED)

User worry: the Pocket Dimension could silently lose items. User's choice: **detect and report only, never
auto-restore.** Code: `src/PocketLedger.*` (design notes in the header), hooks in `Spot.cpp` (cast branch,
MenuSink close, LoadForms) and `main.cpp` (Install at plugin load, check on kPostLoadGame via a task).
- Co-save unique id `'PSPH'`, record `'PKLD'` v1: base FormID (resolved on load) + count + name, per item type.
- Recorded when the chest menu closes after the power opened it (taking items out on purpose = never a loss).
  Checked after every load and on each cast, before the chest opens. A loss: message box + log warning +
  append to `PortalSpheres_PocketLosses.txt` (next to the log). Repeats each load until the chest is opened
  and closed. Chest record missing: a box listing everything it should hold.
- Per-save by design (lives in the `.skse`): loading an older save brings its own list; revert clears it.
  Saves from before the ledger, or with a missing `.skse`, have no list -> silent (log info only). User was
  offered an on-screen note for that case; not asked for.
- `PortalSpheres_PocketDimension.txt` = readable contents from whichever save last closed the chest (not per save).
- Cost: ~25 bytes per item type in the co-save; runs only on load/cast/close.
- Old DLL: `.backups/PortalSpheres-pre-ledger-20261123.dll`. Test steps: `docs/TESTING.md` step 5
  (DevBench removeitem behind the ledger's back). Commit after it passes.

## Session 2026-11-20: Portal Traps (branch `portal-aim-and-pickpocket`)

- **MOUTH LOOK DONE (user-approved 2026-11-20 ~21:42, final commit 5f70afe):** black rune disc (ACTI 85F) + 7 copies of
  ACTI 888 `TrapWispsFrost.nif`, laid 2/7 s apart (`kTrapKind` in `Runes.cpp`; `Runes::Loop` starts each copy's mBegin).
  The wisp NIF (`tools/make_trap_wisps.py`, FLOW mode): the Frost Rune's two ground wisp rings held at a FIXED size
  (inner x2.0, outer x1.0: their fades overlap, no dark band) with the tiling texture scrolled inward (V offset 0 -> 1 over 2 s; polar UVs, V = radius),
  steady alpha 0.7 per copy (additive blending), vertex alphas repainted into soft gradients (every ring edge 0: any edge above 0 drew a line), blue palette, graph + landing sound key renamed. The small dark centre dot is wanted (the "throat").
  Dead ends, so nobody repeats them: shrinking/fading copies BLINK (more copies = worse); emissive-colour edits do
  nothing here (the palette sets the colour); a 4 s loop paired with alpha 0.15 showed nothing (alpha was the cause;
  a 4 s loop alone is untested). Unused now: ACTI 889 (Ash wisps), 87A (spiral Mouth disc), 876/877 (particles).
- **Next: the Tail** (still the spiral disc 87B). Expected: orange, wisps flowing OUTWARD (V offset 0 -> -1).

- **Rune and trap bolts go through the Blue/Orange Portals** like any projectile (`Runes::HandleProjectile` calls
  `Portals::CarryProjectile`; `SphereEntryDistance` stops a rune landing on the wall behind a portal). Tested.
  One bolt in four was lost: the engine killed it at the wall behind the entry portal in the frame it was carried
  (not fixed; affects any bolt fired at a portal close to a wall).
- **Portal Trap: Mouth / Tail** (SPEL 86E/86F, MGEF 870/871, PROJ 872/873, tomes 874/875): a copy of the runes,
  the second `Runes` instance (`Runes::Traps()`, log tag `[trap]`). Uses the rune discs (ACTI 85F/860) for now.
  **One way:** only the Mouth sends; the Tail is an exit only (`Kind::oneWay`). Tested in game. Mouth/Tail pair
  only with each other, runes only with runes.
- **Blue/Orange Rune hidden:** Ohniel carries the trap tomes instead of the rune tomes. The rune records are
  untouched; switching back = giving the rune tomes back to Ohniel.
- **Trap particles: NOT WORKING (in progress, handed to another agent).** ACTI 876/877 (`TrapMouthFX.nif`,
  `TrapTailFX.nif`, made by `tools/make_trap_fx_nif.py` from vanilla `effectsmbientxspiralparticles.nif`) are
  laid and turned with each trap disc (`Runes::Place`, `Turn`, `SizeParticles`). Measured with a dev harness and
  particle logging (removed 2026-11-20; it is in commit e918167, `src/DevFx.*` and `Runes::LogParticles`, if needed again):
  - A scaled reference puts world-space particles at position / scale (2000 units off): the FX ref is placed at
    scale 1 and the disc's size goes on the `Cylinder02` node instead.
  - The mesh emitter ignores edited `Cylinder02:0` vertices but follows the node's scale.
  - The vanilla bomb at negative deltaV threw particles outward; it is set to 0.
  - After that the particles are alive and where they belong (Mouth within ~40 units, Tail rising to ~70),
    BUT NOTHING RENDERS, and neither does vanilla `Effects\FXSteamBillow.nif` spawned with
    `BSTempEffectParticle::Spawn` (flags 7, a guess), indoors or outdoors. Braziers and Firebolt impacts render.
    Logged particle positions for the steam read NaN. Next step that was planned: compare a brazier's particle
    system (node, world space, bounds, flags) with ours (the `near` command in e918167's DevFx).
  - **2026-11-20 later (offline, xelib):** vanilla uses these meshes ONLY as moveable statics (MSTT), never as
    activators: `FXSpiralParticles` 0007774E, `FXSpiralParticlesBig` 00077751, `FXSteamBillow` 00030B39. Ours are
    ACTI. Also suspect: `Turn`/`SizeParticles` call `node->Update` with a zero `NiUpdateData` when they change something.
  - **TEMPORARY test records (remove after the live check):** ACTI 878 `PS_TestSpiralACTI` (vanilla spiral mesh),
    MSTT 879 `PS_TestTrapMouthMSTT` (our Mouth mesh). Deployed. Live check: console-place vanilla MSTT 7774E,
    878, 879 and 876 side by side, then cast a Mouth trap; which ones show tells record type vs mesh vs our code.
  - **Live check result (2026-11-20, snowy exterior, daylight):** none of the four placed refs were visibly
    noticeable (vanilla spiral included, even lifted 80 units clear of the snow: it is faint white
    `fxsnowflakesblur01` specks). But a CAST Mouth trap DOES draw: "pinkish dots" moving in a curve across the disc
    toward the viewer, not inward. So ACTI + PlaceObjectAtMe renders; the real problems are faintness (snow-speck
    texture) and the motion (one-sided drift, likely the world-space gravity/wind direction after `Turn`).
- **Trap look, route B (user's choice 2026-11-20): spinning spiral discs, particles dropped.** ACTI 87A/87B
  `PS_PortalTrapMouthDisc/TailDisc` -> `TrapMouth.nif`/`TrapTail.nif` + `PSTrapBlue.dds`/`PSTrapOrng.dds`, all made by
  `tools/make_trap_nif.py` (from the rune discs; preview GIFs with a 2nd argument). The rune disc's UVs are polar
  (U = angle, V = radius) and vanilla's V-offset controller makes the texture flow radially, so a spiral texture
  turns: Mouth flows IN to a dark centre, Tail flows OUT from a bright centre; 3 arms, 5 s period, emissive white x1.6.
  Particle ACTI 876/877 and their NIFs are kept but no longer placed. Test records 878/879 removed. Built, installed
  (hash-checked), NOT yet seen in game. Tunables are the constants at the top of `make_trap_nif.py`.
- **User verdict on the spiral discs (2026-11-20): they show, but "not Skyrim enough".** Layer-by-layer review of
  vanilla effects in game (one-part-only copies of `magic\runefireprojectile01.nif` and
  `dlc01\effects\aetherialtimewound.nif`, the Conjure Dwarven Sphere summon art; shapes hidden with flag bit 0 at the
  SHAPE level because the rune's NiVisControllers drive the parent nodes):
  - **KEEP:** rune inner wisps (`WispsGround:0`), rune outer wisps (`WispsGroundOuter:0`), rune sparks (its
    NiParticleSystem), time-wound sparkles (`PArraySnowFlakeBunches` particles; user wants it shrunk, turned, played
    with), time-wound shimmer warp (`warp`, BSLightingShader refraction).
  - **MAYBE:** the whole time wound. **DROP:** time-wound clouds and dark streams, rune glyph, rune glow, rune `Plane01`.
  - The user wants the brief effects as a rune FORMS (mBegin), not the armed rune.
  - Method lessons: files added to an MO2 mod folder while MO2 runs are NOT in the game's virtual Data until MO2
    refreshes (a new subfolder was invisible after a game relaunch). Hot-swapping a mesh under an existing, not yet
    loaded file name works, and the game reloads it after the reference is deleted (one name served 12 swaps).
    A placed rune-projectile mesh as an ACTI shows briefly, then vanishes, with mBegin or mLoop.
  - Temporary review records 87C-887 and their meshes: removed (never committed). Wisp comparison: Fire and Ash
    wisps share the vapour texture (Ash = Fire recoloured); Frost uses cloud + dark swirls; Lightning: DROP.
- **Mouth, step 1 (user's design 2026-11-20):** the plain black disc (ACTI 85F `PS_RuneBlue`, back from the spiral)
  with the Frost AND Ash rune wisps "alternating and overlapping", each playing the rune's forming animation BACKWARDS
  on repeat (falling inward instead of surging out). `tools/make_trap_wisps.py` -> `TrapWispsFrost.nif`/`TrapWispsAsh.nif`
  (ACTI 888/889; mBegin keys time-reversed in place, tangents negated, visibility forced on, cycle LOOP; other shapes
  hidden). `Runes::Loop` starts mBegin from code (`PlayAnimation`), the Ash one 1 s (half a loop) after the Frost one;
  a rebuilt 3D restarts both. Wisps scaled so the outer ring ends at the disc rim (`kWispRingRadius` 81.4).
  Tail unchanged (spiral). In game: first cast played once with the landing sound (graph + sound text key kept);
  with both renamed it loops (now the default). Ash 1 s behind only ALTERNATED; user chose 0.5 s for overlap.
  Blue: own palettes (PSBlueWispFro / PSBlueWispAshPalett: brightness + alpha kept, hue 212, saturation >= 0.55).
  Lesson: re-casting replaces the old refs in the same frame, so the game REUSES the cached old mesh; to load a
  swapped NIF, clear first (Close Portals), wait a few seconds, then cast.
  **Live mesh swaps DO work (measured 2026-11-20 21:09):** a wisp NIF overwritten in the MO2 mod folder while the
  game ran showed on the next cast (alpha 0.4 -> 0.5: screenshots 181 -> 182). An earlier note here said live swaps
  never worked; that was wrong: the changes that "didn't show" were emissive-colour edits, which have no visible
  effect on these wisps (the palette sets the colour). Unproven: whether TEXTURES (palettes) reload live; assume a
  restart for those. Verify a swap by timestamps (installed file vs the cast's log line vs the screenshot).
  Unverified: whether the rune's behaviour graph (`Magic\BeginLoopEnd.hkx`, kept) overrides the loop; a
  `--no-graph` build renames it. Built + installed, NOT yet seen in game. MO2 must be refreshed (F5) first: the
  two NIFs were added while MO2 ran.


Two commits on a new branch off `main` (ce3ae1b), not merged; the branch was pushed 2026-11-17. Ask before merging.
- `f707119` **Portal projectiles hit what the ball shows** (`Portals.cpp HandleTransit`, linked mode): exit on the
  line from B's centre along the travel direction (the see-through picture is filmed from B's centre); the
  player's fresh shot with the crosshair on the ball leaves along what the crosshair SHOWS (engine aims the
  arrow from the bow at the real point behind the ball; picture is a glass-ball lens, same formula as
  `View.cpp BallColour`, `SeeThroughBend`); a moving projectile already inside A (shot from right at the
  ball) counts as entering; `[land]` log line. Tested: hits from close and far.
- `cacaa50` **Long Reach pickpocket** (`Spot.cpp PickpocketAtRange`): sneaking required; refused (refund)
  when hostile or in combat; engine activation opens vanilla pickpocket; silent casting (ESP); actors now
  pass `HasModel` (NPC bases have no model, so Long Reach could never target NPCs, alive or dead).
  Tested: townsfolk 7 to 17 m, caught at range with bounty. Description + README updated.
- **Not ours, leave alone:** uncommitted `src/View.cpp`, `docs/WATER-NOTES.md`, `tools/dump_sheet.py` are
  another session's water experiments (morning 2026-11-16). Every DLL deployed since includes them.
- Flame streams and beams (Flames, Staff of Flames, Sparks) never pass through spheres: only
  Missile and Arrow projectiles are hooked. User asked about it; adding flames was offered, not requested.
- NPC arrows through the ball: tested (user, 2026-11-28); they keep their own direction, no crosshair correction.

## Current status

Everything below is built, deployed (hash-checked against `esp-build/` and `build/release/`) and
committed on `feature/spot-powers`. Disarm Portal was reworked 2026-10-18: see `docs/DISARM_PORTAL.md`.
Close Portals (lesser power) was tested in game and works; committed 2026-10-19.
Falling Stone (new bolt spell, `src/Rock.cpp`, branch `feature/rock-spell`) works in game as of 2026-10-19: a hit does exactly 40 damage
and raises the assault crime (engine's `Actor.SendAssaultAlarm`, then a hidden damage spell).

**Open items:**
0. **Falling Stone:** done and tested in game (portal, damage, assault bounty, XP, stagger from the stone's own collision).
1. **Aim preview vanishing indoors** (rune and portal spells, and Portal Focus's ghost): the user is fine with
   it as is (2026-11-17). Not being worked on. Notes if it ever comes back: do NOT retry re-parenting the 3D
   under `Portal Shared Geometry` by hand (it was never drawn afterwards); ideas were respawning the preview
   when the target moves to a different room, or the engine's own re-filing function.
2. **Rune disc a hair darker than before:** texture alpha floor 0.88, rim 0.90. Deployed; no complaint.
3. ~~Test buffs on the user's save~~: removed long ago (user, 2026-11-17).
4. **Stale INI keys:** the deployed INI still has `TomesInLeveledLists` and `HollowBodyChance`.
   Harmless warnings; dropped the next time settings are saved from F1.
5. **Reflection Ward keeps the vanilla `MagicWard` keyword**, so Restoration's Ward Absorb perk
   still applies. User's answer (2026-11-17): leave it be. Not a task.

**Tested in game (all of the former "not yet tested" list, confirmed by the user 2026-11-28):** Pocket Dimension
across save/load; Anchor/Recall (incl. dungeon cell changes); Exile Mark and Exile; Map Portal two-way link and its
save/load; giants and mammoths on floor portals; portal circles; Long Fall Boots (heavy armor, Cushioned, NPCs);
Conjuration perks halving costs; Reach Through lock limits; Close Portals; Disarm Portal edge cases.

**Merged:** `feature/gravity-boots`, `feature/spot-powers` and `feature/rock-spell` were fast-forwarded into `main` on 2026-10-19 (local only; `origin/main`
is still v1.1 until the user asks for a push). Explain each git step to the user; they are new to git.

**Pushing to GitHub:** commits must use the user's private GitHub no-reply address,
`78487880+NiamosStyle@users.noreply.github.com` (already set in this repo's git config), or GitHub refuses the
push ("push declined due to email privacy restrictions"). Check before pushing:
`git log --format=%ae origin/<branch>..HEAD`. Don't worry about older commits, or files, that carry the
user's name or private email: the repo is private, and the user will publish the finished mod later in a new,
public, anonymised repo. Don't rewrite history for it. (The account was renamed JFrostNC -> NiamosStyle; the
old `origin` URL redirects.)

## Where things are

| What | Where |
|---|---|
| Repo | `C:/Modding/PortalSpheres`, remote https://github.com/NiamosStyle/PortalSpheres-private-archive (private; renamed 2026-11-28). Public release repo: https://github.com/NiamosStyle/PortalSkyrimMod (anonymized export only) |
| Branch in use | `main` and `portal-aim-and-pickpocket` are identical (kept in step); the old feature branches are merged into them |
| Game | Skyrim SE 1.7.104, SKSE 2.3.1, MO2. Mod's load-order prefix in game: **FE003xxx** |
| MO2 profile for testing | **"Portal Spheres Test"** (LocalSaves, saves in `profiles/Portal Spheres Test/saves`) |
| Deployed mod | `%LOCALAPPDATA%/ModOrganizer/Skyrim Special Edition/mods/Portal Spheres/` (`SKSE/Plugins/PortalSpheres.dll` + `.ini`, `PortalSpheres.esp`, `meshes/`, `Sound/FX/PortalSpheres/`) |
| Log | `Documents/My Games/Skyrim Special Edition/SKSE/PortalSpheres.log` |
| Other docs | `README.md` (records, design, limitations), `docs/TESTING.md` (test script), `docs/SPOT_PLAN.md` (powers plan), `docs/FALL_KILLS.md`, `docs/DISARM_PORTAL.md`, `docs/HANDOFF-HISTORY.md` (past fixes and results) |

## Build, check, deploy

1. **DLL:** build from a shell that ran `vcvars64.bat` (VS 2022 Build Tools), with `VCPKG_ROOT=C:\vcpkg`:
   `cmake --preset release`, then `cmake --build --preset release`. Unit tests:
   `build/release/PortalSpheresMathTests.exe` (65 checks) and `build/release/WardMathTests.exe` (62).
2. **ESP:** never write the .esp directly (a hook blocks it). Edit `esp-yaml/`, then
   `bash "<game>/tools/spriggit-cli.sh" deserialize --InputPath esp-yaml --OutputPath esp-build/PortalSpheres.esp`
   and copy to `data/PortalSpheres.esp`. Spriggit 0.41.0.
3. **Independent check:** `node tools/verify-esp.js <sandbox>` against a sandbox game folder holding
   `Data/Skyrim.esm` and the built ESP (plus `Data/Strings/skyrim_english.*` for names).
   Currently **283 expectations, all met**. Add expectations for every new record.
4. **Round trip:** serialize the built ESP back (`--PackageVersion 0.41.0 -u`) and `diff -r` against
   `esp-yaml/`. Known harmless diffs: field order in the holding cell, NPC item order, journal text style.
5. **Deploy only with the game closed** (the DLL is locked). Back up the deployed files to
   `.backups/<name>-<date>/` first, copy, then compare sha256.

## What the mod does

- **Blue / Orange Portal** (Novice): linked spheres that move the player, NPCs, ragdolls, corpses,
  arrows and spells, with rotated momentum. **Aim mode:** holding a charged portal spell slows time to
  0.3 and shows a purple sphere where it will land. Replaced Portal Focus, which is shelved.
- **Spot powers:** Reach Through, Long Reach, Pocket Dimension, Disarm Portal, Hollow Body, Exile +
  Exile Mark, Portal Anchor + Recall, Map Portal (two-way link), Falling Stone (a stone drops through a portal on the target), Close Portals (closes every portal
  you have open). Each shows small portal circles.
- **Reflection Ward** (folded in from the old standalone mod; never install both).
- **Long Fall Boots:** heavy armor, vanilla Dwarven Boots stats, 75% less fall damage, no recipe.
- **All spells are Conjuration** (user's choice 2026-10-15).
- **Blue / Orange Rune:** a flat black disc on any floor, wall or ceiling. Anyone touching one comes out
  of the other. Rules are in "User decisions".
- **Tomes are NOT sold or in loot.** All 18 (including the shelved Portal Focus tome) are on **Ohniel**, the falling wizard.
- **Ohniel** (callback to Morrowind's Tarhiel): a male Bosmer waiting alive in the holding cell
  (persistent ACHR 0x856). When the player is within ~10 m of the bridge north-east of Riverwood
  (24972.5, -40748.7) and facing within 60° of the landing spot (22612.9, -38920.2, -165.3), he is
  placed 28.6 m above it, screams, and falls to his death. No save data: a ref no longer in the holding
  cell means it has already happened. Corpse fling is capped for 4 s after death. Details and
  measurements: `docs/HANDOFF-HISTORY.md`.
- **Ohniel fallback (2026-11-29; button PASS in game, SkipOhnielFall on a new game UNTESTED):** for players who
  never trip the fall. F1 > Powers > "Bring me his body now", or INI `[Ohniel] SkipOhnielFall = true` (every game).
  His body comes out of a small orange portal ~2.3 m in front of the player (a chest-high ray keeps it off walls)
  and is killed once his 3D loads. Waits for: 3 s after a load, menus closed, movement controls on, not in combat,
  MQ101 not enabled. Same holding-cell check, so it can only happen once. Not saved: a button request is dropped
  on load. The log names whatever is holding a delivery back ("[ohniel] delivery waiting: ...").
  - **MQ101 gotcha (fixed):** CommonLib `TESQuest::IsRunning()` is only "not stopping" (true for a long-stopped
    quest) and MQ101 never sets its completed flag, so the first build waited forever. Check `IsEnabled()`.
  - **Realm of Lorkhan (the user's alternate start):** overrides MQ101 (name "Unbound"; stopped, stage 1000 after a
    start is chosen) and adds `tc_RealmLorkhanQuest` ("Realm of Lorkhan"), which stays running at stage 0 forever,
    so it can't be the "intro over" signal. **Open test (user deferred):** SkipOhnielFall on a NEW game, idle in
    the Realm before choosing a start. If MQ101 isn't enabled there, the body is delivered into the Realm cell and
    left behind when the player is teleported out; then add a guard before release.
- **Charge time 0.05 s (2026-11-29, DEPLOYED, PASS: user confirmed in game)** on Blue/Orange Portal, Blue/Orange Rune, Trap Mouth/Tail
  (was 0). The Magic menu shows "/sec" on the cost of any spell with charge time 0. Check in game: cost shown per
  cast, casting still feels instant, aim mode still works. **To switch back:** remove the `ChargeTime: 0.05` line
  from the six `esp-yaml/Spells/` files and the six `0.050000` expectations in `tools/verify-esp.js` (800/801 back
  to `'0.000000'`), or copy `.backups/pre-chargetime-2026-11-29/PortalSpheres.esp` over the deployed ESP.
- **Hollow Body spots (2026-11-29, look approved "pretty good" in game (ScreenShot218); FX Persist fix deploys on game exit, UNTESTED):** while Hollow Body lasts, the body (and armor) is
  peppered with Trap Mouth spots, as the Spot (Spider-Man). User's choices: over armor (skin-only would never show),
  only during Hollow Body, all blue Mouth spots. Records only, no DLL change: EFSH **88B** `PS_HollowBodySpotsFXS` is
  0x820's **Hit Shader** (as vanilla Oakflesh's MagicArmorOakFleshFXS on its effect); 0x820's **No Hit Effect** flag
  removed (it blocks the shader), and **FX Persist** added (first test: spots showed, looked good, but vanished after
  about a second; every vanilla ArmorFFSelf* Oakflesh effect has FX Persist, the brief-flash armor potions don't). The EFSH copies Oakflesh's blend (src alpha / inv src alpha, Z test 7 =
  `GreaterThanOrEqualTo`; `EqualTo` is 3) but takes alpha from the texture: NO palette and NO Membrane Grayscale Alpha
  (that makes black transparent). Texture `textures/effects/PSSpotSkin.dds` from `tools/make_spot_skin.py` (6 tiling
  painted spots: black disc, dark throat, blue swirl rings, faint halo; an EFSH can't play the wisp animation).
  Expected weakness: spots follow each mesh's UVs, so size and shape vary per armor piece and seams can cut spots.
  FX Persist PASS (user: "they stay now"; ScreenShot219-222: leather, steel, loincloth/bare skin). Spots DRIFT since
  2026-11-29: `FillTextureAnimationSpeedU/V` 0.04 / 0.07 (vanilla Oakflesh's own shader is ShieldSpellFXS 0x56AC9,
  scrolling -0.45 / 0.1); deployed, UNTESTED. The swirl inside each spot can't turn (an EFSH only scrolls).
  Mixed sizes (user: some spots should cover his whole face): texture now 1024, 1 big + 3 medium + 16 small per tile
  (`SIZES` in make_spot_skin.py), `FillTextureScale` 2 -> 1 (small = the old head size). Deployed, UNTESTED; previous
  ESP + texture in `.backups/pre-spotsizes-2026-11-29/`. The drift may look faster or slower at scale 1.
  Mixed sizes PASS (user: "pretty good"; the big torso spot is big but the face-sized one is liked, kept).
  Tried 2026-11-29 and REVERTED (user: "It looks bad"): a Portal Trap Tail (rune disc + wisps, facing the camera)
  by the attacker instead of Hollow Body's orange disc flash. The disc flashes stay.
  **Tuning knobs:** spot size = `FillTextureScaleU/V` (2; bigger = smaller spots), opacity = `FillPersistentAlphaRatio`,
  blue outline glow = `EdgeEffect*`. Untried alternative if the UVs look bad: flag `TextureEffectProjectUVs`.
  Console check without casting: `player.pms <FE003 + 88B>` / `player.sms`. **To remove:** copy
  `.backups/pre-spotskin-2026-11-29/PortalSpheres.esp` over the deployed ESP. MO2 was open when the new texture was
  added: refresh MO2 (F5) before starting the game.
- F1 menu (SKSE Menu Framework): Powers and Tuning pages.

## Record map (PortalSpheres.esp, ESL, 0x800–0xFFF)

| IDs | Records |
|---|---|
| 800–807 | Blue/Orange Portal SPEL, MGEF, PROJ, sphere ACTIs |
| 808–80B | Long Fall Boots PERK, MGEF, ENCH, ARMO |
| 810–830 | Spot powers SPEL/MGEF/BOOK triplets (810 Portal Focus is shelved) |
| 831/832 | Blue/Orange Portal tomes |
| 833–836 | Ghost sphere + portal disc ACTIs (blue, orange, purple) |
| 840–846 | Holding CELL, pocket chest + ref, Recall/Exile anchors, map-link markers |
| 850–852 | Reflection Ward SPEL, MGEF, tome |
| 853–856 | Ohniel NPC_, outfit OTFT, journal BOOK, persistent ACHR |
| 857/858 | SNDR scream (ships `Sound/FX/PortalSpheres/OhnielScream.xwm`), SNDR impact (vanilla files) |
| 859–862 | Blue/Orange Rune: SPEL 859/85A, MGEF 85B/85C, PROJ 85D/85E, ACTI 85F/860 (`RuneBlue/RuneOrange.nif`), tomes 861/862 (on Ohniel) |
| 863 | Disarm Portal projectile |
| 864–866 | Close Portals SPEL 864, MGEF 865, tome 866 (on Ohniel) |
| 86E–877 | Portal Trap Mouth/Tail: SPEL 86E/86F, MGEF 870/871, PROJ 872/873, tomes 874/875 (on Ohniel instead of the rune tomes), particle ACTI 876/877 |
| 867–86D | Falling Stone: SPEL 867, MGEF 868, PROJ 869, stone ACTI 86A (`FallingStone.nif`), tome 86B (on Ohniel), hidden hostile "strike" SPEL 86C + MGEF 86D |

**Next free ID: 0x878.**

## User decisions to respect

- **Runes:** any surface (they often put one on a ceiling or wall); anyone triggers them; no
  momentum; a wall exit faces out of the wall; a ceiling exit drops you; they clear like the spheres.
- **Landing from a portal stops you** (no slide). Floor compass on by default.
- **Aim mode** is preferred over Portal Focus. Focus is shelved; its records and code remain.
  **Shelved = not being developed further, NOT removed:** its tome stays on Ohniel and it stays part of the
  set (user decision 2026-12-01). Don't pull the tome the way the rune tomes were pulled.
- **Conjuration for every spell;** tomes only on Ohniel.
- **Spell names must not clash with other mods** (user, 2026-12-01). "Recall" became **Return to Anchor**
  (spell, effect, tome, Anchor's description, the Anchor-set message in `Spot.cpp`). EditorIDs and
  FormIDs unchanged (`PS_Recall` 828 etc.), so saves are unaffected. DEPLOYED 2026-12-01
  (ESP 0ac9d520..., DLL 131e5cd5...); backup in `.backups/deployed-pre-return-to-anchor-2026-12-01/`.
  NOT yet seen in game. Nexus check the same day: "Pocket Dimension" is already a spell in Lost Grimoire;
  no "Exile" spell found.
- **Long Fall Boots:** heavy armor, Dwarven Boots look and stats, no crafting recipe.
- **Reflection Ward** defaults confirmed (except it trains Conjuration now).
- **Reach-through lock opening and theft count as crimes.**
- **Hollow Body** returned damage is multiplied by the difficulty setting.
- **No cheap, spammable levelling:** spells train only when they do something. Hollow Body 50%,
  100% when dual cast.
- **Not wanted (user, 2026-11-17):** a "front of the sphere" indicator; moving or rotating placed portals;
  Spy Hole (see-through portals cover it); Portal Barrage; shadows/ambient occlusion in the see-through picture.
- **Maybe later:** flame streams and beams passing through spheres.
- **Eventually (user, 2026-12-02): the lighting seen through a portal should look right.** Not started; the user
  has not yet said what looks wrong. Today the picture is drawn fully lit: no sun shadows, AO or volumetric light
  (SEE-THROUGH.md "Not done yet"). This may reverse the 2026-11-17 "no shadows/AO" line above: ask before building.
  Don't start before the CULL-BUG root cause or the take-turns commit: both touch the same render passes in View.cpp.
  **2026-12-02: diagnosed as MISSING FOG** (`tfog` makes the real view match the picture). Details and suspects:
  SEE-THROUGH.md "Fog is missing from the picture".
  **Fix PASS in game 2026-12-02 and COMMITTED on its own** (without the TEST code): `FogPicture` +
  `SeeThroughFog`. Test tool: `fw c821e` (SkyrimFog) forces fog, `rw` releases it.
- **Gamepad:** the user plays keyboard and mouse. Casting, aim mode's slow time and Map Portal's map click
  already work with a controller; aim mode's look-speed boost scales only mouse moves, not the right stick
  (untested with a controller). Portal Focus is mouse/keyboard only. Not a task unless asked.
- **Leave as is:** the lever handle animating a little after the effect; bolts stopping on grate bars.
- **One mod for everything;** keyboard and mouse player.

## Hazards and lessons

- **Game paused in menus:** `PlayerCharacter::Update` (our OnFrame) stops while a menu like the pickpocket
  ContainerMenu is open. Watch menus with `MenuOpenCloseEvent`, not frame counts.
- **Line endings differ per file** (`Spot.cpp` LF, `PCH.h`/`Portals.cpp` CRLF). Git Bash `sed -i` and MSYS python
  strip CR: check `git diff --stat` before committing and restore the file's original endings.
- **Deploy while the game is open:** run a background loop that waits for `SkyrimSE.exe` to exit, then backs
  up, copies and hash-checks; tell the user it will deploy when they close the game.
- **Falling Stone:** the vanilla falling-rock NIF is on Havok layer 14 (kTrap); the engine's trap listener tracks it and deleting it mid-contact
  crashed the game. `data/meshes/PortalSpheres/FallingStone.nif` is the same mesh on layer 4 (`tools/make_stone_nif.py`). A physics object's NiNode and
  `DevBench GetPositionZ` do not follow it while it is off camera: read the rigid body (`Rock.cpp StoneCenter`). The vanilla trap's damage swung
  4 to 190 per rock, so the plugin deals the damage itself. A Papyrus method call on an actor needs its script object bound first
  (`Rock.cpp SendAssaultAlarm`): a plain `DispatchMethodCall(handle, "Actor", ...)` failed every time on a peaceful guard.
- **Deploy check:** compare the deployed ESP's hash with `esp-build/PortalSpheres.esp` (the fresh
  Spriggit output), not just with `data/`. A failed deserialize in an `&&` chain once left the OLD ESP
  in `data/`; it was deployed, and the game logged `[rune] records missing`. The ESP is locked while
  the game runs.
- **Never fire damaging spells from DevBench near the player.** Do NPC tests away from townsfolk. Give
  test bandits a sword (a leveled one may roll a bow).
- **Don't script player drops with `setpos`** (it killed the player twice).
- **To find where the player is standing,** ask the user to stand on the spot, then read
  `player.getpos`, `getangle` and `GetParentCell` through DevBench. The user's own positions have been
  the most reliable.
- **DevBench:** use Papyrus `call` with `{"form":"0x..."}`. Console commands with a FormID prefix fail
  on vanilla persistent refs.
- **Preserve line endings** when editing with scripts: many files are CRLF. Read and write with
  `newline=''`. Bash heredocs mangle backslashes: write YAML with paths through the Write tool.
- `RE::TESObjectREFR::MoveTo_Impl` is private in CommonLib 12.1: use `MoveTo(player)` then
  `SetPosition(pos, true)`.
- `far` and `near` are windef macros.
- Fall damage: always use game units. The old game-vs-Havok guess for `fallStartHeight` once made a
  4 m drop count as 23 m and killed the player.
