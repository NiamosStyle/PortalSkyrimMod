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
| **Hollow Body** (`Spot.cpp`) | AE `REL::ID(38627)` / SE `REL::ID(37673)` + 4 call sites each (AE +0x194/+0x4A8/+0x517/+0x522, SE +0x185/+0x3C0/+0x429/+0x434), bytes checked per runtime | Each runtime has its own site set; the bytes decide | **PASS 2026-12-08** (34 hits, 13 passed) | **PASS 2026-12-08** (19 hits, 8 passed; 1.7.104: 20 hits, 7 passed) |
| **See-through portals** (`View.cpp`) | 5 MinHook hooks + ~24 ids called or read, all through `Id()` (AE ids as written; the 1.5.97 id of each, matched on the code); raw offsets only into structures CommonLib lays out the same on SE and AE | Prologue checks per runtime (RenderWorld has its own 1.5.97 bytes); cull-test tools AE only | **PASS 2026-12-08** (outdoors, water) | **PASS 2026-12-08** (outdoors, water, interior; 1.7.104: outdoors, water) |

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

## 1.5.97 port log

**2026-12-08: Hollow Body ported.** The 1.5.97 exe is encrypted on disk, so its code was read from the running game
(`tools/re/procdump.py`, read-only; the dump stays out of the repo). `tools/re/port_func.py 38627 <dump>` translated the
AE dispatcher's callees through CommonLib's SE/AE ID pairs and found SE id 37673: its call sequence matches the AE one
call for call (first 18 in order). The four sites take the same arguments in the same order; only the stack slots and
registers that set them up differ (HitData at [rsp+40h] vs 50h, weapon in r14 vs rbp, the perk call's 4th argument
in r12 vs [rsp+30h]), so the hook code is unchanged and only the site table and check bytes are per runtime.
Cross-check: Protean's shield hooks the same 1.5.97 hit call (+628FE0) through its own call-target scan.
Tested in game on 1.5.97, 1.6.1170 and 1.7.104 with the same DLL.

**2026-12-08: see-through ported.** Every engine id in `View.cpp` goes through `Id()`: unchanged on AE, the
matched 1.5.97 id on SE. 17 pairs came from CommonLib (RELOCATION_ID / VariantID) and Riftweaver's 1.5.97 table
(github.com/Realpoison707/Riftweaver-SE-1.5.97, GPL-3.0-or-later) and were each re-checked on the code; 12 were found
here: functions by predicting the SE id from nearby known pairs and scoring instruction streams
(`tools/re/port_ids.py near`: 77258->75472, 106584->99939, 105637->98984 all 1.00/0.93), NiNode::OnVisible by its
vtable slot (0x34, 70307->68956), and globals by the SE instruction that stands where the AE one reads them
(`port_ids.py data`: 411490->525009, 414746->527793, 390982->513241, 390973->513233). Weak scores were read by hand
(77503: 1.5.97 calls lookup 75713 / build 75711 / apply 75712, AE inlines the lookup; 106436: on 1.5.97 a start +
finish wrapper, called on its own here). The cull-test capture ids (390886, 414842, 414845) are not mapped: those
tools refuse to start on 1.5.97. Tested in game: 1.5.97 outdoors / water / interior, 1.6.1170 and 1.7.104 outdoors /
water, same DLL.
