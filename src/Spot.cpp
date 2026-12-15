#include "Spot.h"
#include <span>

#include "Focus.h"
#include "HookOwner.h"
#include "Fx.h"
#include "PocketLedger.h"
#include "Portals.h"
#include "Ray.h"
#include "Pursuit.h"
#include "Jail.h"
#include "Rock.h"
#include "Settings.h"

#include <numbers>
#include <random>

namespace ps::Spot
{
	using portal::Vec3;
	using Ray::ToNi;
	using Ray::ToVec;

	namespace
	{
		constexpr auto kPluginFile = "PortalSpheres.esp"sv;
		// Local FormIDs in PortalSpheres.esp. Keep in sync with esp-yaml/.
		constexpr RE::FormID kFocusSpell = 0x810, kReachSpell = 0x813, kLongReachSpell = 0x816, kPocketSpell = 0x819, kDisarmSpell = 0x81C,
							 kDisarmEffect = 0x81D, kHollowEffect = 0x820, kExileSpell = 0x822, kExileEffect = 0x823, kAnchorSpell = 0x825,
							 kRecallSpell = 0x828, kExileMarkSpell = 0x82B, kMapSpell = 0x82E, kCloseSpell = 0x864;
		constexpr RE::FormID kHoldingCell = 0x840, kPocketChestRef = 0x842, kRecallAnchorRef = 0x843, kExileAnchorRef = 0x844, kGateOriginRef = 0x845,
							 kGateDestRef = 0x846;

		// Conjuration skill needed per lock level (Novice .. Master).
		constexpr float kLockSkill[] = { 0.0f, 15.0f, 30.0f, 50.0f, 75.0f };
		constexpr const char* kLockName[] = { "Novice", "Apprentice", "Adept", "Expert", "Master" };

		struct Forms
		{
			RE::SpellItem*     focus{}, *reach{}, *longReach{}, *pocket{}, *disarm{}, *exile{}, *anchor{}, *recall{}, *exileMark{}, *map{}, *closeAll{};
			RE::EffectSetting* disarmFx{}, *hollowFx{}, *exileFx{};
			RE::TESObjectCELL* cell{};
			RE::TESObjectREFR* chest{}, *recallAnchor{}, *exileAnchor{}, *gateOrigin{}, *gateDest{};
		};
		Forms g;

		bool g_hitHook{ false };
		int  g_crimeEntryParams{ -1 };  // parameter count of the engine's Mod Lockpicking Crime Chance entry point

		// ---- small helpers ---------------------------------------------------------------------

		RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }
		void                 Msg(const std::string& a_text) { RE::SendHUDMessage::ShowHUDMessage(a_text.c_str()); }

