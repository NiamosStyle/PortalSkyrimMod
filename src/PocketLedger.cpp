#include "PocketLedger.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <vector>

namespace ps::PocketLedger
{
	namespace
	{
		constexpr std::uint32_t kUniqueID = 'PSPH';  // this plugin's co-save id
		constexpr std::uint32_t kRecord = 'PKLD';
		constexpr std::uint32_t kVersion = 1;

		struct Entry
		{
			RE::FormID   form{};   // 0 when its plugin is no longer loaded
			std::int32_t count{};
			std::string  name;     // kept so an item from a removed plugin can still be named
		};

		struct State
		{
			RE::TESObjectREFR* chest{};
			bool               hasLedger{};  // false: a new game, or a save from before the ledger existed
			std::vector<Entry> ledger;
			bool               expectMenu{};  // the power opened the chest; record when its menu closes
		} g;

		std::optional<std::filesystem::path> FileNextToLog(std::string_view a_name)
		{
			auto dir = SKSE::log::log_directory();
			if (!dir) {
				return std::nullopt;
			}
			return *dir / a_name;
		}

		std::string Now()
		{
			const auto t = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
			return std::format("{:%Y-%m-%d %H:%M:%S}", std::chrono::current_zone()->to_local(t));
		}

		std::string PlayerName()
		{
			auto* p = RE::PlayerCharacter::GetSingleton();
			const char* n = p ? p->GetName() : nullptr;
			return n && *n ? n : "(unnamed)";
		}

		std::string NameOf(const RE::TESForm* a_form)
		{
			const char* n = a_form ? a_form->GetName() : nullptr;
			if (n && *n) {
				return n;
			}
			return a_form ? std::format("[{:08X}]", a_form->GetFormID()) : "(unknown)";
		}

		std::string Describe(const Entry& a_entry)
		{
			return a_entry.count == 1 ? a_entry.name : std::format("{} x{}", a_entry.name, a_entry.count);
		}

		// The chest right now, by base form.
		std::map<RE::FormID, std::pair<std::int32_t, std::string>> Contents()
		{
			std::map<RE::FormID, std::pair<std::int32_t, std::string>> out;
			if (!g.chest) {
				return out;
			}
			for (const auto& [obj, count] : g.chest->GetInventoryCounts()) {
				if (obj && count > 0) {
					auto& slot = out[obj->GetFormID()];
					slot.first += count;
					slot.second = NameOf(obj);
				}
			}
			return out;
		}

		void WriteContentsFile()
		{
			auto path = FileNextToLog("PortalSpheres_PortalCache.txt");
			if (!path) {
				return;
			}
			std::ofstream f(*path, std::ios::trunc);
			if (!f) {
				logger::warn("[pocket] could not write {}", path->string());
				return;
			}
			f << "Portal Cache contents, recorded " << Now() << " (" << PlayerName() << ")\n";
			f << "This file is rewritten each time you close the Portal Cache. It shows the last character that did.\n\n";
			if (g.ledger.empty()) {
				f << "(empty)\n";
			}
			for (const auto& e : g.ledger) {
				f << std::format("{:>6}  {}  [{:08X}]\n", e.count, e.name, e.form);
			}
		}

		void Record(std::string_view a_why)
		{
			g.ledger.clear();
			for (const auto& [form, slot] : Contents()) {
				g.ledger.push_back({ form, slot.first, slot.second });
			}
			g.hasLedger = true;
			logger::info("[pocket] ledger recorded ({}): {} kinds of item", a_why, g.ledger.size());
			WriteContentsFile();
		}

		void AppendLossFile(std::string_view a_when, const std::vector<Entry>& a_missing, bool a_chestGone)
		{
			auto path = FileNextToLog("PortalSpheres_PocketLosses.txt");
			if (!path) {
				return;
			}
			std::ofstream f(*path, std::ios::app);
			if (!f) {
				logger::warn("[pocket] could not write {}", path->string());
				return;
			}
			f << Now() << "  " << PlayerName() << "  checked " << a_when << ":\n";
			if (a_chestGone) {
				f << "    THE POCKET DIMENSION CHEST WAS NOT FOUND (PortalSpheres.esp missing or changed?). It should hold:\n";
			}
			for (const auto& e : a_missing) {
				f << std::format("    missing {:>5}  {}  [{:08X}]{}\n", e.count, e.name, e.form,
					e.form ? "" : "  (its plugin is no longer loaded)");
			}
			f << "\n";
		}

		void ShowBox(const std::string& a_head, const std::vector<Entry>& a_missing)
		{
			constexpr std::size_t kShown = 8;
			std::string text = a_head;
			for (std::size_t i = 0; i < a_missing.size() && i < kShown; ++i) {
				text += "\n- " + Describe(a_missing[i]);
			}
			if (a_missing.size() > kShown) {
				text += std::format("\n...and {} more.", a_missing.size() - kShown);
			}
			text += "\n\nFull list: PortalSpheres_PocketLosses.txt in the SKSE log folder.";
			RE::DebugMessageBox(text.c_str());
		}

