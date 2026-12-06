#include "Boots.h"

#include "FallKills.h"

#include "Settings.h"
#include "portal/math.h"

namespace ps::Boots
{
	namespace
	{
		constexpr auto kPluginFile = "PortalSpheres.esp"sv;
		// Local FormIDs in PortalSpheres.esp (ESL range). Keep in sync with esp-yaml/.
		constexpr RE::FormID kPerkId = 0x808;    // PERK PS_LongFallBootsPerk
		constexpr RE::FormID kEffectId = 0x809;  // MGEF PS_LongFallBootsEffect
		constexpr RE::FormID kEnchId = 0x80A;    // ENCH PS_LongFallBootsEnchantment
		constexpr RE::FormID kArmorId = 0x80B;   // ARMO PS_LongFallBoots

		constexpr auto kFallEntry = RE::BGSEntryPoint::ENTRY_POINT::kModFallingDamage;  // 58, as vanilla Cushioned

		constexpr float  kMinLoggedDrop = 210.0f;  // game units (3 m); smaller landings are not logged
		constexpr double kLogDelay = 0.3;          // s after landing before health is read back

		RE::BGSPerk*                            g_perk{ nullptr };
		RE::EffectSetting*                      g_effect{ nullptr };
		RE::EnchantmentItem*                    g_ench{ nullptr };
		RE::BGSEntryPointFunctionDataOneValue*  g_value{ nullptr };  // the perk entry's multiplier
		bool                                    g_canProbe{ false };  // engine entry-point table matches the 1-argument call

		double Now()
		{
			using namespace std::chrono;
			return duration<double>(steady_clock::now().time_since_epoch()).count();
		}

		// The factor the engine itself applies to this actor's fall damage, from its own entry-point
		// evaluator (all of the actor's perks, e.g. Cushioned too). nullopt when it can't be asked.
		std::optional<float> EngineFallFactor(RE::Actor* a)
		{
			if (!g_canProbe || !a) {
				return std::nullopt;
			}
			float value = 1.0f;
			RE::BGSEntryPoint::HandleEntryPoint(kFallEntry, a, &value);
			return value;
		}

		bool Wears(RE::Actor* a)
		{
			auto* mt = a && g_effect ? a->AsMagicTarget() : nullptr;
			return mt && mt->HasMagicEffect(g_effect);
		}

		// ---- Fall watch (Debug) ---------------------------------------------------------------
		// Per actor: airborne = character controller without the support flag (the false OnGround
		// after a teleport has no support either, see Portals::UpdateFlights). The engine resets
		// fallStartHeight on landing, so the value from the last airborne frame is kept.
		struct Watch
		{
			bool   airborne{ false };
			float  fallStart{ 0.0f };   // cc->fallStartHeight, game units on 1.7.104
			float  apex{ 0.0f };        // highest z seen while airborne
			float  healthAir{ 0.0f };   // health on the last airborne frame
			bool   pending{ false };
			bool   teleported{ false };      // went through a portal during (or just before) this fall
			bool   justTeleported{ false };  // set by NotifyTeleport, consumed on the next Track
			double teleportTime{ -100.0 };
			bool   pendingTeleported{ false };
			double landedAt{ 0.0 };
			float  landZ{ 0.0f };
			bool   seen{ false };
		};
		std::unordered_map<RE::FormID, Watch> g_watch;

		void Track(RE::Actor* a, double now)
		{
			auto* cc = a ? a->GetCharController() : nullptr;
			if (!cc || !a->Is3DLoaded()) {
				return;
			}
			auto&       w = g_watch[a->GetFormID()];
			const float z = a->GetPosition().z;
			const bool  jumped = std::exchange(w.justTeleported, false);
			const float health = a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
			const bool  supported = cc->flags.all(RE::CHARACTER_FLAGS::kSupport);
			w.seen = true;
			if (!supported) {
				if (!w.airborne) {
					w.airborne = true;
					w.teleported = now - w.teleportTime < 0.5;  // walked into a sphere and came out airborne
					w.apex = z;
				}
				if (jumped) {  // portal exit mid-fall: the height before it no longer counts
					w.teleported = true;
					w.apex = z;
				}
				w.apex = std::max(w.apex, z);
				w.fallStart = cc->fallStartHeight;
				w.healthAir = health;
			} else if (w.airborne) {
				w.airborne = false;
				if (w.apex - z >= kMinLoggedDrop) {
					w.pending = true;
					w.pendingTeleported = w.teleported;
					w.landedAt = now;
					w.landZ = z;
				}
				w.teleported = false;
			}
			if (w.pending && now - w.landedAt >= kLogDelay) {
				w.pending = false;
				const float drop = w.fallStart - w.landZ;
				logger::info("[fall] {:08X} '{}' landed{}: drop {:.1f} m below the engine's fall start, apex {:.1f} m above landing; health {:.1f} -> {:.1f} ({:+.1f}){}; {}",
					a->GetFormID(), a->GetDisplayFullName() ? a->GetDisplayFullName() : "", w.pendingTeleported ? " after a portal exit" : "", drop / Settings::kUnitsPerMeter,
					(w.apex - w.landZ) / Settings::kUnitsPerMeter, w.healthAir, health, health - w.healthAir, a->IsDead() ? " DEAD" : "", Describe(a));
			}
		}
	}

