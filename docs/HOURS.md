# Hours tally

Development time on Portal Spheres with Claude. **At the end of every session, add a row** (date, session
id, active hours, what it was about). In-character play time (the user just playing Skyrim) is NOT counted
here; it can be added later as its own line.

## How hours are measured

Active time from the session transcript: the gaps between consecutive message timestamps, each gap capped
at 15 minutes (so breaks don't count). Run `python tools/session_hours.py 15` and read the row for the
session (transcripts live in `~/.claude/projects/C--Games-steamapps-common-Skyrim-Special-Edition/` and
`.../C--Modding-PortalSpheres/`). The cap is the main uncertainty: 5 min vs 30 min changed the Oct 26 -
Nov 30 total from 37 h to 65 h. Long silent play-tests between messages are undercounted.

## Baseline (estimated 2026-11-30)

| Period | Hours | Source |
|---|---|---|
| Oct 13 (v1 from scratch, before git) | ~6-10 | guess from memory notes |
| Oct 14-19 (60 commits: v1.1, Spot powers, Ohniel, runes, Ward) | ~30 | git commit times per day |
| Oct 26 - Nov 30 (18 Portal Spheres sessions) | ~52 (37-65) | transcripts, 15-min cap |
| **Total to 2026-11-30** | **~90 (75-105)** | |

## Sessions from 2026-11-30 on

| Date | Session | Hours | Work |
|---|---|---|---|
| 2026-11-30 | d858ac68 | 1.0 (0.4 already in the baseline; +0.6 new) | Hollow Body: enchantments, poisons, perk on-hit spells blocked (PASS); hours tally started |
| 2026-12-02 | b01ff20a | 2.9 | Photo Mode (built, untried); Pocket Dimension renamed Portal Cache (PASS); take turns + fog in the picture (fog PASS); cull-bug explainer; stuck-draw lock investigated (not ours as far as seen, not reproduced) |
| 2026-12-08 | 37b0b1b3 | 6.1 (shared with Protean: both ported together) | Skyrim 1.5.97: see-through + Hollow Body ported, every feature tested there (PASS); fresh install of the 1.0.1 zip PASS; release 1.0.1 built (not uploaded) |
| 2026-12-10 | 3988a554 | 3.5 | 1.0.2 released (pushed + tagged; Nexus upload by the user): Survival travel switch, no XP for refused casts, see-through clash logging names the mod + message box, skill-hook owner logging; 1.5.97 reporter + skill-crash reporter investigated; tested on all three versions |
| 2026-12-15 | 6f3cdf5a | 1.8 | 1.0.3 released (pushed + tagged; Nexus upload by the user): NoSkills switch (PASS in game: Hollow Body + ward, no Conjuration XP), unique doc names; shader-mod chaining tested with Bottled Shaders (Reverse Z on and off: broken picture both ways) and reverted to branch see-through-chain |

**Running total:** ~104.9 h (as of 2026-12-15 end of session 6f3cdf5a). Sessions 2026-12-03 to 12-06 (the 1.0.0 release) were not logged here: add them if wanted.
