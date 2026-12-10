#include "Hooks.h"

#include "Portals.h"
#include "Spot.h"
#include "Ward.h"

#include <MinHook.h>
#include <intrin.h>

namespace ps::Hooks
{
	namespace
	{
		struct PlayerUpdate
		{
			static void thunk(RE::PlayerCharacter* a_this, float a_delta)
			{
				func(a_this, a_delta);
				Ward::Get().OnPlayerUpdate(a_this);  // first: where the ward is this frame
				Portals::Get().OnFrame();
			}
			static inline REL::Relocation<decltype(thunk)> func;
			static constexpr std::size_t                   idx = 0xAD;  // Actor::Update, SE/AE
		};

		// One instantiation per projectile class: each vtable gets its own original pointer. Reflection
		// Ward tests BEFORE the original update (impacts are processed inside it) and again after it;
		// the portals' transit test runs last.
		template <class Tag>
		struct ProjectileUpdate
		{
			static void thunk(RE::Projectile* a_this, float a_delta)
			{
				auto& ward = Ward::Get();
				ward.BeforeProjectileUpdate(a_this, a_delta, Tag::kArrow);
				const RE::NiPoint3 before = a_this->GetPosition();
				func(a_this, a_delta);
				ward.AfterProjectileUpdate(a_this, before, Tag::kArrow);
				Portals::Get().AfterProjectileUpdate(a_this, before);
			}
			static inline REL::Relocation<decltype(thunk)> func;
			static constexpr std::size_t                   idx = 0xAB;  // Projectile::UpdateImpl, SE/AE
		};
		// Flame and Beam projectiles: test tracing only (docs/WARD_BEAMS.md "Test harness"). The engine
		// absorbs them at the ward; nothing here changes them.
		template <class Tag>
		struct TraceUpdate
		{
			static void thunk(RE::Projectile* a_this, float a_delta)
			{
				Ward::Get().PrepareEchoProjectile(a_this);  // before the update: the echo must never hit the player
				func(a_this, a_delta);
				Ward::Get().TraceProjectile(a_this, Tag::kName);
			}
			static inline REL::Relocation<decltype(thunk)> func;
			static constexpr std::size_t                   idx = 0xAB;  // Projectile::UpdateImpl, SE/AE
		};
		struct FlameTag
		{
			static constexpr const char* kName = "flame";
		};
		struct BeamTag
		{
			static constexpr const char* kName = "beam";
		};
		struct MissileTag
		{
			static constexpr bool kArrow = false;
		};
		struct ArrowTag
		{
			static constexpr bool kArrow = true;
		};

		// Skill XP (Ward::FilterSkillXP drops the Destruction XP of missiles the ward sent back). Both entry points: the
		// engine's magic-hit XP arrives through UseSkill, which calls AddSkillExperience (measured 2026-11-28).
		struct UseSkill
		{
			static void thunk(RE::PlayerCharacter* a_this, RE::ActorValue a_av, float a_points, RE::TESForm* a_object)
			{
				if (Spot::HoldCastXP(a_av, a_points, a_object)) {
					return;
				}
				if (Ward::Get().FilterSkillXP("UseSkill", a_av, a_points, a_object, _ReturnAddress())) {
					return;
				}
				func(a_this, a_av, a_points, a_object);
			}
			static inline REL::Relocation<decltype(thunk)> func;
			static constexpr std::size_t                   idx = 0xF7;  // Actor::UseSkill, SE/AE
		};

		using AddSkillExperience_t = void (*)(RE::PlayerCharacter*, RE::ActorValue, float, RE::TESForm*, std::uint32_t);
		AddSkillExperience_t g_origAddSkillExperience = nullptr;
		void Hook_AddSkillExperience(RE::PlayerCharacter* a_this, RE::ActorValue a_av, float a_points, RE::TESForm* a_object, std::uint32_t a_action)
		{
			if (Ward::Get().FilterSkillXP("AddSkillExperience", a_av, a_points, a_object, _ReturnAddress())) {
				return;
			}
			g_origAddSkillExperience(a_this, a_av, a_points, a_object, a_action);
		}

		void InstallAddSkillExperience()
		{
			if (const auto st = MH_Initialize(); st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
				logger::error("[xp] MH_Initialize failed: {}", MH_StatusToString(st));
				return;
			}
			const auto addr = REL::Relocation<std::uintptr_t>{ RELOCATION_ID(39413, 40488) }.address();
			if (const auto st = MH_CreateHook(reinterpret_cast<void*>(addr), reinterpret_cast<void*>(&Hook_AddSkillExperience),
					reinterpret_cast<void**>(&g_origAddSkillExperience));
				st != MH_OK) {
				logger::error("[xp] AddSkillExperience: MH_CreateHook failed: {}", MH_StatusToString(st));
				return;
			}
			if (const auto st = MH_EnableHook(reinterpret_cast<void*>(addr)); st != MH_OK) {
				logger::error("[xp] AddSkillExperience: MH_EnableHook failed: {}", MH_StatusToString(st));
				return;
			}
			logger::info("hooked PlayerCharacter::AddSkillExperience at {:#x}", addr);
		}

		template <class T>
		void WriteVfunc(REL::VariantID a_vtable, const char* a_name)
		{
			REL::Relocation<std::uintptr_t> vtbl{ a_vtable };
			T::func = vtbl.write_vfunc(T::idx, T::thunk);
			logger::info("hooked {} vfunc {:#x}", a_name, T::idx);
		}
	}

	void Install()
	{
		WriteVfunc<PlayerUpdate>(RE::VTABLE_PlayerCharacter[0], "PlayerCharacter::Update");
		WriteVfunc<ProjectileUpdate<MissileTag>>(RE::VTABLE_MissileProjectile[0], "MissileProjectile::UpdateImpl");
		WriteVfunc<ProjectileUpdate<ArrowTag>>(RE::VTABLE_ArrowProjectile[0], "ArrowProjectile::UpdateImpl");
		WriteVfunc<TraceUpdate<FlameTag>>(RE::VTABLE_FlameProjectile[0], "FlameProjectile::UpdateImpl");
		WriteVfunc<TraceUpdate<BeamTag>>(RE::VTABLE_BeamProjectile[0], "BeamProjectile::UpdateImpl");
		WriteVfunc<UseSkill>(RE::VTABLE_PlayerCharacter[0], "PlayerCharacter::UseSkill");
		InstallAddSkillExperience();
	}
}
