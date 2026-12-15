# Open bug: the second picture loses the nearby world (found 2026-11-29; NOT a water bug, see 2026-11-30)

Status: **OPEN, not reproducible on demand.** A test build is deployed (uncommitted changes in `src/View.cpp`). This
file is everything a future session needs to pick it up. Evidence: `research/cull-bug-2026-11-29/` and
`research/cull-bug-2026-11-30/` (the second has the full raw dumps 001 + 002, the log, the INI and both screenshots).

**Evidence kept (2026-12-05):** on the dev machine only, in the old private copy's `research/cull-bug-*` folders. The
Nov 29-30 folders keep their logs, text dumps and PNG previews; their raw target dumps (.bin/.q, 4.2 GB) were deleted
after the findings below were written down. `research/cull-bug-2026-12-03-1.6.1170/` (a real sighting on 1.6.1170, with
the per-draw traces) is kept whole and has **not been analysed yet**: start there.

**Reporter capture 2026-12-07 (received 2026-12-13, v1.0.0, cull test 0, no description yet):** kept untracked in the
old private copy's `research/cull-bug-2026-12-07-reporter/` (its log holds the reporter's Windows user name: never commit).
Frame 3097: blue (first) visits 1478 nodes, pre-pass 712 / colour 1470 draws; orange (second) 1286 nodes, 474 / 1167.
Both pictures draw plenty of nearby geometry, unlike our sightings (loaded cells gone, depth empty), and the screenshot's
orange ball shows rock and stairs. A capture frame always makes both pictures, so it does not show what mode 0 alternation
showed in normal play. **NOT this bug (reporter's words, read 2026-12-13):** ENB + Terrain Helper + Theo's Render
Pipeline + DLSS Quality + "DLSS 5"; "when the camera points at the portal everything looks broken", "landscape texture still black" in the
picture; mode 1 (blue skipped) did NOT help (mode 1 fixed the cull bug every time), and the pictures still contain
objects. Read as: the landscape INSIDE the ball pictures renders black (the screenshots show nothing wrong outside the
balls). First screenshot (user's copy, 2026-12-13): in the near blue ball the grass/rocks are fine but the ground under
them is black (snow outside). The link's blue-flames ball = cull test mode 1 (blue skipped), expected. Terrain Helper
source (github hakasapl/TerrainHelper, read 2026-12-13): it only activates when ENB is loaded, and just binds height
maps (PS slots 16-21) in BSLightingShader::SetupMaterial for EVERY draw, so our pictures get them too; ENB's shaders do
the terrain shading -> ENB is the main suspect. Asked the reporter (2026-12-13): Shift+F12 (ENB off) while looking
at a ball; does the ground come back? (Unsure Shift+F12 also drops ENB's shader replacements.) Repro, if ever: ENB
goes in the game root, so use the 1.6.1170 test copy, never the main install. Planned item HANDOFF "Shader mods"
(i)/(iv) was never done.

## Test tools: the hidden switch (2026-12-05, in the released DLL)

The test tools below ship in the release but are **off** for everyone. To turn them on, create
`PortalSpheres_Test.ini` next to `PortalSpheres.log` (`Documents/My Games/Skyrim Special Edition/SKSE/`) containing

    CullTests = true

and start the game (it is read once at startup: the extra hook can only be installed then). The log says
`[view] CULL TESTS ON ...`; without the file it says `[view] cull tests off`. While on:

- **Home** cycles the cull test modes (Shift+Home goes back); the HUD names each one. Mode 0 = as released.
- **Print Screen** makes the next frame a capture: state, node visits, every draw, targets, written to
  `SKSE/PortalSpheres_dumps/` (numbered NNN_...). `tools/visit_diff.py` compares two captures' visit lists.
- Each picture's draws are counted (shown in the `[view-debug]` line when `SeeThroughDebug` is on).

Off (no file, or any other value) = no extra hook, no keys read, no files written. Delete the file and restart
to turn them off. `SeeThroughDebug` no longer turns any of this on; it only adds log lines.

## FOURTH SIGHTING 2026-11-30 ~20:03 -- NOT A CULL BUG: the objects are visited, then never reach the picture

- Mode 6 on purpose, open snowy hillside at night (player (-1365,-33181,869); orange ball 290 away, blue 3796 away; orange
  picture camera at (-424,-36251,2892)). BAD capture **001** (mode 6, ScreenShot241: sky + LOD hills + black slivers,
  loaded cells gone), GOOD capture **002** (mode 1, same spot, look direction ~2 degrees off). Evidence + log:
  `research/cull-bug-2026-11-30-night/` (dumps, `orange_bad-left_good-right.png`).
- **Visit diff (tools/visit_diff.py), orange pass:** bad visited 950 nodes, good 925; only 4 frontier nodes differ (a
  Nordic ruin platform, a skeleton). **The cull keeps the nearby world in the bad picture.** Every earlier note that says
  "culled away" is wrong: the loss happens AFTER NiNode::OnVisible.
- Bad orange: colour = sky/LOD only, depth ds000/ds001 empty (white). Good: terrain fills the view, depth written.
- Water-stage draw counts: bad 186, good 156 (more in bad, not fewer). The trace only covers the water stage, so the main
  geometry draws (where the land should appear) are not traced yet.
- Node snapshot (first 0x180 bytes of every object): a pass changes no BSTriShape field except billboards. So the
  leftover state is not in the geometry objects themselves.
- **New search area, between "node visited" and "pixels written":** leaf geometry OnVisible / accumulator registration
  (per-shader-property or per-batch state, which lives outside the node snapshot), batch render pass lists, and the main
  geometry draws of the second picture (transforms, depth state, target). Mode 3 (own accumulators) did not fix it, so
  it is state shared outside our accumulator objects.
- **Cull queue ruled out** (BSCullingProcess::cullQueue, a 4096-slot lock-free queue inside cull object A; indices
  queued at A+0x20140, free at A+0x30150): healthy in every dump (4096 free before and after each picture, nothing
  pending). Bad and good orange both pushed exactly 84 entries. No leak.
- Reproducing it is NOT cheap: the user needed about an hour of play in mode 6 (user, 2026-11-30). Each sighting must
  yield everything; don't plan on "make it happen again" for a single extra measurement.

### Capture build deployed 2026-11-30 ~21:00 (UNCOMMITTED; previous DLL in `.backups/deployed-pre-drawtrace-2026-11-30/`)

- **Every draw of both submits** (pre-pass and colour) of each picture is counted every frame with SeeThroughDebug on.
  The per-second `[view-debug]` line now ends with `draws pre-pass N colour M`: the log alone shows WHEN the second
  picture's draws drop, without a capture. In a capture frame each draw is one line in `NNN_draws_<pass>.txt` (targets,
  depth/stencil state, write mask, blend, cull mode, vs/ps), with the water stage marked.
- **Shader properties in the snapshot**: `NNN_nodes.txt` now also diffs each geometry's shader + alpha property (first
  0x90 bytes) and prints, per stage, the most common lastRenderPassState (+0x34) and lastAccumulatedFrameCount (+0x80)
  values and how many render pass lists (+0x40) are empty. Suspects: per-frame bookkeeping in BSShaderProperty that the
  real view and both pictures share.
- Procedure unchanged: mode 6, play until it shows, Print Screen, Home x2 (to mode 1), Print Screen, tell Claude.
  Before relaunching, copy `build/dumps/` and the log. Compare: `draws_pass_orange` bad vs good (missing vs made-wrong),
  and the shader property lines of the bad vs the good `nodes.txt`.

## Live tests at the bugged spot (2026-11-30, game still running from the second sighting)

- `ToggleOcclusion` (GPU occlusion query): it was OFF already (first toggle printed "Occlusion Query : on"); toggled
  back off. Not the cause.
- `SetINI "bEnableBoundingVolumeOcclusion:General" 0` (occlusion boxes/planes; was 1): no change, also after looking
  away and back. Restored to 1. Probably not the cause (unless the engine only reads it at load).
- Cull test modes, while bugged: **1 (blue skipped) FIXES orange**; **2 (orange first, then blue): orange correct, blue
  shows a picture** (its camera stands next to the player, so a missing-object fault would hardly show at that
  distance); **3 (own accumulators): still bugged**; **4: worse (invalid mode)**; **5 (second picture without
  camera-related updates): still bugged**.
- Conclusion: the FIRST picture of a frame is always right; the second inherits something from the first that is not
  our accumulators and not the ctx+0x60 camera updates.

## Deep dive 2026-11-30 (afternoon): the leading theory is BSFadeNode's fade state

**Measurement** (test build, `NNN_nodes.txt`, copies in `research/cull-bug-2026-11-30/node-snapshots/`): on Print
Screen every object under the scene root (20242) is copied (0x180 bytes) before the first picture and after each picture.
Two GOOD captures. What our pictures change on the objects, every frame: only the **BSFadeNode family** (BSFadeNode,
BSTreeNode, BSLeafAnimNode) at **+0x13C** (stamp = the per-frame counter id 390886, incremented in id 36564), **+0x144 /
+0x148** (a size/distance value), occasionally **+0x130 = currentFade** and +0x168; plus billboard rotations (NiBillboardNode
faces each camera; harmless). No cell-level NiNode, no flag word, no terrain node changed. kNotVisible is only set for
actors (fn at 0x73c5f5).

**The fade code** (BSFadeNode::OnVisible id 105485 -> id 105486; size from id 105506 uses the CULLING camera's position
[process+0x18]+0xA0 and its +0x184):
- children are culled when `currentFade (+0x130) <= 0`.
- per call (not per frame!) the fade moves one step toward the target for THIS camera: in by dt / 2.0 (id 390877),
  out by dt / id 390878, each step capped at 0.1 (id 390885). Size thresholds 0.7 (id 390879) and 0.3 (id 390880),
  with hysteresis on flag bit 14 of +0xF4 ("faded in").
- a node not stamped for more than 1 frame snaps (fade 1 or 0); not stamped for 20+ frames with +0x134 < 600 and small
  size -> fade 0 at once.
- **One fade value per object, shared by the main camera and both pictures.** Each picture pushes it toward what ITS
  camera wants.

**Theory:** a tug of war. The blue picture's camera stands next to you (at the orange ball) and sees the trees around the far
blue ball as small -> it fades them OUT one step per frame. The orange picture's camera stands at the blue ball, right among
those trees, and fades them IN. The main view adds a fade-in step only while those trees are in YOUR view at a good size.
If out-steps win (fade-out faster than fade-in, or the main view not helping), currentFade sinks to 0 and the whole
BSFadeNode subtree is skipped: trees, rocks, statics vanish from the picture that needs them. It persists while the
setup persists, depends on where YOU look (22 degrees changed the main view's help), on distances, and needs both pictures:
all as observed. Mode 1 (no blue picture) removes the fade-out pusher: fixed, as observed.
**Not yet explained:** mode 2 (order swapped) also looked right; terrain also seemed to vanish (is land under a fade node?).

**Predictions:** P1 a bad capture shows currentFade ~0 on the missing trees' fade nodes, visited by both pictures.
P2 the alternating workaround keeps the tug of war (blue frame out, orange frame in), so it may NOT fully fix it.
P3 isolating the fade state per picture fixes it and also stops the pictures from making main-view objects pop.
Repro recipe from the theory: forest; blue ball far (~60 m) among trees, orange ball near you; look so the far trees are
small/out of your main view; wait a few seconds for the fade to sink.

**Fix candidates:** F1 hook BSFadeNode::OnVisible during our passes, save +0x130/+0x13C/+0x140/+0x144/+0x148/+0xF4 bit 14
on the first visit of a frame, restore after each picture: every picture then starts from the main view's fade state, and
nothing we do leaks into the main view. F2 (blunter) force currentFade = 1 for every fade node our passes visit. F3 save and
restore the whole cull object A (id 414842, 0x30210 bytes): unlikely to matter and risky (heap pointers inside).

## Next capture tools (built + deployed 2026-11-30 ~15:45; fade test code F1 removed)

- Cull test modes now: 0 normal (= SeeThroughAlternate, THE CONFIRMED FIX, default on), 1 skip blue, 2 orange first,
  3 own accumulators, 4 invalid, 5 no camera updates, **6 both pictures every frame (the old way: to make the bug
  happen)**. A capture frame (Print Screen) always makes both pictures, except in mode 1.
- **Visit trace:** hook on NiNode::OnVisible (id 70307; runs only for nodes that passed the cull test). In a capture
  frame each picture's visits go to `NNN_visits_pass_blue.txt` / `NNN_visits_pass_orange.txt` (node, parent, type,
  name, world bound, flags). Compare a BAD orange (mode 6, bug showing) with a GOOD orange of the same camera (mode 1):
  `python -I tools/visit_diff.py BAD GOOD` prints the frontier (first nodes the bad cull stops visiting) and their
  parents.
- **Whole cull object A** (id 414842, 0x30210 bytes) as binary at every DumpState stage: `NNN_cullA_<stage>.bin`.
- Procedure: portal-hop overland in mode 6 until the orange (far-camera) picture loses the nearby world; Print Screen;
  Home x2 (6 -> 0 -> 1); Print Screen; tell Claude before relaunching.
- Note NiNode::OnVisible itself: children are processed only if world bound radius (+0xF0) != 0 or flag bit 11.

## THIRD SIGHTING 2026-11-30 15:20 -- fade theory FALSIFIED, alternation CONFIRMED live

- Trigger: the user travelled overland by portal hops (both earlier sightings happened during the same kind of travel).
  Night, open hillside. Orange ball 396 away (near), blue 4155 away (far), as in sighting 2. Same look: sky, LOD ground,
  slivers; every loaded-cell object gone from the orange (second) picture.
- Mode 7 capture **003** (ScreenShot239), then mode 6 (F1 on): **still bugged**, capture **004** (ScreenShot240). Mode 0
  (alternation): **correct picture at once**. Evidence: `research/cull-bug-2026-11-30-evening/` (dumps 001-004, log).
- Fade report in 003/004: identical before/after each picture; no tree/static at fade 0. **The fade theory is wrong**;
  F1 (modes 6/7, Hook_FadeOnVisible) can be removed.
- Repro method: portal-hop overland for a while with both balls in view. Points at something that builds up or goes
  stale while cells attach/detach. Per-node state of the first 0x180 bytes of every scene-graph node is NOT it (snapshot
  diff). Not yet covered: objects outside the node tree (BSMultiBound objects, cell/grid structures, shadow scene node
  lists, the middle 0x130..0x30180 of cull object A).

## F1 test results 2026-11-30 (late afternoon; Portal Spheres Test profile, Community Shaders on)

Test modes added: **6** = both pictures every frame + F1 (hook on BSFadeNode::OnVisible id 105485, fade fields saved on
first visit and put back after each picture); **7** = both pictures, F1 off, measuring only. First build refused the hook
(15 prologue bytes given, HookSpec compares 16): check `hooked BSFadeNode::OnVisible` in the log before testing.
- Mode 6, two sessions: pictures visit 300-950 fade nodes a frame and change fades 0-300 times a second, often LOWER
  (up to ~100/s), never to zero within one picture (one step per visit). All put back.
- Mode 7, ~100 s, forest: fade nodes the pictures visit that sit at 0 are clouds (CloudDistant*, CloudShape*), markers,
  FX and stale interior clutter; **no tree or static reached 0**; net lowerings per second 0-36. Bug NOT reproduced.
- So: the push-down is real, but in this session it never added up to a vanished tree. Fade theory still unproven
  (~50%). A bad capture (Print Screen) now reports the fade family, which settles it next time.
- Side finding (cosmetic, debug-only): green speckles along pool edges and on grassy ground inside a ball = pixels the
  colour pass did not paint because its depth must EQUAL the pre-pass (grass sway / Community Shaders grass shader /
  water edges). Without debug they show the real scene behind the ball. Not this bug.

## Workaround built 2026-11-30 (user's choice; confirm in game, then B = the root cause may be researched)

`SeeThroughAlternate` (INI [General], F1 "Take turns (one picture per frame)", default ON): with both balls on screen
only one picture is made per frame, in turn (a ball without last frame's picture goes first); the other ball shows its
picture from the frame before. The shader looks the picture up through the camera it was made for (`picFwd/picUp/
picRight`, `g_picCam`), so a one-frame-old picture stays lined up while turning. Every picture is now the first of its
frame. Halves the see-through cost. Off in cull test modes 1-5 (they keep their own order).

## Second sighting (2026-11-30 12:59, user) -- read this first

- **Place: a snowy pine forest, no lake anywhere near.** The "big water" in the first report was a coincidence; the
  title of this file was wrong. Profile "Portal Spheres Test" with **Community Shaders 2.0.0** and Engine Fixes loaded
  (the first sighting was without them), so neither mod is the cause and neither is required for it.
- Session: long and varied again (Immersive Roleplay tests, Reach Through on chests and a house door, arena ward tests
  with `coc EEarena`, then out in the world).
- Both balls on screen in BOTH screenshots (user: "both portals are visible in both the bugged version and not").
  `ScreenShot233.png` = BAD (capture serial **001**), `ScreenShot234.png` = GOOD (serial **002**), ~8 s apart.
- **Same player position** (134825, 8059, -11383) in both; only the look direction differs: BAD (0.86, -0.51, 0.01),
  GOOD (0.99, -0.13, 0.08), about 22 degrees of yaw. Orange ball 459 units away, blue ball 4342 away.
- Both frames: blue picture first, orange picture SECOND (`cull test 0, second picture of the frame`). Only the second
  (orange) picture is wrong, exactly as on 2026-11-29. Orange draw count BAD **74** vs GOOD **131** (blue: 118 vs 109).
- What the bad orange picture contains (`orange-pass_bad-left_good-right.png`, rows: rt001 colour, rt002, ds000, ds001):
  sky, distant LOD terrain (blurry, no trees), black slivers of distant mountain edges, vertical smear bands. **Every
  loaded-cell object is missing: trees, rocks, near terrain, grass.** The good picture has all of them. So the cull
  drops the loaded cells and keeps sky + LOD. That fits the lake case too (lake bed and sunken logs survived there).
- `NNN_state.txt` diff, before pass_orange (cull object A, id 414842): the only differences are the 12 plane slots
  (+0x3C..+0x98 frustum, +0xAC..+0x108 custom: identical copies), which hold the PREVIOUS (blue) pass's planes and
  differ only because the look direction differs. Flags +0x118..+0x121 identical (`00000000 01010001 00000000`).
  Nothing in the dumped ranges of object A/B or our accumulators explains bad vs good. (`001_state.txt` also holds
  two blocks from an older run, frame 7024, appended in front; use the frame-3521 blocks. 002 = frame 3682.)
- New suspect (untested): something view-dependent that the engine computes ONCE per frame for the MAIN camera and
  our second cull reuses: exterior **occlusion** (occlusion planes/boxes of the loaded cells, or the
  previous-frame occlusion query results), or the loaded-cell / grid visibility list. Reused from the main view, it
  would hide loaded-cell objects that the player can't see but the portal camera can, and keep LOD + sky, which
  are culled separately. It would also depend on where the PLAYER looks (here 22 degrees changed it) and could need a
  long session if it builds up with loaded cells. Next: find which per-frame occlusion data the cull reads (RE around
  id 106930 / 71081 and BSCullingProcess occluder lists) and test with it disabled for our passes.

## Symptom (user, 2026-11-29)

Near a big lake, with BOTH balls' yellow SeeThroughDebug boxes on screen at once, the orange ball shows only water and
sky: the shore, trees and grass are gone. Turn a few degrees so the blue ball (and its box) leaves the screen and
everything pops back. User: it only happens around large bodies of water ("tested repeatedly"), and only when both
yellow boxes are on screen. It is NOT the old water problems (stale river, smear, no surface; see `WATER-NOTES.md`),
and NOT a regression from the 2026-11-28 cleanup (that diff touched no culling code: `git diff c533f55 HEAD`).

## What the captures showed (21:22, screenshots 228 bad / 229 good, same player position, ~3 deg apart)

- Bad frame: both pictures ran (blue first, orange second). Good frame: only orange ran.
- The blue picture in the bad frame was complete. Only the SECOND picture of the frame is affected.
- Bad orange picture: the colour copy our water hook takes at water-stage START (kMAIN_COPY, before any water is drawn)
  holds only sky + lake bed + sunken logs. Nothing above the water plane was drawn; the depth pre-pass drew nothing
  either. So the land is not painted over by water: it is culled away before drawing, along the water plane.
- The water-stage draw count was 44 (bad) vs 114 (good).
- Images: `stage-start-copies_bad-left_good-right.png` (rows: kMAIN_COPY colour, kMAIN_COPY depth, post-prepass
  depth), `orange-pass-colour-depth_bad-top_good-bottom.png`, `screenshot228-bad-both-balls.png`,
  `screenshot229-good-one-ball.png`, `blue-pass-in-bad-frame.png`.
- The raw bad capture (serial 001) was OVERWRITTEN by a later session: dump serials restart at 001 every game launch.
  **Copy `build/dumps/NNN_*` somewhere safe before relaunching the game.**

## Reproducibility

It showed repeatedly in a long, varied session (load, Map Portal to Riverwood, rune tests in a stone-tower interior,
combat with bandits, many portal spells; then the lake). In a fresh session (straight to the lake by Map Portal) it
could NOT be reproduced, with the same sphere spots. So something builds up during play. Unknown what; the user
"did a lot". Don't ask the user for exact steps: wait for it to happen and capture it.

## Engine facts established (1.7.104, `tools/re/`)

- The cull context we build in `RunPass` (`cullInto`) is copied into an ENGINE-OWNED, static `BSCullingProcess` by
  id 106930: ctx+0x50 -> process+0x30198 (cull mode; we use 3 = ignore multibounds), ctx+0x5E -> +0x11E,
  ctx+0x60 -> +0x11C (camera-related updates), ctx+0x5F -> +0x11F (custom planes; the 0x70-byte plane buffer at ctx+0x38
  -> +0xAC..+0x118), ctx+0x62 -> +0x11D, ctx+0x5D -> +0x121, ctx+0x18 -> +0x301A0, ctx+0x28 -> +0x30190, then id 71081
  with the frustum (ctx+0x20). Everything else in the object keeps whatever the engine last left there.
- Two static objects exist: **A = id 414842** (used when ctx byte 0x5C == 0, our case) and **B = id 414845**. ctx 0x5C != 0
  is NOT just "the other object": it takes another setup path (id 108602 with ctx+0x10 camera and float ctx+0x54, then
  id 108603 with ctx+0x08), which our ctx does not fill. Test mode 4 therefore gives its own artefact (leaves and
  background missing, `mode4-artifact-NOT-the-bug.png`). **Mode 4 is not evidence.**
- Ruled out: `BSMultiBoundNode::OnVisible` per-frame cache (id 76690; skipped in cull mode 3); `BSFadeNode::OnVisible`
  (id 105485; fade recomputed per camera); the secondary-view switch id 414746 (only id 16335, 53101/53102, the water
  stage id 106584 and water render passes id 106945 touch it, none of them culling).
- Our per-picture water code (`WaterSaveAndClear`, `Hook_WaterStage`) never writes kMAIN colour or depth.

## Test build (deployed 2026-11-29 ~22:00, UNCOMMITTED)

All marked `TEST (2026-11-29)` in `src/View.cpp`. Only active with **SeeThroughDebug** on.

- **Home** cycles cull tests (Shift+Home back); a HUD note and a `[view] Portal cull test N` log line name each.
  `[view-debug]` lines end with `cull test N, first/second picture of the frame`.
  | Mode | Does |
  |---|---|
  | 0 | normal (as released) |
  | 1 | skip the blue picture when both balls are on screen (should confirm the trigger) |
  | 2 | draw orange first, then blue (does the fault move to blue?) |
  | 3 | each ball has its own pair of accumulators (`g_accOwn`) instead of the shared `g_acc` / `g_accPre` |
  | 4 | INVALID, see above |
  | 5 | second picture: ctx+0x60 = 0 (no camera-related updates in its cull) |
- **Print Screen** (as before) dumps targets and traces, and now also `build/dumps/NNN_state.txt`: before and after
  each picture, the raw dwords of cull object A and B (offsets 0x0-0x130 and 0x30180-0x30210) and our accumulators
  (0x0-0x180). Purpose: diff a BAD capture against a GOOD one and see which persistent field differs.
- Backups: released DLL in `.backups/deployed-pre-cull-test-2026-11-29/`; first test build (no state dump) in
  `.backups/deployed-cull-test-v1-2026-11-29/`.

## What the user was asked to do

Play normally with SeeThroughDebug on. Now and then, when the balls look fine near water, press Print Screen (GOOD
captures). When the ball shows only water: Print Screen FIRST (BAD capture), then Home through modes 1, 2, 3, 5 and
note which bring the land back. Then tell Claude, and copy the dumps before relaunching.

## How the next session uses this

1. Ask the user which serials were bad and good, and which modes fixed it. Find them in the log:
   `grep "view-dump\] state at\|Portal cull test\|view-debug" PortalSpheres.log` (log:
   `Documents/My Games/Skyrim Special Edition/SKSE/PortalSpheres.log`; it is overwritten on each launch).
2. Diff the `before pass_orange` blocks of a bad and a good `NNN_state.txt` (cull object A, and the shared
   accumulators). A field that differs and is not one id 106930 writes is the suspect leftover.
3. `python tools/dump_sheet.py NNN` turns the target dumps into PNGs. Compare `NNN_pass_orange_rt002` (stage-start
   colour copy) with the good one: lake bed only = the bug.
4. Fix: reset the suspect field before our cull (or use our own accumulators / our own cull object, whichever the
   modes point to), make it the default, delete the TEST code, rebuild, deploy (game closed, sha256 check with
   `sha256sum < file`: a path with a backslash makes `sha256sum file` prefix the hash with `\`), user verifies.
5. If modes 1-3/5 all fail and the state diff shows nothing, next suspects: per-frame globals our passes share with the
   real frame (water system state; anything set by the first pass's water stage), and the engine's water-plane culling
   used for reflections/underwater views.
