#include "Boots.h"
#include "FallKills.h"
#include "Focus.h"
#include "Fx.h"
#include "Hooks.h"
#include "Menu.h"
#include "Portals.h"
#include "Jail.h"
#include "Pursuit.h"
#include "Rock.h"
#include "Runes.h"
#include "Settings.h"
#include "Ohniel.h"
#include "PocketLedger.h"
#include "Roleplay.h"
#include "Spot.h"
#include "View.h"
#include "Ward.h"

namespace
{
	// A loading screen means a cell change through a door, fast travel, or a game load: spheres
	// do not survive any of them (v1 has no save persistence). The event arrives on the UI
	// thread, so it only raises a flag; the main-thread frame hook does the actual cleanup.
	class LoadingMenuWatcher : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static LoadingMenuWatcher* Get()
		{
			static LoadingMenuWatcher w;
			return &w;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			if (a_event && a_event->opening && a_event->menuName == RE::LoadingMenu::MENU_NAME) {
				ps::Portals::Get().RequestClear();
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPostLoad:
			ps::Menu::Register();  // every plugin is loaded now, including SKSEMenuFramework.dll
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			ps::FallKills::Install();  // death sink only; needs no records
			ps::Boots::LoadForms();  // independent of the portal records; only logs if they are missing
			if (ps::Portals::Get().LoadForms()) {
				ps::Hooks::Install();
				ps::View::Install();  // after the portal records: it only reads the placed spheres
				RE::UI::GetSingleton()->AddEventSink<RE::MenuOpenCloseEvent>(LoadingMenuWatcher::Get());
				ps::Fx::LoadForms();
				ps::Focus::LoadForms();
				ps::Focus::Install();
				ps::Spot::LoadForms();
				ps::Rock::LoadForms();
				ps::Ohniel::LoadForms();
				ps::Ward::Get().LoadForms();  // missing records only switch the ward off
				ps::Runes::ForBoth([](ps::Runes& r) { r.LoadForms(); });  // missing records only switch that pair off
				ps::Spot::Install();
				ps::Roleplay::LoadForms();
				ps::Roleplay::Install();
				ps::Roleplay::Apply();  // Hollow Body's shader only; no player yet
			}
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			ps::Focus::Cancel("loading a save");  // gives back time and controls before the load
			ps::FallKills::Reset();
			ps::Spot::Reset();
			ps::Rock::Reset();
			ps::Pursuit::Reset();
			ps::Jail::Reset();
			ps::Ohniel::Reset();
			ps::Fx::Clear();
			ps::Ward::Get().Reset();
			ps::Portals::Get().ResetWithoutTouching();
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			ps::Portals::Get().CleanupOrphans();
			ps::Pursuit::Snapshot("game loaded");
			ps::View::OnGameLoaded();  // says once on screen if see-through could not start
			ps::Hooks::CheckSkillHooks();  // logs a mod that patched our skill-XP hooks after us
			SKSE::GetTaskInterface()->AddTask([]() { ps::Roleplay::Apply(); });  // after the load settles
			if (a_msg->type == SKSE::MessagingInterface::kPostLoadGame) {
				SKSE::GetTaskInterface()->AddTask([]() { ps::PocketLedger::OnGameLoaded(); });  // after the load settles
			}
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse, { .logName = "PortalSpheres" });  // -> Documents/My Games/<game>/SKSE/PortalSpheres.log

	auto& settings = ps::Settings::Get();
	settings.Load();
	spdlog::set_level(settings.debug ? spdlog::level::info : spdlog::level::warn);
	spdlog::flush_on(settings.debug ? spdlog::level::info : spdlog::level::warn);

	logger::info("Portal Spheres loaded on runtime {}; MaxExitSpeed {} m/s, ReentryCooldown {} s, MaxRange {} m, SphereRadius {} m, VisualScale {}, "
	             "LongFallBootsReduction {}%",
		REL::Module::get().version().string(), settings.maxExitSpeed, settings.reentryCooldown, settings.maxRange, settings.sphereRadius,
		settings.visualScale, settings.longFallReduction);

	ps::PocketLedger::Install();  // co-save callbacks must be registered at plugin load

	if (!SKSE::GetMessagingInterface()->RegisterListener(OnMessage)) {
		logger::critical("could not register for SKSE messages");
		return false;
	}
	return true;
}
