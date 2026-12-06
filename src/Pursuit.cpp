#include "Pursuit.h"

namespace ps::Pursuit
{
	namespace
	{
		RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

		struct State
		{
			bool          valid{ false };
			bool          combat{ false };
			bool          yieldAttempted{ false };
			bool          escaping{ false };
			bool          servingJail{ false };
			bool          jailQueued{ false };
			bool          resistArrest{ false };
			std::int32_t  jailSentence{ 0 };
			std::int32_t  bountyTotal{ 0 };  // all factions, through the engine's own reader

			bool operator==(const State&) const = default;
		};
		State g_last;

		struct Trip
		{
			bool                 pending{ false };
			std::string          what;
			RE::NiPoint3         from;
			RE::TESWorldSpace*   fromWorld{};
			RE::TESObjectCELL*   fromCell{};
			int                  frames{ 0 };
		};
		Trip g_trip;
		constexpr int kTripFrames = 180;  // loaded frames after the trip before the arrival snapshot (~3 s)

		// Guards after the player, counted every kCountFrames (the guards' own state: the player's
		// HighProcessData::numberGuardsPursuing stayed 0 through whole guard fights, 2026-11-19).
		struct GuardCount
		{
			int  fighting{ 0 };  // combat target is the player
			int  alarmed{ 0 };   // on an alarm package (pursuing to arrest)
			bool operator==(const GuardCount&) const = default;
		};
		GuardCount    g_lastCount{ -1, -1 };
		int           g_countThrottle{ 0 };
		constexpr int kCountFrames = 30;

