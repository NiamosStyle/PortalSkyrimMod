#pragma once

#include "portal/math.h"

namespace ps::Ray
{
	struct Hit
	{
		bool              hit{ false };
		portal::Vec3      point;
		portal::Vec3      normal;
		RE::TESObjectREFR* ref{ nullptr };  // the reference that owns the hit collidable, when there is one
		RE::COL_LAYER      layer{ RE::COL_LAYER::kUnidentified };  // the hit collidable's own layer (for logs)
	};

	// Havok ray through a_cell's world on the given collision layer, skipping a_ignore's own body.
	// kItemPick is the layer the crosshair's activation pick uses (doors, containers, items, bodies;
	// walls block it); kLOS is the line-of-sight layer the portal bolts use.
	// a_bodyZone: also skip any hit inside a_ignore's standing space (the default; catches body parts the system
	// group misses). Off for Map Portal's arrival (2026-12-03): the player stands half inside a rock there, the rock's
	// top is inside that space, and every retry landed in it again until the attempts ran out ("ground not found").
	Hit Cast(RE::TESObjectCELL* a_cell, const portal::Vec3& a_from, const portal::Vec3& a_to, RE::Actor* a_ignore, RE::COL_LAYER a_layer,
		bool a_bodyZone = true);

	// Camera position and look direction (first or third person). False when there is no camera.
	bool Camera(portal::Vec3& a_pos, portal::Vec3& a_dir);

	inline portal::Vec3 ToVec(const RE::NiPoint3& p) { return { p.x, p.y, p.z }; }
	inline RE::NiPoint3 ToNi(const portal::Vec3& v) { return { v.x, v.y, v.z }; }
}
