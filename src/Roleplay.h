#pragma once

namespace ps::Roleplay
{
	// "Immersive Roleplay" (INI [Powers] ImmersiveRoleplay, F1 checkbox): the player slowly turning into the Spot.
	// Two hidden records do the work, both vanilla mechanisms:
	//   Spot Form      (SPEL 0x88E, Ability)  constant effect 0x88D whose hit shader is 0x88C, a copy of Hollow
	//                                          Body's spots (0x88B). Abilities are never cured.
	//   Spot Sickness  (SPEL 0x890, Disease)  constant effect 0x88F that does nothing. It only makes the
	//                                          condition GetDisease true, which starts vanilla's own "Player is
	//                                          diseased" greetings (quest WICommentDiseased 0xAD7AD: "You look
	//                                          sick...", with its own random chance and cooldown).
	// A cure (shrine, potion, spell) removes the disease; the plugin gives it back a frame later, silently.
	// While it is on, Hollow Body's own hit shader is taken off in memory (never saved), so casting it adds no
	// second layer of spots and its end can't take the permanent ones with it.
	// Reach Through (Spot.cpp ReachThroughImmersive) opens any lock and keeps it locked; its effect's skill usage is
	// set to 0 here while this is on (no Conjuration XP for casting it).
	void LoadForms();  // kDataLoaded
	void Install();    // kDataLoaded, after LoadForms: the cure watch
	void Apply();      // main thread: bring the player and Hollow Body in line with the setting (load, new game, menu)
}
