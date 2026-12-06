#include "Jail.h"

namespace ps::Jail
{
	namespace
	{
		std::atomic<bool> g_pending{ false };
		std::string       g_what;  // written before g_pending is set, read after it is cleared

		// Jailed: still in the cell (sentence to serve, escaping not set yet: a portal straight out of the cell,
		// 2026-11-23 12:07) or out of it and escaping. SetEscaping(false, true) needs only the prison faction,
		// not the escaping flag (disassembly of 40660). The sentence/escaping test keeps a prison faction left
		// over after serving time from ever costing an escape bounty.
		bool Jailed(RE::PlayerCharacter* a_player)
		{
			auto& rt = a_player->GetPlayerRuntimeData();
			return rt.currentPrisonFaction && (a_player->GetPlayerFlags().escaping || rt.jailSentence > 0);
		}

		std::string Describe(RE::PlayerCharacter* a_player)
		{
			auto&       rt = a_player->GetPlayerRuntimeData();
			const auto* faction = rt.currentPrisonFaction;
			const bool  escaping = a_player->GetPlayerFlags().escaping;  // a bitfield can't bind to format's references
			return std::format("escaping {}, prison faction {:08X} '{}', jail sentence {}, its bounty {}", escaping,
				faction ? faction->GetFormID() : 0, faction ? faction->GetName() : "", rt.jailSentence, faction ? a_player->GetCrimeGoldValue(faction) : 0);
		}
	}

	void OnPlayerTrip(RE::TESObjectREFR* a_to, std::string_view a_what)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !a_to || !Jailed(player)) {
			return;
		}
		auto* from = player->GetParentCell();
		auto* to = a_to->GetParentCell();
		if (from && from == to) {
			// Still inside the same cell, as a sphere hop past the bars is: the escape isn't over yet.
			logger::info("[jail] {} while jailed, but within the same cell {:08X}: still in jail", a_what, from->GetFormID());
			return;
		}
		g_what = std::string(a_what);
		g_pending = true;
	}

	void OnFrame()
	{
		if (!g_pending.exchange(false)) {
			return;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !Jailed(player)) {
			return;
		}
		auto* faction = player->GetPlayerRuntimeData().currentPrisonFaction;  // the call clears it
		logger::info("[jail] {} out of jail: completing the escape as the jail door does; before: {}", g_what, Describe(player));
		player->SetEscaping(false, true);
		logger::info("[jail] after: {}; {:08X} bounty now {}", Describe(player), faction ? faction->GetFormID() : 0, faction ? player->GetCrimeGoldValue(faction) : 0);
		if (player->GetPlayerRuntimeData().currentPrisonFaction) {
			// A hold whose escape bounty is 0 (The Reach: Cidhna Mine, 2026-11-23) takes the engine's shortcut,
			// which only clears the escaping flag. The user's choice: finish it ourselves, with no bounty (that
			// hold's own 0), no message and no escape events. Clearing the prison record is what lets the
			// inventory menu show the quest items again.
			auto& rt = player->GetPlayerRuntimeData();
			rt.currentPrisonFaction = nullptr;
			rt.jailSentence = 0;
			player->GetPlayerFlags().escaping = false;
			logger::info("[jail] the engine left the prison record (escape bounty 0); cleared it ourselves: {}", Describe(player));
		}
	}

	void Reset()
	{
		g_pending = false;
	}
}
