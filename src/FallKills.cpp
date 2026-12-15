#include "FallKills.h"

#include "Settings.h"

namespace ps::FallKills
{
	namespace
	{
		constexpr double kLinkWindow = 30.0;  // s a portal exit keeps an actor "portal-linked" (a long drop can take a while)
		constexpr double kLandWindow = 6.0;   // s after landing in which a no-killer death still counts as the fall (measured 2026-10-17: the death event came 2.0 s after a 63 m landing)

		double Now()
		{
			using namespace std::chrono;
			return duration<double>(steady_clock::now().time_since_epoch()).count();
		}

		struct Linked
		{
			double markedAt{ 0.0 };
			bool   airborne{ false };       // no support under it on the last frame
			double lastAirborne{ -100.0 };  // time of the last airborne frame (= the landing moment, +- a frame)
		};
		std::unordered_map<RE::FormID, Linked> g_linked;

		bool IsAirborne(RE::Actor* a)
		{
			auto* cc = a ? a->GetCharController() : nullptr;
			return cc && !cc->flags.all(RE::CHARACTER_FLAGS::kSupport);
		}

		class DeathSink final : public RE::BSTEventSink<RE::TESDeathEvent>
		{
		public:
			static DeathSink* Get()
			{
				static DeathSink s;
				return std::addressof(s);
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent* a_event, RE::BSTEventSource<RE::TESDeathEvent>*) override
			{
				if (!a_event || !a_event->dead) {  // dead == true is the death itself (false is the "dying" start)
					return RE::BSEventNotifyControl::kContinue;
				}
				auto* victim = a_event->actorDying ? a_event->actorDying->As<RE::Actor>() : nullptr;
				if (!victim || victim->IsPlayerRef()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto it = g_linked.find(victim->GetFormID());
				if (it == g_linked.end()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const Linked link = it->second;
				g_linked.erase(it);

				const auto& st = Settings::Get();
				const double now = Now();
				// No killer = environmental. Combined with "in the air, or just landed" that is the fall.
				const bool noKiller = !a_event->actorKiller || !a_event->actorKiller.get();
				const bool linked = now - link.markedAt <= kLinkWindow;
				const bool fell = IsAirborne(victim) || link.airborne || now - link.lastAirborne <= kLandWindow;
				const bool friendly = victim->IsPlayerTeammate();
				const float xp = st.noSkills ? 0.0f : st.fallKillXP + st.fallKillXPPerLevel * static_cast<float>(victim->GetLevel());

				logger::info("[fallkill] {:08X} '{}' died: noKiller {}, linked {} ({:.1f}s), fell {}, teammate {}, xp {:.1f}{}", victim->GetFormID(),
					victim->GetDisplayFullName() ? victim->GetDisplayFullName() : "", noKiller, linked, now - link.markedAt, fell, friendly, xp,
					(noKiller && linked && fell && !friendly && xp > 0.0f) ? " -> AWARDED" : " -> no award");

				if (noKiller && linked && fell && !friendly && xp > 0.0f) {
					if (auto* player = RE::PlayerCharacter::GetSingleton()) {
						player->AddSkillExperience(RE::ActorValue::kConjuration, xp);
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Install()
	{
		if (auto* src = RE::ScriptEventSourceHolder::GetSingleton()) {
			src->AddEventSink<RE::TESDeathEvent>(DeathSink::Get());
		}
	}

	void Reset()
	{
		g_linked.clear();
	}

	void Mark(RE::Actor* a)
	{
		if (!a || a->IsPlayerRef() || a->IsDead()) {
			return;
		}
		auto& l = g_linked[a->GetFormID()];
		l.markedAt = Now();
		l.airborne = false;  // the exit teleport reads as unsupported for a frame; the next OnFrame sets this properly
		l.lastAirborne = -100.0;
	}

	void OnFrame()
	{
		if (g_linked.empty()) {
			return;
		}
		const double now = Now();
		std::erase_if(g_linked, [&](auto& kv) {
			auto& l = kv.second;
			if (now - l.markedAt > kLinkWindow) {
				return true;
			}
			auto* a = RE::TESForm::LookupByID<RE::Actor>(kv.first);
			if (!a) {
				return true;  // unloaded
			}
			// A dead actor is NOT dropped here: the death event can land a frame later than the landing,
			// and the 30 s window prunes it anyway.
			if (a->Is3DLoaded()) {
				l.airborne = IsAirborne(a);
				if (l.airborne) {
					l.lastAirborne = now;
				}
			}
			return false;
		});
	}
}
