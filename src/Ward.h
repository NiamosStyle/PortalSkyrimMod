#pragma once

#include "Fx.h"
#include "ward/math.h"

#include <mutex>

namespace ps
{
	// Reflection Ward (folded in from the standalone ReflectionWard mod, 2026-10-14): a Conjuration
	// concentration ward that mirrors incoming missile spells and arrows back as the caster's own.
	// In game a portal circle (Fx disc) hangs at the front of the ward instead of the vanilla dome.
	// All state and behaviour. Every method runs on the game's main thread (called from the
	// PlayerCharacter::Update and Projectile::UpdateImpl hooks and SKSE messages).
	class Ward
	{
	public:
		static Ward& Get();

		bool LoadForms();      // kDataLoaded: look up our records; false = plugin missing, nothing hooked
		void ApplySettings();  // push changed settings into live state (Magicka cost)
		void Reset();          // kPreLoadGame / kNewGame: forget per-projectile history and the ward state

		// Hooks
		void OnPlayerUpdate(RE::PlayerCharacter* a_player);
		void BeforeProjectileUpdate(RE::Projectile* a_proj, float a_delta, bool a_arrow);
		void AfterProjectileUpdate(RE::Projectile* a_proj, const RE::NiPoint3& a_before, bool a_arrow);
		// Flame and Beam projectile updates (test tracing only; they are never reflected here).
		void TraceProjectile(RE::Projectile* a_proj, const char* a_kind);

		// Ward-hit event (TESMagicWardHitEvent, the event behind Papyrus OnWardHit). Queued, handled on
		// the next player update.
		void QueueWardHit(RE::TESObjectREFR* a_target, RE::TESObjectREFR* a_caster, RE::FormID a_spell, std::uint32_t a_status);

	private:
		// Streams, beams and breath (docs/WARD_BEAMS.md, Method 1): the ward's WardPower effect lets the
		// engine absorb them; each absorbed hit is re-cast at the attacker from an orange portal beside
		// the player, by an invisible marker (a non-actor caster, as vanilla traps), blamed on the player.
		struct WardHit
		{
			RE::ObjectRefHandle caster;
			RE::FormID          spell{ 0 };
			std::uint32_t       status{ 0 };
		};
		struct Echo
		{
			bool                running{ false };  // a concentration echo is being cast
			RE::SpellItem*      spell{ nullptr };
			RE::ObjectRefHandle attacker;
			double              lastHit{ 0.0 };     // real seconds: the last absorbed hit of this stream
			double              lastCast{ 0.0 };    // the last CastSpellImmediate (start, re-aim, or a one-shot echo)
			ward::Vec3          aimedAt{};          // attacker position at the last cast
			ward::Vec3          castFrom{};         // exit portal position at the last cast
			double              shownUntil{ 0.0 };  // the orange portal stays open until then
			float               xpSeconds{ 0.0f };
		};

		void               HoldWardPower(RE::PlayerCharacter* a_player);
		void               DropWardPower(RE::PlayerCharacter* a_player);
		void               SetWardStrength(RE::PlayerCharacter* a_player);
		void               ApplyWardCost();
		[[nodiscard]] RE::Effect* WardEffectItem() const;
		void               HandleWardHits(RE::PlayerCharacter* a_player);
		void               UpdateEcho(RE::PlayerCharacter* a_player, double a_delta);
		void               StopEcho(const char* a_why);
		bool               CastEcho(RE::PlayerCharacter* a_player, RE::SpellItem* a_spell, RE::Actor* a_attacker);
		[[nodiscard]] ward::Vec3 ExitPointFor(RE::Actor* a_attacker) const;
		[[nodiscard]] bool       EchoClear(RE::Actor* a_attacker) const;
		RE::TESObjectREFR* Emitter(RE::PlayerCharacter* a_player);
		void               DropEmitter();

	public:
		void PrepareEchoProjectile(RE::Projectile* a_proj);  // hook: before any projectile update

		// Destruction XP from sent-back missiles and Archery XP from sent-back arrows are dropped (user, 2026-11-28); the
		// player stays the caster/shooter (kill credit). The engine's hit XP keeps no link to our projectile (a scope around
		// its update and explosion hooks both missed it, 2026-11-28), but each grant names its skill (and, for spells, the
		// spell): so TryReflect books one grant per missile/arrow sent back, and the XP hooks drop the next matching grant
		// while the booking lasts (3 s). Arrows match any Archery grant: you can't hold a ward and loose a bow at once.
		// XP hooks (PlayerCharacter::UseSkill vfunc and AddSkillExperience): true = drop this grant.
		bool FilterSkillXP(const char* a_via, RE::ActorValue a_skill, float a_points, RE::TESForm* a_object, const void* a_ret);

