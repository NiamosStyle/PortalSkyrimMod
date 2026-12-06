#pragma once

namespace ps::Ohniel
{
	// The falling wizard (a callback to Tarhiel outside Seyda Neen in Morrowind). Ohniel
	// (PortalSpheres.esp 0x853, persistent ref 0x856) waits alive in the mod's holding cell. The first
	// time the player comes over the bridge north-east of Riverwood looking roughly toward his landing
	// spot, he is moved ~28 m above it, an orange portal circle flashes where he drops out, and the
	// portal flight code (Portals::StartFall) carries him down. The fall kills him; he carries all the
	// spell tomes, a pair of Long Fall Boots and his journal.
	//
	// No save data: "has it happened?" is whether his reference is still in the holding cell, and the
	// body is a persistent reference, so the engine never cleans it up.

	void LoadForms();  // kDataLoaded
	void OnFrame();    // main thread, from Portals::OnFrame
	void Reset();      // kPreLoadGame

	// Fallback for players who never see the fall (they never cross that bridge, fast travel, start
	// elsewhere, or a landscape mod changed the spot): his body, with everything he carries, comes out of
	// an orange portal in front of the player instead. Asked for by the F1 menu button, or every game by
	// the INI setting SkipOhnielFall. Waits until it is safe to do (see ReadyToDeliver in Ohniel.cpp).
	// Only ever happens once, by the same "still in the holding cell?" check as the fall.
	void RequestDelivery();  // main thread (the menu sends it as an SKSE task)

	// For the menu, which draws on the render thread.
	enum class Status
	{
		kNoGame,       // no game loaded yet (or loading)
		kUnavailable,  // records missing
		kWaiting,      // still in the holding cell: the fall (or a delivery) has not happened
		kRequested,    // delivery asked for, waiting for a safe moment
		kHappened      // fallen or delivered in this playthrough
	};
	Status GetStatus();
}
