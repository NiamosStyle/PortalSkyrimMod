#include "Roleplay.h"

#include "Settings.h"

namespace ps::Roleplay
{
	namespace
	{
		using namespace std::literals;

		constexpr auto       kPluginFile = "PortalSpheres.esp"sv;
		constexpr RE::FormID kSpotsSpell = 0x88E;     // PS_ImmersiveSpots (Ability)
		constexpr RE::FormID kSicknessSpell = 0x890;  // PS_ImmersiveSickness (Disease)
		constexpr RE::FormID kSicknessEffect = 0x88F;
		constexpr RE::FormID kHollowEffect = 0x820;   // PS_HollowBodyEffect
		constexpr RE::FormID kReachEffect = 0x814;    // PS_ReachThroughEffect

		RE::SpellItem*       g_spots{ nullptr };
		RE::SpellItem*       g_sickness{ nullptr };
		RE::EffectSetting*   g_sicknessFx{ nullptr };
		RE::EffectSetting*   g_hollowFx{ nullptr };
		RE::TESEffectShader* g_hollowShader{ nullptr };  // Hollow Body's own hit shader, as loaded from the ESP
		RE::EffectSetting*   g_reachFx{ nullptr };
		float                g_reachSkillMult{ 1.0f };   // Reach Through's skill usage multiplier, as loaded
		std::atomic_bool     g_pending{ false };

		bool Ready() { return g_spots && g_sickness && g_sicknessFx; }

		bool Loading()
		{
			auto* ui = RE::UI::GetSingleton();
			return !ui || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME);
		}

		// A cure removes the disease spell and its effect. Anything else that only ends the effect would leave
		// the spell in the list with nothing active, so that counts as missing too.
		bool HasSickness(RE::PlayerCharacter* a_player)
		{
			auto* target = a_player->AsMagicTarget();
			return a_player->HasSpell(g_sickness) && target && target->HasMagicEffect(g_sicknessFx);
		}

		class CureWatch final : public RE::BSTEventSink<RE::TESActiveEffectApplyRemoveEvent>
		{
		public:
			static CureWatch* Get()
			{
				static CureWatch s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESActiveEffectApplyRemoveEvent* a_event,
				RE::BSTEventSource<RE::TESActiveEffectApplyRemoveEvent>*) override
			{
				// Cheap filter only: any effect ending on the player while the setting is on queues one check.
				if (a_event && !a_event->isApplied && a_event->target && a_event->target->IsPlayerRef() && Settings::Get().immersiveRoleplay &&
					!g_pending.exchange(true)) {
					SKSE::GetTaskInterface()->AddTask([]() {
						g_pending = false;
						Apply();
					});
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void LoadForms()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		g_spots = dh->LookupForm<RE::SpellItem>(kSpotsSpell, kPluginFile);
		g_sickness = dh->LookupForm<RE::SpellItem>(kSicknessSpell, kPluginFile);
		g_sicknessFx = dh->LookupForm<RE::EffectSetting>(kSicknessEffect, kPluginFile);
		g_hollowFx = dh->LookupForm<RE::EffectSetting>(kHollowEffect, kPluginFile);
		g_hollowShader = g_hollowFx ? g_hollowFx->data.effectShader : nullptr;
		g_reachFx = dh->LookupForm<RE::EffectSetting>(kReachEffect, kPluginFile);
		g_reachSkillMult = g_reachFx ? g_reachFx->data.skillUsageMult : 1.0f;
		if (!Ready()) {
			logger::warn("[roleplay] records missing (88E/88F/890); Immersive Roleplay is off");
		}
	}

	void Install()
	{
		if (Ready()) {
			RE::ScriptEventSourceHolder::GetSingleton()->AddEventSink<RE::TESActiveEffectApplyRemoveEvent>(CureWatch::Get());
		}
	}

	void Apply()
	{
		if (!Ready()) {
			return;
		}
		const bool on = Settings::Get().immersiveRoleplay;
		if (g_hollowFx) {
			g_hollowFx->data.effectShader = on ? nullptr : g_hollowShader;  // memory only; the ESP is untouched
		}
		if (g_reachFx) {
			g_reachFx->data.skillUsageMult = on ? 0.0f : g_reachSkillMult;  // Reach Through gives no Conjuration XP
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || Loading()) {
			return;  // kPostLoadGame / kNewGame call this again once the game is up
		}
		if (on) {
			if (!player->HasSpell(g_spots)) {
				player->AddSpell(g_spots);
				logger::info("[roleplay] Spot Form added");
			}
			if (!HasSickness(player)) {
				const bool cured = player->HasSpell(g_sickness);
				if (cured) {
					player->RemoveSpell(g_sickness);  // spell still listed but its effect gone: start it again
				}
				player->AddSpell(g_sickness);
				logger::info("[roleplay] Spot Sickness {}", cured ? "restarted" : "added (new, or given back after a cure)");
			}
		} else {
			if (player->HasSpell(g_spots)) {
				player->RemoveSpell(g_spots);
				logger::info("[roleplay] Spot Form removed");
			}
			if (player->HasSpell(g_sickness)) {
				player->RemoveSpell(g_sickness);
				logger::info("[roleplay] Spot Sickness removed");
			}
		}
	}
}
