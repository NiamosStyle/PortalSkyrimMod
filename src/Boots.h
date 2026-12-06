#pragma once

namespace ps::Boots
{
	// Long Fall Boots (PortalSpheres.esp 0x808-0x80B). The fall damage reduction itself is pure
	// records -- ARMO -> constant ENCH -> MGEF "Perk to Apply" -> PERK with the vanilla entry point
	// "Mod Falling Damage" (Multiply Value), the mechanism of the Heavy Armor perk Cushioned -- so
	// the engine applies it on every landing, portal flights included. The plugin only:
	//   * pushes the INI/menu percentage into the perk entry and the enchantment's magnitude;
	//   * with Debug on, logs each landing of a tracked actor: drop, health before/after, and the
	//     factor the engine's own entry-point evaluator returns for that actor.
	// All functions run on the main thread.

	void LoadForms();      // kDataLoaded. Missing records only disable the boots, never the portals.
	void ApplySettings();  // Settings::longFallReduction -> perk entry value + enchantment magnitude
	void OnFrame();        // Debug only: fall watch (see Boots.cpp)
	void NotifyTeleport(RE::Actor* a_actor);  // Portals: this actor just went through a sphere (fall watch restarts its apex)

	// "Long Fall Boots: x0.25 (worn)" style summary for log lines about an actor.
	[[nodiscard]] std::string Describe(RE::Actor* a_actor);
}
