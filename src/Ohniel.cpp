#include "Ohniel.h"

#include "Fx.h"
#include "Portals.h"
#include "Ray.h"
#include "Settings.h"

namespace ps::Ohniel
{
	using portal::Vec3;
	using Ray::ToNi;
	using Ray::ToVec;

	namespace
	{
		constexpr auto       kPluginFile = "PortalSpheres.esp"sv;
		constexpr RE::FormID kOhnielRef = 0x856, kHoldingCell = 0x840;
		// SNDR: his own voice type's (MaleEvenToned) vanilla "Aaaiiee!" flee line, heard to 8000 units;
		// the vanilla kill-move body fall, to 6000. The engine's own death grunt carries only a few metres.
		constexpr RE::FormID kScreamSound = 0x857, kImpactSound = 0x858;
		constexpr RE::FormID kTamriel = 0x3C;
		constexpr RE::FormID kMQ101 = 0x3372B;  // Unbound (the Helgen intro): no delivery while it runs

		// Picked in game by the user (2026-10-15): where he lands (a little off the road outside
		// Riverwood, open sky, cell RiverwoodBridge) and where the player is when he starts to fall
		// (just starting across the bridge, ~43 m away).
		constexpr Vec3  kLanding{ 22612.9f, -38920.2f, -165.3f };
		constexpr Vec3  kTrigger{ 24972.5f, -40748.7f, -119.3f };
		constexpr float kTriggerRadius = 700.0f;  // ~10 m
		constexpr float kMaxViewAngle = 60.0f;    // degrees between the player's facing and the landing spot
		constexpr float kDropHeight = 2000.0f;    // ~28.5 m above the landing spot
		constexpr float kPortalScale = 1.6f;      // the orange circle he falls out of
		constexpr double kFallTimeout = 12.0;     // s; after this he is dead whatever happened
		// After the impact. In the second live test (2026-10-15) the corpse died on the impact frame and
		// was flung ~62 m. For a few seconds his ragdoll bodies are held under a walking-pace speed, and
		// if the body still ends up away from the landing spot it is put back there.
		constexpr double kSettleTime = 4.0;        // s
		constexpr float  kSettleMaxSpeed = 350.0f; // game units / s (~5 m/s): enough to crumple, not to fly
		constexpr float  kSettleMaxDrift = 500.0f; // ~7 m
		// Delivery (the fallback): how far in front of the player the body comes out, how high above
		// the player's feet it drops from, and how long after a load before it may happen.
		constexpr float  kDeliverDistance = 160.0f;  // ~2.3 m
		constexpr float  kDeliverHeight = 60.0f;
		constexpr float  kDeliverMinGap = 60.0f;     // closer than this to a wall: drop him at the player's side of it
		constexpr double kDeliverSettle = 3.0;       // s after a load

		enum class Stage
		{
			kWaiting,  // in the holding cell
			kMoved,    // moved into the sky, waiting for his 3D and character controller
			kFalling,  // flight registered; waiting for the landing to kill him
			kSettling, // dead: keep the ragdoll from being flung, then check where it lies
			kDelivered,  // fallback: moved in front of the player, killed once his 3D loads
			kDone
		};

		RE::Actor*         g_ohniel{ nullptr };
		RE::BGSSoundDescriptorForm* g_scream{ nullptr };
		RE::BGSSoundDescriptorForm* g_impact{ nullptr };
		RE::TESObjectCELL* g_cell{ nullptr };
		Stage              g_stage{ Stage::kWaiting };
		int                g_throttle{ 0 };
		double             g_since{ 0.0 };  // real seconds in the current stage
		float              g_fastest{ 0.0f };  // fastest ragdoll body speed seen while settling
		bool               g_deliverRequested{ false };
		std::atomic<int>   g_status{ static_cast<int>(Status::kNoGame) };

		void SetStatus(Status a_status) { g_status.store(static_cast<int>(a_status), std::memory_order_relaxed); }

		RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

		float Deg(float a_rad) { return a_rad * 57.29578f; }