	private:
		ward::Vec3                                  _exitPoint{};       // where the orange exit portal is (beside the attacker)
		double                                      _lastTooCloseLog{ -10.0 };
		std::unordered_set<const void*>             _prepared;          // echo projectiles already put in the player's group
		struct XPDebt
		{
			RE::ActorValue                        skill{ RE::ActorValue::kDestruction };
			RE::FormID                            object{ 0 };  // the grant's form (the spell); 0 = any (arrows)
			std::chrono::steady_clock::time_point until{};
		};
		std::vector<XPDebt>                         _xpDebts;           // skill grants to drop (one per missile/arrow sent back)
		std::vector<XPDebt>                         _echoNoXP;          // Immersive Roleplay: spells echoed lately; all their XP dropped
		std::mutex                                  _xpLock;
		void BookXPDebt(RE::ActorValue a_skill, RE::FormID a_object);
		static constexpr int                        kSkillCount = 18;
		float                                       _meter[kSkillCount][2]{};  // XPTrace: last level + xp of every skill
		bool                                        _meterSeen{ false };
		void WatchSkillMeters(RE::PlayerCharacter* a_player);

		// Test controls (docs/WARD_BEAMS.md "Test harness"): read from PortalSpheres_Test.ini next to the
		// log, re-read when the file changes, so a test script can switch them while the game runs.
		// Absent file = everything off / the default behaviour.
		struct TestControls
		{
			bool trace{ false };  // log echo + attacker flame/beam projectiles, ward effect flags, why the ward ended
			// 0 never re-aim; 1 re-cast (does nothing to a running stream: proven 2026-11-24); 2 interrupt, then
			// re-cast (the default: the stream follows, 2026-11-24); 3 interrupt, fresh marker, re-cast
			int  reaim{ 2 };
			bool xp{ false };  // log every magic-school skill XP grant (any skill: amount, source form, caller) and skill-meter change
		};
		struct TraceEntry
		{
			const void* proj{ nullptr };
			double      lastLog{ -1.0 };
			std::uint32_t lines{ 0 };
			bool        impactLogged{ false };
		};
		void PollTestFile();
		void TraceWardEffect(RE::PlayerCharacter* a_player);
		void LogWardEnd(RE::PlayerCharacter* a_player);

		TestControls                                _test;
		std::filesystem::file_time_type             _testStamp{};
		bool                                        _testFileSeen{ false };
		double                                      _testNextCheck{ 0.0 };
		std::unordered_map<RE::FormID, TraceEntry>  _trace;
		std::uint32_t                               _wardFlags{ 0xFFFFFFFF };  // ward ActiveEffect flags last frame (trace)
		float                                       _wardElapsed{ 0.0f };
		float                                       _wardMagnitude{ 0.0f };
		int                                         _handState[2]{ -1, -1 };

		double                                      _clock{ 0.0 };  // real seconds, advanced in OnPlayerUpdate
		std::chrono::steady_clock::time_point       _lastTick{};
		float                                       _blockedSinceLog{ 0.0f };
		double                                      _lastPowerLog{ 0.0 };
		double                                      _lastStrengthLog{ -10.0 };
		Echo                                        _echo;
		RE::ObjectRefHandle                         _emitter;
		Fx::Ghost                                   _exitDisc;
		std::vector<WardHit>                        _hits;
		std::mutex                                  _hitsLock;
		std::unordered_map<RE::FormID, double>      _oneShotLast;  // per spell: the last one-shot echo

	private:
		struct State
		{
			bool          active{ false };
			ward::Cap     cap;
			std::uint32_t group{ 0 };  // the caster's Havok collision group (CFilter system group)
		};

		// Per-projectile history: projectile FormIDs are recycled, so the pointer is checked too.
		struct Track
		{
			const void*   proj{ nullptr };
			bool          moved{ false };  // moved >= 1 unit in its last update (stuck arrows keep a stale velocity)
			std::uint64_t seen{ 0 };       // frame counter at the last update
		};

		[[nodiscard]] bool Eligible(RE::Projectile* a_proj, bool a_arrow, RE::PlayerCharacter* a_player) const;
		bool               TryReflect(RE::Projectile* a_proj, const ward::Vec3& a_p0, const ward::Vec3& a_p1, bool a_arrow, const char* a_phase);
		void               Prune();

		RE::EffectSetting*          _effect{ nullptr };
		RE::SpellItem*              _spell{ nullptr };
		RE::BGSSoundDescriptorForm* _sound{ nullptr };
		float                       _vanillaBaseCost{ 0.65f };
		float                       _loadItemCost{ 0.0f };       // the ward effect's cost as the engine computed it at load
		float                       _loadItemMagnitude{ 60.0f }; // ...for this record magnitude
		std::vector<float>          _loadCosts;                  // every effect's cost at load (Immersive Roleplay scales them all)
		float                       _lastImmersiveCost{ -1.0f }; // the per-second cost last set for Immersive Roleplay (log on change)
		Fx::Ghost                   _disc;  // the portal circle at the front of the ward

		State                                      _state;
		std::uint64_t                              _frame{ 0 };
		std::uint32_t                              _reflectedThisCast{ 0 };
		std::unordered_map<RE::FormID, Track>      _tracks;
		// Projectile updates are expected on the main thread (Portal Spheres relied on that), but the
		// map is written for every projectile every frame, so it is locked anyway: uncontended, ~free.
		mutable std::mutex                         _tracksLock;
	};
}
