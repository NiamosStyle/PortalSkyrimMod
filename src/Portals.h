#pragma once

#include "portal/math.h"

#include <atomic>
#include <functional>

namespace ps
{
	enum class Color : std::uint8_t
	{
		kBlue = 0,
		kOrange = 1
	};

	[[nodiscard]] constexpr const char* ColorName(Color c) { return c == Color::kBlue ? "Blue" : "Orange"; }
	[[nodiscard]] constexpr Color       Other(Color c) { return c == Color::kBlue ? Color::kOrange : Color::kBlue; }

	// All state and behaviour. Every method except RequestClear() runs on the game's main thread
	// (called from the PlayerCharacter::Update and Projectile::UpdateImpl hooks).
	class Portals
	{
	public:
		static Portals& Get();

		static constexpr float kOrbHeight = 83.9f;  // units: orb centre above the sphere NIF's origin at scale 1

		bool LoadForms();             // kDataLoaded: look up our records, apply INI range to the bolts
		void ResetWithoutTouching();  // kPreLoadGame: forget refs WITHOUT dereferencing stale handles
		void CleanupOrphans();        // kPostLoadGame / kNewGame: delete sphere refs that a save carried in
		int  SweepStrays();           // delete every sphere/disc/rune visual in the loaded cells, tracked or not; returns the count
		void RequestClear() { _clearRequested = true; }  // any thread (loading screen opened)
		void ApplySettings();  // main thread: push changed settings into live state (bolt range, sphere size)

		// Hooks
		void AfterProjectileUpdate(RE::Projectile* a_proj, const RE::NiPoint3& a_before);
		// Rune bolts (Runes.cpp) go through the spheres like any projectile. CarryProjectile: true when a_proj was sent
		// through this frame. SphereEntryDistance: how far along a->b the segment first enters a sphere a projectile
		// would be carried through (0 when a is already inside one), or -1 for none.
		bool                CarryProjectile(RE::Projectile* a_proj, const portal::Vec3& a_before) { return HandleTransit(a_proj, a_before); }
		[[nodiscard]] float SphereEntryDistance(const portal::Vec3& a_a, const portal::Vec3& a_b) const;
		void OnFrame();

		// Placing without a bolt (Portal Focus, Map Portal). Main thread.
		void PlaceAt(Color a_color, const portal::Vec3& a_center, const portal::Vec3& a_facing, const char* a_how);
		// A portal was just opened on a_actor (an NPC the aim struck): send it through the other portal
		// when that one is open. Main thread.
		void SendThrough(Color a_color, RE::Actor* a_actor, RE::TESObjectREFR* a_shooter = nullptr);
		// A gate (Map Portal): a sphere of a_color at a_center; when the player walks into it, a_onEnter
		// runs once instead of a teleport (it moves the player to a far place). NPCs ignore gates.
		// Placing a new sphere of that colour, or any clear (loading screen), closes it.
		void OpenGate(Color a_color, const portal::Vec3& a_center, const portal::Vec3& a_facing, std::function<void()> a_onEnter);
		[[nodiscard]] bool GateOpen(Color a_color) const { return static_cast<bool>(_gate[static_cast<int>(a_color)]); }
		void               Close(Color a_color) { Remove(a_color); _gate[static_cast<int>(a_color)] = nullptr; }
		[[nodiscard]] bool Active(Color a_color) const { return _spheres[static_cast<int>(a_color)].active; }
		// A placed sphere as the see-through view needs it (View.cpp).
		struct Placed
		{
			bool         active{ false };
			portal::Vec3 center;
			portal::Vec3 facing;
		};
		// The loaded 3D of a sphere's flame/disc visual (null when none); the see-through pass hides it.
		[[nodiscard]] RE::NiAVObject* GetVisual3D(Color a_color) const
		{
			auto ref = _spheres[static_cast<int>(a_color)].ref.get();
			return ref ? ref->Get3D() : nullptr;
		}
		[[nodiscard]] Placed GetPlaced(Color a_color) const
		{
			const auto& s = _spheres[static_cast<int>(a_color)];
			return { s.active, s.center, s.facing };
		}
		// Closes both spheres, any gate and both runes (Close Portals; also the loading-screen clear).
		void ClearAll(const char* a_reason);

		// A plain drop (no exit velocity) under the same flight watch as a portal exit: keeps a falling
		// actor out of the engine's false OnGround hover and counts fall damage from the apex. Ohniel.
		void StartFall(RE::Actor* a_actor);

		// Another system (the runes) moved this actor: drop its last position sample so the sphere scan
		// does not read the jump as a pass through a sphere, and start the usual re-entry cooldown.
		void ForgetActor(RE::Actor* a_actor);

		// The skip rules from the settings (player on a horse, kill moves, followers, essential, ...).
		[[nodiscard]] static bool ShouldSkipActor(RE::Actor* a_actor);

