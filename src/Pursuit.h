#pragma once

namespace ps::Pursuit
{
	// READ-ONLY diagnostics for guard pursuit that outlives a Recall / Map Portal trip. Once (2026-11-19), after a
	// crime in Solitude and a Recall to Whiterun, the game kept saying guards were pursuing, blocking resting,
	// waiting and fast travel. Several repeat tests could not reproduce it: guard combat ended by itself seconds
	// after the trip. This stays in so a recurrence is captured. Nothing here changes game state.
	//   - on change: the player's combat flag, arrest/jail flags, total bounty (engine reader)
	//   - every 0.5 s, on change: guards with the player as combat target, guards on an alarm package
	//   - snapshots (before and ~3 s after each trip, on load): bounty per faction, each guard fighting/pursuing
	// Ruled out: HighProcessData::numberGuardsPursuing on the player (0 through whole guard fights).
	// Lines start with [pursuit]; logged only with Debug on.

	void OnFrame();                         // main thread: one line whenever the tracked state changes
	void OnTrip(std::string_view a_what);   // just before a Recall / Map Portal / link MoveTo of the player
	void Snapshot(std::string_view a_why);  // full state, bounties and nearby guards
	void Reset();                           // kPreLoadGame
}
