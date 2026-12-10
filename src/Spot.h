#pragma once

namespace ps::Spot
{
	// The Spot-style powers (PortalSpheres.esp 0x810-0x844). Each spell is a Script-archetype effect
	// with no script; the plugin reacts to the cast (TESSpellCastEvent) or to the effect landing on a
	// target (TESMagicEffectApplyEvent), and does the work with the engine's own mechanisms:
	//   Reach Through   lock -> Papyrus ObjectReference.Lock(false); owned locks raise the engine's
	//                   trespass alarm (the lockpicking crime), scaled by the Quick Hands entry point
	//   Long Reach      TESObjectREFR::ActivateRef by the player (theft is the engine's own)
	//   Pocket Dim.     a persistent chest in the mod's holding cell, activated remotely
	//   Disarm Portal   the vanilla Disarm archetype; the dropped weapon is moved to the caster
	//   Hollow Body     hook on the physical-hit call (ID 38627 +0x4A8, verified bytes): melee damage
	//                   to the player is zeroed and dealt to the attacker
	//   Exile           target MoveTo the Exile Mark (a persistent marker)
	//   Anchor/Recall   persistent marker MoveTo player / player MoveTo marker
	//   Map Portal      opens the map; the player's custom map marker becomes a gate's destination
	// The spell tomes are not sold or in random loot: they are found on one body (see the falling-body event).

	void LoadForms();  // kDataLoaded
	void Install();    // kDataLoaded: event sinks + the Hollow Body hook
	void OnFrame();    // main thread, from Portals::OnFrame
	void Reset();      // kPreLoadGame: forget pending work without touching references
	// From the UseSkill hook: true = the engine's cast XP of a spell that may still be refused is held
	// back (paid out ~1.5 s later unless the cast is refused; see "Cast XP waits for the outcome").
	bool HoldCastXP(RE::ActorValue a_skill, float a_points, RE::TESForm* a_object);
}