		void Check(std::string_view a_when)
		{
			if (!g.hasLedger) {
				logger::info("[pocket] no ledger in this save yet ({}); the first one is taken when the Portal Cache closes", a_when);
				return;
			}
			if (!g.chest) {
				std::vector<Entry> all = g.ledger;
				for (const auto& e : all) {
					logger::warn("[pocket] chest not found; it should hold {}", Describe(e));
				}
				AppendLossFile(a_when, all, true);
				ShowBox("Portal Spheres: the Portal Cache chest could not be found. PortalSpheres.esp may be missing or changed. "
				        "Don't keep playing on this save until that's fixed. It should hold:",
					all);
				return;
			}

			const auto         now = Contents();
			std::vector<Entry> missing;
			for (const auto& e : g.ledger) {
				const auto         it = e.form ? now.find(e.form) : now.end();
				const std::int32_t have = it != now.end() ? it->second.first : 0;
				if (have < e.count) {
					missing.push_back({ e.form, e.count - have, e.name });
				}
			}
			for (const auto& [form, slot] : now) {  // gains are not losses; log them so they can be explained
				const auto it = std::ranges::find(g.ledger, form, &Entry::form);
				const std::int32_t had = it != g.ledger.end() ? it->count : 0;
				if (slot.first > had) {
					logger::info("[pocket] {}: {} x{} appeared that the ledger does not have", a_when, slot.second, slot.first - had);
				}
			}

			if (missing.empty()) {
				logger::info("[pocket] {}: all {} kinds of item present", a_when, g.ledger.size());
				return;
			}
			for (const auto& e : missing) {
				logger::warn("[pocket] {}: MISSING {}{}", a_when, Describe(e), e.form ? "" : " (its plugin is no longer loaded)");
			}
			AppendLossFile(a_when, missing, false);
			ShowBox(std::format("Portal Spheres: {} item{} missing from the Portal Cache since you last closed it:",
						missing.size() == 1 ? "An" : std::to_string(missing.size()), missing.size() == 1 ? " is" : "s are"),
				missing);
			// The ledger is kept: the report repeats on each load until the player opens the chest, and
			// closing it records what is really there.
		}

		// Co-save --------------------------------------------------------------------------------

		void OnSave(SKSE::SerializationInterface* a_intfc)
		{
			if (!g.hasLedger) {
				return;
			}
			if (!a_intfc->OpenRecord(kRecord, kVersion)) {
				logger::error("[pocket] could not open the co-save record");
				return;
			}
			const auto n = static_cast<std::uint32_t>(g.ledger.size());
			a_intfc->WriteRecordData(n);
			for (const auto& e : g.ledger) {
				const auto len = static_cast<std::uint16_t>(std::min<std::size_t>(e.name.size(), 0xFFFF));
				a_intfc->WriteRecordData(e.form);
				a_intfc->WriteRecordData(e.count);
				a_intfc->WriteRecordData(len);
				a_intfc->WriteRecordData(e.name.data(), len);
			}
		}

		void OnLoad(SKSE::SerializationInterface* a_intfc)
		{
			std::uint32_t type{}, version{}, length{};
			while (a_intfc->GetNextRecordInfo(type, version, length)) {
				if (type != kRecord) {
					continue;
				}
				if (version != kVersion) {
					logger::error("[pocket] co-save ledger has version {}, expected {}; ignored", version, kVersion);
					continue;
				}
				std::uint32_t n{};
				if (a_intfc->ReadRecordData(n) != sizeof(n)) {
					logger::error("[pocket] co-save ledger is truncated");
					continue;
				}
				std::vector<Entry> ledger;
				bool               ok = true;
				for (std::uint32_t i = 0; i < n && ok; ++i) {
					Entry         e;
					std::uint16_t len{};
					ok = a_intfc->ReadRecordData(e.form) == sizeof(e.form) && a_intfc->ReadRecordData(e.count) == sizeof(e.count) &&
					     a_intfc->ReadRecordData(len) == sizeof(len);
					if (ok) {
						e.name.resize(len);
						ok = a_intfc->ReadRecordData(e.name.data(), len) == len;
					}
					if (ok) {
						RE::FormID resolved{};
						e.form = a_intfc->ResolveFormID(e.form, resolved) ? resolved : 0;  // load order may have changed
						ledger.push_back(std::move(e));
					}
				}
				if (!ok) {
					logger::error("[pocket] co-save ledger is truncated after {} entries", ledger.size());
				}
				g.ledger = std::move(ledger);
				g.hasLedger = true;
				logger::info("[pocket] ledger loaded: {} kinds of item", g.ledger.size());
			}
		}

		void OnRevert(SKSE::SerializationInterface*)
		{
			g.hasLedger = false;
			g.ledger.clear();
			g.expectMenu = false;
		}
	}

	void Install()
	{
		auto* s = SKSE::GetSerializationInterface();
		s->SetUniqueID(kUniqueID);
		s->SetSaveCallback(OnSave);
		s->SetLoadCallback(OnLoad);
		s->SetRevertCallback(OnRevert);
	}

	void SetChest(RE::TESObjectREFR* a_chest) { g.chest = a_chest; }

	void OnGameLoaded() { Check("after loading"); }

	void BeforeOpen()
	{
		Check("on opening");
		g.expectMenu = true;
	}

	void OnContainerMenuClosed()
	{
		if (!g.expectMenu) {
			return;
		}
		g.expectMenu = false;
		Record("menu closed");
	}
}
