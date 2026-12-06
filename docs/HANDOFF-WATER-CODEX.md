# Handoff: water inside see-through portals (written 2026-11-16, late evening)

For whoever picks this up next. Everything here was measured or read from the executable unless it says "guess".
The long, dated log of every experiment is `docs/WATER-NOTES.md`; this file is the short version.

## Status: solved on 2026-11-16, 22:20 (kept as a record)

The user confirmed full water in the balls (screenshot 162) and it is now the default. This file was written as a
handoff while the problem was open; it is kept because the engine facts, ids and tools below are still the map of
this code. The test table further down is from before the fix: test 0 is now the full water, test 15 the simple
flat water, test 16 the same as test 0.

Three things were wrong with water in a portal's picture (`src/View.cpp`):

1. **The engine's blend with last frame's water** painted stale water into the ball. Fix: the secondary-view
   switch (id 414746) is held on while drawing, so water goes straight into the picture and the blend never runs.
2. **The picture's camera was not current when the water was drawn.** Until the stage's own
   `id 77503(state, *(accumulator + 0x10), flags)` call, which sits AFTER the water, the engine's current camera
   position (ids 388909 to 388911, slot 12 row 40) is the real camera's. Fix: the stage hook makes that call and
   uploads the per-frame constants (id 77258, with the byte at id 411490 held on) before the water.
3. **The water read its own surface as the ground behind it.** The solid stage stamps the water surface into the
   main depth buffer (stencil 4) before the water stage; the engine's kPOST_ZPREPASS_COPY (ds 7) is taken before
   that. Fix: `RunPass` copies ds 7 after its depth pre-pass; the hook takes only the colour copy and
   kMAIN_COPY's depth at stage start.

**DONE 2026-11-28 (user-tested):** test modes, debug cut groups and both water settings removed; the fix is always on (no F1 option). Draw trace and target dumps kept (SeeThroughDebug + Print Screen). Not yet checked in game: interiors, underwater, night, the tunnel option.

## Working with the user

- The user tests in game and sends screenshots (`C:/Games/steamapps/common/Skyrim Special Edition/ScreenShotNNN.png`).
  Every round costs them a game restart. Bundle experiments into one build.
- Explain in plain words; they are not a graphics programmer. They observed, correctly: the problem only exists
  when water is seen THROUGH a sphere.
- Deploy is the assistant's job: build, back up the deployed DLL to `.backups/<name>-<date>/`, copy to
  `%LOCALAPPDATA%/ModOrganizer/Skyrim Special Edition/mods/Portal Spheres/SKSE/Plugins/`, compare sha256. Only with
  SkyrimSE.exe closed; if it is open, wait for it to exit.
- Build: a shell that ran `vcvars64.bat` (VS 2022 Build Tools), `VCPKG_ROOT=C:\vcpkg`, `cmake --build --preset release`.
- **Nothing from this work is committed.** Uncommitted: `src/View.cpp`, `src/Spot.cpp`, `src/Settings.cpp`,
  `src/Menu.cpp`, `README.md`, `docs/WATER-NOTES.md`, this file, `tools/dump_sheet.py`, `tools/re/`. Branch
  `portal-aim-and-pickpocket`. Ask the user before committing; stage files by name.
- `src/Spot.cpp` also carries an unrelated, untested change from the same session: Map Portal sends you to the
  nearest map marker when the custom marker is inside a walled city (`Travel`, `EnclosedWorldAt`,
  `NearestFastTravelSpot`).

## Game and tools

- Skyrim SE **1.7.104**, SKSE 2.3.1, CommonLibSSE-NG in `extern/`. All ids below are Address Library ids for this
  runtime (`versionlib-1-7-104-0.bin`: format 5, a flat table of 4-byte offsets from byte 0x60, indexed by id).
- The executable's code is not encrypted on disk, so it can be disassembled directly.
- `tools/re/` (needs `pip install capstone pefile numpy`):
  - `sk.py id106584 400` or `sk.py 0x151f540 400`: disassemble, with ids resolved on calls and globals.
  - `xref.py 0x3436469`: every instruction that references an address.
  - `scan.py` (module): `calls_to(offset)`, `func_of(offset)`.
  - `tr3.py 002`: compare a water draw in a pass with one in the real frame, from the draw traces. It reads the
    FIRST stage in the pass file. Trace files written before the last build were appended to across game sessions,
    so an old file can start with a stale capture; new captures start their files over.
