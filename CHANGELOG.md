# Changelog

## 1.0.3 (2026-12-15)

- **Leave skills alone**: new switch `NoSkills` (INI `[General]`, F1 > Tuning, default off, needs a restart). On, Portal
  Spheres installs no skill-experience hooks and gives no skill XP of its own (Hollow Body, Falling Stone, Reflection
  Ward, fall kills), so it can't clash with a skill or levelling mod. Casting the spells still trains Conjuration.
- **Unique file names**: the readme, changelog and licence are now `README Portal.md`, `CHANGELOG Portal.md` and
  `LICENSE Portal.txt`, so they no longer clash with other mods' files of the same name in MO2 or Vortex.

## 1.0.2 (2026-12-10)

- **Survival Mode**: Return to Anchor and Map Portal now work while Survival Mode is on (it keeps fast travel off).
  New setting `SurvivalAllowsTravel` (F1 > Other powers, INI `[Powers]`, default on); with it on they also ignore
  quests that lock fast travel, so switch it off during such a quest. No effect without Survival Mode.
- **No skill XP for refused casts**: Reach Through, Long Reach, Exile and Return to Anchor gave Conjuration XP even
  when they refused and gave the Magicka back. Their XP now waits until the cast has worked.
- **See-through portals that can't start now say so**: a message on screen once per session, and the log names the
  mod that changed the game code first (for example `already patched by another mod? found a jump ..., in
  SomeMod.dll`). Every clash is listed, and none of the see-through hooks is installed unless all of them can be.
- **Skill XP hooks are checked too**: if another mod patches the same skill-XP functions before or after Portal
  Spheres, the log names it (useful if the game crashes when a skill levels up).

## 1.0.1 (2026-12-08)

- **Skyrim SE 1.5.97**: see-through portals and Hollow Body now work there too (they were switched off). One DLL for
  1.5.97, 1.6.1170 and 1.7.104. Every feature was tested on 1.5.97, and the new hooks on all three.
- Release check: the plugin must keep header 1.70 and its FormIDs in 0x800-0xFFF, so it still loads on 1.5.97.

## 1.0.0 (2026-12-05)

First public release.

- **Blue Portal** and **Orange Portal** (Novice Conjuration): linked spheres that carry you, NPCs, arrows and missile
  spells from one to the other, keeping their momentum.
- **See-through portals**: look into a sphere and see the other side, live (Skyrim 1.6+).
- **Long Fall Boots**: heavy boots that cut fall damage by 99 % (adjustable).
- **Spot powers**: Portal Focus, Reach Through, Long Reach, Portal Cache, Disarm Portal, Hollow Body, Exile,
  Portal Anchor + Return to Anchor, Exile Mark and Map Portal, plus Blue/Orange Rune, Portal Traps, Falling Stone,
  Close Portals and the Reflection Ward. Every tome is carried by Ohniel.
- Optional in-game settings menu (SKSE Menu Framework, F1), Immersive Roleplay option, Photo Mode for screenshots.
- Tested on 1.7.104 and 1.6.1170.
