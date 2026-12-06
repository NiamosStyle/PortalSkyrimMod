#pragma once

#include "portal/math.h"

namespace ps::Fx
{
	// Portal-looking visuals for the powers: short-lived sphere references (the blue / orange / purple
	// portal NIFs) at any scale. Main thread only.

	enum class Kind
	{
		kBlue,  // full portal spheres (orb + dark disc)
		kOrange,
		kPurple,
		kDiscBlue,  // portal circles: the same summon-portal mesh with the orb hidden (dark disc,
		kDiscOrange,  // swirl lines, wisps), on a billboard so it always faces the camera
		kDiscPurple,
		kCount
	};

	void LoadForms();  // kDataLoaded
	void OnFrame();    // expire flashes (real time)
	void Clear();      // kPreLoadGame: forget without touching references (they don't survive a load)

	// A portal that opens at a_center for a_seconds (real time), then closes. a_scale is relative to
	// the full-size portal (Settings::visualScale).
	void Flash(Kind a_kind, const portal::Vec3& a_center, float a_scale, float a_seconds);

	// Interior cells are split into rooms (roombounds joined by portals at doorways); each object's 3D
	// is filed under the room it was placed in, and a room's objects are drawn only when the engine
	// thinks that room is in view. A preview that moves would stay filed under its first room: in game
	// the rune preview spawned through a doorway, was filed under the next room, and vanished for good
	// once swept back into the player's room (filed under 'Portal Shared Geometry', which is drawn from
	// every room, the same preview was fine). This keeps a moving object under that shared node.
	// No-op outdoors, or before its 3D loads. Main thread.
	// NOT CALLED: in game (2026-10-16) a preview re-parented this way was never drawn again, anywhere.
	// Attaching by hand does not register the object with the engine's room/portal draw lists. Kept
	// only as a record of what was tried; see docs/HANDOFF.md.
	void KeepDrawn(RE::TESObjectREFR* a_ref);

	// A sphere that follows a point every frame (aim previews).
	class Ghost
	{
	public:
		void Show(Kind a_kind, const portal::Vec3& a_center, float a_scale);  // creates it on first use
		void Hide();
		// Out of sight but kept (a rune preview over open air): parked far below a_below; Show brings it
		// back. Cheaper than Hide + Show when the crosshair flickers on and off a surface every frame.
		// (Culling the root node instead hid it for good in game: clearing the flag never showed it again.)
		void Conceal(const portal::Vec3& a_below);
		[[nodiscard]] bool Shown() const { return static_cast<bool>(_ref); }
		[[nodiscard]] RE::TESObjectREFRPtr Ref() const { return _ref.get(); }

	private:
		RE::ObjectRefHandle _ref;
		float               _scale{ 1.0f };
	};

	// Moves a placed sphere reference so its orb is centred on a_center: the reference AND its loaded
	// 3D (SetPosition alone left the model behind in game).
	void MoveOrb(RE::TESObjectREFR* a_ref, const portal::Vec3& a_center, float a_scale);
}