		// Plays at the actor and follows him (his head when it is there).
		void PlayOn(RE::BGSSoundDescriptorForm* a_sound, RE::Actor* a_actor)
		{
			auto* audio = RE::BSAudioManager::GetSingleton();
			if (!a_sound || !audio || !a_actor) {
				return;
			}
			RE::BSSoundHandle handle;
			if (!audio->GetSoundHandle(handle, a_sound) || !handle.IsValid()) {
				logger::warn("[ohniel] sound {:08X} could not be built", a_sound->GetFormID());
				return;
			}
			handle.SetPosition(a_actor->GetPosition());
			if (auto* root = a_actor->Get3D()) {
				auto* head = root->GetObjectByName("NPC Head [Head]");
				handle.SetObjectToFollow(head ? head : root);
			}
			handle.Play();
		}

		void Finish(const char* a_how)
		{
			if (g_ohniel && g_stage == Stage::kFalling) {
				PlayOn(g_impact, g_ohniel);
			}
			if (g_ohniel && !g_ohniel->IsDead()) {
				g_ohniel->AsActorValueOwner()->DamageActorValue(RE::ActorValue::kHealth, 100000.0f);
			}
			logger::info("[ohniel] {} (dead {}, at {:.0f}, {:.0f}, {:.0f})", a_how, g_ohniel && g_ohniel->IsDead(), g_ohniel ? g_ohniel->GetPositionX() : 0.0f,
				g_ohniel ? g_ohniel->GetPositionY() : 0.0f, g_ohniel ? g_ohniel->GetPositionZ() : 0.0f);
			const bool wasFalling = g_stage == Stage::kFalling;
			g_stage = wasFalling && g_ohniel && g_ohniel->Is3DLoaded() ? Stage::kSettling : Stage::kDone;
			SetStatus(Status::kHappened);
			g_since = 0.0;
			g_fastest = 0.0f;
		}

		void Settle()
		{
			auto&       portals = Portals::Get();
			const float fastest = portals.CalmRagdoll(g_ohniel, kSettleMaxSpeed);
			if (fastest > g_fastest) {
				if (fastest > 2.0f * kSettleMaxSpeed && g_fastest <= 2.0f * kSettleMaxSpeed) {
					logger::info("[ohniel] ragdoll body at {:.0f} u/s after {:.2f} s; capped at {:.0f}", fastest, g_since, kSettleMaxSpeed);
				}
				g_fastest = fastest;
			}
			if (g_since < kSettleTime) {
				return;
			}
			Vec3 c;
			if (portals.RagdollCentre(g_ohniel, c)) {
				const float drift = std::hypot(c.x - kLanding.x, c.y - kLanding.y);
				if (drift > kSettleMaxDrift) {
					const Vec3 delta{ kLanding.x - c.x, kLanding.y - c.y, kLanding.z + 40.0f - c.z };
					portals.ShiftRagdoll(g_ohniel, delta);
					logger::info("[ohniel] body had drifted {:.0f} units to ({:.0f}, {:.0f}, {:.0f}); put back at the landing spot", drift, c.x, c.y, c.z);
				} else {
					logger::info("[ohniel] body settled {:.0f} units from the landing spot (fastest body {:.0f} u/s)", drift, g_fastest);
				}
			} else {
				logger::info("[ohniel] no ragdoll bodies to check after settling");
			}
			g_stage = Stage::kDone;
		}

		bool ShouldDrop()
		{
			auto* player = Player();
			auto* ws = player->GetWorldspace();
			if (!ws || ws->GetFormID() != kTamriel || player->IsDead()) {
				return false;
			}
			const Vec3 p = ToVec(player->GetPosition());
			if (std::hypot(p.x - kTrigger.x, p.y - kTrigger.y) > kTriggerRadius || std::abs(p.z - kTrigger.z) > 600.0f) {
				return false;
			}
			// Facing: yaw 0 = north (+Y), clockwise.
			const float toLanding = std::atan2(kLanding.x - p.x, kLanding.y - p.y);
			float       diff = std::abs(Deg(toLanding - player->GetAngleZ()));
			diff = std::fmod(diff, 360.0f);
			if (diff > 180.0f) {
				diff = 360.0f - diff;
			}
			return diff <= kMaxViewAngle;
		}