- `tools/dump_sheet.py [serial]`: turns the target dumps in `build/dumps` into PNGs.

## How to capture (already built in)

With `SeeThroughDebug = true` (F1 menu or INI), **Print Screen** writes for that frame, to `build/dumps`:
- every engine render target and depth target at quarter size, at frame start and after each pass (`.q`);
- `NNN_trace_pass_blue.txt`, `NNN_trace_pass_orange.txt`, `NNN_trace_real.txt`: every draw call inside the engine's
  water stage, with targets, depth / stencil / blend / raster state, pixel shader textures (named `rtN`, `dsN`,
  `rtNcopy` when they are engine targets), and constant buffers 0, 1, 2, 12 of both shader stages as floats.
  Serial numbers restart each game session and overwrite older files.

(Removed 2026-11-28: the Home-key test modes and the `SeeThroughWaterCut` setting; the fix is always on.)

| Test | What a pass does |
|---|---|
| 0 | Default: the engine's secondary-view switch held on for the whole pass: simple water, no blend |
| 1 to 12 | The old way plus one group of engine targets emptied around the passes (the morning's bisect) |
| 13 | The old way, kRAW_WATER filled with the ball's last picture (dead end) |
| 14 | The old way: full water through the engine's kRAW_WATER + blend. No frame-constants upload |
| 15 | Full water drawn straight into the picture; refracts last frame's picture, pre-pass depth |
| 16 | Full water straight into the picture; colour and depth copies taken when the water stage starts |
| 17 | 16, with the water's near/far camera forced to the picture's (it already is: no effect) |
| 18 | 16, with the depth copies set to "far" (no effect on the look) |
| 19 | 16 in the balls, and the REAL view's water also drawn without the blend |
| 20 | 16, with submit flags 0x41 |

## How the engine draws water (read from the executable)

- A pass calls `Renderer::SubmitAccumulator` (id 106436). For render mode 0 that reaches the accumulator's
  post-solid stage, **id 106584** (called from id 106582): decals, then water, then blended things. We hook it
  (`Hook_WaterStage`).
- `BSWaterShader::SetupTechnique` (id 107362) chooses the colour target of every water draw: kRAW_WATER (rt 88) if
  the byte at id 415112 is set, else kMAIN (rt 1).
- id 106584 computes that byte at its start. It is 1 in normal play and 0 if, among other things, the byte at
  **id 414746** is set. When 1, the stage ends the water with the blend effect `id 107285(effect, 88, 1)`, which mixes
  kRAW_WATER with last frame's water (kWATER_1/2, rt 89/90) using motion vectors and the water mask (blue of
  kNORMAL_TAAMASK_SSRMASK, rt 4/5) and writes kMAIN.
- id 414746 is the engine's own "not the screen's view" switch (id 16335 sets it around a render and restores it).
  It is also read where water geometry is collected (id 106945): on, water gets the simple distant technique.
- Water geometry setup (id 107365) binds: slot 1 refraction = kMAIN's copy side, slot 3 reflection cubemap or the
  material's texture, slot 7 depth = depth of kPOST_ZPREPASS_COPY (ds 7), slots 10/11 = kSSR / kSSR_RAW (rt 109 /
  110), slot 12 = motion vectors (rt 7). Depth is turned into distance with near/far of the camera at global
  id 414580.
- Per-frame constants (constant buffer slot 12, buffer at id 411384): uploaded by **id 77258(renderer, flags)** from
  the camera data made current by id 77503. id 77258 returns at once unless the byte at **id 411490** is set; the
  engine sets it at frame begin and clears it at frame end. Our passes run BEFORE the engine's frame function
  (hook on id 36559), so the byte is 0 during a pass unless we hold it.

## What is established

1. **The stale river and the smear in the balls came from the blend.** In a pass the blend runs, but the pass's own
   water never shows up in kRAW_WATER, so the blend paints whatever old water kRAW_WATER holds at that spot of the
   screen. Skipping the blend (tests 0, 15 to 20) removes both. Why the pass's water does not land in kRAW_WATER
   was never found; no draw trace of test 14 exists yet.
