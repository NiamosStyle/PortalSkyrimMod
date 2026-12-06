# Cleanup after the water fix: instructions (written 2026-11-16, late evening)

> **DONE 2026-11-28**, tested in game by the user. Then, by the user's choice, `SeeThroughWaterCut` was removed too:
> the fix is always on. Kept as a record.

For the assistant doing the cleanup. The user will have tested the working build a few more times first; ask them
how that went before touching anything.

## Where things stand

- Commit `c533f55` on branch `portal-aim-and-pickpocket` is the **working state**: water in the portal balls is
  drawn properly (seen in game as test 16, screenshot 162; test 0, the default, takes the same path). The deployed
  DLL was built from it. This commit is the safe point: `git diff c533f55 -- src/View.cpp` shows everything the
  cleanup changed.
- `src/View.cpp` still contains all the scaffolding used to find the fix: about twenty Home-key test modes, target
  dumps, and a draw-call trace. The cleanup removes what is dead and keeps the fix exactly as it is.
- Background: `docs/HANDOFF-WATER-CODEX.md` (short; the three causes and the engine ids) and `docs/WATER-NOTES.md`
  (long, dated log). Read the first. You do not need the second unless something surprises you.

## Rules

1. **The behaviour of the default path must not change.** This is a deletion job. Do not "improve" the fix, reorder
   its steps, or merge its copies. Each step's place in the frame is what makes it work.
2. **Be economical.** The session that found the fix was very expensive for the user. Read `View.cpp` once, plan
   the edits, make them, build once. Do not disassemble the game, do not re-derive anything, do not re-read the
   long notes. No subagents.
3. One build, one deploy, then the user tests. Deploying is your job (see "Build and deploy"). Do not commit until
   the user has confirmed the cleaned build in game.
4. If anything below does not match the code you find, stop and ask rather than guess.

## The fix that must survive, piece by piece

All in `src/View.cpp`, anonymous namespace. After the cleanup these must still happen, in this order, whenever
`Settings::Get().seeThroughWaterCut` is on:

In `RunPass`, per picture:
1. `WaterSaveAndClear()` is called before the pass (in `RenderViews`) and `WaterRestore()` after all passes. Keep,
   with only the group-0 entries of `kCutSlots` (see "Remove").
2. Before the depth pre-pass: the frame-constants block. It holds the byte at `kIdFrameConstantsOpen` on
   (`g_frameOpenHeld`, `g_frameOpenWas`), calls `kIdSetCameraData` with `g_cam` and `kIdUploadFrameConstants`.
   Keep as is. (The early upload itself turned out not to be what fixes the water, but the held byte is what lets
   the stage hook and the engine upload at all. Do not try to trim it.)
3. Depth pre-pass submit (unchanged, older code).
4. After the pre-pass, before the colour submit: copy main depth to `kPOST_ZPREPASS_COPY` and set
   `g_stage.waterDepthTaken = true` (the block starting `if (stageCopy && prepass)`).
5. Arm the stage hook: `g_stage.box`, `g_stage.done = 0`, `g_stage.active = true`.
6. `HoldSecondaryView()` right before the colour submit.
7. Colour submit with `kSubmitFlags` (0x51).
8. After it: `ReleaseSecondaryView()`, `ReleaseFrameConstants()`, `g_stage.active = false`.
9. The same three releases in `GuardedPass`'s `__except` handler.

In `Hook_WaterStage` (hook on id 106584, `kWaterStage`), when a pass is running:
10. If `g_frameOpenHeld`: call `kIdSetCameraData` with the camera at `accumulator + 0x10`, then
    `kIdUploadFrameConstants`. This is cause 2's fix. Keep exactly.
11. If `g_stage.active`: copy kMAIN colour (the box) to kMAIN_COPY, copy main depth to depth target kMAIN_COPY, and
    skip kPOST_ZPREPASS_COPY when `g_stage.waterDepthTaken`. Then `g_stage.active = false`.
12. Call the original.

Fallback that must survive: if the water stage hook could not be installed (`g_origWaterStage == nullptr`), the
pass holds the secondary-view switch for the WHOLE pass instead (simple flat water): the
`if (SimpleWaterOn() && ...) HoldSecondaryView();` before the pre-pass.

## Remove

Work through these in order; each is independent enough to check by compiling in your head.

1. **Test modes.** Remove `g_cutMode`, `CutModeKey()` and its call in `RenderViews`, `kCutGroupNames`,
   `kGroupCount`, `kRawWaterGroup`, and the constants `kRawFromPicture`, `kSimpleWater`, `kDirectWater`,
   `kStageCopyWater`, `kWaterCamera`, `kWaterFarDepth`, `kRealDirectWater`, `kEngineFlags`, `kEngineSubmitFlags`,
   `kCutModeCount`. Then resolve every use as if `g_cutMode == 0`:
   - `SimpleWaterOn()` becomes "the stage hook is missing": `return !g_origWaterStage;`
   - `FullWaterOn()` becomes `return g_origWaterStage != nullptr;` (or inline both into `RunPass`).
   - `stageCopy` stays `cutOn && FullWaterOn()`.
   - the frame-constants block loses its `if (g_cutMode != kSimpleWater)` condition; give it `if (cutOn)` so the
     whole fix is behind the one setting.
   - `colourFlags` goes; the colour submit uses `kSubmitFlags` again.
2. **`kCutSlots` debug groups.** Keep only the five entries with group 0 (kWATER_1, kWATER_2, both
   kNORMAL_TAAMASK_SSRMASK targets, depth-stencil kMAIN_COPY stencil). Remove the `group` field and `CutSlotOn()`;
   the `depthToo` field can go too (no remaining entry sets it). `g_waterSave` / `g_slotSaved` shrink with the
   array (they are sized by `kCutCount`). The "saved elsewhere" loop in `WaterSaveAndClear` was only for the depth
   copy being listed twice; with one entry it can go, but leaving it is harmless. Prefer leaving it.
