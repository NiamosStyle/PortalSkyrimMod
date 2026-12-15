#include "Hooks.h"

#include "Portals.h"
#include "HookOwner.h"
#include "Settings.h"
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

		std::uintptr_t               g_skillExpAddr = 0;  // AddSkillExperience, once our hook is in
		std::array<std::uint8_t, 16> g_skillExpBytes{};   // its first bytes right after hooking (our jump)

		void InstallAddSkillExperience()
		{
			if (const auto st = MH_Initialize(); st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
				logger::error("[xp] MH_Initialize failed: {}", MH_StatusToString(st));
				return;
			}
			const auto addr = REL::Relocation<std::uintptr_t>{ RELOCATION_ID(39413, 40488) }.address();
			if (const auto* p = reinterpret_cast<const std::uint8_t*>(addr); p[0] == 0xE9 || p[0] == 0xEB || (p[0] == 0xFF && p[1] == 0x25)) {
				// Another mod got here first. MinHook builds on top of a jump safely, so we still hook; the log says who.
				logger::warn("[xp] AddSkillExperience is already patched by another mod? found {}; hooking on top of it",
					HookOwner::Describe(addr));
			}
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
			g_skillExpAddr = addr;
			std::memcpy(g_skillExpBytes.data(), reinterpret_cast<const void*>(addr), g_skillExpBytes.size());
		}

		template <class T>
		void WriteVfunc(REL::VariantID a_vtable, const char* a_name)
		{
			REL::Relocation<std::uintptr_t> vtbl{ a_vtable };
			T::func = vtbl.write_vfunc(T::idx, T::thunk);
			logger::info("hooked {} vfunc {:#x}", a_name, T::idx);
		}
	}

	namespace
	{
		std::uintptr_t g_useSkillThunk = 0;
		bool           g_skillHooksChecked = false;
	}

	void CheckSkillHooks()
	{
		if (g_skillHooksChecked) {
			return;
		}
		g_skillHooksChecked = true;
		if (!g_skillExpAddr && !g_useSkillThunk) {
			return;  // NoSkills (or the hook failed, already logged): nothing of ours to check
		}
		bool ok = true;
		if (g_skillExpAddr && std::memcmp(reinterpret_cast<const void*>(g_skillExpAddr), g_skillExpBytes.data(), g_skillExpBytes.size()) != 0) {
			ok = false;
			logger::warn("[xp] AddSkillExperience was patched again AFTER Portal Spheres: found {}. If the game crashes when a skill "
						 "levels up, that mod and Portal Spheres are the likely clash.",
				HookOwner::Describe(g_skillExpAddr));
		}
		if (g_useSkillThunk) {
			REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
			const auto                      now = reinterpret_cast<const std::uintptr_t*>(vtbl.address())[UseSkill::idx];
			if (now != g_useSkillThunk) {
				ok = false;
				logger::warn("[xp] PlayerCharacter::UseSkill was replaced AFTER Portal Spheres, by {}. If the game crashes when a "
							 "skill levels up, that mod and Portal Spheres are the likely clash.",
					HookOwner::ModuleOf(now));
			}
		}
		if (ok) {
			logger::info("[xp] skill XP hooks are still ours after loading (AddSkillExperience, UseSkill)");
		}
	}

	void Install()
	{
		WriteVfunc<PlayerUpdate>(RE::VTABLE_PlayerCharacter[0], "PlayerCharacter::Update");
		WriteVfunc<ProjectileUpdate<MissileTag>>(RE::VTABLE_MissileProjectile[0], "MissileProjectile::UpdateImpl");
		WriteVfunc<ProjectileUpdate<ArrowTag>>(RE::VTABLE_ArrowProjectile[0], "ArrowProjectile::UpdateImpl");
		WriteVfunc<TraceUpdate<FlameTag>>(RE::VTABLE_FlameProjectile[0], "FlameProjectile::UpdateImpl");
		WriteVfunc<TraceUpdate<BeamTag>>(RE::VTABLE_BeamProjectile[0], "BeamProjectile::UpdateImpl");
		if (Settings::Get().noSkills) {
			logger::warn("[xp] NoSkills = true: skill XP hooks NOT installed (UseSkill, AddSkillExperience); Portal Spheres grants no XP");
			return;
		}
		WriteVfunc<UseSkill>(RE::VTABLE_PlayerCharacter[0], "PlayerCharacter::UseSkill");
		InstallAddSkillExperience();
		g_useSkillThunk = reinterpret_cast<std::uintptr_t>(&UseSkill::thunk);
	}
}
