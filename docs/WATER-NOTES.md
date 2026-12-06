# Water and see-through portals: where the investigation stands (2026-11-16)

## The problem

A river or lake BEHIND the portal you look at shows up on the ball (dark water, sparkles, or a grey veil in the
river's on-screen shape). First reported at screenshot 10; reproduced in 129-133 (Orange by a river, Blue in the sky).

## What is known (from captures of the engine's targets)

- The river is INSIDE the portal's picture, not painted over the ball afterwards. The main target right after the
  picture's pass already carries the real view's water shape in its alpha, including the notches where the
  first-person hands cover the water. So it is a screen-space leftover of the real frame, not water geometry
  drawn again.
- kWATER_1 / kWATER_2 (R10G10B10A2, full size) are the engine's water images (this frame / last frame). The
  picture's pass WRITES kWATER_1 itself. Emptying both before the passes (and restoring them after) changed
  nothing visible: the shape comes from a third source, not yet found.
- kRAW_WATER (RGBA16F) holds the picture pass's own water render. kTEMPORAL_AA_WATER_1/2 have no texture.
- Cutting the ball's outline out of kWATER_1/2 after the overlay removed the sparkles but left a veil (that code
  path is still in DrawBalls as a_cutTarget / PSCut, currently unused).

## State of the code

- `SeeThroughWaterCut` (F1: "Keep real water off the ball"): empties the targets that carry the water shape
  around the passes (see "Experiment now in the code"). Experimental.
- `SeeThroughWater` (F1: "Water fix in portal pictures"): gives the picture's water the picture's own depth and
  last frame's colour to refract. Removes ghosts of the real view inside water seen THROUGH a portal (shots
  127/128). The water there is still darker than real water. Experimental.
- Capture tool: with `SeeThroughDebug` on, Print Screen writes to build/dumps: main, raw_water, water_1, water_2
  after each pass and after the overlay (full size, .bin), and EVERY render target and depth target at the start of
  the frame at quarter size (.q; file name has size, DXGI format, bytes per pixel).

## Capture of screenshot 134 (dump serial 001)