		std::string Describe(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return "<none>";
			}
			const char* name = a_ref->GetDisplayFullName();
			return std::format("{:08X} '{}'", a_ref->GetFormID(), name ? name : "");
		}

		float Roll()
		{
			static std::mt19937                   rng{ std::random_device{}() };
			std::uniform_real_distribution<float> d(0.0f, 100.0f);
			return d(rng);
		}

		// ---- Cast XP waits for the outcome -------------------------------------------------------
		// The engine grants a spell's skill XP at the cast (Actor::UseSkill, object = the spell), before
		// the effect decides whether it can act (2026-12-10: a refused Return to Anchor still trained
		// Conjuration while Refund gave the Magicka back: free XP by recasting). So the XP of the spells
		// that can be refused is held for kXPWait; Refund drops it, otherwise it is paid out then. A
		// refusal that comes first is remembered for kXPWait and drops the XP that follows it.
		using XPClock = std::chrono::steady_clock;
		constexpr auto kXPWait = std::chrono::milliseconds(1500);
		struct HeldXP
		{
			RE::FormID      spell;
			RE::ActorValue  skill;
			float           points;
			XPClock::time_point at;
		};
		std::mutex                                          g_xpLock;
		std::vector<HeldXP>                                 g_heldXP;
		std::vector<std::pair<RE::FormID, XPClock::time_point>> g_refused;
		thread_local bool                                   g_xpReplay = false;

		bool Refusable(RE::FormID a_id)
		{
			for (const auto* s : { g.reach, g.longReach, g.exile, g.recall, g.map }) {
				if (s && s->GetFormID() == a_id) {
					return true;
				}
			}
			return false;
		}

		void MarkRefused(RE::SpellItem* a_spell)
		{
			if (!a_spell || !Refusable(a_spell->GetFormID())) {
				return;
			}
			const auto       id = a_spell->GetFormID();
			std::scoped_lock lock(g_xpLock);
			const auto       before = g_heldXP.size();
			std::erase_if(g_heldXP, [&](const HeldXP& h) { return h.spell == id; });
			if (g_heldXP.size() == before) {
				g_refused.emplace_back(id, XPClock::now());  // the XP has not arrived yet
			}
			logger::info("[xp] {:08X} '{}' refused: its cast XP is {}", id, a_spell->GetName(), g_heldXP.size() == before ? "dropped when it comes" : "dropped");
		}

		void ReleaseHeldXP()
		{
			std::vector<HeldXP> pay;
			{
				std::scoped_lock lock(g_xpLock);
				const auto       now = XPClock::now();
				std::erase_if(g_refused, [&](const auto& r) { return now - r.second > kXPWait; });
				std::erase_if(g_heldXP, [&](const HeldXP& h) {
					if (now - h.at < kXPWait) {
						return false;
					}
					pay.push_back(h);
					return true;
				});
			}
			for (const auto& h : pay) {
				auto* spell = RE::TESForm::LookupByID(h.spell);
				logger::info("[xp] {:08X} not refused: paying its cast XP {:+.2f}", h.spell, h.points);
				g_xpReplay = true;
				Player()->UseSkill(h.skill, h.points, spell);
				g_xpReplay = false;
			}
		}

		// The cast already paid for a spell that found nothing to do: give the Magicka back (and no XP).
		void Refund(RE::SpellItem* a_spell)
		{
			MarkRefused(a_spell);
			auto* player = Player();
			if (a_spell && a_spell->GetSpellType() == RE::MagicSystem::SpellType::kSpell) {
				const float cost = a_spell->CalculateMagickaCost(player);
				player->AsActorValueOwner()->RestoreActorValue(RE::ActorValue::kMagicka, cost);
			}
		}

		template <class F>
		void Later(F&& a_fn)
		{
			SKSE::GetTaskInterface()->AddTask(std::forward<F>(a_fn));
		}

		// A marker still in the holding cell has never been set.
		bool MarkerSet(RE::TESObjectREFR* a_marker) { return a_marker && g.cell && a_marker->GetParentCell() != g.cell; }

		// What the crosshair is on, within Settings::reachRange: the activation pick layer, so walls
		// block it and doors, containers, items and bodies are found as the crosshair would find them.
		// a_wanted says which references the power can use.
		//
		// A bare ray is unforgiving at range: in game Long Reach found the big puzzle pillars in Bleak
		// Falls Barrow but never the lever (a thin handle on a wall plate), because a ray a hair off it
		// lands on the wall. So when the ray itself finds nothing wanted, the nearest wanted reference
		// within a small cone around the crosshair is taken, if the camera can see some part of it.
		// Sampling several points also lets you reach through bars and grates, between the bars.
		Vec3 g_lastReachPoint;

		constexpr float kReachConeTan = 0.045f;  // ~2.6 degrees around the crosshair, plus the object's own size

		// Triggers and markers are activators with no model: never a target.
		bool HasModel(RE::TESObjectREFR* a_ref)
		{
			if (a_ref->As<RE::Actor>()) {
				return a_ref->Get3D() != nullptr;  // an NPC's base has no model of its own (the race supplies the body)
			}
			auto* model = a_ref->GetBaseObject() ? a_ref->GetBaseObject()->As<RE::TESModel>() : nullptr;
			return model && model->GetModel() && *model->GetModel();
		}

		RE::TESObjectREFR* CrosshairRef(const std::function<bool(RE::TESObjectREFR*)>& a_wanted, const char* a_who)
		{
			Vec3 cam, dir;
			if (!Ray::Camera(cam, dir)) {
				return nullptr;
			}
			auto*       player = Player();
			auto*       cell = player->GetParentCell();
			const float range = Settings::Get().ReachRangeUnits();
			const auto  hit = Ray::Cast(cell, cam, cam + dir * range, player, RE::COL_LAYER::kItemPick);
			g_lastReachPoint = hit.hit ? hit.point - dir * 12.0f : cam + dir * 200.0f;  // just in front of the surface
			if (hit.hit && hit.ref && hit.ref != player && HasModel(hit.ref) && a_wanted(hit.ref)) {
				return hit.ref;
			}

			RE::TESObjectREFR* best = nullptr;
			float              bestScore = 1.0f;
			Vec3               bestPoint;
			int                considered = 0;
			RE::TES::GetSingleton()->ForEachReferenceInRange(player, range, [&](RE::TESObjectREFR* r) {
				if (!r || r == player || r->IsDisabled() || !HasModel(r) || !a_wanted(r)) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				auto* node = r->Get3D();
				if (!node) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const Vec3  c = ToVec(node->worldBound.center);
				const float rad = std::clamp(node->worldBound.radius, 4.0f, 80.0f);
				const Vec3  v = c - cam;
				const float along = portal::Dot(v, dir);
				if (along < 30.0f || along > range) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				const float off = portal::Length(v - dir * along);
				const float score = off / (rad + along * kReachConeTan);  // < 1: inside the cone
				if (score >= bestScore) {
					return RE::BSContainer::ForEachResult::kContinue;
				}
				++considered;
				// Can the camera see it? The centre and four points around it, across the view.
				const Vec3 side = portal::Normalized(portal::Cross(dir, Vec3{ 0.0f, 0.0f, 1.0f }), { 1.0f, 0.0f, 0.0f });
				const Vec3 up = portal::Cross(side, dir);
				const float k = rad * 0.4f;
				for (const Vec3 p : { c, c + side * k, c - side * k, c + up * k, c - up * k }) {
					const float d = portal::Length(p - cam);
					const auto  los = Ray::Cast(cell, cam, p + portal::Normalized(p - cam) * 4.0f, player, RE::COL_LAYER::kItemPick);
					if (!los.hit || los.ref == r || portal::Length(los.point - cam) >= d - 4.0f) {
						best = r;
						bestScore = score;
						bestPoint = (los.hit && los.ref == r ? los.point : p) - portal::Normalized(p - cam) * 12.0f;
						break;
					}
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			if (best) {
				g_lastReachPoint = bestPoint;
				logger::info("[{}] crosshair ray hit {} ({:.0f} units, layer {}); took {} near the crosshair (score {:.2f})", a_who,
					hit.hit ? Describe(hit.ref) : "nothing", hit.hit ? portal::Length(hit.point - cam) : 0.0f, static_cast<int>(hit.layer), Describe(best), bestScore);
			} else {
				logger::info("[{}] nothing usable: crosshair ray hit {} ({:.0f} units, layer {}), {} candidate(s) near the crosshair, none visible", a_who,
					hit.hit ? Describe(hit.ref) : "nothing", hit.hit ? portal::Length(hit.point - cam) : 0.0f, static_cast<int>(hit.layer), considered);
			}
			return best;
		}

		// ---- Portal visuals (Fx) -----------------------------------------------------------------

		Vec3 Facing(RE::Actor* a) { return { std::sin(a->GetAngleZ()), std::cos(a->GetAngleZ()), 0.0f }; }
		Vec3 Chest(RE::Actor* a) { return ToVec(a->GetPosition()) + Vec3{ 0.0f, 0.0f, a->GetHeight() * 0.65f }; }
		Vec3 Hand(RE::Actor* a) { return Chest(a) + Facing(a) * 55.0f; }

		// A small pair: orange at your hand, blue where you reached (Reach Through, Long Reach).
		void ReachFx(const Vec3& a_there)
		{
			Fx::Flash(Fx::Kind::kDiscOrange, Hand(Player()), 0.22f, 1.4f);
			Fx::Flash(Fx::Kind::kDiscBlue, a_there, 0.22f, 1.4f);
		}

		// ---- Papyrus: Game.IsFastTravelEnabled() ------------------------------------------------
		// Quests switch fast travel off for scripted sections; Recall and Map Portal respect that.

		class Callback : public RE::BSScript::IStackCallbackFunctor
		{
		public:
			explicit Callback(std::function<void(bool)> a_fn) :
				_fn(std::move(a_fn)) {}
			void operator()(RE::BSScript::Variable a_result) override
			{
				const bool v = a_result.IsBool() ? a_result.GetBool() : true;
				Later([fn = _fn, v]() { fn(v); });
			}
			void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

		private:
			std::function<void(bool)> _fn;
		};

		// a_questLocksOnly: ask Game.IsFastTravelControlsEnabled (false only after a script called
		// EnableFastTravel(false): the quest lock) instead of Game.IsFastTravelEnabled. The latter is
		// also false in EVERY interior and in combat (UESP; Game.psc), which made Recall refuse in
		// every dungeon (2026-10-17). Recall and Map Portal both use the quest-lock-only check (Map Portal since
		// 2026-11-19: it refused indoors the same way).
		// Survival Mode (Creation Club, ccQDRSSE001-SurvivalMode.esl) re-locks fast travel every 5 s with the
		// same Game.EnableFastTravel(false) that quests use (Survival_PlayerInfo.psc), so under it the lock is
		// always on and a quest's lock can't be told apart. "Survival is on" = its global Survival_ModeEnabled
		// (ESL local 0x826). No ESL (e.g. 1.5.97 without the CC content) = never on.
		bool SurvivalOn()
		{
			auto* dh = RE::TESDataHandler::GetSingleton();
			auto* glob = dh ? dh->LookupForm<RE::TESGlobal>(0x826, "ccQDRSSE001-SurvivalMode.esl") : nullptr;
			return glob && glob->value >= 1.0f;
		}

		void IfFastTravelAllowed(RE::SpellItem* a_spell, std::function<void()> a_then, bool a_questLocksOnly = false)
		{
			if (Settings::Get().survivalAllowsTravel && SurvivalOn()) {
				// User decision 2026-12-10: under Survival these always work (quest locks included; the
				// SurvivalAllowsTravel switch is there for a quest that must not be left this way).
				logger::info("[spot] Survival Mode is on and SurvivalAllowsTravel = true: the fast-travel lock is not checked");
				Later([then = std::move(a_then)]() { then(); });
				return;
			}
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			const char* fn = a_questLocksOnly ? "IsFastTravelControlsEnabled" : "IsFastTravelEnabled";
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb{ new Callback([a_spell, fn, then = std::move(a_then)](bool a_ok) {
				auto* cell = Player()->GetParentCell();
				logger::info("[spot] Game.{} -> {} (interior {}, in combat {})", fn, a_ok, cell && cell->IsInteriorCell(), Player()->IsInCombat());
				if (a_ok) {
					then();
				} else {
					Msg("Something here keeps your portals from opening.");
					Refund(a_spell);
				}
			}) };
			if (!vm || !vm->DispatchStaticCall("Game", fn, RE::MakeFunctionArguments(), cb)) {
				logger::warn("[spot] could not ask Game.{}; allowing", fn);
				Later([fn = cb]() mutable { (*fn)(RE::BSScript::Variable{}); });
			}
		}

		// ---- Reach Through ---------------------------------------------------------------------

		// The lockpicking crime: vanilla reports a detected pick of an owned lock as trespass (5 gold),
		// and Quick Hands lowers the chance through the Mod Lockpicking Crime Chance entry point.
		void LockCrime(RE::TESObjectREFR* a_ref)
		{
			auto* player = Player();
			if (!a_ref->IsCrimeToActivate()) {
				return;
			}
			// Nobody sees you, no crime: the engine's own lockpicking crime (1.7.104 +0x950476) first asks
			// ProcessLists::RequestHighestDetectionLevelAgainstActor (id 41408) and skips everything at 0 or below.
			std::uint32_t los = 0;
			const auto    seen = RE::ProcessLists::GetSingleton()->RequestHighestDetectionLevelAgainstActor(player, los);
			if (seen <= 0) {
				logger::info("[reach] {}: owned, but nobody detects you (detection {}, {} in line of sight): no crime", Describe(a_ref), seen, los);
				return;
			}
			RE::TESForm* owner = a_ref->GetOwner();
			if (!owner) {
				if (auto* cell = a_ref->GetParentCell()) {
					owner = cell->GetOwner();
				}
			}
			float chance = 100.0f;
			if (g_crimeEntryParams == 1) {
				RE::BGSEntryPoint::HandleEntryPoint(RE::BGSEntryPoint::ENTRY_POINT::kModLockpickingCrimeChance, player, &chance);
			} else if (g_crimeEntryParams == 2) {
				RE::BGSEntryPoint::HandleEntryPoint(RE::BGSEntryPoint::ENTRY_POINT::kModLockpickingCrimeChance, player, a_ref, &chance);
			}
			const float roll = Roll();
			logger::info("[reach] {} is owned by {:08X}: crime chance {:.0f}%, roll {:.0f}", Describe(a_ref), owner ? owner->GetFormID() : 0, chance, roll);
			if (roll < chance) {
				// The last argument is an existing crime's ID, not a crime type (CommonLib's name for it
				// is misleading): -1 creates a new trespass crime, which is what the engine's own
				// lockpicking crime passes (1.7.104 RVA 0x950512). Any other value looks up that crime,
				// finds nothing and silently does nothing; kTrespass (2) gave no bounty in game.
				player->TrespassAlarm(a_ref, owner, -1);
			}
		}

		// Immersive Roleplay: a load door reached through is unlocked only for the engine's own door activation (fade,
		// loading screen, followers, arrival marker); this locks it again once the loading screen is over.
		struct DoorRelock
		{
			RE::ObjectRefHandle door;
			bool                active{ false };
			bool                sawLoading{ false };
			int                 frames{ 0 };
		};
		DoorRelock g_relock;

		// Immersive Roleplay chests: locking again right after ActivateRef was NOT enough (2026-11-30: the chest was
		// unlocked afterwards), so the lock is also set again when the loot menu closes.
		RE::ObjectRefHandle g_chestRelock;

		void RelockChest(const char* a_when)
		{
			auto chest = g_chestRelock.get();
			if (!chest) {
				return;
			}
			if (auto* lock = chest->GetLock()) {
				const bool was = lock->IsLocked();
				lock->SetLocked(true);
				chest->AddChange(RE::TESObjectREFR::ChangeFlags::kLockExtra);
				logger::info("[reach] {} locked again {} (it was {})", Describe(chest.get()), a_when, was ? "still locked" : "UNLOCKED");
			}
		}

		void RelockDoor(const char* a_why)
		{
			if (!g_relock.active) {
				return;
			}
			if (auto door = g_relock.door.get()) {
				if (auto* lock = door->GetLock()) {
					lock->SetLocked(true);
					door->AddChange(RE::TESObjectREFR::ChangeFlags::kLockExtra);
				}
				logger::info("[reach] {} locked again ({})", Describe(door.get()), a_why);
			}
			g_relock = {};
		}

		void UpdateRelock()
		{
			if (!g_relock.active) {
				return;
			}
			if (RE::UI::GetSingleton()->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
				g_relock.sawLoading = true;
			} else if (g_relock.sawLoading) {
				RelockDoor("after the loading screen");
			} else if (++g_relock.frames > 600) {
				RelockDoor("no loading screen came");  // the activation didn't lead through (about 10 s)
			}
		}

		// Immersive Roleplay: any lock, no skill, keyed locks too, and the lock stays. Chests are unlocked only for the
		// engine's activation check (loot menu or lockpicking is decided inside ActivateRef), then locked again at once.
		// Load doors take you through and lock again after the loading screen. Other doors: unlocked and opened, as before.
		void ReachThroughImmersive(RE::TESObjectREFR* a_ref, RE::REFR_LOCK* a_lock)
		{
			LockCrime(a_ref);
			ReachFx(g_lastReachPoint);
			const auto* base = a_ref->GetBaseObject();
			const bool  loadDoor = a_ref->extraList.HasType(RE::ExtraDataType::kTeleport);
			const int   level = static_cast<int>(a_ref->GetLockLevel());
			if (base && base->Is(RE::FormType::Container)) {
				a_lock->SetLocked(false);
				a_ref->ActivateRef(Player(), 0, nullptr, 1, false);
				logger::info("[reach] immersive: opened {} through its lock (level {})", Describe(a_ref), level);
				g_chestRelock = a_ref->CreateRefHandle();
				RelockChest("right after opening");
				return;
			}
			if (base && base->Is(RE::FormType::Door) && loadDoor) {
				RelockDoor("another door reached");
				a_lock->SetLocked(false);
				a_ref->AddChange(RE::TESObjectREFR::ChangeFlags::kLockExtra);
				g_relock = { .door = a_ref->CreateRefHandle(), .active = true };
				logger::info("[reach] immersive: through load door {} (level {})", Describe(a_ref), level);
				a_ref->ActivateRef(Player(), 0, nullptr, 1, false);
				return;
			}
			a_lock->SetLocked(false);
			a_ref->AddChange(RE::TESObjectREFR::ChangeFlags::kLockExtra);
			logger::info("[reach] immersive: unlocked {} (level {})", Describe(a_ref), level);
			if (base && base->Is(RE::FormType::Door)) {
				a_ref->ActivateRef(Player(), 0, nullptr, 1, false);
			} else {
				Msg("The lock clicks open.");
			}
		}

		void ReachThrough()
		{
			auto* ref = CrosshairRef([](RE::TESObjectREFR* r) { auto* l = r->GetLock(); return l && l->IsLocked(); }, "reach");
			auto* lock = ref ? ref->GetLock() : nullptr;
			if (!ref || !lock || !lock->IsLocked()) {
				Msg("There's no lock there to reach into.");
				Refund(g.reach);
				return;
			}
			if (Settings::Get().immersiveRoleplay) {
				ReachThroughImmersive(ref, lock);
				return;
			}
			const auto level = ref->GetLockLevel();
			const int  idx = static_cast<int>(level);
			if (level == RE::LOCK_LEVEL::kRequiresKey || idx < 0 || idx > 4) {
				Msg("This lock only opens with its key.");
				Refund(g.reach);
				return;
			}
			const float skill = Player()->AsActorValueOwner()->GetActorValue(RE::ActorValue::kConjuration);
			if (skill < kLockSkill[idx]) {
				Msg(std::format("This {} lock is too intricate for your portals (Conjuration {:.0f}).", kLockName[idx], kLockSkill[idx]));
				Refund(g.reach);
				return;
			}
			LockCrime(ref);
			ReachFx(g_lastReachPoint);
			lock->SetLocked(false);
			ref->AddChange(RE::TESObjectREFR::ChangeFlags::kLockExtra);
			const auto* base = ref->GetBaseObject();
			const bool  loadDoor = ref->extraList.HasType(RE::ExtraDataType::kTeleport);
			logger::info("[reach] unlocked {} ({} lock{})", Describe(ref), kLockName[idx], loadDoor ? ", load door: left closed" : "");
			if (base && (base->Is(RE::FormType::Container) || (base->Is(RE::FormType::Door) && !loadDoor))) {
				ref->ActivateRef(Player(), 0, nullptr, 1, false);
			} else {
				Msg("The lock clicks open.");
			}
		}

		// ---- Long Reach ------------------------------------------------------------------------

		// Pull levers and pull chains are FURNITURE, not activators (LeverPushAnimatingNoPlayer and kin, e.g.
		// the Bleak Falls Barrow pillar lever 000AA8C3): Skyrim.esm tags all five with ActivatorLever.
		constexpr RE::FormID kActivatorLeverKwd = 0x06DEAD;

		bool IsLeverFurniture(const RE::TESForm* a_base)
		{
			const auto* furn = a_base->As<RE::TESFurniture>();
			return furn && furn->HasKeywordID(kActivatorLeverKwd);
		}

		bool Reachable(const RE::TESForm* a_base)
		{
			using FT = RE::FormType;
			if (IsLeverFurniture(a_base)) {
				return true;
			}
			switch (a_base->GetFormType()) {
			case FT::Door:
			case FT::Container:
			case FT::Activator:
			case FT::Flora:
			case FT::Tree:
			case FT::Weapon:
			case FT::Armor:
			case FT::Book:
			case FT::Misc:
			case FT::Ingredient:
			case FT::AlchemyItem:
			case FT::Ammo:
			case FT::KeyMaster:
			case FT::Scroll:
			case FT::SoulGem:
			case FT::Note:
			case FT::NPC:
				return true;
			default:
				return false;
			}
		}

		// Pickpocket at range (Long Reach on a living NPC). The player must be sneaking; the engine's own activation
		// then opens its pickpocket menu (theft, detection and the steal chance are all vanilla). Whether that menu
		// stays open with the target far away is what the watch below finds out (first test, 2026-11-16).
		struct PickWatch
		{
			RE::ActorHandle                       target;
			int                                   frames{ 0 };
			bool                                  active{ false };
			bool                                  opened{ false };
			std::chrono::steady_clock::time_point openedAt{};
		};
		PickWatch g_pick;

		float MetresTo(RE::Actor* a_actor)
		{
			return portal::Length(ToVec(a_actor->GetPosition()) - ToVec(Player()->GetPosition())) / 70.0f;
		}

		void PickpocketAtRange(RE::Actor* a_target)
		{
			auto* player = Player();
			if (!player->IsSneaking()) {
				Msg("You must be sneaking to reach into a pocket.");
				Refund(g.longReach);
				logger::info("[pickpocket] {}: refused, not sneaking", Describe(a_target));
				return;
			}
			// The vanilla rules: no pickpocketing someone hostile to you (bandits, hostile mercenaries: even unaware of
			// you, their faction is at war with you) or someone already fighting.
			if (a_target->IsHostileToActor(player)) {
				Msg("They're hostile to you. You can't pick their pockets.");
				Refund(g.longReach);
				logger::info("[pickpocket] {}: refused, hostile to the player", Describe(a_target));
				return;
			}
			if (a_target->IsInCombat()) {
				Msg("They're fighting. You can't pick their pockets now.");
				Refund(g.longReach);
				logger::info("[pickpocket] {}: refused, in combat", Describe(a_target));
				return;
			}
			ReachFx(g_lastReachPoint);
			logger::info("[pickpocket] {}: reaching in from {:.1f} m (sneaking)", Describe(a_target), MetresTo(a_target));
			g_pick = { .target = a_target->CreateRefHandle(), .active = true };
			a_target->ActivateRef(player, 0, nullptr, 1, false);
		}

		// Driven by menu events (MenuSink below), not by frames: the game is paused while the menu is open, so a
		// frame count only resumed after it closed and wrongly reported "no menu" (first test, 2026-11-16).
		void OnContainerMenu(bool a_opening)
		{
			if (g_chestRelock) {
				RelockChest(a_opening ? "as the loot menu opened" : "as the loot menu closed");
				if (!a_opening) {
					g_chestRelock = {};
				}
			}
			if (!g_pick.active) {
				return;
			}
			auto        target = g_pick.target.get();
			const float m = target ? MetresTo(target.get()) : -1.0f;
			if (a_opening) {
				g_pick.opened = true;
				g_pick.openedAt = std::chrono::steady_clock::now();
				logger::info("[pickpocket] menu opened, target {:.1f} m away", m);
			} else if (g_pick.opened) {
				const auto s = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_pick.openedAt).count();
				logger::info("[pickpocket] menu closed after {:.1f} s, target {:.1f} m away", s, m);
				g_pick.active = false;
			}
		}

		// If no menu came within a couple of seconds of game time, say so (the engine refused the activation).
		void UpdatePickpocket()
		{
			if (!g_pick.active || g_pick.opened || ++g_pick.frames <= 120) {
				return;
			}
			auto target = g_pick.target.get();
			logger::warn("[pickpocket] no pickpocket menu (dialogue open: {}); the engine did not open it at {:.1f} m",
				RE::UI::GetSingleton()->IsMenuOpen(RE::DialogueMenu::MENU_NAME), target ? MetresTo(target.get()) : -1.0f);
			g_pick.active = false;
		}

		void LongReach()
		{
			auto*       ref = CrosshairRef([](RE::TESObjectREFR* r) { return r->GetBaseObject() && Reachable(r->GetBaseObject()); }, "longreach");
			const auto* base = ref ? ref->GetBaseObject() : nullptr;
			if (!ref || !base || !Reachable(base)) {
				Msg("There's nothing there to reach.");
				Refund(g.longReach);
				return;
			}
			if (auto* a = ref->As<RE::Actor>(); a && !a->IsDead()) {
				PickpocketAtRange(a);
				return;
			}
			if (ref->extraList.HasType(RE::ExtraDataType::kTeleport)) {
				Msg("That door leads elsewhere. Walk through it yourself.");
				Refund(g.longReach);
				return;
			}
			if (ref->IsLocked()) {
				Msg("It's locked. Reach Through can open it.");
				Refund(g.longReach);
				return;
			}
			ReachFx(g_lastReachPoint);
			if (IsLeverFurniture(base)) {
				// Activating furniture makes the player walk over and use it. Do what a hand pull does
				// for the lever's scripts instead: send the activate event (Papyrus OnActivate, with
				// the player as the activator), and play the lever's own push animation from its graph.
				Later([h = ref->CreateRefHandle()]() {
					auto lever = h.get();
					if (!lever) {
						return;
					}
					const char* played = "none";
					for (const char* ev : { "LeverPushStart", "Lever_PlayerPush", "LeverPush" }) {
						if (lever->NotifyAnimationGraph(ev)) {
							played = ev;
							break;
						}
					}
					RE::TESActivateEvent event{ RE::NiPointer<RE::TESObjectREFR>(lever.get()), RE::NiPointer<RE::TESObjectREFR>(Player()) };
					RE::ScriptEventSourceHolder::GetSingleton()->SendEvent(&event);
					logger::info("[longreach] pulled lever {} (activate event sent; animation event '{}')", Describe(lever.get()), played);
				});
				return;
			}
			const auto count = std::max(1, ref->extraList.GetCount());
			logger::info("[longreach] activating {} (x{})", Describe(ref), count);
			ref->ActivateRef(Player(), 0, nullptr, count, false);
		}

		// ---- Disarm Portal ---------------------------------------------------------------------
		// The vanilla Disarm effect drops the weapon next to the target; it then moves to the caster.

		struct DisarmWatch
		{
			RE::ActorHandle                target;
			double                         until{ 0.0 };
			std::unordered_set<RE::FormID> before;  // weapon references already lying around at cast time
			bool                           atLanding{ false };  // snapshot taken after the effect landed: it may already include the drop
			double                         landed{ 0.0 };       // when the effect landed on the target
			bool                           forced{ false };     // the engine did not disarm: the mod dropped the weapon itself
		};
		std::optional<DisarmWatch>     g_disarm;
		std::unordered_set<RE::FormID> g_disarmMoved;  // drops already brought to the player

		std::unordered_set<RE::FormID> WeaponsNear(RE::TESObjectREFR* a_center, float a_radius)
		{
			std::unordered_set<RE::FormID> out;
			RE::TES::GetSingleton()->ForEachReferenceInRange(a_center, a_radius, [&](RE::TESObjectREFR* r) {
				if (r && r->GetBaseObject() && r->GetBaseObject()->Is(RE::FormType::Weapon)) {
					out.insert(r->GetFormID());
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			return out;
		}

		// The vanilla Disarm effect often lands and does nothing (it ignores a weapon held but not raised, and fails now and then on
		// raised ones too). This unequips and drops the right-hand weapon the same way the engine would; bound weapons are left alone.
		bool ForceDisarm(RE::Actor* a)
		{
			auto* weap = a->GetEquippedObject(false) ? a->GetEquippedObject(false)->As<RE::TESObjectWEAP>() : nullptr;
			if (!weap || weap->IsBound()) {
				return false;
			}
			// Same two calls Papyrus' UnequipItem / DropObject make, with no extra-data list: the "worn" list looked up before the
			// unequip can be freed by it, and handing that stale pointer to DropObject is the suspect for the 2026-10-18 crashes
			// (a heap corruption that surfaced later in a NIF loader thread).
			RE::ActorEquipManager::GetSingleton()->UnequipObject(a, weap, nullptr, 1, nullptr, false, false, true, true);
			// Dropped straight at the player's feet, so the engine-created drop never needs a MoveTo.
			const auto at = ToNi(ToVec(Player()->GetPosition()) + Facing(Player()) * 50.0f + Vec3{ 0.0f, 0.0f, 35.0f });
			a->DropObject(weap, nullptr, 1, &at);
			logger::info("[disarm] engine did not disarm {}: dropped {} at the player's feet itself", Describe(a), weap->GetName());
			return true;
		}

		// The engine's Disarm is an effect with its own Update(), so the fallback waits until it is gone from the target before forcing
		// anything (measured 2026-10-18: it is already gone 0.5 s after landing).
		bool DisarmEffectActive(RE::Actor* a)
		{
			// Not a->GetActiveEffectList(): that virtual has no entry in Actor's vtable for this game build (CTD 2026-10-18, call through 0).
			auto* mt = a && g.disarmFx ? a->AsMagicTarget() : nullptr;
			return mt && mt->HasMagicEffect(g.disarmFx);
		}

		void UpdateDisarm()
		{
			if (!g_disarm) {
				return;
			}
			if (Portals::Now() > g_disarm->until) {
				auto expired = g_disarm->target.get();
				int  nearby = 0, skipped = 0;
				if (expired) {
					RE::TES::GetSingleton()->ForEachReferenceInRange(expired.get(), 400.0f, [&](RE::TESObjectREFR* r) {
						if (r && r->GetBaseObject() && r->GetBaseObject()->Is(RE::FormType::Weapon)) {
							++nearby;
							skipped += g_disarm->before.contains(r->GetFormID()) ? 1 : 0;
						}
						return RE::BSContainer::ForEachResult::kContinue;
					});
				}
				logger::info("[disarm] watch expired, no dropped weapon found near {} ({} weapon ref(s) within 400, {} ignored as pre-existing, snapshot at landing {}, weapon state {}, right hand {})",
					expired ? Describe(expired.get()) : "no target", nearby, skipped, g_disarm->atLanding,
					expired && expired->As<RE::Actor>() ? static_cast<int>(expired->As<RE::Actor>()->GetWeaponState()) : -1,
					expired && expired->As<RE::Actor>() && expired->As<RE::Actor>()->GetEquippedObject(false) ? expired->As<RE::Actor>()->GetEquippedObject(false)->GetName() : "-");
				g_disarm.reset();
				return;
			}
			// Set by the cast; the target is only known once the effect lands (ApplySink), a frame or more later.
			auto target = g_disarm->target.get();
			if (!target) {
				return;
			}
			if (!g_disarm->forced && g_disarm->landed > 0.0 && Portals::Now() - g_disarm->landed >= 0.5 &&
				!(target->As<RE::Actor>() && DisarmEffectActive(target->As<RE::Actor>()))) {
				g_disarm->forced = true;
				logger::info("[disarm] engine effect over {:.1f}s after landing, weapon still in hand?", Portals::Now() - g_disarm->landed);
				if (auto* a = target->As<RE::Actor>(); a && !a->IsDead() && ForceDisarm(a)) {
					Fx::Flash(Fx::Kind::kDiscOrange, ToVec(Player()->GetPosition()) + Facing(Player()) * 50.0f + Vec3{ 0.0f, 0.0f, 35.0f }, 0.3f, 1.4f);
					g_disarm.reset();
					return;
				}
			}
			RE::TESObjectREFR* found = nullptr;
			RE::TES::GetSingleton()->ForEachReferenceInRange(target.get(), 400.0f, [&](RE::TESObjectREFR* r) {
				if (r && r->GetBaseObject() && r->GetBaseObject()->Is(RE::FormType::Weapon) && !r->IsDisabled() && !g_disarmMoved.contains(r->GetFormID()) &&
					// A landing snapshot can contain the drop itself; then only a runtime-created (0xFF) reference counts.
					(g_disarm->atLanding ? r->GetFormID() >= 0xFF000000 : !g_disarm->before.contains(r->GetFormID()))) {
					found = r;
					return RE::BSContainer::ForEachResult::kStop;
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
			if (found) {
				logger::info("[disarm] {} dropped {}: moved to the player", Describe(target.get()), Describe(found));
				g_disarmMoved.insert(found->GetFormID());
				found->MoveTo(Player());
				Fx::Flash(Fx::Kind::kDiscOrange, ToVec(Player()->GetPosition()) + Facing(Player()) * 50.0f + Vec3{ 0.0f, 0.0f, 35.0f }, 0.3f, 1.4f);
				g_disarm.reset();
			}
		}

		// ---- Exile -----------------------------------------------------------------------------

		bool QuestBound(RE::Actor* a)
		{
			auto* aliases = a->extraList.GetByType<RE::ExtraAliasInstanceArray>();
			if (!aliases) {
				return false;
			}
			RE::BSReadLockGuard lock(aliases->lock);
			for (const auto* inst : aliases->aliases) {
				if (inst && inst->alias && inst->alias->flags.any(RE::BGSBaseAlias::FLAGS::kQuestObject, RE::BGSBaseAlias::FLAGS::kEssential,
											   RE::BGSBaseAlias::FLAGS::kProtected)) {
					return true;
				}
			}
			return false;
		}

		// a_dual: the player was dual casting when the effect landed (Exile is Target Actor with no bolt, so it lands
		// at the release). Dual casting raises the level cap by the game's dual-cast factor: 50 -> 110.
		void Exile(RE::Actor* a, bool a_dual)
		{
			const float baseLevel = g.exile && !g.exile->effects.empty() && g.exile->effects[0] ? g.exile->effects[0]->effectItem.magnitude : 50.0f;
			const float maxLevel = a_dual ? baseLevel * Rock::DualFactor() : baseLevel;
			logger::info("[exile] target {} level {}, level cap {:.0f}{}", Describe(a), a->GetLevel(), maxLevel, a_dual ? " (dual cast)" : "");
			const char* why = nullptr;
			if (!MarkerSet(g.exileAnchor)) {
				why = "You haven't set an Exile Mark.";
			} else if (a->IsPlayerRef() || a->IsDead()) {
				why = "";
			} else if (a->IsEssential() || a->IsProtected() || QuestBound(a)) {
				why = "Something holds them here: they can't be exiled.";
			} else if (a->IsPlayerTeammate()) {
				why = "You won't send a companion away.";
			} else if (a->GetCurrentScene()) {
				why = "They're caught up in something; the portal won't take them.";
			} else if (a->GetLevel() > maxLevel) {
				why = "They're too powerful to push through.";
			}
			if (why) {
				if (*why) {
					Msg(why);
				}
				Refund(g.exile);
				logger::info("[exile] {} refused: {}", Describe(a), *why ? why : "dead or player");
				return;
			}
			logger::info("[exile] {} -> Exile Mark {}", Describe(a), Describe(g.exileAnchor));
			Msg(std::format("{} falls through a portal.", a->GetDisplayFullName() ? a->GetDisplayFullName() : "They"));
			a->StopCombat();
			Fx::Flash(Fx::Kind::kDiscOrange, ToVec(a->GetPosition()) + Vec3{ 0.0f, 0.0f, 40.0f }, std::max(0.6f, a->GetHeight() / 160.0f), 1.6f);
			a->MoveTo(g.exileAnchor);
		}

		// ---- Anchors, Recall -------------------------------------------------------------------

		int g_arrivalFlash{ 0 };  // > 0: counting frames after a Recall until the orange arrival flash

		void UpdateArrivalFlash()
		{
			if (g_arrivalFlash <= 0) {
				return;
			}
			auto* player = Player();
			if (RE::UI::GetSingleton()->IsMenuOpen(RE::LoadingMenu::MENU_NAME) || !player->Is3DLoaded()) {
				g_arrivalFlash = 1;
				return;
			}
			if (++g_arrivalFlash >= 10) {
				g_arrivalFlash = 0;
				Fx::Flash(Fx::Kind::kDiscOrange, Chest(player) - Facing(player) * 120.0f, 0.8f, 2.0f);
			}
		}

		void SetMarker(RE::TESObjectREFR* a_marker, const char* a_text)
		{
			if (!a_marker) {
				return;
			}
			a_marker->MoveTo(Player());
			Fx::Flash(Fx::Kind::kDiscPurple, ToVec(Player()->GetPosition()) + Facing(Player()) * 90.0f + Vec3{ 0.0f, 0.0f, 50.0f }, 0.5f, 1.6f);
			Msg(a_text);
			logger::info("[anchor] {} set at {} in {:08X}", Describe(a_marker), Ray::ToVec(a_marker->GetPosition()).x,
				a_marker->GetParentCell() ? a_marker->GetParentCell()->GetFormID() : 0);
		}

		void Recall()
		{
			if (!MarkerSet(g.recallAnchor)) {
				Msg("You haven't set a Portal Anchor.");
				Refund(g.recall);
				return;
			}
			IfFastTravelAllowed(g.recall, []() {
				logger::info("[recall] player -> {}", Describe(g.recallAnchor));
				Fx::Flash(Fx::Kind::kDiscBlue, Hand(Player()) + Facing(Player()) * 60.0f, 0.8f, 1.0f);
				g_arrivalFlash = 1;
				Pursuit::OnTrip("Recall");
				Jail::OnPlayerTrip(g.recallAnchor, "Recall");
				Player()->MoveTo(g.recallAnchor);
			}, true);
		}

		// ---- Map Portal ------------------------------------------------------------------------

		bool g_mapPending{ false };
		struct MarkerSnapshot
		{
			bool         had{ false };
			RE::NiPoint3 pos;
		};
		MarkerSnapshot g_mapBefore;  // the custom marker when Map Portal opened the map

		MarkerSnapshot CurrentMarker()
		{
			auto marker = Player()->GetPlayerRuntimeData().playerMapMarker.get();
			if (!marker || marker->IsDisabled() || !marker->GetWorldspace()) {
				return {};
			}
			return { true, marker->GetPosition() };
		}

		// The map grows a place's icon whenever the cursor comes near it (the same as for fast travel), and the
		// icon then hides what's under it. Clicking it asks "fast travel there?", and that box's "move the marker"
		// puts the custom marker under the cursor: in game (Nov 21) a click on Solitude's icon left it 1532 units
		// from the city's marker, outside the walls, inside the ridge by the gate. So the icon the map had
		// highlighted at the click is the destination; the custom marker only says a choice was made.
		RE::ObjectRefHandle g_mapIcon;

		// UI thread, map open: the icon the map has highlighted (MapMenu::selectedMarker, an index into its
		// marker list), or an empty handle. Anything that doesn't look like a map marker is ignored.
		RE::ObjectRefHandle HighlightedIcon(const char* a_when)
		{
			auto menu = RE::UI::GetSingleton()->GetMenu<RE::MapMenu>();
			auto* data = menu ? menu->GetRuntimeData2() : nullptr;
			if (!data) {
				return {};
			}
			const std::int32_t  index = data->selectedMarker;
			const std::uint32_t count = data->mapMarkers.size();
			if (index < 0 || static_cast<std::uint32_t>(index) >= count) {
				logger::info("[map] {}: no icon highlighted (index {} of {})", a_when, index, count);
				return {};
			}
			auto  ref = RE::TESObjectREFR::LookupByHandle(data->mapMarkers[index].ref);
			auto* extra = ref ? ref->extraList.GetByType<RE::ExtraMapMarker>() : nullptr;
			if (!ref || !extra || !extra->mapData || ref.get() == Player()->GetPlayerRuntimeData().playerMapMarker.get().get()) {
				logger::info("[map] {}: icon {} of {} is {}: ignored", a_when, index, count, ref ? std::format("{:08X}, not a place's map marker", ref->GetFormID()) : "no reference");
				return {};
			}
			logger::info("[map] {}: icon {} of {} highlighted: {:08X} '{}' at ({:.0f}, {:.0f}) in {:08X}", a_when, index, count, ref->GetFormID(),
				extra->mapData->locationName.GetFullName(), ref->GetPositionX(), ref->GetPositionY(), ref->GetWorldspace() ? ref->GetWorldspace()->GetFormID() : 0);
			return ref->CreateRefHandle();
		}

		// UI thread, on a button press in the map: remember the icon the click is about. A click answering the
		// fast-travel box keeps the icon the box is about.
		void RecordMapClick()
		{
			auto* ui = RE::UI::GetSingleton();
			if (!g_mapPending || !ui->IsMenuOpen(RE::MapMenu::MENU_NAME) || ui->IsMenuOpen(RE::MessageBoxMenu::MENU_NAME)) {
				return;
			}
			g_mapIcon = HighlightedIcon("click");
		}

		// UI thread, after a click in the map: a newly placed (or moved) custom marker closes the map,
		// which opens the gate (OnMapClosed). In game the user expected the click itself to finish.
		void CloseMapIfMarkerPlaced()
		{
			if (!g_mapPending || !RE::UI::GetSingleton()->IsMenuOpen(RE::MapMenu::MENU_NAME)) {
				return;
			}
			const auto now = CurrentMarker();
			if (now.had && (!g_mapBefore.had || now.pos.GetDistance(g_mapBefore.pos) > 1.0f)) {
				logger::info("[map] custom marker placed: closing the map");
				RE::UIMessageQueue::GetSingleton()->AddMessage(RE::MapMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide, nullptr);
			}
		}

		class MapClickSink : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			static MapClickSink* Get()
			{
				static MapClickSink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (!a_event || !g_mapPending) {
					return RE::BSEventNotifyControl::kContinue;
				}
				for (auto* e = *a_event; e; e = e->next) {
					auto* b = e->AsButtonEvent();
					if (b && b->IsDown() && (b->GetDevice() == RE::INPUT_DEVICE::kMouse || b->GetDevice() == RE::INPUT_DEVICE::kGamepad)) {
						SKSE::GetTaskInterface()->AddUITask([]() { RecordMapClick(); });
					}
					// After the release: the map menu has handled the click (and placed the marker) by then.
					if (b && b->IsUp() &&(b->GetDevice() == RE::INPUT_DEVICE::kMouse || b->GetDevice() == RE::INPUT_DEVICE::kGamepad)) {
						SKSE::GetTaskInterface()->AddUITask([]() { CloseMapIfMarkerPlaced(); });
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		// The two-way link: Map Portal's departure and arrival points are kept in two persistent markers
		// (holding cell), positioned where a traveller stands on coming out, facing away from the sphere.
		// The game saves their positions, so the link survives loading screens and saves. Whenever one
		// end's area is loaded, its sphere is (re)opened as a gate to the other end: blue at the
		// departure, orange at the arrival. The link lasts until Map Portal is used again.
		constexpr float kGateBack = 160.0f;   // sphere centre behind the marker
		constexpr float kGateHeight = 64.0f;  // sphere centre above the marker (about half a person)

		struct Arrival
		{
			bool pending{ false };
			int  frames{ 0 };
			bool toGround{ true };  // false at a fast-travel spot or carriage stop: placed on the ground by design
		};
		Arrival g_arrival;
		int     g_linkThrottle{ 0 };

		Vec3 Forward(float a_yaw) { return { std::sin(a_yaw), std::cos(a_yaw), 0.0f }; }

		void ParkMarker(RE::TESObjectREFR* a_marker)
		{
			if (a_marker && g.chest && MarkerSet(a_marker)) {
				a_marker->MoveTo(g.chest);  // back into the holding cell: "not set"
			}
		}

		void SetMarkerHere(RE::TESObjectREFR* a_marker, float a_yaw)
		{
			if (a_marker) {
				a_marker->MoveTo(Player());
				a_marker->SetAngle({ 0.0f, 0.0f, a_yaw });
			}
		}

		void TravelLink(RE::ObjectRefHandle a_to)
		{
			auto to = a_to.get();
			if (!to || !MarkerSet(to.get())) {
				return;
			}
			logger::info("[link] travelling to {} at ({:.0f}, {:.0f}, {:.0f})", Describe(to.get()), to->GetPositionX(), to->GetPositionY(), to->GetPositionZ());
			Pursuit::OnTrip("Map Portal link");
			Jail::OnPlayerTrip(to.get(), "Map Portal link");
			Player()->MoveTo(to.get());
		}

		// Opens the sphere of an end whose area is loaded, as a gate to the other end.
		void MaintainLink()
		{
			if (g_arrival.pending || g_mapPending || !MarkerSet(g.gateOrigin) || !MarkerSet(g.gateDest)) {
				return;
			}
			if (++g_linkThrottle < 15) {
				return;
			}
			g_linkThrottle = 0;
			auto*       player = Player();
			auto*       here = player->GetParentCell();
			auto&       portals = Portals::Get();
			const Color colors[2] = { Color::kBlue, Color::kOrange };
			RE::TESObjectREFR* ends[2] = { g.gateOrigin, g.gateDest };
			for (int e = 0; e < 2; ++e) {
				const Color c = colors[e];
				if (portals.GateOpen(c) || portals.Active(c)) {
					continue;  // already open, or the player placed that colour by hand
				}
				auto* marker = ends[e];
				auto* cell = marker->GetParentCell();
				if (!cell || !here || !cell->IsAttached()) {
					continue;
				}
				if (cell->IsInteriorCell() ? cell != here : (marker->GetWorldspace() != player->GetWorldspace() ||
																portal::Length(ToVec(marker->GetPosition()) - ToVec(player->GetPosition())) > 12000.0f)) {
					continue;
				}
				const Vec3 f = Forward(marker->GetAngleZ());
				const Vec3 center = ToVec(marker->GetPosition()) - f * kGateBack + Vec3{ 0.0f, 0.0f, kGateHeight };
				auto       other = ends[1 - e]->CreateRefHandle();
				portals.OpenGate(c, center, f, [other]() { Later([other]() { TravelLink(other); }); });
				logger::info("[link] {} end open at ({:.0f}, {:.0f}, {:.0f})", ColorName(c), center.x, center.y, center.z);
			}
		}

		// ---- Map Portal into a walled city ------------------------------------------------------
		// A walled city is a world of its own laid over the outer world's ground (same coordinates). The map's custom
		// marker only knows the outer world; arriving there inside the walls puts you in the outer world's low-detail
		// stand-in for the city (screenshot 147, Whiterun). So a click inside the walls goes where fast travel goes.
		//
		// Recorded in game (Nov 17, with a temporary fast-travel logger): fast travel to Riften, Windhelm, Whiterun, Solitude, Dragonsreach
		// and Karthwasten put the player inside the city's own world, on the chosen map marker's linked reference
		// when it has one (2-8 units off, its facing), else on the marker itself (its facing).
		//
		// "Inside the walls": the outline (convex hull) of the city world's teleport doors. Every house, shop and keep
		// door is inside, and the gates (doors out to the outer world) stand in the walls. Measured in Skyrim.esm:
		// Whiterun's doors span x 19367..30014 against its wall pieces' 19296..30784. Those doors are persistent, so
		// they are loaded at any time. A city world: a child world with a map marker of its own (fast travel lands
		// you in it) and at least one gate out to its parent; that rules out caves and dungeons laid out as worlds.
		//
		// Not discovered yet: the carriage drop-off outside the city instead (vanilla's CarriageSystemScript markers).

		struct Pt
		{
			float x, y;
		};

		struct City
		{
			RE::TESWorldSpace* world{ nullptr };
			std::vector<Pt>    hull;  // counter-clockwise
		};

		constexpr float kCityMargin = 256.0f;  // a click on the wall line, or just inside a gate, still counts

		// The doors leave corners of some cities outside their outline: Riften's southeast corner (the cemetery and
		// the Thieves Guild's cistern entrance) lies up to 900 units beyond it, so a click there landed in the outer
		// world's stand-in. And a click on the wall itself (its outer face is up to 1200 units out from the pieces'
		// centres) landed on top of the outer world's copy of the wall. Walls aren't persistent (not loaded until
		// you're near), so their corners are written down here, measured in Skyrim.esm:
		//   Whiterun, Riften: the outer face of the walls, i.e. the outline of the wall pieces' bounding boxes (both
		//     the city's and the outer world's copies; rubble, chunks and markers left out).
		//   Windhelm: the wall pieces' centres. Its pieces are huge and curved, so their boxes reach far over the
		//     river (2400+ units); its gate clicks work.
		// All of a city's doors lie inside. Solitude's and Markarth's wall pieces don't ring them (cliffs do), so
		// those keep the door outline.
		struct WallOutline
		{
			RE::FormID world;
			Pt         corners[21];
			int        count;
		};
		constexpr WallOutline kWallOutlines[] = {
			{ 0x1A26F /*Whiterun*/,
				{ { 18107, -8062 }, { 18137, -8400 }, { 21076, -10341 }, { 24089, -11387 }, { 24819, -11387 }, { 25707, -11084 }, { 26782, -9759 }, { 30089, -5068 }, { 30497, -4225 }, { 30740, -2613 }, { 31097, 1678 }, { 29142, 3998 }, { 27895, 4495 }, { 20312, -814 }, { 19939, -1181 }, { 19631, -1843 } },
				16 },
			{ 0x16BB4 /*Riften*/,
				{ { 170911, -100408 }, { 172500, -102459 }, { 174528, -102459 }, { 175576, -102432 }, { 177477, -100562 }, { 178005, -99461 }, { 178015, -97463 }, { 178015, -95000 }, { 177223, -93172 }, { 176390, -92232 }, { 174741, -92232 }, { 171859, -92257 }, { 171592, -92648 }, { 170911, -98726 } },
				14 },
			{ 0x1691D /*Windhelm*/,
				{ { 128960, 40896 }, { 129024, 37440 }, { 129280, 35456 }, { 129856, 34688 }, { 136896, 33600 }, { 142720, 36736 }, { 142144, 41216 },
					{ 132672, 43392 }, { 130624, 43328 }, { 129344, 42816 } },
				10 },
		};

		std::vector<Pt> ConvexHull(std::vector<Pt> a_pts)
		{
			std::sort(a_pts.begin(), a_pts.end(), [](const Pt& a, const Pt& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
			if (a_pts.size() < 3) {
				return a_pts;
			}
			const auto cross = [](const Pt& o, const Pt& a, const Pt& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
			std::vector<Pt> h(2 * a_pts.size());
			std::size_t     k = 0;
			for (std::size_t i = 0; i < a_pts.size(); ++i) {
				while (k >= 2 && cross(h[k - 2], h[k - 1], a_pts[i]) <= 0.0f) --k;
				h[k++] = a_pts[i];
			}
			for (std::size_t i = a_pts.size() - 1, t = k + 1; i > 0; --i) {
				while (k >= t && cross(h[k - 2], h[k - 1], a_pts[i - 1]) <= 0.0f) --k;
				h[k++] = a_pts[i - 1];
			}
			h.resize(k - 1);
			return h;
		}

		// Signed distance from a_p to the hull: negative inside.
		float HullDistance(const std::vector<Pt>& a_hull, Pt a_p)
		{
			float worst = -FLT_MAX;
			for (std::size_t i = 0; i < a_hull.size(); ++i) {
				const Pt    a = a_hull[i], b = a_hull[(i + 1) % a_hull.size()];
				const float ex = b.x - a.x, ey = b.y - a.y, len = std::sqrt(ex * ex + ey * ey);
				if (len < 1.0f) {
					continue;
				}
				// Outward normal of a counter-clockwise edge is (ey, -ex).
				worst = std::max(worst, ((a_p.x - a.x) * ey - (a_p.y - a.y) * ex) / len);
			}
			return worst;
		}

		const std::vector<City>& Cities()
		{
			static std::vector<City> list;
			static bool              built = false;
			if (built) {
				return list;
			}
			built = true;
			auto* data = RE::TESDataHandler::GetSingleton();
			if (!data) {
				return list;
			}
			for (auto* world : data->GetFormArray<RE::TESWorldSpace>()) {
				if (!world || !world->parentWorld || !world->persistentCell) {
					continue;
				}
				std::vector<Pt>           doors;
				std::vector<RE::NiPoint3> outerDoors;  // where the gates come out in the parent world
				int                       gates = 0, markers = 0;
				world->persistentCell->ForEachReference([&](RE::TESObjectREFR* a_ref) {
					if (!a_ref || a_ref->GetWorldspace() != world) {
						return RE::BSContainer::ForEachResult::kContinue;
					}
					if (a_ref->extraList.HasType<RE::ExtraMapMarker>()) {
						++markers;
					}
					auto* tele = a_ref->extraList.GetByType<RE::ExtraTeleport>();
					if (tele && tele->teleportData) {
						const auto p = a_ref->GetPosition();
						doors.push_back({ p.x, p.y });
						auto other = tele->teleportData->linkedDoor.get();
						if (other && other->GetWorldspace() == world->parentWorld) {
							++gates;
							outerDoors.push_back(other->GetPosition());
						}
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
				if (markers == 0 || gates == 0 || doors.size() < 3) {
					continue;
				}
				for (const auto& w : kWallOutlines) {
					if (w.world == world->GetFormID()) {
						doors.insert(doors.end(), w.corners, w.corners + w.count);
					}
				}
				City city{ world, ConvexHull(doors) };
				// A city overlays its parent's ground, so its gates come out right at its walls. A world with its own
				// coordinates (Fort Dawnguard's courtyard, DLC1HunterHQWorld) has its gate's other side far away.
				float gateGap = FLT_MAX;
				for (const auto& d : outerDoors) {
					gateGap = std::min(gateGap, HullDistance(city.hull, { d.x, d.y }));
				}
				if (gateGap > 2000.0f) {
					logger::info("[city] {:08X} '{}' skipped: its nearest gate comes out {:.0f} units from its outline, so it doesn't overlay the map", world->GetFormID(),
						world->GetFormEditorID(), gateGap);
					continue;
				}
				float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
				for (const auto& p : city.hull) {
					x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
				}
				logger::info("[city] {:08X} '{}' in {:08X}: {} doors ({} gates), {} map marker(s), gate {:.0f} from the outline; outline of {} corners within ({:.0f}, {:.0f}) to ({:.0f}, {:.0f})",
					world->GetFormID(), world->GetFormEditorID(), world->parentWorld->GetFormID(), doors.size(), gates, markers, gateGap, city.hull.size(), x0, y0, x1, y1);
				list.push_back(std::move(city));
			}
			return list;
		}

		// -> the walled city a_marker's spot is inside, or null.
		const City* CityAt(RE::TESObjectREFR* a_marker)
		{
			auto*      outer = a_marker->GetWorldspace();
			const auto pos = a_marker->GetPosition();
			for (const auto& city : Cities()) {
				if (city.world->parentWorld != outer) {
					continue;
				}
				const float d = HullDistance(city.hull, { pos.x, pos.y });
				if (d < 3000.0f) {  // log the near misses too: they show where the line is
					logger::info("[city] click ({:.0f}, {:.0f}) is {:.0f} units {} the outline of '{}'", pos.x, pos.y, std::abs(d), d <= 0.0f ? "inside" : "outside",
						city.world->GetFormEditorID());
				}
				if (d <= kCityMargin) {
					return &city;
				}
			}
			return nullptr;
		}

		// Fast travel's arrival spot for a map marker: its linked reference, or the marker itself.
		RE::TESObjectREFR* ArrivalSpot(RE::TESObjectREFR* a_mapMarker)
		{
			auto* linked = a_mapMarker->GetLinkedRef(nullptr);
			return linked ? linked : a_mapMarker;
		}

		// -> the discovered (fast-travelable) map marker in a_city nearest a_pos, or null. a_name: its place name.
		RE::TESObjectREFR* NearestCityMarker(const City& a_city, const RE::NiPoint3& a_pos, std::string& a_name)
		{
			RE::TESObjectREFR* best = nullptr;
			float              bestDist = 0.0f;
			for (const auto& handle : Player()->GetPlayerRuntimeData().currentMapMarkers) {
				auto ref = handle.get();
				if (!ref || ref->IsDisabled() || ref->GetWorldspace() != a_city.world) {
					continue;
				}
				auto* extra = ref->extraList.GetByType<RE::ExtraMapMarker>();
				const bool travel = extra && extra->mapData && extra->mapData->flags.all(RE::MapMarkerData::Flag::kVisible, RE::MapMarkerData::Flag::kCanTravelTo);
				logger::info("[city]   marker {:08X} '{}' at ({:.0f}, {:.0f}): {}", ref->GetFormID(), extra && extra->mapData ? extra->mapData->locationName.GetFullName() : "?",
					ref->GetPositionX(), ref->GetPositionY(), travel ? "can fast travel" : "not discovered");
				if (!travel) {
					continue;
				}
				const float dist = ref->GetPosition().GetDistance(a_pos);
				if (!best || dist < bestDist) {
					best = ref.get();
					bestDist = dist;
					a_name = extra->mapData->locationName.GetFullName();
				}
			}
			return best;
		}

		// The carriage drop-off nearest the city's gates (vanilla CarriageSystemScript properties, Skyrim.esm).
		RE::TESObjectREFR* CarriageStop(const City& a_city)
		{
			static constexpr RE::FormID kStops[] = { 0x108D8D /*Whiterun*/, 0x0B0EF6 /*Windhelm*/, 0x0B09FF /*Solitude*/, 0x0B0A00 /*Riften*/, 0x0B09FE /*Markarth*/ };
			Pt c{ 0.0f, 0.0f };
			for (const auto& p : a_city.hull) {
				c.x += p.x / a_city.hull.size(), c.y += p.y / a_city.hull.size();
			}
			RE::TESObjectREFR* best = nullptr;
			float              bestDist = 0.0f;
			for (const auto id : kStops) {
				auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
				if (!ref || ref->GetWorldspace() != a_city.world->parentWorld) {
					continue;
				}
				const float d = HullDistance(a_city.hull, { ref->GetPositionX(), ref->GetPositionY() });
				if (d < 15000.0f && (!best || d < bestDist)) {  // Windhelm's stands 9238 units out
					best = ref;
					bestDist = d;
				}
			}
			if (best) {
				logger::info("[city] carriage stop {:08X} at ({:.0f}, {:.0f}), {:.0f} units outside the outline", best->GetFormID(), best->GetPositionX(), best->GetPositionY(), bestDist);
			}
			return best;
		}

		void Travel(RE::ObjectRefHandle a_marker, RE::ObjectRefHandle a_icon)
		{
			auto marker = a_marker.get();
			if (!marker) {
				Msg("The marker is gone; the portal collapses.");
				return;
			}
			logger::info("[map] travelling to custom marker at ({:.0f}, {:.0f}, {:.0f}) in world {:08X}", marker->GetPositionX(), marker->GetPositionY(),
				marker->GetPositionZ(), marker->GetWorldspace() ? marker->GetWorldspace()->GetFormID() : 0);
			RE::TESObjectREFR* target = marker.get();
			const City*        city = nullptr;
			// Clicked on a place's icon: go where fast travel to it goes.
			if (auto icon = a_icon.get()) {
				auto*             extra = icon->extraList.GetByType<RE::ExtraMapMarker>();
				const std::string name = extra && extra->mapData ? extra->mapData->locationName.GetFullName() : "";
				const bool        travel = extra && extra->mapData && extra->mapData->flags.all(RE::MapMarkerData::Flag::kVisible, RE::MapMarkerData::Flag::kCanTravelTo);
				for (const auto& c : Cities()) {
					if (c.world == icon->GetWorldspace()) {
						city = &c;
					}
				}
				// Undiscovered too (except inside a walled city: the carriage stop, below): the spot under the icon is
				// often inside scenery (Nov 21, the Statue to Meridia: you had to climb out of it), while the marker's
				// own spot is where fast travel would stand you, on open ground by design.
				if (travel || !city) {
					target = ArrivalSpot(icon.get());
					logger::info("[map] clicked the icon of {:08X} '{}' ({}): arriving as fast travel does, at {:08X}", icon->GetFormID(), name,
						travel ? "discovered" : "not discovered yet", target->GetFormID());
					Msg(std::format("The portal opens at {}.", name).c_str());
					g_arrival = { .pending = true, .frames = 0, .toGround = false };
					Pursuit::OnTrip("Map Portal");
					Jail::OnPlayerTrip(target, "Map Portal");
					Player()->MoveTo(target);
					return;
				}
				logger::info("[map] clicked the icon of {:08X} '{}', not discovered yet, inside a walled city", icon->GetFormID(), name);
			}
			if (!city) {
				city = CityAt(marker.get());
			}
			if (city) {
				std::string name;
				if (auto* mm = NearestCityMarker(*city, marker->GetPosition(), name)) {
					target = ArrivalSpot(mm);
					logger::info("[map] inside '{}': arriving as fast travel to {:08X} '{}' does, at {:08X}", city->world->GetFormEditorID(), mm->GetFormID(), name, target->GetFormID());
					Msg(std::format("The portal opens at {}.", name).c_str());
				} else if (auto* stop = CarriageStop(*city)) {
					target = stop;
					logger::info("[map] inside '{}', nothing there discovered yet: arriving at the carriage stop", city->world->GetFormEditorID());
					Msg("You've never been inside those walls: the portal lets you out where the carriage stops.");
				} else {
					Msg("You've never been inside those walls, and the portal finds no way in; it collapses.");
					logger::info("[map] inside '{}', nothing discovered and no carriage stop: not travelling", city->world->GetFormEditorID());
					return;
				}
			}
			g_arrival = { .pending = true, .frames = 0, .toGround = target == marker.get() };
			Pursuit::OnTrip("Map Portal");
			Jail::OnPlayerTrip(target, "Map Portal");
			Player()->MoveTo(target);
		}

		// The map's custom marker sits at the height the map's terrain gave it, which can be under the
		// real ground or in the air. Once the cell is in, drop the player onto the surface below.
		void FinishArrival()
		{
			auto* player = Player();
			auto* cell = player->GetParentCell();
			if (!cell || !player->Is3DLoaded() || !cell->GetbhkWorld()) {
				return;
			}
			if (++g_arrival.frames < 10) {
				return;
			}
			const Vec3 pos = ToVec(player->GetPosition());
			// A fast-travel spot is already on the ground, and fast travel leaves you there. In game (Nov 17) the ray
			// from the Dragonsreach spot missed the steps (not in yet) and dropped the player 563 units, under the
			// terrain into the water.
			if (!g_arrival.toGround) {
				g_arrival.pending = false;
				logger::info("[map] arrived at a fast-travel spot, z {:.0f}: left as placed", pos.z);
				SetMarkerHere(g.gateDest, player->GetAngleZ());
				g_linkThrottle = 15;
				logger::info("[link] open: {} <-> {}", Describe(g.gateOrigin), Describe(g.gateDest));
				return;
			}
			// From well above first: the marker's height is the bare terrain, which can be buried inside a rock or
			// cliff (Nov 21, the ridge by Solitude's gate: the old ray, from 200 above, started inside the rock and
			// stood the player on the terrain within it). The highest surface up to kArrivalLift above is where you
			// can stand; under an overhang that means on top of it.
			constexpr float kArrivalLift = 2000.0f;
			// No body-zone skip (2026-12-03, a rock outcrop on the plains west of Whiterun): placed half inside the rock,
			// its top was inside the player's own standing space, so the ray skipped it four times and found "no ground".
			// The player's own capsule is still skipped (system group, and the hit ref).
			auto hit = Ray::Cast(cell, pos + Vec3{ 0.0f, 0.0f, kArrivalLift }, pos - Vec3{ 0.0f, 0.0f, 3000.0f }, player, RE::COL_LAYER::kLOS, false);
			if (!hit.hit) {
				hit = Ray::Cast(cell, pos + Vec3{ 0.0f, 0.0f, 200.0f }, pos - Vec3{ 0.0f, 0.0f, 3000.0f }, player, RE::COL_LAYER::kLOS, false);
			}
			// In game the first try (10 frames after the loading screen) found no ground at all: the
			// terrain's collision wasn't in yet. Keep trying for about 3 s before giving up.
			if (!hit.hit && g_arrival.frames < 180) {
				return;
			}
			g_arrival.pending = false;
			if (hit.hit && std::abs(hit.point.z - pos.z) > 20.0f) {
				const Vec3 feet = hit.point + Vec3{ 0.0f, 0.0f, 5.0f };
				logger::info("[map] arrival z {:.0f} -> ground {:.0f}", pos.z, feet.z);
				player->SetPosition(ToNi(feet), true);
				if (auto* cc = player->GetCharController()) {
					cc->fallStartHeight = feet.z;
					cc->fallTime = 0.0f;
				}
			} else {
				logger::info("[map] arrival z {:.0f}, ground {}", pos.z, hit.hit ? std::format("{:.0f}", hit.point.z) : "not found");
			}
			// You came out of the orange portal: the link's arrival end is here, facing the way you face.
			SetMarkerHere(g.gateDest, player->GetAngleZ());
			g_linkThrottle = 15;  // open the orange end on the next frame
			logger::info("[link] open: {} <-> {}", Describe(g.gateOrigin), Describe(g.gateDest));
		}

		void OnMapClosed()
		{
			if (!std::exchange(g_mapPending, false)) {
				return;
			}
			auto* player = Player();
			auto  marker = player->GetPlayerRuntimeData().playerMapMarker.get();
			if (!marker || marker->IsDisabled() || !marker->GetWorldspace()) {
				Msg("No custom marker was placed; the portal doesn't open.");
				logger::info("[map] closed without a usable custom marker ({})", marker ? "disabled or no worldspace" : "none");
				return;
			}
			// A new link replaces the old one.
			auto& portals = Portals::Get();
			for (const Color c : { Color::kBlue, Color::kOrange }) {
				if (portals.GateOpen(c)) {
					portals.Close(c);
				}
			}
			ParkMarker(g.gateDest);
			// Departure end: where you stand now; coming back, you step out of the blue sphere facing away from it.
			const float yaw = player->GetAngleZ();
			SetMarkerHere(g.gateOrigin, yaw + std::numbers::pi_v<float>);
			const Vec3 f = Forward(yaw + std::numbers::pi_v<float>);
			const Vec3 center = ToVec(player->GetPosition()) - f * kGateBack + Vec3{ 0.0f, 0.0f, kGateHeight };
			auto       handle = marker->CreateRefHandle();
			auto       icon = std::exchange(g_mapIcon, {});
			portals.OpenGate(Color::kBlue, center, f, [handle, icon]() { Later([handle, icon]() { Travel(handle, icon); }); });
			Msg("A portal opens in front of you. Step through.");
			logger::info("[map] gate open toward marker ({:.0f}, {:.0f}, {:.0f})", marker->GetPositionX(), marker->GetPositionY(), marker->GetPositionZ());
		}

		// Close Portals: every portal the mod has open, including the Map Portal link, whose two
		// persistent markers go back to the holding cell so MaintainLink doesn't reopen it.
		void ClosePortals()
		{
			g_mapPending = false;
			g_arrival.pending = false;
			ParkMarker(g.gateOrigin);
			ParkMarker(g.gateDest);
			Portals::Get().ClearAll("Close Portals");
			// Spheres a save carried into cells that weren't loaded at load time are not tracked; sweep them too.
			if (const int stray = Portals::Get().SweepStrays()) {
				logger::info("[close] removed {} untracked portal visual(s)", stray);
			}
			Msg("All portals closed.");
		}

		void MapPortal()
		{
			IfFastTravelAllowed(g.map, []() {
				g_mapPending = true;
				g_mapBefore = CurrentMarker();
				g_mapIcon = {};
				RE::UIMessageQueue::GetSingleton()->AddMessage(RE::MapMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kShow, nullptr);
				Msg("Click where the portal should open.");
			}, true);
		}

		// ---- Hollow Body: the physical-hit call ----------------------------------------------
		// Address Library ID 38627 is the shared physical-hit dispatcher on 1.7.104; the call at +0x4A8
		// receives (Actor* target, HitData&) and applies it. Verified bytes around the call (from
		// ConditionalArrowEmbedding, built for 1.7.104.0) are checked before patching.

		// What the difficulty setting multiplies damage TO the player by (applied after the hit hook: in
		// game a logged 21.3 took ~64 health on Legendary). Vanilla game settings, one per difficulty.
		float DifficultyMultToPlayer()
		{
			static constexpr const char* kNames[] = { "fDiffMultHPToPCVE", "fDiffMultHPToPCE", "fDiffMultHPToPCN", "fDiffMultHPToPCH", "fDiffMultHPToPCVH",
				"fDiffMultHPToPCL" };
			const auto difficulty = std::clamp(Player()->GetGameStatsData().difficulty, 0, 5);
			const auto* setting = RE::GameSettingCollection::GetSingleton()->GetSetting(kNames[difficulty]);
			return setting ? setting->GetFloat() : 1.0f;
		}

		// The pass-through chance is the active effect's magnitude (50 in the ESP). The effect has Power
		// Affects Magnitude, so dual casting multiplies it by fMagicDualCastingEffectivenessBase (2.2):
		// 110, i.e. every hit. Highest of any active instances; 0 when Hollow Body is not active.
		float HollowChance(RE::Actor* a_actor)
		{
			auto* mt = a_actor->AsMagicTarget();
			auto* list = mt ? mt->GetActiveEffectList() : nullptr;
			float chance = 0.0f;
			if (list) {
				for (auto* ae : *list) {
					if (ae && ae->GetBaseObject() == g.hollowFx &&
						!ae->flags.any(RE::ActiveEffect::Flag::kInactive, RE::ActiveEffect::Flag::kDispelled)) {
						chance = std::max(chance, ae->magnitude);
					}
				}
			}
			return std::min(chance, 100.0f);
		}

		// What a passed-through hit carries besides its damage: the weapon's enchantment, its poison and
		// the attacker's perk on-hit spells (entry point Apply Combat Hit Spell, e.g. the Falmer's poison).
		// Hits are processed on several worker threads, so the "this hit passed through" marker is
		// thread_local: set by HitHook, kept for the rest of the dispatcher (id 38627), cleared by its last
		// call (+0x522, the HitData destructor). Inside that span:
		//   - the perk on-hit spell call (+0x517, id 38766) is skipped. That function casts the spell
		//     FROM THE VICTIM onto the victim (instant caster of the target), so an AddTarget filter keyed
		//     on the attacker never sees it (first test 2026-11-30: Falmer poison passed, no log line);
		//   - the player's AddTarget refuses everything whose caster is the attacker or the player.
		// For kRiderWindow afterwards, enchantments/poisons from that attacker are refused too (in case the
		// engine applies some later). Debug logs each one.
		thread_local RE::Actor*               t_passAttacker{ nullptr };
		// The roll is made EARLY, at the weapon riders call (+0x194, id 38748: perk Apply Combat Hit Spell
		// [Falmer poison = perk crFalmerPoison01, entry 51], weapon enchantment + charge, weapon poison +
		// dose), which runs BEFORE the hit hook. A passed hit skips that call; HitHook reuses the roll.
		thread_local RE::Actor*               t_rollAttacker{ nullptr };
		thread_local bool                     t_rollPassed{ false };
		RE::ObjectRefHandle                   g_passAttacker;
		std::chrono::steady_clock::time_point g_passTime{};
		constexpr std::chrono::milliseconds   kRiderWindow{ 500 };

		bool OnHit(RE::Actor* a_target, RE::HitData& a_hit)
		{
			auto* player = Player();
			if (a_target != player || !g.hollowFx) {
				return false;
			}
			const float chance = HollowChance(player);
			const bool  active = chance > 0.0f;
			auto       attacker = a_hit.aggressor.get();
			// Melee: the flag, or a melee weapon with no projectile behind the hit (first live test: no
			// pass-through at all, so both are checked and every player hit is logged with Debug on).
			const bool melee = a_hit.flags.any(RE::HitData::Flag::kMeleeAttack) || (a_hit.weapon && a_hit.weapon->IsMelee() && !a_hit.sourceRef.get());
			// totalDamage may not be filled in yet at this call; fall back to the physical damage.
			const float dmg = a_hit.totalDamage > 0.0f ? a_hit.totalDamage : a_hit.physicalDamage;
			if (Settings::Get().debug) {
				logger::info("[hollow] hit on player: flags {:08X} melee {} total {:.1f} physical {:.1f} weapon {} source {} attacker {} hollow chance {:.0f}%",
					a_hit.flags.underlying(), melee, a_hit.totalDamage, a_hit.physicalDamage, a_hit.weapon ? a_hit.weapon->GetName() : "-",
					a_hit.sourceRef.get() ? "projectile" : "-", Describe(attacker.get()), chance);
			}
			// Use the early roll from the riders call when this hit had one (same attacker, same thread).
			const bool early = t_rollAttacker && t_rollAttacker == attacker.get();
			const bool rolled = early ? t_rollPassed : Roll() < chance;
			t_rollAttacker = nullptr;
			if (!active || !melee || !attacker || attacker.get() == player || dmg <= 0.0f || !rolled) {
				return false;
			}
			g_passAttacker = attacker->CreateRefHandle();
			g_passTime = std::chrono::steady_clock::now();
			// Trains only when it works, like vanilla's armor spells (experience when struck) and wards
			// (when they block); the effect's own SkillUsageMultiplier is 0, so casting gives nothing.
			if (const float xp = Settings::Get().hollowBodySkillXP; xp > 0.0f && !Settings::Get().noSkills) {
				player->AddSkillExperience(RE::ActorValue::kConjuration, xp);
			}
			a_hit.totalDamage = 0.0f;
			a_hit.physicalDamage = 0.0f;
			a_hit.targetedLimbDamage = 0.0f;
			a_hit.stagger = 0.0f;
			a_hit.pushBack = 0.0f;
			a_hit.flags.reset(RE::HitData::Flag::kCritical, RE::HitData::Flag::kSneakAttack, RE::HitData::Flag::kFatal, RE::HitData::Flag::kDismemberLimb,
				RE::HitData::Flag::kExplodeLimb, RE::HitData::Flag::kCrippleLimb, RE::HitData::Flag::kDisarm);
			// The attacker gets what the player would have taken: the hit's damage times the difficulty
			// multiplier the engine applies to damage on the player (user's choice, 2026-10-14).
			const float mult = DifficultyMultToPlayer();
			Later([h = attacker->CreateRefHandle(), dmg, mult]() {
				auto ref = h.get();
				auto* a = ref ? ref->As<RE::Actor>() : nullptr;
				if (a && !a->IsDead()) {
					Fx::Flash(Fx::Kind::kDiscBlue, Chest(Player()) + Facing(Player()) * 35.0f, 0.3f, 0.6f);
					Fx::Flash(Fx::Kind::kDiscOrange, Chest(a), 0.3f, 0.6f);
					a->AsActorValueOwner()->DamageActorValue(RE::ActorValue::kHealth, dmg * mult);
					logger::info("[hollow] {:.1f} melee damage (x{:.2f} difficulty) passed through the player into {}", dmg * mult, mult, Describe(a));
				}
			});
			return true;
		}

		struct HitHook
		{
			static void thunk(RE::Actor* a_target, RE::HitData& a_hit)
			{
				const bool passed = OnHit(a_target, a_hit);
				auto       attacker = a_hit.aggressor.get();
				t_passAttacker = passed ? attacker.get() : nullptr;
				func(a_target, a_hit);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// id 38627 +0x194: the weapon riders (attacker, weapon entry, flag, target). Rolls Hollow Body early.
		struct RidersHook
		{
			static void thunk(RE::Actor* a_attacker, void* a_weapon, bool a_flag, RE::Actor* a_target)
			{
				t_rollAttacker = nullptr;
				auto* player = Player();
				if (a_target == player && g.hollowFx && a_attacker && a_attacker != player) {
					const float chance = HollowChance(player);
					if (chance > 0.0f) {
						t_rollAttacker = a_attacker;
						t_rollPassed = Roll() < chance;
						if (t_rollPassed) {
							if (Settings::Get().debug) {
								logger::info("[hollow] weapon riders (on-hit perk spell, enchantment, poison) of {} skipped (hit passes through)",
									Describe(a_attacker));
							}
							return;
						}
					}
				}
				func(a_attacker, a_weapon, a_flag, a_target);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// id 38627 +0x517: the perk on-hit spell (target, spell, attacker, ...). Skipped for a passed-through hit.
		struct PerkHitSpellHook
		{
			static void thunk(RE::Actor* a_target, RE::MagicItem* a_spell, RE::Actor* a_attacker, void* a_arg)
			{
				if (t_passAttacker && a_target == Player()) {
					if (Settings::Get().debug) {
						logger::info("[hollow] on-hit spell '{}' {:08X} from {} skipped (hit passed through)", a_spell ? a_spell->GetName() : "-",
							a_spell ? a_spell->GetFormID() : 0, Describe(a_attacker));
					}
					return;
				}
				func(a_target, a_spell, a_attacker, a_arg);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// id 38627 +0x522: the dispatcher's last call (destroys its HitData); ends the passed-through span.
		struct HitEndHook
		{
			static void thunk(void* a_hitData)
			{
				t_passAttacker = nullptr;
				t_rollAttacker = nullptr;
				func(a_hitData);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// The player's MagicTarget::AddTarget (PlayerCharacter vtable 4 = its MagicTarget part, slot 1).
		struct AddTargetHook
		{
			static bool thunk(RE::MagicTarget* a_this, RE::MagicTarget::AddTargetData& a_data)
			{
				if (a_data.caster && a_data.magicItem) {
					const bool during = t_passAttacker && (a_data.caster == t_passAttacker || a_data.caster == Player());
					bool       recent = false;
					if (!during && g_passAttacker) {
						auto ref = g_passAttacker.get();
						recent = ref && ref.get() == a_data.caster && std::chrono::steady_clock::now() - g_passTime < kRiderWindow;
					}
					if (during || recent) {
						const auto type = a_data.magicItem->GetSpellType();
						const bool rider = type == RE::MagicSystem::SpellType::kEnchantment || a_data.magicItem->IsPoison();
						const bool block = during || rider;
						if (Settings::Get().debug) {
							logger::info("[hollow] {} '{}' {:08X} (type {}, source {}) from {} {} the pass-through hit: {}",
								rider ? "rider" : "spell", a_data.magicItem->GetName(), a_data.magicItem->GetFormID(), static_cast<int>(type),
								a_data.source ? a_data.source->GetName() : "-", Describe(a_data.caster), during ? "during" : "just after",
								block ? "BLOCKED" : "let through");
						}
						if (block) {
							return false;
						}
					}
				}
				return func(a_this, a_data);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};

		// 0 = not tried, 1 = installed, 2 = refused (logged once). Tried at kDataLoaded and again each frame
		// until the player exists. AsMagicTarget() (not static_cast) because the MagicTarget base sits at a
		// different offset on SE and AE; a static_cast read the wrong word on 1.7.104 (first build, 2026-11-30).
		int g_addTargetHook{ 0 };

		void InstallAddTargetHook()
		{
			if (g_addTargetHook != 0 || !g_hitHook) {
				return;
			}
			auto* player = Player();
			auto* mt = player ? player->AsMagicTarget() : nullptr;
			if (!mt) {
				return;  // retry next frame
			}
			REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[4] };
			const auto actual = *reinterpret_cast<std::uintptr_t*>(mt);
			if (actual != vtbl.address()) {
				g_addTargetHook = 2;
				logger::warn("[hollow] player MagicTarget vtable {:#x} != expected {:#x}; enchantments/poisons will still pass Hollow Body",
					actual - REL::Module::get().base(), vtbl.address() - REL::Module::get().base());
				return;
			}
			AddTargetHook::func = vtbl.write_vfunc(1, AddTargetHook::thunk);
			g_addTargetHook = 1;
			logger::info("[hollow] AddTarget hook installed (enchantments and poisons of passed-through hits are refused)");
		}

		void InstallHitHook()
		{
			// The same dispatcher on both runtimes: AE id 38627 (checked on 1.7.104 and 1.6.1170) and SE id 37673
			// (1.5.97, found 2026-12-08 by matching its call sequence to the AE one with tools/re/port_func.py; the
			// four calls below take the same arguments in the same order, only the stack slots and registers that set
			// them up differ). The bytes around each call are the real guard: where they differ, nothing is patched.
			// docs/VERSIONS.md.
			struct Sites
			{
				std::uint64_t                  id;
				std::size_t                    hit, riders, perk, end;
				std::span<const std::uint8_t>  hitPrefix, hitSuffix, ridersPrefix, perkPrefix, endPrefix;
			};
			static constexpr std::uint8_t aeHitPre[]{ 0x48, 0x8D, 0x54, 0x24, 0x50, 0x48, 0x8B, 0xCF };
			static constexpr std::uint8_t aeHitSuf[]{ 0xF3, 0x0F, 0x10, 0x8C, 0x24, 0xCC, 0x00, 0x00, 0x00 };
			static constexpr std::uint8_t aeRiders[]{ 0x4C, 0x8B, 0xCF, 0x44, 0x0F, 0xB6, 0xC6, 0x48, 0x8B, 0xD5, 0x48, 0x8B, 0xCB };
			static constexpr std::uint8_t aePerk[]{ 0x4C, 0x8B, 0x4C, 0x24, 0x30, 0x4C, 0x8B, 0xC3, 0x48, 0x8B, 0xCF };
			static constexpr std::uint8_t aeEnd[]{ 0x48, 0x8D, 0x4C, 0x24, 0x50 };
			// 1.5.97: HitData at [rsp+40h] (AE 50h), the weapon in r14 (AE rbp), the perk call's 4th argument in r12
			// (AE [rsp+30h]).
			static constexpr std::uint8_t seHitPre[]{ 0x48, 0x8D, 0x54, 0x24, 0x40, 0x48, 0x8B, 0xCF };
			static constexpr std::uint8_t seHitSuf[]{ 0xF3, 0x0F, 0x10, 0x8C, 0x24, 0xBC, 0x00, 0x00, 0x00 };
			static constexpr std::uint8_t seRiders[]{ 0x4C, 0x8B, 0xCF, 0x44, 0x0F, 0xB6, 0xC6, 0x49, 0x8B, 0xD6, 0x48, 0x8B, 0xCB };
			static constexpr std::uint8_t sePerk[]{ 0x4D, 0x8B, 0xCC, 0x4C, 0x8B, 0xC3, 0x48, 0x8B, 0xCF };
			static constexpr std::uint8_t seEnd[]{ 0x48, 0x8D, 0x4C, 0x24, 0x40 };
			const Sites s = REL::Module::IsAE() ?
			                    Sites{ 38627, 0x4A8, 0x194, 0x517, 0x522, aeHitPre, aeHitSuf, aeRiders, aePerk, aeEnd } :
			                    Sites{ 37673, 0x3C0, 0x185, 0x429, 0x434, seHitPre, seHitSuf, seRiders, sePerk, seEnd };
			auto matches = [](std::uintptr_t a_site, std::span<const std::uint8_t> a_before, std::span<const std::uint8_t> a_after) {
				const auto* p = reinterpret_cast<const std::uint8_t*>(a_site);
				return std::equal(a_before.begin(), a_before.end(), p - a_before.size()) && p[0] == 0xE8 &&
				       std::equal(a_after.begin(), a_after.end(), p + 5);
			};
			const REL::Relocation<std::uintptr_t> dispatcher{ REL::ID(s.id) };
			const auto                            site = dispatcher.address() + s.hit;
			if (!matches(site, s.hitPrefix, s.hitSuffix)) {
				logger::warn("[hollow] unexpected bytes at the hit call (id {} +{:#x}); Hollow Body is off (no patch written)", s.id, s.hit);
				logger::warn("[hollow] at the hit call: already patched by another mod? found {}", HookOwner::Describe(site));
				return;
			}
			// The three other calls in the same dispatcher.
			const auto ridersSite = dispatcher.address() + s.riders;
			const auto perkSite = dispatcher.address() + s.perk;
			const auto endSite = dispatcher.address() + s.end;
			const bool earlyOk = matches(ridersSite, s.ridersPrefix, {});
			const bool ridersOk = matches(perkSite, s.perkPrefix, {}) && matches(endSite, s.endPrefix, {});
			SKSE::AllocTrampoline(80);
			HitHook::func = SKSE::GetTrampoline().write_call<5>(site, HitHook::thunk);
			if (ridersOk && earlyOk) {
				HitEndHook::func = SKSE::GetTrampoline().write_call<5>(endSite, HitEndHook::thunk);
				RidersHook::func = SKSE::GetTrampoline().write_call<5>(ridersSite, RidersHook::thunk);
				PerkHitSpellHook::func = SKSE::GetTrampoline().write_call<5>(perkSite, PerkHitSpellHook::thunk);
				logger::info("[hollow] on-hit spell hooks installed (perk spells of passed-through hits are skipped)");
			} else {
				logger::warn("[hollow] unexpected bytes at the on-hit spell calls; perk on-hit spells (e.g. Falmer poison) still pass Hollow Body");
				for (const auto [name, at, ok] : { std::tuple{ "riders call", ridersSite, earlyOk }, std::tuple{ "perk call", perkSite, matches(perkSite, s.perkPrefix, {}) },
						 std::tuple{ "end call", endSite, matches(endSite, s.endPrefix, {}) } }) {
					if (!ok) {
						logger::warn("[hollow] at the {}: already patched by another mod? found {}", name, HookOwner::Describe(at));
					}
				}
			}
			g_hitHook = true;
			logger::info("[hollow] hit hook installed at {:#x}", site - REL::Module::get().base());
			InstallAddTargetHook();
		}

		// ---- Event sinks -----------------------------------------------------------------------

		class CastSink : public RE::BSTEventSink<RE::TESSpellCastEvent>
		{
		public:
			static CastSink* Get()
			{
				static CastSink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESSpellCastEvent* a_event, RE::BSTEventSource<RE::TESSpellCastEvent>*) override
			{
				if (!a_event || !a_event->object || !a_event->object->IsPlayerRef()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const RE::FormID spell = a_event->spell;
				const bool       dual = Rock::IsSpell(spell) && Rock::WasDualCast(spell);
				Later([spell, dual]() { OnPlayerCast(spell, dual); });
				return RE::BSEventNotifyControl::kContinue;
			}

			static void OnPlayerCast(RE::FormID a_spell, bool a_dual)
			{
				const auto is = [&](RE::SpellItem* s) { return s && s->GetFormID() == a_spell; };
				if (is(g.focus)) Focus::Toggle();
				else if (is(g.reach)) ReachThrough();
				else if (is(g.longReach)) LongReach();
				else if (is(g.pocket)) {
					if (g.chest) {
						Fx::Flash(Fx::Kind::kDiscPurple, Hand(Player()) + Facing(Player()) * 40.0f, 0.45f, 2.0f);
						PocketLedger::BeforeOpen();
						g.chest->ActivateRef(Player(), 0, nullptr, 1, false);
					}
				} else if (is(g.disarm)) {
					// Snapshot weapons already on the ground near the player before the effect lands.
					// If the effect already landed (and armed the watch), keep that one.
					if (g_disarm && g_disarm->target.get()) {
						return;
					}
					g_disarm = DisarmWatch{ .target = {}, .until = Portals::Now() + 3.0, .before = WeaponsNear(Player(), 3500.0f) };
				} else if (is(g.anchor)) SetMarker(g.recallAnchor, "Portal Anchor set. Return to Anchor will bring you back here.");
				else if (is(g.exileMark)) SetMarker(g.exileAnchor, "Exile Mark set. Exile sends its targets here.");
				else if (is(g.recall)) Recall();
				else if (is(g.map)) MapPortal();
				else if (is(g.closeAll)) ClosePortals();
				else if (Rock::IsSpell(a_spell)) Rock::OnCast(a_dual);
			}
		};

		class ApplySink : public RE::BSTEventSink<RE::TESMagicEffectApplyEvent>
		{
		public:
			static ApplySink* Get()
			{
				static ApplySink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* a_event, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
			{
				if (!a_event || !a_event->caster || !a_event->caster->IsPlayerRef() || !a_event->target) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const RE::FormID fx = a_event->magicEffect;
				auto*            target = a_event->target->As<RE::Actor>();
				if (!target) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto handle = target->CreateRefHandle();
				if (g.exileFx && fx == g.exileFx->GetFormID()) {
					const bool dual = g.exile && Rock::WasDualCast(g.exile->GetFormID());
					Later([handle, dual]() {
						auto ref = handle.get();
						if (auto* a = ref ? ref->As<RE::Actor>() : nullptr) {
							Exile(a, dual);
						}
					});
				} else if (Rock::IsEffect(fx)) {
					Later([handle]() { Rock::OnLanded(handle); });
				} else if (g.disarmFx && fx == g.disarmFx->GetFormID()) {
					logger::info("[disarm] effect landed on {} (level {}, dual cast {}, weapon watch {}, weapon state {}, in combat {}, right hand {}, left hand {})", Describe(target),
						target->GetLevel(), g.disarm && Rock::WasDualCast(g.disarm->GetFormID()), g_disarm ? "armed" : "not armed", static_cast<int>(target->GetWeaponState()), target->IsInCombat(),
						target->GetEquippedObject(false) ? target->GetEquippedObject(false)->GetName() : "-",
						target->GetEquippedObject(true) ? target->GetEquippedObject(true)->GetName() : "-");
					Later([handle]() {
						auto ref = handle.get();
						if (auto* a = ref ? ref->As<RE::Actor>() : nullptr) {
							// Same readings on the main thread, a frame later (the landing line is read off-thread).
							logger::info("[disarm] a frame later: weapon state {}, in combat {}, right hand {}, left hand {}", static_cast<int>(a->GetWeaponState()), a->IsInCombat(),
								a->GetEquippedObject(false) ? a->GetEquippedObject(false)->GetName() : "-", a->GetEquippedObject(true) ? a->GetEquippedObject(true)->GetName() : "-");
							// The cast event can arrive after the projectile has already landed; arm the watch here then.
							if (!g_disarm) {
								g_disarm = DisarmWatch{ .target = {}, .until = Portals::Now() + 3.0, .before = WeaponsNear(Player(), 3500.0f), .atLanding = true };
								logger::info("[disarm] watch armed at landing (cast event had not run)");
							}
							g_disarm->target = a->CreateRefHandle();
							g_disarm->landed = Portals::Now();
							g_disarm->until = std::max(g_disarm->until, g_disarm->landed + 8.0);  // outlast the engine effect before forcing
							g_disarm->forced = false;
							Fx::Flash(Fx::Kind::kDiscBlue, Hand(a), 0.3f, 1.4f);
						}
					});
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		class MenuSink : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			static MenuSink* Get()
			{
				static MenuSink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (!a_event) {
					return RE::BSEventNotifyControl::kContinue;
				}
				if (!a_event->opening && a_event->menuName == RE::MapMenu::MENU_NAME) {
					Later([]() { OnMapClosed(); });
				} else if (a_event->opening && a_event->menuName == RE::LoadingMenu::MENU_NAME) {
					Later([]() {
						Focus::Cancel("loading screen");
						if (g_relock.active) {
							g_relock.sawLoading = true;  // frames may not run while it is up
						}
					});
				} else if (a_event->menuName == RE::ContainerMenu::MENU_NAME) {
					const bool opening = a_event->opening;
					Later([opening]() {
						OnContainerMenu(opening);
						if (!opening) {
							PocketLedger::OnContainerMenuClosed();
						}
					});
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void LoadForms()
	{
		auto*      dh = RE::TESDataHandler::GetSingleton();
		const auto spell = [&](RE::FormID id) { return dh->LookupForm<RE::SpellItem>(id, kPluginFile); };
		g.focus = spell(kFocusSpell);
		g.reach = spell(kReachSpell);
		g.longReach = spell(kLongReachSpell);
		g.pocket = spell(kPocketSpell);
		g.disarm = spell(kDisarmSpell);
		g.exile = spell(kExileSpell);
		g.anchor = spell(kAnchorSpell);
		g.recall = spell(kRecallSpell);
		g.exileMark = spell(kExileMarkSpell);
		g.map = spell(kMapSpell);
		g.closeAll = spell(kCloseSpell);
		g.disarmFx = dh->LookupForm<RE::EffectSetting>(kDisarmEffect, kPluginFile);
		g.hollowFx = dh->LookupForm<RE::EffectSetting>(kHollowEffect, kPluginFile);
		g.exileFx = dh->LookupForm<RE::EffectSetting>(kExileEffect, kPluginFile);
		g.cell = dh->LookupForm<RE::TESObjectCELL>(kHoldingCell, kPluginFile);
		const auto ref = [&](RE::FormID id) {
			auto* f = dh->LookupForm(id, kPluginFile);
			return f ? f->As<RE::TESObjectREFR>() : nullptr;
		};
		g.chest = ref(kPocketChestRef);
		PocketLedger::SetChest(g.chest);
		g.recallAnchor = ref(kRecallAnchorRef);
		g.exileAnchor = ref(kExileAnchorRef);
		g.gateOrigin = ref(kGateOriginRef);
		g.gateDest = ref(kGateDestRef);

		const bool spells = g.focus && g.reach && g.longReach && g.pocket && g.disarm && g.exile && g.anchor && g.recall && g.exileMark && g.map && g.closeAll;
		const bool rest = g.disarmFx && g.hollowFx && g.exileFx && g.cell && g.chest && g.recallAnchor && g.exileAnchor && g.gateOrigin && g.gateDest;
		if (!spells || !rest) {
			logger::warn("[spot] some power records are missing from {} (spells {}, effects/cell/refs {})", kPluginFile, spells, rest);
		} else {
			logger::info("[spot] powers loaded; holding cell {:08X}, pocket chest {:08X}", g.cell->GetFormID(), g.chest->GetFormID());
		}

		if (const auto* info = RE::BGSEntryPoint::GetEntryPoint(RE::BGSEntryPoint::ENTRY_POINT::kModLockpickingCrimeChance)) {
			g_crimeEntryParams = info->parameters.count;
			logger::info("[reach] engine entry point {}: '{}', {} parameter(s)", static_cast<int>(RE::BGSEntryPoint::ENTRY_POINT::kModLockpickingCrimeChance),
				info->name ? info->name : "?", g_crimeEntryParams);
		}
	}

	void Install()
	{
		auto* events = RE::ScriptEventSourceHolder::GetSingleton();
		events->AddEventSink<RE::TESSpellCastEvent>(CastSink::Get());
		events->AddEventSink<RE::TESMagicEffectApplyEvent>(ApplySink::Get());
		RE::UI::GetSingleton()->AddEventSink<RE::MenuOpenCloseEvent>(MenuSink::Get());
		if (auto* idm = RE::BSInputDeviceManager::GetSingleton()) {
			idm->AddEventSink<RE::InputEvent*>(MapClickSink::Get());
		}
		InstallHitHook();
	}

	bool HoldCastXP(RE::ActorValue a_skill, float a_points, RE::TESForm* a_object)
	{
		if (g_xpReplay || !a_object || !Refusable(a_object->GetFormID())) {
			return false;
		}
		const auto       id = a_object->GetFormID();
		std::scoped_lock lock(g_xpLock);
		const auto       now = XPClock::now();
		if (const auto it = std::find_if(g_refused.begin(), g_refused.end(), [&](const auto& r) { return r.first == id && now - r.second <= kXPWait; });
			it != g_refused.end()) {
			g_refused.erase(it);
			logger::info("[xp] {:08X} '{}' was refused: its cast XP {:+.2f} dropped", id, a_object->GetName(), a_points);
			return true;
		}
		g_heldXP.push_back({ id, a_skill, a_points, now });
		return true;
	}

	void OnFrame()
	{
		InstallAddTargetHook();  // no-op once tried
		ReleaseHeldXP();
		UpdateDisarm();
		UpdateArrivalFlash();
		UpdatePickpocket();
		UpdateRelock();
		if (g_arrival.pending) {
			if (RE::UI::GetSingleton()->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
				g_arrival.frames = 0;
			} else {
				FinishArrival();
			}
		}
		MaintainLink();
	}

	void Reset()
	{
		RelockDoor("loading a save");  // never leave a door unlocked in the game being left
		RelockChest("before loading a save");
		g_chestRelock = {};
		g_disarm.reset();
		g_disarmMoved.clear();
		g_mapPending = false;
		g_arrival = {};
		g_linkThrottle = 0;
		g_arrivalFlash = 0;
		g_pick = {};
		std::scoped_lock lock(g_xpLock);  // XP held from the game being left is not paid into the next one
		g_heldXP.clear();
		g_refused.clear();
	}
}