3. **Test 13's block in `RenderViews`**: the `if (g_cutMode == kRawFromPicture && ...)` block that copies `g_tex[i]`
   into kRAW_WATER before `GuardedPass`.
4. **Depth camera test (17).** Remove `kIdDepthCamera`, `g_depthCamWas`, the `depthCam` / `depthCamWas` locals, the
   `toldCam` log block, and the restore in `GuardedPass`'s handler.
5. **Far depth test (18).** Remove `StageCopy::farDepth`, its assignment, and the `ClearDepthStencilView` on it in
   the hook. The `&& !g_stage.farDepth` conditions go with it.
6. **Real-view direct water test (19).** Remove `g_testRealDirect` and the block in `Hook_WaterStage` that sets the
   secondary-view byte around the original call.
7. **`PSCut` / `a_cutTarget`** in `DrawBalls`, if still present and unused (the notes call it unused since the
   morning). Check for callers first; if anything passes `a_cutTarget = true`, leave it.
8. **The setting `SeeThroughWater`** ("Water fix in portal pictures"). The default path skips it
   (`if (Settings::Get().seeThroughWater && !stageCopy)`). It still acts when the stage hook is missing, where the
   simple water needs no refraction copies. Remove the setting (`Settings.h`, `Settings.cpp` key, `Menu.cpp`
   checkbox) and the whole block it guards in `RunPass`. An old INI that still has the key only logs a harmless
   "unknown key" warning (the handoff notes this pattern for other stale keys).
9. **Comments.** Several comments above `kCutSlots`, above the mode constants and in `RunPass` narrate the
   investigation ("Debug (screenshot 137)…", "Third attempt (trace of 21:58)…"). Rewrite them to say what the code
   does and why, in present tense, without the history. Keep the reasons: they are not obvious. The short version
   of each reason is in `docs/HANDOFF-WATER-CODEX.md` under "Status".

## Keep (ask the user if unsure)

- **Target dumps and the draw trace** (`DumpBeginFrame`, `DumpTargets`, `DumpAll`, `TraceDraw`, `TracePatch`,
  `TracedWaterStage`, the `g_trace*` globals). They only act with `SeeThroughDebug` on and Print Screen pressed,
  and they are what found this bug. My recommendation is to keep them. If the user wants them gone, that is a
  second, separate deletion: the hook then calls `g_origWaterStage` directly and `g_traceLabel` disappears.
- The water stage hook stays optional (`InstallHook(kWaterStage, …)` failing must not disable see-through).
- `tools/re/` and `tools/dump_sheet.py`.
- The setting name `SeeThroughWaterCut` and its F1 label. Renaming an INI key resets the user's choice.

## Check before building

- `grep -n "g_cutMode\|kGroupCount\|k.*Water = \|farDepth\|g_testRealDirect\|g_depthCamWas\|seeThroughWater\b" src/`
  finds nothing but `seeThroughWaterCut`.
- `HoldSecondaryView` has exactly two call sites in `RunPass` (whole-pass fallback; before the colour submit) and
  `ReleaseSecondaryView` is reached on every path out of `RunPass` after them, including the exception handler.
  There is no early `return` between the first hold and the releases; keep it that way.
- `g_stage.waterDepthTaken` is reset to false at the top of the water section of every pass.
- Line endings: `src/View.cpp`, `Settings.cpp`, `Menu.cpp` are LF. If you edit with a script, write with
  `newline=""` and check `git diff --stat` shows only the lines you meant.

## Build and deploy

- Build from a shell that ran `vcvars64.bat` (VS 2022 Build Tools), `VCPKG_ROOT=C:\vcpkg`:
  `cmake --build --preset release`. Then `build/release/PortalSpheresMathTests.exe` (81 checks).
- Deploy only with SkyrimSE.exe closed (if it is open, wait for it to exit): back up the deployed DLL to
  `.backups/deployed-pre-water-cleanup-<date>/`, copy `build/release/PortalSpheres.dll` to
  `%LOCALAPPDATA%/ModOrganizer/Skyrim Special Edition/mods/Portal Spheres/SKSE/Plugins/`, compare sha256.

## What to ask the user to test

One session, at the river with both portals, "Keep real water off the ball" on:
1. Water in a ball looks like the river beside it: dark, sparkling, bed visible only in the shallows.
2. The real river behind a ball does not show through it, and nothing smears when the camera moves.
3. Turn "Keep real water off the ball" off and on in F1: off brings the old faults back, on fixes them at once.
4. If they have time: a ball showing water indoors, at night, and with the tunnel option on. These were never
   checked, before or after.

If 1 or 2 fails, do not debug: `git diff c533f55 -- src/View.cpp`, find which kept step the cleanup disturbed, and
restore it. When the user confirms, commit `src/View.cpp`, `src/Settings.cpp`, `src/Settings.h`, `src/Menu.cpp` by
name, and update the "Left to do" lines in `docs/WATER-NOTES.md` and `docs/HANDOFF-WATER-CODEX.md`.

## Also open (not part of this cleanup)

- Commit `5461dac`: Map Portal sends you to the nearest map marker when the custom marker is inside a walled city.
  **Never tested in game.** The log prints `[map] …` lines for such a trip; the commit message and
  `src/Spot.cpp` (`EnclosedWorldAt`, `NearestFastTravelSpot`) name the three assumptions to check.
- Neither commit is pushed or merged. Ask before doing either.
