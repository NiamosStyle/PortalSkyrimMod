# Game versions: what ties Portal Spheres to 1.7.104 (audit 2026-11-28)

Goal (user, 2026-11-28): run on **1.5.97** (SE), **1.6.1170** (last AE before 1.7) and **1.7.104** (the dev install),
one DLL. Read-only audit; nothing below has been run on 1.5.97 or 1.6.1170 yet.

## Already multi-version by construction

- CommonLibSSE-NG is built with `ENABLE_SKYRIM_SE` and `ENABLE_SKYRIM_AE` ON (`CMakeLists.txt`), so the DLL carries
  both the SE `SKSEPlugin_Query` path and the AE declaration, and every CommonLib call resolves through
  `RELOCATION_ID(se, ae)` / versioned runtime-data accessors.
- Our own two `RELOCATION_ID` pairs have both IDs: `AddSkillExperience` (39413, 40488), and (60096, 60849).
- vfunc hooks use indices CommonLib documents as SE/AE-identical: Actor::Update 0xAD, Projectile::UpdateImpl 0xAB,
  Actor::UseSkill 0xF7 (`Hooks.cpp`).
- The collision phantom (`unk0E0`) is read through `GetProjectileRuntimeData()`, which is versioned.
- Everything else (portals, runes, traps, ward, Spot powers except Hollow Body, boots, Ohniel, ledger, jail,
  fall kills, Falling Stone, F1 menu code) goes through CommonLib. Expected to work on all three: **untested**.

## Tied to one build

| Feature | Dependency | Guard today | Risk on 1.6.1170 | Risk on 1.5.97 |
|---|---|---|---|---|
| **Hollow Body** (`Spot.cpp`) | `REL::ID(38627)` + call site at `+0x4A8`, bytes checked | AE only (1.5.97: off with a log line); on AE the call-site bytes decide | Runs if the call-site bytes match (likely, untested); otherwise off with a log line, no patch written | Off (safe). Needs the SE ID and SE call-site offset |
| **See-through portals** (`View.cpp`) | 4 MinHook hooks (ids 36559, 107142, 77520, 106584) with prologue checks, plus ~21 IDs used directly (calls and globals: 77453, 77240, 77454, 77247, 70641, 106919, 106921, 106436, 106437, 411451, 411393, 390951, 388819, 388840, 388841, 388845, 414746, 77503, 411479, 77258, 411490) and engine-structure offsets (accumulator +0x10/+0x150/+0x5C, the culling context layout) | AE only (1.5.97: off with a log line, no ID looked up); prologue checks on the 4 hooks | Probably fine: same ID numbering; prologue checks refuse changed functions | Off (safe since the gate). Before it: an ID missing from the SE Address Library made CommonLib stop the game (`report_id_lookup_failure`) |

## Plan

1. **Gate by runtime: DONE 2026-11-28** (tested on 1.7.104: see-through and Hollow Body still work):
   - `View::Install`: return early unless `REL::Module::IsAE()` (log "see-through portals need 1.6+"), so no AE ID is ever
     looked up on 1.5.97.
   - Hollow Body: relax "1.7.104 only" to "AE, and the bytes at the site match"; keep the byte check as the real guard.
2. **Test copies** of 1.6.1170 and 1.5.97 (separate game folders, made with a downgrade patcher or Steam depots),
   each with its own SKSE (1.6.1170: SKSE 2.2.6; 1.5.97: SKSE 2.0.20) and Address Library. Check that SKSE Menu
   Framework (the F1 menu) and DevBench support each; if the menu framework doesn't, the plugin needs to run without
   it (settings from the INI only).
3. **1.6.1170 smoke test:** load, log shows every hook installed or cleanly refused; run the quick feature checks.
4. **1.5.97:** everything except see-through and Hollow Body expected to work; then port Hollow Body (SE ID + offset,
   found by matching the call site's byte pattern in the 1.5.97 executable). See-through on 1.5.97 is a large port
   (~25 IDs, renderer differences) and may not be worth it: ship it as "1.6+ only".
5. Mod page: a per-version feature table.

The same method applies to Protean (the user's most-requested change there too).
