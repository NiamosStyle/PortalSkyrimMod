#pragma once

namespace ps::PocketLedger
{
	// A record of what the Portal Cache chest should hold, so a silent loss gets noticed.
	//
	// The chest's contents only change legitimately while the player has it open, so the ledger is
	// re-recorded each time that menu closes and checked against the chest:
	//   - after every game load
	//   - each time the power is cast, before the chest opens
	// Anything missing is reported with a message box, a warning in PortalSpheres.log, and a line in
	// PortalSpheres_PocketLosses.txt (append-only, next to the log; that log is replaced every launch).
	// Detect and report only: nothing is put back (user's choice, 2026-11-23).
	//
	// The ledger is stored in the SKSE co-save, so it always matches its own save. Each recording also
	// writes PortalSpheres_PocketDimension.txt, a readable list of the contents.

	void Install();                            // SKSEPluginLoad: co-save callbacks
	void SetChest(RE::TESObjectREFR* a_chest); // Spot::LoadForms (null when the record is missing)
	void OnGameLoaded();                       // kPostLoadGame (main thread)
	void BeforeOpen();                         // the power was cast: check, then expect the menu
	void OnContainerMenuClosed();              // main thread; records only after BeforeOpen
}