	void NotifyTeleport(RE::Actor* a_actor)
	{
		FallKills::Mark(a_actor);  // Conjuration XP if it dies from the fall (independent of Debug)
		if (a_actor && Settings::Get().debug) {
			auto& w = g_watch[a_actor->GetFormID()];
			w.justTeleported = true;
			w.teleportTime = Now();
		}
	}

	void LoadForms()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		g_perk = dh->LookupForm<RE::BGSPerk>(kPerkId, kPluginFile);
		g_effect = dh->LookupForm<RE::EffectSetting>(kEffectId, kPluginFile);
		g_ench = dh->LookupForm<RE::EnchantmentItem>(kEnchId, kPluginFile);
		const auto* armor = dh->LookupForm<RE::TESObjectARMO>(kArmorId, kPluginFile);
		g_value = nullptr;
		if (g_perk) {
			for (auto* entry : g_perk->perkEntries) {
				if (!entry || entry->GetType() != RE::PERK_ENTRY_TYPE::kEntryPoint) {
					continue;
				}
				auto* ep = static_cast<RE::BGSEntryPointPerkEntry*>(entry);
				if (ep->entryData.entryPoint.get() == kFallEntry && ep->functionData &&
					ep->functionData->GetType() == RE::BGSEntryPointFunctionData::ENTRY_POINT_FUNCTION_DATA::kOneValue) {
					g_value = static_cast<RE::BGSEntryPointFunctionDataOneValue*>(ep->functionData);
				}
			}
		}
		if (!g_perk || !g_effect || !g_ench || !armor || !g_value) {
			logger::warn("Long Fall Boots records missing or changed in {} (perk {}, effect {}, enchantment {}, boots {}, entry {}); "
			             "the INI reduction can't be applied",
				kPluginFile, g_perk != nullptr, g_effect != nullptr, g_ench != nullptr, armor != nullptr, g_value != nullptr);
		} else {
			logger::info("Long Fall Boots: boots {:08X}, perk {:08X} (Mod Falling Damage, ESP value x{:.2f})", armor->GetFormID(), g_perk->GetFormID(),
				g_value->data);
		}

		// The engine's own entry-point table: confirms index 58 is the falling-damage entry on this
		// runtime, and that it takes only the perk owner (so the debug probe call is well-formed).
		if (const auto* info = RE::BGSEntryPoint::GetEntryPoint(kFallEntry)) {
			g_canProbe = info->parameters.count == 1;
			logger::info("engine entry point {}: '{}', {} parameter(s){}", static_cast<int>(kFallEntry), info->name ? info->name : "?",
				info->parameters.count, g_canProbe ? "" : " -- unexpected, debug fall factor disabled");
		}
		ApplySettings();
	}

	void ApplySettings()
	{
		const float pct = Settings::Get().longFallReduction;
		const float mult = portal::FallDamageMultiplier(pct);
		if (g_value) {
			g_value->data = mult;  // read by the engine on every landing, so this applies at once
		}
		// The enchantment's magnitude only feeds the item card ("reduced by <mag>%"). Boots already
		// worn keep showing the old number in Active Effects until re-equipped; the damage is right.
		if (g_ench && !g_ench->effects.empty() && g_ench->effects[0]) {
			g_ench->effects[0]->effectItem.magnitude = std::round(pct);
		}
		if (g_value) {
			logger::info("Long Fall Boots: fall damage x{:.2f} while worn ({:.0f}% reduction)", mult, pct);
		}
	}

	std::string Describe(RE::Actor* a)
	{
		// Log arguments are evaluated even when info is filtered out, so do nothing without Debug:
		// the engine probe below then never runs in normal play.
		if (!Settings::Get().debug) {
			return {};
		}
		if (!g_effect) {
			return "Long Fall Boots: records not loaded";
		}
		const auto f = EngineFallFactor(a);
		return std::format("Long Fall Boots {}, engine fall damage factor {}", Wears(a) ? "WORN" : "not worn", f ? std::format("x{:.2f}", *f) : "n/a");
	}

	void OnFrame()
	{
		if (!Settings::Get().debug) {
			g_watch.clear();
			return;
		}
		const double now = Now();
		for (auto& [id, w] : g_watch) {
			w.seen = false;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		Track(player, now);
		if (auto* pl = RE::ProcessLists::GetSingleton()) {
			pl->ForEachHighActor([&](RE::Actor* a) {
				if (a && a != player) {
					Track(a, now);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}
		std::erase_if(g_watch, [](const auto& kv) { return !kv.second.seen; });
	}
}