		// The fallback must not drop a corpse into the Helgen cart, a fight, a menu or a loading screen.
		// Returns nullptr when ready, else what is holding the delivery back (logged when it changes).
		const char* DeliveryBlocker()
		{
			auto* player = Player();
			if (g_since < kDeliverSettle) {
				return "just loaded";
			}
			if (!player->Is3DLoaded() || !player->GetParentCell()) {
				return "player not loaded";
			}
			if (player->IsDead()) {
				return "player dead";
			}
			if (player->IsInCombat()) {
				return "player in combat";
			}
			if (auto* ui = RE::UI::GetSingleton(); !ui || ui->GameIsPaused()) {
				return "game paused (a menu is open)";
			}
			if (auto* controls = RE::ControlMap::GetSingleton(); !controls || !controls->IsMovementControlsEnabled()) {
				return "movement controls disabled";
			}
			// Enabled = running, as Papyrus IsRunning means it. Not CommonLib's TESQuest::IsRunning(): that is
			// only "not stopping", true for a quest that stopped long ago; and MQ101 never sets its completed
			// flag (live, 2026-11-29: stage 1000, Papyrus IsRunning false, IsCompleted false).
			if (auto* intro = RE::TESForm::LookupByID<RE::TESQuest>(kMQ101); intro && intro->IsEnabled()) {
				return "Helgen intro (MQ101) running";
			}
			return nullptr;
		}

		bool ReadyToDeliver()
		{
			static const char* s_last = nullptr;
			const char*        blocker = DeliveryBlocker();
			if (blocker && blocker != s_last) {
				logger::info("[ohniel] delivery waiting: {}", blocker);
			}
			s_last = blocker;
			return blocker == nullptr;
		}

		void Deliver()
		{
			auto*       player = Player();
			const Vec3  feet = ToVec(player->GetPosition());
			const float yaw = player->GetAngleZ();  // 0 = north (+Y), clockwise
			const Vec3  dir{ std::sin(yaw), std::cos(yaw), 0.0f };
			// Chest-high ray toward the drop point, so he never comes out inside a wall or a door.
			const Vec3 chest = feet + Vec3{ 0.0f, 0.0f, 100.0f };
			float      dist = kDeliverDistance;
			const auto hit = Ray::Cast(player->GetParentCell(), chest, chest + dir * kDeliverDistance, player, RE::COL_LAYER::kLOS);
			if (hit.hit) {
				dist = std::max(0.0f, portal::Length(hit.point - chest) - kDeliverMinGap);
			}
			const Vec3 at = feet + dir * dist + Vec3{ 0.0f, 0.0f, kDeliverHeight };

			g_ohniel->MoveTo(player);
			g_ohniel->SetPosition(ToNi(at), true);
			g_ohniel->SetHeading(yaw + 3.14159265f);  // facing the player
			Fx::Flash(Fx::Kind::kDiscOrange, at + Vec3{ 0.0f, 0.0f, 90.0f }, 0.8f, 1.4f);
			g_stage = Stage::kDelivered;
			g_since = 0.0;
			g_deliverRequested = false;
			logger::info("[ohniel] delivered ({}) to ({:.0f}, {:.0f}, {:.0f}), {:.0f} units in front of the player{}",
				Settings::Get().ohnielSkipFall ? "SkipOhnielFall" : "menu button", at.x, at.y, at.z, dist, hit.hit ? " (a wall was closer)" : "");
		}

		void Drop()
		{
			auto*      player = Player();
			const Vec3 start = kLanding + Vec3{ 0.0f, 0.0f, kDropHeight };
			// Into the player's worldspace first (his 3D is not loaded yet, so nothing shows there), then
			// up into the sky above the landing spot, the way the portals place actors.
			g_ohniel->MoveTo(player);
			g_ohniel->SetPosition(ToNi(start), true);
			g_ohniel->SetHeading(0.4f);
			g_stage = Stage::kMoved;
			g_since = 0.0;
			logger::info("[ohniel] dropping from ({:.0f}, {:.0f}, {:.0f}); player at ({:.0f}, {:.0f}, {:.0f})", start.x, start.y, start.z, player->GetPositionX(),
				player->GetPositionY(), player->GetPositionZ());
		}
	}

