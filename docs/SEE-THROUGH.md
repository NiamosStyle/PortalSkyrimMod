# See-through portals (src/View.cpp)

Look into an open portal and see what you will step out of on the other side.

## How it works

1. **Before the engine's frame function** (id 36559) the world is rendered once per visible portal, from
   the exit sphere's point of view (see Linked portals below; with `LinkedPortals = false`, the main camera carried
   through the pair: `p' = B.centre + R (p - A.centre)`, `R` being the teleport's `portal::ExitRotation`). The render uses the engine's own calls
   (copy of the world camera, `BSShaderAccumulator`, `BSCullingProcess::Process`, `SubmitAccumulator`)
   into the main HDR target, with the **full** frustum, so the picture lines up pixel for pixel with the
   real view.
2. The picture is copied into a private texture; the main targets are cleared again.
3. After the real world pass (`Main::RenderWorld`, id 107142) a full-screen draw intersects every
   pixel's ray with the portal's disc and, inside it, shows the stored picture (depth-tested against the
   real depth buffer, so things in front of the portal still hide it).
4. Geometry between the virtual camera and the exit portal (the wall it hangs on) is removed with an
   oblique near plane patched into the camera matrices (hook on `State::BuildCameraStateData`, id 77520)
   plus custom cull planes.

All hooked functions have their first 16 bytes checked; on a mismatch (another game version) nothing is
hooked and the log says so. A pass that raises an exception twice switches the feature off for the session.

## Linked portals (`LinkedPortals = true`, the default)

The two spheres are one space seen from two places: walk into A and you leave B on its far side (the far end of
the same chord through the ball), heading the same way, with no turn.

Looking through sphere A you see out of sphere B, so the picture is rendered from a camera **at B's centre**, with
your own orientation (nothing is rotated). Consequences:

- B itself is hidden in the picture (the camera is inside it, and its flame would fill the middle).
- A is not hidden. Seen from B it is an ordinary object at its real place, small and far like an NPC or the
  player, and it does not follow you when you step aside.
- Things in the picture look bigger the closer you are to A, which is correct for a window onto that spot.

With `LinkedPortals = false` the old facing-based rule applies (leave B along its facing; the picture is the carried
view).

## Take turns (`SeeThroughAlternate = true`, the default; F1 "Take turns (one picture per frame)", applies at once)

With both balls on screen, only one picture is made per frame, in turn; the other ball shows its picture from the frame
before. The shader looks that picture up through the camera it was made for (`picFwd/picUp/picRight`, `g_picCam`), so it
stays lined up while you turn. A ball without last frame's picture goes first. Why: the SECOND picture of a frame can lose
every loaded-cell object (root cause still open, `docs/CULL-BUG.md`); every picture is now the first of its frame.
Confirmed live 2026-11-30. Also halves the see-through cost. A Print Screen capture frame still makes both pictures.

## Tunnel (`SeeThroughTunnel`, default false since 1.0.0, F1 switch, applies at once)

Sphere A, seen in the picture, is also drawn as a see-through ball. What it shows is your own view: the last finished
frame, copied once per frame. Two portals facing each other therefore make a tunnel. Each level lags one frame, and
the nested picture is faded (gain 0.85, rim 0.6, clamped to 4.0) so the glow does not build up to white.

## Shimmer (F1 sliders, all apply at once; added 2026-11-28. Shipped OFF in 1.0.0: strength 0, the user's tested values)

The picture in a ball has a slow heat-haze ripple, like the time wound's warp effect but drawn by our own ball shader,
so it bends the picture itself and shader mods (ENB, Community Shaders) can't change it. The shader reads the picture a
little off along four crossing sine ripples fixed to the ball and scaled to the ball's size on screen; red and blue are
read slightly apart along the ripple (a faint colour fringe). The tunnel ball uses the same shader, so it shimmers too.

| INI key (`[Tuning]`) | Default | Meaning |
|---|---|---|
| `ShimmerStrength` | 0 | push as a fraction of the ball's size; 0 = off (crystal clear) |
| `ShimmerSpeed` | 0 | ripple speed |
| `ShimmerSize` | 1 | ripples across the ball |
| `ShimmerClearCentre` | 0 | 0 = even; 1 = still in the middle, strongest at the rim |
| `ShimmerFringe` | 0.99 | colour fringe; 0 = none |

The shader is compiled at run time (`D3DCompile`): check edits offline first with the Windows SDK's `fxc.exe`
(`/T ps_5_0 /E PSMain`), or a typo only shows in game as balls that never draw.

## Other details

- Pixels the picture never drew (cleared to a marker colour) are see-through, so the real scene shows behind the
  ball there instead of black.
