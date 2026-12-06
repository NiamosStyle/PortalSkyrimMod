#pragma once

namespace ps::FallKills
{
	// Conjuration XP when an NPC that went through a portal dies from the fall (2026-10-17).
	//
	// Fall damage has no attacker, so vanilla gives nobody credit. Here the player gets it, because
	// the portals are the player's doing:
	//   * Mark(actor)   -- Boots::NotifyTeleport calls it for every portal / rune exit. The actor is
	//                      "portal-linked" for kLinkWindow seconds.
	//   * OnFrame()     -- cheap per-frame watch of the MARKED actors only: records when each was last
	//                      airborne (character controller without the support flag) and when it landed.
	//   * TESDeathEvent -- a linked, non-player, non-teammate actor that dies with no killer while
	//                      airborne or within kLandWindow (6) s of landing was killed by the fall. The player
	//                      gets Settings::fallKillXP + level * Settings::fallKillXPPerLevel Conjuration
	//                      skill uses (PlayerCharacter::AddSkillExperience, as Hollow Body and the Ward do).
	// Works with Debug off (it does not use the Boots debug fall watch). All on the main thread.

	void Install();   // kDataLoaded: registers the death sink
	void Reset();     // kPreLoadGame: forget every marked actor
	void OnFrame();   // from Portals' per-frame update, after the actor scan
	void Mark(RE::Actor* a_actor);
}
