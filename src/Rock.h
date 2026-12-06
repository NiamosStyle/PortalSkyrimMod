#pragma once

namespace ps::Rock
{
	// Falling Stone (PortalSpheres.esp 0x867-0x86B). A hostile Target Actor bolt: when it lands on an actor,
	// a small blue portal opens above them and a stone falls out of it.
	//
	// Vanilla analogue: the rock traps (TrapFallingRockLg01). The stone is the trap's own mesh and Havok
	// body, held in the air (keyframed) and then released (dynamic), the way PhysicsTrap.fireTrap does it.
	// The damage is NOT the trap's: measured in game 2026-10-19, the vanilla rock's damage swung from
	// ~4 (a soldier) to ~190 (a horse) because every contact re-applies it, so the stone is a plain
	// activator with no trap script and the plugin deals the damage once, if the stone comes down on the
	// target (a target that walks out from under it is missed and earns nothing).
	//
	//   cast event      remembers the cast; no landing within a couple of seconds = a missed bolt, refunded
	//   effect landed   opens the portal, spawns and holds the stone
	//   OnFrame         releases it, watches it fall, hits once, deletes it
	//
	// Main thread only (the sinks in Spot.cpp hand over through the task queue).

	void LoadForms();  // kDataLoaded
	void OnFrame();    // main thread, from Portals::OnFrame; also records the player's casting hands for WasDualCast
	void Reset();      // kPreLoadGame: forget pending work without touching references

	[[nodiscard]] bool IsSpell(RE::FormID a_spell);
	[[nodiscard]] bool IsEffect(RE::FormID a_effect);

	[[nodiscard]] float DualFactor();         // fMagicDualCastingEffectivenessBase (2.2); Exile uses it too
	[[nodiscard]] bool WasDualCast(RE::FormID a_spell);  // a_spell was released as a dual cast within the last 1.5 s (any thread)
	void OnCast(bool a_dual);                    // the player cast the spell (a_dual: dual cast, x fMagicDualCastingEffectivenessBase damage)
	void OnLanded(RE::ObjectRefHandle a_target);  // its bolt landed on an actor
}