2. **Simple water (test 0) works** and is the default.
3. **Full water drawn straight into kMAIN is fine in the real frame** (test 19, screenshot 150: the river looks
   normal; the dump shows the blend really was bypassed).
4. **The same thing in a pass gives no surface.** The water covers the right area and changes the picture by a
   thin haze only (about 10% brighter than the copy taken before the water).
5. **A water draw in a pass matches the real frame's draw** in targets, depth / stencil / blend / raster state,
   shaders, texture bindings and per-material constants (traces 001 of 20:27 and 002 of 21:50). Differences found:
   - slot 12 rows 40 to 42 (camera position, previous position, FrameParams). At the stage's first draws (the
     water) row 40 held the REAL camera's position; at the last draws the picture's. Candidate fix 1 addresses
     this; whether the water's surface depends on it is unknown.
   - per-draw constants that should differ (world matrices, water plane distance, two values in pixel constant
     rows 17 and 18 whose meaning I did not work out: 246.5 in the pass, 109.6 in the real frame);
   - the stage's flags: 0x41 in the real frame, 0x51 in a pass;
   - after the water, the pass's blended effects read depth from ds 0 (bound as the depth target at that moment)
     where the real frame reads ds 7.
6. The picture camera has the real camera's orientation and frustum (linked portals), so slot 12's matrices are
   supposed to be the same in a pass and in the real frame.

## Ruled out

- The depth the water reads: setting the depth copies to "far" changed nothing (test 18).
- The near/far camera (id 414580): it already is the picture's camera in a pass (log line, test 17).
- The oblique near plane: it was off in the test shots.
- Uploading the frame constants before the submits (first attempt): the position is not current yet at that point.
- Emptying or refilling kRAW_WATER (tests 9, 12, 13): feeds the blend, does not fix it.

## Not yet looked at (my order of suspicion)

1. **Contents of what the water samples in a pass**, as opposed to which texture is bound: the reflection cubemap,
   kSSR / kSSR_RAW (they hold the real view's reflections), the depth copy outside the ball's box (we set depth to
   "nearest" there to save fill rate). Dump them at stage start in a pass.
2. **Stencil.** Water draws with stencil on: ref 1, read mask 1, func NOT_EQUAL, and the geometry setup switches
   stencil modes 0xE to 0x14 with refs 3, 5, 9, 0x11, 0x21, 0x41, 0x81. The pass clears kMAIN's stencil to 0 and
   never runs whatever the real frame draws into it before water.
3. **The two unexplained per-draw values** (pixel constants rows 17, 18, w). Decode the water pixel shader's
   constant layout (the game's compiled shaders, or Community Shaders' `Water.hlsl` as a reference for names).
4. **Things the real frame does between its solid pass and the water stage that a pass skips**, e.g. the first call
   in id 106584 (`id 107125`, only when `flags & 0xA == 0`) or the work in id 36555 before the submit.
5. The route the engine itself uses (kRAW_WATER + blend, test 14) with clean inputs: find why the pass's water does
   not reach kRAW_WATER (take a draw trace in test 14), and give the blend an empty history and the pass's own
   mask and motion vectors.

## Where the code is

All in `src/View.cpp`, anonymous namespace:
- `RunPass`: one picture. Camera copy, targets, cull, depth pre-pass submit, colour submit, copy to `g_tex[i]`.
- `Hook_WaterStage`, `TracedWaterStage`, `TraceDraw`, `TracePatch`: the stage hook and the draw trace.
- `HoldSecondaryView` / `ReleaseSecondaryView`: the id 414746 switch. `ReleaseFrameConstants`: the id 411490 byte.
- `kCutSlots`, `WaterSaveAndClear`, `WaterRestore`: engine targets emptied before every pass and given back after.
- `CutModeKey`, `SimpleWaterOn`, the `k...Water` constants: the test modes.
- `DumpBeginFrame`, `DumpTargets`, `DumpAll`: the Print Screen captures.
Much of this is scaffolding for experiments; once the cause is known most of the test modes can go.
