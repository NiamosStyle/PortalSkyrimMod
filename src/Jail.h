#pragma once

namespace ps::Jail
{
	// Leaving jail by portal counts as escaping, just as leaving through the jail's door does.
	//
	// Vanilla (watched 2026-11-23, Windhelm): once out of the cell the engine sets PlayerCharacter
	// flags.escaping; activating the jail's exit door then calls PlayerCharacter::SetEscaping(false, true)
	// (ID 40660), which adds the prison faction's escape bounty (+100 Eastmarch), shows the escape
	// notification, clears the prison faction and the jail sentence, sends the JailEscape event (misc stat)
	// and the escape-jail story event, and clears the flag. Recall / Map Portal never touch the door, so the
	// flag stayed set and every guard in Skyrim treated the player as a fleeing prisoner (Riften, bounty 0).
	// Items: quest items stay in the player's inventory data in jail but the inventory menu HIDES them (user,
	// 2026-11-23: menu showed only rags + lockpick; DevBench listed the quest items). The door shows them again.
	// Gear and gold stay in the evidence chest either way. A portal straight out of the cell happens before the
	// engine sets escaping (12:07 test), so the trigger is "jailed", not "escaping". A hold with escape bounty 0
	// (The Reach) takes the engine's shortcut (flag only); we then clear the prison record ourselves, which is
	// what shows the quest items again (verified in Cidhna Mine 2026-11-23).

	// Any thread, just before the player's MoveTo: if jailed (in the cell or escaping) and a_to is in another cell, the escape
	// completes on the next main-thread frame (the door does it on the main thread).
	void OnPlayerTrip(RE::TESObjectREFR* a_to, std::string_view a_what);
	void OnFrame();  // main thread
	void Reset();    // kPreLoadGame
}