		GuardCount CountGuards(RE::PlayerCharacter* a_player)
		{
			GuardCount c{};
			if (auto* lists = RE::ProcessLists::GetSingleton()) {
				lists->ForAllActors([&](RE::Actor* a) {
					if (a && !a->IsDead() && a->IsGuard()) {
						const auto target = a->GetActorRuntimeData().currentCombatTarget.get();
						c.fighting += target && target.get() == a_player;
						c.alarmed += a->IsAlarmed();
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
			}
			return c;
		}

		// The crime-gold map's keys are the factions the player has a record with. Its values read 0 while the
		// engine reported a 25 bounty (2026-11-19), so the amounts come from GetCrimeGoldValue, not the map.
		std::int32_t BountyTotal(RE::PlayerCharacter* a_player)
		{
			std::int32_t total = 0;
			for (const auto& [faction, gold] : a_player->GetCrimeValue().crimeGoldMap) {
				total += faction ? a_player->GetCrimeGoldValue(faction) : 0;
			}
			return total;
		}

		State Read()
		{
			State s;
			auto* player = Player();
			if (!player) {
				return s;
			}
			s.valid = true;
			s.combat = player->IsInCombat();
			const auto& flags = player->GetPlayerFlags();
			s.yieldAttempted = flags.attemptedYieldInCurrentCombat;
			s.escaping = flags.escaping;
			s.servingJail = flags.servingJailTime;
			s.jailQueued = flags.goToJailQueued;
			auto& rt = player->GetPlayerRuntimeData();
			s.resistArrest = rt.resistArrestCrime != nullptr;
			s.jailSentence = rt.jailSentence;
			s.bountyTotal = BountyTotal(player);
			return s;
		}

		std::string Describe(const State& s)
		{
			return std::format("in combat {}, yield attempted {}, escaping jail {}, serving jail {}, jail queued {}, resist-arrest crime {}, jail sentence {}, bounty total {}",
				s.combat, s.yieldAttempted, s.escaping, s.servingJail, s.jailQueued, s.resistArrest, s.jailSentence, s.bountyTotal);
		}

		std::string Where(RE::TESWorldSpace* a_world, RE::TESObjectCELL* a_cell)
		{
			if (a_world) {
				return std::format("world {:08X} '{}'", a_world->GetFormID(), a_world->GetFormEditorID());
			}
			return std::format("interior {:08X} '{}'", a_cell ? a_cell->GetFormID() : 0, a_cell && a_cell->GetFullName() ? a_cell->GetFullName() : "");
		}
	}

	void Snapshot(std::string_view a_why)
	{
		auto* player = Player();
		if (!player) {
			return;
		}
		const State s = Read();
		logger::info("[pursuit] snapshot ({}): {}", a_why, Describe(s));
		for (const auto& [faction, gold] : player->GetCrimeValue().crimeGoldMap) {
			if (const auto bounty = faction ? player->GetCrimeGoldValue(faction) : 0; bounty != 0) {
				logger::info("[pursuit]   bounty {:08X} '{}': {}", faction->GetFormID(), faction->GetName(), bounty);
			}
		}
		// Every actor with a process (high, middle and low), so guards left behind in an unloaded-ish state show too.
		int count = 0;
		if (auto* lists = RE::ProcessLists::GetSingleton()) {
			lists->ForAllActors([&](RE::Actor* a) {
				if (!a || a->IsDead() || !a->IsGuard()) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const auto target = a->GetActorRuntimeData().currentCombatTarget.get();
				const bool onPlayer = target && target.get() == player;
				// Only guards actually after the player: "hostile" was true for every guard in the hold (24 of them).
				if (!onPlayer && !a->IsAlarmed()) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				++count;
				auto* high = a->GetHighProcess();
				const auto* pkg = a->GetCurrentPackage();
				logger::info("[pursuit]   guard {:08X} '{}': process {}, in combat {}, target is player {}, alarmed {}, package type {}, {}, distance {:.0f}", a->GetFormID(),
					a->GetDisplayFullName() ? a->GetDisplayFullName() : "", high ? "high" : (a->GetActorRuntimeData().currentProcess ? "middle/low" : "none"), a->IsInCombat(), onPlayer,
					a->IsAlarmed(), pkg ? static_cast<int>(pkg->packData.packType.get()) : -1, Where(a->GetWorldspace(), a->GetParentCell()), a->GetWorldspace() == player->GetWorldspace() ? a->GetPosition().GetDistance(player->GetPosition()) : -1.0f);
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}
		logger::info("[pursuit]   {} guard(s) fighting or pursuing the player, of all actors with a process", count);
	}

	void OnTrip(std::string_view a_what)
	{
		auto* player = Player();
		if (!player) {
			return;
		}
		g_trip = { .pending = true, .what = std::string(a_what), .from = player->GetPosition(), .fromWorld = player->GetWorldspace(), .fromCell = player->GetParentCell() };
		Snapshot(std::format("{}: before the trip, at {}", a_what, Where(g_trip.fromWorld, g_trip.fromCell)));
	}

	void OnFrame()
	{
		auto* player = Player();
		if (!player || !player->Is3DLoaded()) {
			return;
		}
		const State s = Read();
		if (s.valid && !(s == g_last)) {
			logger::info("[pursuit] changed: {}", Describe(s));
			g_last = s;
		}
		if (++g_countThrottle >= kCountFrames) {
			g_countThrottle = 0;
			const GuardCount c = CountGuards(player);
			if (!(c == g_lastCount)) {
				logger::info("[pursuit] guards with the player as combat target: {}, guards on an alarm package: {}", c.fighting, c.alarmed);
				g_lastCount = c;
			}
		}
		if (g_trip.pending && ++g_trip.frames >= kTripFrames) {
			g_trip.pending = false;
			auto*       world = player->GetWorldspace();
			const bool  sameWorld = world && world == g_trip.fromWorld;
			const float dist = sameWorld ? player->GetPosition().GetDistance(g_trip.from) : -1.0f;
			// The agreed rule (2026-11-19): far away = more than 10,000 units (~140 m), or a different worldspace.
			// Interiors (no worldspace) are logged as they are; the rule for them is still open.
			logger::info("[pursuit] {} arrived at {} from {}: {}", g_trip.what, Where(world, player->GetParentCell()), Where(g_trip.fromWorld, g_trip.fromCell),
				sameWorld ? std::format("same worldspace, {:.0f} units", dist) : "different worldspace or an interior");
			Snapshot(std::format("{}: ~3 s after arrival", g_trip.what));
		}
	}

	void Reset()
	{
		g_last = {};
		g_trip = {};
		g_lastCount = { -1, -1 };
	}
}
