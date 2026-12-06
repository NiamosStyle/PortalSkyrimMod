#include "Ray.h"

#include <xmmintrin.h>

namespace ps::Ray
{
	using portal::Vec3;

	namespace
	{
		Vec3 HkToVec(const RE::hkVector4& h)
		{
			alignas(16) float f[4];
			_mm_store_ps(f, h.quad);
			return { f[0], f[1], f[2] };
		}

		// The same body test as the portal bolts' ray: a hit inside the caster's capsule is their own body.
		bool InsideBody(RE::Actor* a_actor, const Vec3& a_point)
		{
			if (!a_actor) {
				return false;
			}
			const Vec3  feet = ToVec(a_actor->GetPosition());
			const float dx = a_point.x - feet.x;
			const float dy = a_point.y - feet.y;
			return dx * dx + dy * dy < 48.0f * 48.0f && a_point.z > feet.z - 10.0f && a_point.z < feet.z + a_actor->GetHeight() + 20.0f;
		}
	}

	Hit Cast(RE::TESObjectCELL* a_cell, const Vec3& a_from, const Vec3& a_to, RE::Actor* a_ignore, RE::COL_LAYER a_layer, bool a_bodyZone)
	{
		Hit   out;
		auto* world = a_cell ? a_cell->GetbhkWorld() : nullptr;
		if (!world) {
			return out;
		}
		std::uint32_t group = 0;
		if (auto* cc = a_ignore ? a_ignore->GetCharController() : nullptr) {
			RE::CFilter f;
			cc->GetCollisionFilterInfo(f);
			group = f.GetSystemGroup();
		}
		const float s = RE::bhkWorld::GetWorldScale();
		const Vec3  dir = portal::Normalized(a_to - a_from);
		Vec3        from = a_from;
		for (int attempt = 0; attempt < 4; ++attempt) {
			RE::bhkPickData pick;
			pick.rayInput.from = RE::hkVector4(from.x * s, from.y * s, from.z * s, 0.0f);
			pick.rayInput.to = RE::hkVector4(a_to.x * s, a_to.y * s, a_to.z * s, 0.0f);
			pick.ray = RE::hkVector4((a_to.x - from.x) * s, (a_to.y - from.y) * s, (a_to.z - from.z) * s, 0.0f);
			pick.rayInput.filterInfo.SetCollisionLayer(a_layer);
			if (group) {
				pick.rayInput.filterInfo.SetSystemGroup(group);
			}
			{
				RE::BSReadLockGuard lock(world->worldLock);
				world->PickObject(pick);
			}
			if (!pick.rayOutput.HasHit()) {
				return out;
			}
			const Vec3 point = from + (a_to - from) * pick.rayOutput.hitFraction;
			auto*      ref = RE::TESHavokUtilities::FindCollidableRef(*pick.rayOutput.rootCollidable);
			if ((a_ignore && ref == a_ignore) || (a_bodyZone && InsideBody(a_ignore, point))) {
				from = point + dir * 5.0f;  // own body: continue just past it
				if (portal::Dot(a_to - from, dir) <= 0.0f) {
					return out;
				}
				continue;
			}
			out.hit = true;
			out.point = point;
			out.normal = portal::Normalized(HkToVec(pick.rayOutput.normal), {});
			out.ref = ref;
			out.layer = pick.rayOutput.rootCollidable->GetCollisionLayer();
			return out;
		}
		return out;
	}

	bool Camera(Vec3& a_pos, Vec3& a_dir)
	{
		auto* cam = RE::PlayerCamera::GetSingleton();
		auto* root = cam ? cam->cameraRoot.get() : nullptr;
		if (!root) {
			return false;
		}
		a_pos = ToVec(root->world.translate);
		a_dir = portal::Normalized(ToVec(root->world.rotate.GetVectorY()));
		return true;
	}
}