	void LoadForms()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		auto* f = dh->LookupForm(kOhnielRef, kPluginFile);
		g_ohniel = f ? f->As<RE::Actor>() : nullptr;
		g_cell = dh->LookupForm<RE::TESObjectCELL>(kHoldingCell, kPluginFile);
		g_scream = dh->LookupForm<RE::BGSSoundDescriptorForm>(kScreamSound, kPluginFile);
		g_impact = dh->LookupForm<RE::BGSSoundDescriptorForm>(kImpactSound, kPluginFile);
		if (!g_scream || !g_impact) {
			logger::warn("[ohniel] sounds missing (scream {}, impact {}); he falls silently", g_scream != nullptr, g_impact != nullptr);
		}
		if (!g_ohniel || !g_cell) {
			logger::warn("[ohniel] records missing (ref {}, holding cell {}); the falling wizard is off", g_ohniel != nullptr, g_cell != nullptr);
		}
	}

	void Reset()
	{
		g_stage = Stage::kWaiting;
		g_throttle = 0;
		g_since = 0.0;
		g_deliverRequested = false;  // a request belongs to the game it was made in
		SetStatus(g_ohniel && g_cell ? Status::kNoGame : Status::kUnavailable);
	}

	void RequestDelivery()
	{
		if (!g_ohniel || !g_cell || g_stage != Stage::kWaiting) {
			logger::info("[ohniel] delivery asked for, but {}", !g_ohniel || !g_cell ? "his records are missing" : "he has already fallen or been delivered");
			return;
		}
		g_deliverRequested = true;
		SetStatus(Status::kRequested);
		logger::info("[ohniel] delivery asked for (menu button); waiting for a safe moment");
	}

	Status GetStatus() { return static_cast<Status>(g_status.load(std::memory_order_relaxed)); }

	void OnFrame()
	{
		if (!g_ohniel || !g_cell) {
			SetStatus(Status::kUnavailable);
			return;
		}
		if (g_stage == Stage::kDone) {
			return;
		}
		g_since += std::clamp(RE::BSTimer::GetSingleton()->realTimeDelta, 0.0f, 0.25f);

		switch (g_stage) {
		case Stage::kWaiting:
			if (++g_throttle < 10) {
				return;
			}
			g_throttle = 0;
			if (g_ohniel->GetParentCell() != g_cell) {
				// Already happened in this playthrough. A save taken mid-fall comes back with him
				// alive out there: finish it so the body is where it belongs.
				if (!g_ohniel->IsDead()) {
					Finish("found alive outside the holding cell after a load; killed");
				} else {
					g_stage = Stage::kDone;
					SetStatus(Status::kHappened);
				}
				return;
			}
			if (Settings::Get().ohnielSkipFall) {
				g_deliverRequested = true;
			}
			SetStatus(g_deliverRequested ? Status::kRequested : Status::kWaiting);
			if (g_deliverRequested) {
				if (ReadyToDeliver()) {
					Deliver();
				}
				return;  // no fall while a delivery is pending
			}
			if (ShouldDrop()) {
				Drop();
			}
			return;

		case Stage::kDelivered:
			if (g_ohniel->Is3DLoaded()) {
				Finish("delivered; killed");
			} else if (g_since > 5.0) {
				Finish("delivered, 3D never loaded; killed where he is");
			}
			return;

		case Stage::kMoved:
			if (g_ohniel->Is3DLoaded() && g_ohniel->GetCharController()) {
				Fx::Flash(Fx::Kind::kDiscOrange, kLanding + Vec3{ 0.0f, 0.0f, kDropHeight + 60.0f }, kPortalScale, 1.6f);
				Portals::Get().StartFall(g_ohniel);
				PlayOn(g_scream, g_ohniel);
				g_stage = Stage::kFalling;
				g_since = 0.0;
				logger::info("[ohniel] 3D loaded at ({:.0f}, {:.0f}, {:.0f}); falling", g_ohniel->GetPositionX(), g_ohniel->GetPositionY(), g_ohniel->GetPositionZ());
			} else if (g_since > 5.0) {
				Finish("3D never loaded after the move; killed where he is");
			}
			return;

		case Stage::kFalling:
			if (g_ohniel->IsDead()) {
				Finish("died from the fall");
				return;
			}
			if (auto* cc = g_ohniel->GetCharController(); cc && cc->flags.all(RE::CHARACTER_FLAGS::kSupport) && g_since > 0.5) {
				Finish("landed alive; killed");
				return;
			}
			if (g_since > kFallTimeout) {
				Finish("fall timed out; killed");
			}
			return;

		case Stage::kSettling:
			Settle();
			return;

		default:
			return;
		}
	}
}