- NPCs within 3500 units of a ball are kept animated while a ball is drawn, so they move when seen only through it.
- In the picture you appear with your third-person body; the first-person arms are hidden during the passes.

- The picture is only rendered for the part of the screen the ball covers: the ball's own outline
  (`portal::SphereTangentRect`, the same from every side) widened by what the lens looks beyond it. (It used to be
  sized from the flat disc of the circle portals, which cut the picture to a strip, or dropped it, when the portal was
  seen edge-on to its facing.)

## Debug marks (`SeeThroughDebug = true`, F1 switch, applies at once)

For screenshots. A yellow frame shows the area each ball's picture was rendered for; a ball is tinted red where it
looks outside that area and green where the picture has nothing drawn (yellow: both). Both cameras, the ball and the
area are logged once a second per ball as `[view-debug]` lines, and so is a ball that gets no picture.

## Known problems

**Community Shaders (2026-11-30):** its water Screen Space Reflections show each ball's own glow on water inside its
picture; turn them off (Dynamic Cubemaps > Enable Screen Space Reflections). Note only, no code fix (user's choice).

**OPEN (2026-11-29):** with both balls on screen near big water, the second picture of a frame can lose everything
above the water plane, after a long session. See `docs/CULL-BUG.md`.

Water in a ball is drawn properly since 2026-11-16 (see `docs/WATER-NOTES.md`, last section); always on since
2026-11-28 (the "Keep real water off the ball" option is gone: off only brought back a river showing through the ball). A ball that is
partly off screen shows a band of its rim colour at the screen edge: its lens looks past the edge, where there is no
picture. Real objects between the two spheres do not hide the other sphere beyond what the engine already draws.

Dark blobs in clouds and near terrain missing with the exit sphere in mid-air were both seen with earlier versions
and not since the camera moved to the exit sphere and the picture's area was sized from the ball (checked in one
place and weather).

## Not done yet

**Fog is missing from the picture (CONFIRMED 2026-12-02).** Overcast day, Community Shaders on: the real view was hazy
and muted, the picture of the same rock crisp, dark, saturated, mountains sharp to the horizon, sky a flat gradient with
no clouds (ScreenShot251 = picture, ScreenShot252 = real view). Console `tfog` (fog off) made the real view match
the picture; `tfog` again made them differ. So the "wrong lighting" the user sees is fog, not lights or tonemapping.
Untested causes: (1) our pass runs before the frame function (id 36559), so the per-frame fog constants may not be
loaded yet (most likely); (2) fog distance measured from the wrong eye (as happened with water, WATER-NOTES.md);
(3) Community Shaders computes fog its own way. Missing clouds may be the same cause (the sky's own per-frame data).
CAUSE FOUND (2026-12-02): the engine does not fog opaque geometry while drawing it. Opaque draws run with
FrameParams.z = 0 (frame constants id 77258: y = !(flags & 2), z = flags & 4, w = flags & 0x80; only the blended list
at accumulator +0xA8 gets bit 4, in id 106584). Fog is added afterwards by the image-space SAO composite
(ISSAOCompositeFog) from depth, which only runs on the real view. FIX: PASS in game 2026-12-02 (user, forced fog weather `fw c821e`: "that fixed it"):
`FogPicture` in View.cpp repeats that composite on the picture with the engine's live values (id 107320's recipe:
fog property from id 105637(byte id 390982); FogParam = (near/(far-near), 1/(far-near), power +0x84, clamp +0x88),
colours +0x38/+0x44, fade id 390973), formula from Community Shaders' ISSAOComposite.hlsl. INI [General]
SeeThroughFog / F1 "Fog in the picture", live. Rollback: `.backups/pre-fog-2026-12-02/`.
Community Shaders widens the gap: the user's CS 2.0.0 has Cloud/Terrain/Screen-Space Shadows, Volumetric Lighting,
Image-Based Lighting (tints fog) and Linear Lighting (changes the fog curve) acting on the real view. The fix copies
the VANILLA fog path, so the tint/strength may differ slightly under CS; remaining brightness would be the shadows.


Ambient occlusion, sun shadows (the picture is drawn fully lit; the user doesn't want these added, 2026-11-17), volumetric light, things passing half way through.
Another rendering mod (ENB, Community Shaders) may break the hooks.

## Credit and licence

The order of engine calls and the ids come from Riftweaver (Geotide/Riftweaver, GPL-3.0-or-later),
read from its source. `View.cpp` is written independently, but follows its technique closely. Portal Spheres is
GPL-3.0-or-later too (see `LICENSE`), so the two licences agree; Riftweaver is credited in the README and on the mod page.