No portal had a picture at that moment (the log says 0 balls; the save's spheres had been removed on load), so
only the frame-start dumps exist. The river is in view with hands raised, so they still show where the real
view's water shape lives at the start of the frame. Every target was compared with kWATER_1's alpha
(`tools/dump_sheet.py` makes the pictures):

| Target | Where the shape is | Match |
|---|---|---|
| kWATER_1, kWATER_2 | all channels | exact (already emptied: no effect) |
| kNORMAL_TAAMASK_SSRMASK and _SWAP (rt 4/5) | blue = the TAA/SSR water mask | exact |
| depth-stencil kMAIN_COPY (ds 1) | stencil 4 and 5 = water | exact |
| kMAIN (rt 1) | alpha 0 on water | exact (the pass clears kMAIN itself) |
| kMAIN_ONLY_ALPHA (rt 3) | colour | partial (0.81) |
| kRAW_WATER (rt 88) | colour | partial (0.47) |

So the new suspects are the TAA/SSR mask and the stencil of the depth copy. The picture's pass clears kMAIN's
depth-stencil but not kMAIN_COPY's. Water and the effects after it test or read kMAIN_COPY, and the pass would
inherit the real view's water stencil from it.

## Experiment now in the code

`SeeThroughWaterCut` now saves, empties and restores, around the passes: kWATER_1/2, both
kNORMAL_TAAMASK_SSRMASK targets, and the STENCIL of depth-stencil kMAIN_COPY. The capture now also dumps every
target after each pass (`NNN_pass_blue_*.q`, `NNN_pass_orange_*.q`).

## Results (screenshots 135, 136; dump serial 002)

- 135, one ball with a picture (Orange, river behind it): **the cut works**, no water on the ball.
- 136, both balls with a picture: both pictures broken. The capture showed why: the cut ran only before the
  FIRST pass. After Orange's pass, kNORMAL_TAAMASK_SSRMASK_SWAP, kMAIN and its alpha still held Blue's box, so the
  second pass inherited the first pass's leftovers, just as the first one had inherited the real view's.
- Fixed: the targets are saved once and emptied before EVERY pass. Built and deployed; not yet tested in game.

## Screenshot 137 (dump serial 001 of the 11:37 session; the earlier 001 was overwritten)

Both balls with a picture, cut before every pass. The dumps:
- Each pass's picture holds only its own view (Blue's box after Blue's pass, Orange's after Orange's); nothing
  carries over between them.
- The engine's real water (kWATER_1 after the overlay) is NOT painted over the balls. The sparkles on the balls are
  in the overlay output already, in the same places as in each pass's own picture: both portals stand by the
  river, so the water there is what they really see.
- What remains: where a ball reaches the edge of the screen (Blue's top, Orange's bottom), its lens looks
  outside the rendered area. The picture there is smeared rows, with SeeThroughDebug's red/magenta tint. This is
  the screen-edge limit of the picture, not water.

Correction (from the user): the smear is not only at the screen edge. Inside the balls the picture repeats and
smears exactly within the outline of SOLID things in the real view (the rock behind Blue, the ground behind
Orange), and it moves with the camera. It looks the same with "Water fix in portal pictures" on or off.

So the pass still reads something from the real view that tells solid from water. These targets are left
untouched inside Blue's box during Blue's pass: kMAIN_COPY colour, kMAIN_ONLY_ALPHA, motion vectors, refraction
normals, imagespace temp copy, volumetric lighting (3), SAO (5), TAA mask, raw water, SSR (3), and the depth of the
depth copies (kMAIN_COPY, kPOST_ZPREPASS_COPY).

Bisect tool (in the code now): with SeeThroughDebug on, **Home** cycles which group is ALSO emptied around the
passes. A notification shows "Portal water test N: <group>"; N = 12 empties every group. Order: 0 water fix
only, 1 main colour copy, 2 main only-alpha, 3 motion vectors, 4 refraction normals, 5 imagespace temp copy,
6 volumetric lighting, 7 SAO, 8 TAA mask, 9 raw water, 10 SSR, 11 depth copies, 12 all.

### Bisect result: raw water (kRAW_WATER)

Tests 9 (raw water) and 12 (all) remove the smear; the others don't. But with raw water emptied, the water in
the balls goes dark and shows a rushing image.

The 11:37 capture explains it. At the start of a frame, kRAW_WATER holds the two PICTURES' water from earlier
frames, smeared and piled up, not the real river. After each pass it reads empty. The pass reads raw water as the
water's "last frame" and blends it in shifted, so the pictures feed their own water back into themselves. The real
frame overwrites raw water only where the real river is, so the old picture water survives just where the real
view has solid things: the outline the user saw.

Test 13 (in the code): raw water is emptied and then filled with the ball's own picture from last frame before its
pass, so the water has a sensible "last frame" and no feedback from the other ball or older frames.

### Test 13 result (screenshot 140): worse

Looking straight at the balls, the water goes white and grey and washed out. Moving the head brings back
repeating smears of the landscape over the water. Feeding the picture back into raw water is just another
feedback loop. Test 13 is a dead end.

### What this says about raw water

Order in a frame: our passes (Hook_Frame, before the engine's frame function), then the real frame, then the
overlay (after Main::RenderWorld).
- Right after each pass, kRAW_WATER is all zero. When it was emptied before the pass (test 9), the picture's water
  came out dark: the pass's water READS raw water but never writes its own into it.
- The real frame's water stage writes raw water only where real water is, and nothing else clears it, so
  everywhere else it keeps stale water from earlier frames (65% of the screen in the 11:37 capture).
- So the water in a picture is made from whatever raw water holds at that spot on the screen. Where the real view
  has the river, that's the real river (this was the original bug). Where the real view has solid things, it's
  stale water that never gets cleared (the smear).

The real fix: the pass has to draw its OWN water into kRAW_WATER before the step that blends raw water in. In the
real frame that happens in a separate water stage of Main::RenderWorld, not in the accumulator submit the pass
uses. Next: find that stage (the function that renders water geometry into kRAW_WATER) and call it inside the
pass, with the picture's camera, between the colour submit and the water composite.

### What the engine's code says (disassembly of 1.7.104, afternoon 2026-11-16)

The plan above was half wrong: the engine's water stage already runs inside the pass. Read from the executable:

- `BSWaterShader::SetupTechnique` (id 107362) picks the colour target for every water draw: kRAW_WATER if the
  byte at id 415112 is set, else kMAIN.
- That byte is set in one place, the accumulator's water stage (id 106584, called from id 106582 when the
  accumulator's render mode is 0, so by our colour submit too). It is 1 unless, among other things, the byte at
  **id 414746** is set. When it is 1 the stage ends with the blend effect: `id 107285(effect, kRAW_WATER, kMAIN)`,
  which mixes raw water with last frame's water (kWATER_1/2), using the motion vectors and the water mask (blue
  of kNORMAL_TAAMASK_SSRMASK), and writes kMAIN.
- id 414746 is the engine's own "this is not the screen's view" switch. Function id 16335 saves it, sets it to 1,
  renders, and puts it back. It is read in a second place: `id 106945`, where water geometry is collected. With
  it on, water gets the simple distant-water technique instead of the full one.

The captures agree on the blend: with raw water emptied before the pass, kWATER_1 and the picture's water come out
empty (the blend ran on nothing); with raw water holding something, the picture's water is that something. What
is still NOT explained: the pass's own water draws never show up in kRAW_WATER, although the water mask is
written in the right shape.

### Tests 14 and 15 (in the code, built and deployed; not yet tested in game)

Both hold id 414746 at 1 during a pass, so water is drawn straight into the picture and the blend never runs:
- **14**: for the whole pass. The engine's simple distant water (no refraction, no depth fade).
- **15**: only while drawing (after the geometry is collected). The full water technique, without the blend.

If neither shows any water in the ball, the water draws themselves fail in the pass (first suspect: the colour
pass's equal-depth test, `acc[0x5C] = 1`; water is not in the depth pre-pass).

Tools for this: a throwaway disassembler (capstone + the address library file `versionlib-1-7-104-0.bin`, which
is a flat table of 4-byte offsets from byte 0x60, indexed by id). The executable's code is not encrypted on disk.

### Results of tests 14 and 15 (screenshots 141, 142; dump serials 001, 002 of the 17:05 session)

The notifications on screen lag behind: 141 was taken in test 14, 142 in test 15 (see the log's times).
- **14 works**: the ball shows flat grey-green water, no smear, no stale river. The water mask stays empty and
  kRAW_WATER is not touched. It is dull (no sparkle, no refraction), as distant water is.
- **15 draws the full water straight into the picture**, but "Water fix in portal pictures" was off, so the water
  refracted the engine's copies of the REAL view: rocks where the water should be.

So the water draws do land once they are sent to the colour target, and the blend is what painted stale water.

### Tests 15 (changed) and 16 (built and deployed; not yet tested in game)

- **15** now applies the "water fix" copies itself, whatever the setting: pre-pass depth, and LAST frame's picture
  as the colour to refract. That picture already has water in it, so the water may darken (feedback).
- **16**: a new optional hook on the accumulator's water stage (id 106584). While a pass's colour submit runs, it
  copies kMAIN's colour (the ball's box) to kMAIN_COPY and kMAIN's depth to the two depth copies, right when the
  stage starts: the solid scene of this very pass, without water. The log says once whether the stage was reached
  and which copies were made (`[view] water stage copies: ...`).
- Shift+Home steps the test number back (from 0 straight to 16).

### Results of tests 16 and 15 (screenshots 143 = test 16, 144 = test 15; dump serials 001, 002 of the 17:09 session)

- The water stage hook installs and is reached in every pass; all three copies are made (log). In the capture,
  kMAIN_COPY holds the picture's own solid scene inside the ball's box.
- Neither test shows stale river, smear or the real view's rocks.
- In both, the water in the ball is almost perfectly clear: the riverbed gravel with a slight ripple. The grey
  surface and the white sparkles of the real river beside the ball are missing. Test 14 showed opaque grey-green
  water at the same place. Test 15 without the water fix (142, the real view's depth) was just as clear, so the
  clearness does not seem to depend on which depth the water gets. Near clip was off, so the oblique near plane
  is not the cause.
- Not yet known: which part of the water's surface (reflection, sun sparkle, depth fog) is lost when it is drawn
  straight into the picture, and why.

### Why the water of 15/16 looks like "no water" (user: "like polarized glasses")

Capture of test 16 (serial 001, 17:09): compared with the copy taken when the water stage starts, the finished
picture differs only by a thin haze over the water's area (about 10% brighter, alpha stays 1). The water is drawn
over the right area but comes out nearly transparent.

Read from `BSWaterShader` geometry setup (id 107365), what a water draw binds:
- reflections (technique flag 4): kSSR and kSSR_RAW (the real view's), motion vectors, and the material's
  reflection texture or the reflections cubemap;
- refraction (flag 8): the copy side of kMAIN;
- depth (flag 0x10): the depth of kPOST_ZPREPASS_COPY.
The technique setup (id 107362) takes near/far for turning depth into distance from the camera at global
**id 414580** (+0x160, +0x164). Reflection, sparkle and fog all fade out where the water is shallow, so a wrong
depth (or wrong near/far) would give exactly this look. Not proven.

### Tests 17 and 18 (built and deployed; not yet tested in game)

Both are test 16 plus one change:
- **17**: the camera at id 414580 is this pass's camera during the submit.
- **18**: the depth copies are "far" everywhere: the water is as deep as can be. If the water turns solid and
  reflective, the look is depth-driven and the depth the water gets in a pass is the thing to fix. If it stays a
  thin veil, the cause is elsewhere (blend state, constants).
In tests 16 to 18 the log says which camera id 414580 points at and its near/far next to the picture's
(`[view] water depth camera: ...`).

### Results of tests 18 and 17 (screenshots 145 = test 18, 146 = test 17)

- Both look like test 16: riverbed and plants, no surface. **The depth idea is wrong**: with the depth copies
  set to "far" (18) the water is just as clear.
- The log shows the camera at id 414580 already IS the picture's camera during a pass (near 15, far 353840, same
  as the picture's), so test 17 changes nothing.
- What is established: the full water technique draws an opaque result that is almost only refraction (in 142 it
  showed the real view's cliff from the colour copy). Its reflection, sparkle and fog weights are near zero in a
  pass, for a reason not found. Not from the depth copies, not from near/far. Candidates not yet looked at: the
  per-draw constants set in id 107365 (eye position, water plane, the flag tests 0x100 / 0x8000) and the globals
  at ids 415113 / 415117 and 388909 to 388911.
- Test 14 (the engine's simple water for secondary views) remains the only mode that shows water as water.

### Default since the evening of 2026-11-16: simple water in the balls

By the user's decision, with "Keep real water off the ball" on and no test chosen (test 0), every pass holds the
engine's secondary-view switch (id 414746) on: what was tested as test 14. **The test numbers changed:** test 0 is
the new default, and test 14 is now the OLD behaviour (full water through the engine's blend); tests 1 to 13 are
that old behaviour plus their group. Built and deployed; the default itself was seen working as test 14 (141).

The user's observation to keep in mind: the oddness now only shows when looking at water THROUGH a sphere. The
real view's water, also right behind a ball, is fine.

### Test 19 (built and deployed; not yet tested in game)

Draws the REAL view's water the way tests 15/16 drew the pictures': the full technique straight into the colour
target, no blend (the water stage hook holds the switch on for the real frame's stage only; the geometry is
collected as usual). The balls keep the default simple water.
- Real river turns to clear glass too: "full technique without the blend" is itself the thin veil. The surface
  then lives in what the blend adds, and the way forward is the engine's own route (kRAW_WATER plus blend) with
  clean inputs, not drawing straight into the picture.
- Real river stays normal: the technique is fine without the blend and something in a pass starves it; compare
  the per-draw constants of id 107365 between a pass and the real frame.

### Result of test 19 (screenshot 150): the real river stays normal

With the real view's water drawn without the blend, the river looks as always: dark, opaque, sparkling. The
capture confirms the blend was bypassed (kMAIN's alpha is 1 on the water; with the blend it is 0). So the full
technique is fine without the blend, and **something specific to a pass starves the water** of its surface, as
the user suspected ("only when looking at water through a sphere").

### Draw trace (built and deployed; not yet run)

With SeeThroughDebug on, the Print Screen frame now also writes every draw call made inside the engine's water
stage to `build/dumps/NNN_trace_pass_blue.txt`, `..._pass_orange.txt` and `..._real.txt`: render targets, depth
target, depth / stencil / blend / raster state, the textures on the pixel shader's slots (named rtN / dsN where
they are engine targets), and the shader constant buffers (slots 0, 1, 2, 12, pixel and vertex) as floats.
Test 19 now also draws the balls' water as test 16 does, so one Print Screen in test 19 with both balls showing
water gives the same technique, drawn the same way, in a pass and in the real view. The difference between a
water draw in the two files is the answer.

### The draw trace's answer (serial 001 of 20:27, screenshot 151): stale per-frame constants

A water draw in the pass and the same draw in the real frame have the same targets, depth, stencil, blend and
raster state, the same shaders and the same textures. The per-draw constants differ as they should. But
**constant buffer slot 12 (the per-frame camera constants: view, projection, their inverses, camera position) is
identical in the pass and in the real frame**, although the cameras are 300 units apart.

Why, from the executable: the upload of that buffer (id 77258) returns at once unless the byte at id 411490 is
set. The engine sets it at frame begin (id 77245's body) and clears it at frame end. Our passes run before the
engine's frame function, so the byte is 0 and every draw in a picture sees the last REAL camera in slot 12. Most
shaders place vertices with per-draw matrices, so the pictures looked right; water turns the depth buffer into a
distance with slot 12's inverse matrices, got nonsense, and faded its reflection, sparkle and fog as for water a
finger deep. Other effects that read depth in a picture (fog, soft particles, decals) were probably off too.

Also seen in the trace: the real frame's stage gets flags 0x41, ours 0x51; and in a pass the blended effects after
the water read depth from ds0 (bound as the depth target at the time) where the real frame reads ds7.

### Fix (built and deployed; not yet tested in game)

Every pass now, before its submits: holds id 411490 on, makes the picture's camera current (id 77503) and uploads
the per-frame constants (id 77258); the byte goes back after the colour submit. Always on, except in test 14 (the
old way). The default water in the balls is still the simple one. To see the full water with the fix: test 16
(or 19). If it looks right, make it the default; then try whether the engine's own route (kRAW_WATER plus blend,
test 14 with the fix) is usable too.

### Result of the frame-constants fix (screenshots 152 default, 153 and 154 test 16; traces 001 to 003 of 21:49)

No visible change: test 16 still shows the riverbed (153), and a fish and weeds under invisible water (154). The
default simple water (152) still shows water.

Trace 002 says why the fix did nothing, and corrects the finding above:
- The picture camera has the real camera's orientation and frustum (linked portals), and the matrices in slot 12
  are relative to the camera, so slot 12 SHOULD be nearly identical in a pass and in the real frame. The only
  rows that differ are the camera position (row 40), the previous position (41) and FrameParams (42).
- At the stage's first draws (the water) row 40 is still the REAL camera's position; at its last draws it is the
  picture camera's (the stage's own upload, now allowed). The upload I added before the submits ran too early:
  the engine makes the picture's camera position current inside the submit.
- Everything else in a water draw matches the real frame's: states, shaders, texture bindings, per-material
  constants. Left as differences: row 40 to 42 of slot 12, and the CONTENTS of the textures (depth copy ds7,
  colour copy, the real view's SSR in rt109 / rt110, the cubemap).

### Second attempt (built and deployed; not yet tested in game)

The upload is repeated when the water stage starts in a pass (in the stage hook), when the position is current.
I do not know that the camera position in slot 12 is what the water's surface depends on; it is the one known
difference left in the constants. If test 16 is still clear after this, the next suspects are texture contents:
dump ds7 and the colour copy as the water sees them (at stage start in a pass) and compare with the real frame's.

### Test 20 and the handoff (late evening 2026-11-16)

Test 20 added: test 16 with the engine's own submit flags, 0x41 (ours are 0x51). Built; deploys when the game
closes. Shift+Home from 0 now reaches 20 first, and 16 on the fifth press.

The user will hand the problem to another assistant if tests 16 and 20 fail. The short version of everything in
this file, with the ids, tools and open suspects, is `docs/HANDOFF-WATER-CODEX.md`. The disassembly and trace
scripts are now in `tools/re/`.

### Result of the second attempt (screenshots 155, 156, test 16; trace 002 of 21:58)

Still no surface. The trace: with the upload repeated at stage start, the water draws STILL have the real camera's
position in slot 12 row 40 (-92740, 68474, -12388; the picture camera was at -92912, 68611, -12514). The last draws
of the same stage have the picture's. So until the stage's own `id 77503(state, accumulator + 0x10 camera, flags)`
runs (it sits after the water), the engine's "current camera position" globals (ids 388909 to 388911) still hold
the real camera's, and an upload just copies that.

Working idea (guess, fits everything seen): during a pass, up to that call, the picture is rendered RELATIVE TO THE
REAL CAMERA'S POSITION, with the offset to the picture camera carried in the view matrix. Solid geometry does not
care. The water's pixel shader takes its view direction and its depth-to-distance step from positions relative to
that origin, assumes the eye sits at the origin, and so computes fresnel, sparkle and fog for the wrong eye point.

Caution for older trace readings: until this build the trace files were opened for append, so a file could start
with an earlier session's capture of the same serial. `tr3.py` reads the first stage of the pass file; for
`002_trace_*` of 21:58 the right one is the last. Fixed: a capture now starts its files over.

### Third attempt (built; deploys when the game closes; not yet tested in game)

At stage start in a pass the hook now makes the accumulator's camera current (id 77503, as the stage does later)
and then uploads (id 77258). Test 16 or 20 shows the result. Check in the trace that row 40 of slot 12 at the
water draws is the picture camera's position.

### Result of test 20 (screenshot 158, 22:02): no change

With the engine's submit flags (0x41) the ball still shows the riverbed and fish with no surface. The flags are
not the cause. (That session ran the build before the third attempt.) The third attempt was deployed at the end of
that session and is the one thing still untested.

### Result of the third attempt (screenshots 159 test 16, 160 and 161 test 18; captures 001 to 003 of 22:04)

**The camera step was a real cause.** With the accumulator's camera made current before the water (attempt 3),
test 18 (depth copies set to "far") now shows proper water in the ball: dark, opaque, sparkling like the river
beside it (160). Before attempt 3, test 18 changed nothing. Test 16 still shows clear rock (159).

So the water now reacts to depth, and in test 16 the depth it reads is wrong. Capture 001 (test 16): over the water
pixels (stencil 4) the main depth buffer after the pass is an exact plane (affine fit residual 1e-7, the
quantisation step), and kPOST_ZPREPASS_COPY is identical to it. The depth the water measures against is the
water's own surface, so every pixel is zero deep. The solid stage stamps the water surface into depth and stencil
before the water stage starts; the engine's kPOST_ZPREPASS_COPY is taken BEFORE that, right after the pre-pass. The
stage hook copied it at stage start: too late. (The morning's "water fix" code had this timing right.)

### Fourth change (built and deployed; not yet tested in game)

In the stage-copy tests (16 to 20) kPOST_ZPREPASS_COPY is now copied from the main depth after the pass's depth
pre-pass and left alone by the stage hook; the hook still takes the colour copy and kMAIN_COPY's depth at stage
start. Test 16 should now show water with a surface AND a visible bed in the shallows. Default is still the simple
water until the user confirms.

### SOLVED in test 16 (screenshot 162, 22:20); made the default

The user confirmed and the screenshot shows it: the orange ball has dark, sparkling water around a rock. The log
of that session says the water's depth copy was "taken after the pre-pass".

The three things that were wrong with water in a picture, in the order found:
1. The engine's blend with last frame's water painted stale water (the smear, the real river's shape). Fix: hold
   the secondary-view switch (id 414746) on while drawing, so water goes straight into the picture.
2. The picture's camera was not current when the water was drawn (the engine does that step after the water).
   Fix: the stage hook calls id 77503 and uploads the per-frame constants (id 77258) first.
3. The water measured its depth against a copy taken after its own surface had been stamped into the depth
   buffer. Fix: kPOST_ZPREPASS_COPY is copied after the pass's depth pre-pass.

Default (test 0) is now that path, when "Keep real water off the ball" is on. Test 16 is the same thing. Test 15
is now the simple flat water (also the fallback if the water stage cannot be hooked). Test 14 is still the old
behaviour. Built and deployed; the default itself has only been seen as test 16.

**DONE 2026-11-28 (user-tested):** test modes, debug cut groups and both water settings removed; the fix is always on (no F1 option). Draw trace and target dumps kept (SeeThroughDebug + Print Screen). Not checked yet:
water in the balls indoors, underwater, at night, with the tunnel option, and with only one ball visible.

## Next step (old: done above)

1. (Done 2026-11-16: the build is deployed to the MO2 mod folder and its hash checked. The previous DLL is in
   .backups/deployed-pre-water-cut-2026-11-16.)
2. At the river with BOTH portals placed (Orange by the river, looking through Blue), check whether the water on
   the ball is gone with "Keep real water off the ball" on, and back with it off.
3. Either way, press Print Screen with SeeThroughDebug on, then run `python tools/dump_sheet.py`. Compare the
   pass_* targets with the start ones: whichever still has the river shape after the pass is the one that leaks.
   If the cut works, narrow it down by cutting one target at a time.