		// A dead actor's ragdoll: caps every simulated body's speed at a_maxSpeed (game units / s) and
		// returns the fastest speed seen before the cap, or -1 when it has no ragdoll bodies yet.
		float CalmRagdoll(RE::Actor* a_actor, float a_maxSpeed);
		// Mean ragdoll body position (the reference position lags behind a corpse). False when none.
		bool RagdollCentre(RE::Actor* a_actor, portal::Vec3& a_out);
		// Moves every ragdoll body by a_delta (game units), keeping the pose.
		void ShiftRagdoll(RE::Actor* a_actor, const portal::Vec3& a_delta);

		// Game time in seconds: real time scaled by the engine's global time multiplier, so cooldowns
		// and flight physics stay right while time is slowed (Portal Focus). Advanced once per frame.
		[[nodiscard]] static double Now();

	private:
		struct Sphere
		{
			bool                active{ false };
			RE::ObjectRefHandle ref;
			portal::Vec3        center;
			portal::Vec3        facing;
		};

		struct Bolt
		{
			Color               color;
			portal::Vec3        origin;
			portal::Vec3        last;
			RE::ObjectRefHandle shooter;
			bool                placed{ false };
			const void*         proj{ nullptr };  // identity check: projectile FormIDs are recycled
			float               moved{ 0.0f };    // distanceMoved last frame; a reused ID restarts near 0
		};

		struct LastExit
		{
			Color  color;  // the sphere the actor came OUT of
			double time;
		};

		// Where an actor was last frame. A ragdolled actor is tracked by its physics bodies, not its
		// reference; a frame where that switches is not tested for a crossing.
		struct ActorSample
		{
			portal::Vec3 center;
			bool         ragdoll{ false };
		};

		struct PendingVelocity
		{
			portal::Vec3 velocity;  // game units / s
			int          framesLeft;
		};

		void HandleBolt(RE::Projectile* a_proj, Color a_color, const portal::Vec3& a_before);
		bool HandleTransit(RE::Projectile* a_proj, const portal::Vec3& a_before);  // true: sent through a sphere this frame
		RE::Actor* NearestActor(const portal::Vec3& a_point, RE::TESObjectREFR* a_origin);
		void ScanActors();
		void TeleportActor(RE::Actor* a_actor, Color a_from, const portal::Vec3& a_measuredVelocity);
		void TeleportRagdoll(RE::Actor* a_actor, Color a_from, const std::vector<RE::bhkRigidBody*>& a_bodies);
		void ApplyPendingVelocities();
		void UpdateFlights();
		void Place(Color a_color, const portal::Vec3& a_center, const portal::Vec3& a_facing, RE::TESObjectREFR* a_spawnNear, const char* a_how);
		void Remove(Color a_color);

		[[nodiscard]] bool  Paired() const { return _spheres[0].active && _spheres[1].active; }
		[[nodiscard]] bool  OnCooldown(std::unordered_map<RE::FormID, double>& a_map, RE::FormID a_id) const;
		[[nodiscard]] Sphere&       S(Color c) { return _spheres[static_cast<std::size_t>(c)]; }

		RE::BGSProjectile* _boltBase[2]{};
		RE::TESBoundObject* _sphereBase[2]{};
		std::array<Sphere, 2> _spheres{};

		std::unordered_map<RE::FormID, Bolt>            _bolts;
		std::unordered_map<RE::FormID, double>          _actorCooldown;
		std::unordered_map<RE::FormID, double>          _projCooldown;
		std::unordered_map<RE::FormID, const void*>     _projCooldownOwner;  // recycled IDs: cooldown applies to the same object only
		// Projectiles sent through a sphere, watched until they stop, to log where they landed ([land]).
		struct LandWatch
		{
			const void*  proj;
			const void*  base;
			portal::Vec3 exit;
			portal::Vec3 dir;
			double       start;
		};
		std::mutex                                      _landLock;  // projectile updates run on several threads
		std::unordered_map<RE::FormID, LandWatch>       _landWatch;
		void WatchLanding(RE::Projectile* a_proj, const portal::Vec3& a_before);
		static inline double                            s_clock{ 0.0 };          // see Now()
		double                                          _frameDt{ 1.0 / 60.0 };  // last frame's game-time duration, for measured actor velocity
		std::function<void()>                           _gate[2];                // see OpenGate
		std::unordered_map<RE::FormID, ActorSample>     _lastActorCenter;
		std::unordered_map<RE::FormID, LastExit>        _lastExit;  // for the no-bounce option
		std::unordered_map<RE::FormID, PendingVelocity> _pendingVelocity;
		// Ballistic flight after an exit, until the actor really lands (see UpdateFlights).
		struct Flight
		{
			double       start;
			portal::Vec3 carry;  // horizontal exit velocity held during the flight, game units / s
			double       lastLog{ -1.0 };
			int          lastState{ -1 };
			float        vz{ 0.0f };          // last trusted vertical velocity, game units / s
			float        gravity{ 920.0f };   // measured from the engine's own in-air frames, game units / s^2
			double       lastTime{ -1.0 };
			portal::Vec3 lastPos{};
			bool         hasLastPos{ false };
			float        boost{ 1.4f };  // multiplier on the set horizontal velocity; adapted so the ACTUAL speed matches carry
		};
		std::unordered_map<RE::FormID, Flight> _flights;
		double                                          _lastLoneMessage{ -100.0 };
		std::atomic<bool>                               _clearRequested{ false };
	};
}
