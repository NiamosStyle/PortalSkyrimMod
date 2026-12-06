#pragma once

#include "Portals.h"

#include <unordered_set>

namespace ps
{
	// Blue / Orange Rune: a flat dark disc laid on whatever surface the bolt hits (floor, wall or
	// ceiling). Anyone who touches one comes out of the other, standing still: on a floor rune you
	// stand on it, from a wall rune you step out facing away from the wall, from a ceiling rune you
	// drop. You have to step off before a rune can send you again. One rune per colour; they clear
	// like the spheres (a new cast of that colour, a loading screen, loading a save).
	//
	// Vanilla analogue: the rune spells (Fire Rune etc.), a projectile that rests on a surface and
	// goes off when someone comes close. Here the bolt lays our own disc and the proximity test is
	// ours, as the portal spheres do it. The bolt goes through the portal spheres like any projectile
	// and lays its rune where it lands beyond them. Main thread only.
	//
	// Two independent pairs share this code: Blue / Orange Rune (Get) and Portal Trap: Mouth / Tail
	// (Traps, 2026-11-20: a copy of the runes that will get Riftweaver-like fall-through behaviour; the
	// rune tomes are off Ohniel for now, so switching back is giving them back). Mouth is Color::kBlue,
	// Tail Color::kOrange. Each pair only links with itself. Traps are one way (2026-11-20): the Mouth is the
	// entrance, the Tail only an exit; stepping on a Tail does nothing.
	class Runes
	{
	public:
		struct Kind
		{
			const char* tag;           // log prefix
			RE::FormID  spell[2];      // SPEL (refund on a failed cast)
			RE::FormID  bolt[2];       // PROJ
			RE::FormID  disc[2];       // ACTI
			RE::FormID  fx[2];         // ACTI effect laid with the disc, turned like it, its mBegin looped (0: none)
			int         fxCount;       // copies of it, layered (at most kMaxFx)
			double      fxInterval;    // s between the copies' loop starts, so they overlap into one constant motion
			const char* needSurface;   // HUD: the bolt found no surface
			const char* otherMissing;  // HUD: stepped on one end, the other is not laid
			bool        oneWay;        // only Color::kBlue sends (the trap's Mouth); kOrange (the Tail) is an exit only
		};

		static Runes& Get();    // Blue / Orange Rune
		static Runes& Traps();  // Portal Trap: Mouth / Tail
		template <class F>
		static void ForBoth(F&& a_fn)
		{
			a_fn(Get());
			a_fn(Traps());
		}

		bool LoadForms();             // kDataLoaded
		void ApplySettings();         // bolt range from MaxRange
		void ResetWithoutTouching();  // kPreLoadGame: forget refs WITHOUT dereferencing stale handles
		void ClearAll(const char* a_reason);

		// From the projectile hook. True when it was a rune bolt (handled; no other processing).
		bool HandleProjectile(RE::Projectile* a_proj, const RE::NiPoint3& a_before);
		void OnFrame();

	private:
		explicit Runes(const Kind& a_kind) : _k(a_kind) {}

		static constexpr int kMaxFx = 12;

		struct Rune
		{
			bool                active{ false };
			RE::ObjectRefHandle ref;
			std::array<RE::ObjectRefHandle, kMaxFx> fx;  // effect copies (traps: wisps), placed and turned with the disc
			std::array<const void*, kMaxFx>         fxLooping{};    // the 3D whose loop was started (compared, never dereferenced)
			std::array<double, kMaxFx>              fxStartedAt{};
			portal::Vec3        center;  // on the surface
			portal::Vec3        normal;  // out of the surface
			bool                oriented{ false };  // the loaded 3D's +Z checked against normal (logged once)
		};

		struct Bolt
		{
			Color               color;
			RE::ObjectRefHandle shooter;
			portal::Vec3        last;
			const void*         proj{ nullptr };  // identity check: projectile FormIDs are recycled
			float               moved{ 0.0f };
			bool                done{ false };
		};

		void Place(Color a_color, const portal::Vec3& a_point, const portal::Vec3& a_normal);
		void Fail(Color a_color, RE::TESObjectREFR* a_shooter, const char* a_why);
		void Remove(Color a_color);
		void KeepOriented(Rune& a_rune);
		void Loop(Rune& a_rune, int a_slot);
		void Send(RE::Actor* a_actor, Color a_from);
		[[nodiscard]] bool Touching(RE::Actor* a_actor, const Rune& a_rune) const;
		[[nodiscard]] bool Paired() const { return _runes[0].active && _runes[1].active; }
		template <class F>
		void ForEachActorNear(F&& a_fn);

		const Kind&                    _k;
		RE::BGSProjectile*             _boltBase[2]{};
		RE::TESBoundObject*            _discBase[2]{};
		RE::TESBoundObject*            _fxBase[2]{};
		RE::SpellItem*                 _spell[2]{};
		std::array<Rune, 2>            _runes{};
		std::unordered_map<RE::FormID, Bolt> _bolts;
		std::unordered_set<RE::FormID> _disarmed;  // must step off every rune before one sends them again
		double                         _lastMessage{ -100.0 };
	};
}
