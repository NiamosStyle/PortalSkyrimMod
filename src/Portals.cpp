#include "Portals.h"

#include "Boots.h"
#include "FallKills.h"
#include "Focus.h"
#include "Fx.h"
#include "Settings.h"
#include "Ohniel.h"
#include "Ray.h"
#include "Roleplay.h"
#include "Pursuit.h"
#include "Jail.h"
#include "Rock.h"
#include "Runes.h"
#include "Spot.h"
#include "Ward.h"

#include <xmmintrin.h>

namespace ps
{
	using portal::Vec3;

	namespace
	{
		constexpr auto kPluginFile = "PortalSpheres.esp"sv;
		// Local FormIDs in PortalSpheres.esp (ESL range). Keep in sync with esp-yaml/.
		constexpr RE::FormID kBoltId[2] = { 0x804, 0x805 };    // PROJ PS_BluePortalProjectile / PS_OrangePortalProjectile
		constexpr RE::FormID kSphereId[2] = { 0x806, 0x807 };  // ACTI PS_PortalSphereBlue / PS_PortalSphereOrange
		constexpr RE::FormID kDiscId[2] = { 0x834, 0x835 };    // ACTI PS_PortalDiscBlue / PS_PortalDiscOrange (PortalCircles)
		constexpr RE::FormID kAllVisualIds[] = { 0x806, 0x807, 0x833, 0x834, 0x835, 0x836, 0x85F, 0x860, 0x876, 0x877, 0x87A, 0x87B, 0x888, 0x889 };  // every portal-looking ACTI: runes, trap discs, trap wisps, old trap particles (cleanup)

		constexpr float kRayLookahead = 40.0f;          // units past the bolt's frame step when probing for a surface
		constexpr float kVisualOrbHeight = Portals::kOrbHeight;
		constexpr float kCasterBodyRadius = 48.0f;      // units; horizontal radius treated as the caster's own body for bolt rays
		constexpr float kProjectileClearance = 30.0f;   // exit offset beyond the sphere surface for projectiles
		constexpr float kActorClearance = 15.0f;        // extra exit offset for actors
		constexpr float kActorCapsuleRadius = 30.0f;    // approx. horizontal half-width of a humanoid
		constexpr float kScanMargin = 450.0f;           // actor scan radius beyond the sphere radius
		constexpr float kLoneMessageInterval = 2.0f;    // s between "other portal" messages
		constexpr int   kVelocityFrames = 2;            // frames to (re)apply exit velocity after a teleport

		Vec3         ToVec(const RE::NiPoint3& p) { return { p.x, p.y, p.z }; }
		RE::NiPoint3 ToNi(const Vec3& v) { return { v.x, v.y, v.z }; }
		Vec3         ToVec(const RE::hkVector4& h)
		{
			alignas(16) float f[4];
			_mm_store_ps(f, h.quad);
			return { f[0], f[1], f[2] };
		}

		RE::hkVector4 ToHk(const Vec3& v) { return RE::hkVector4(v.x, v.y, v.z, 0.0f); }

		std::string Fmt(const Vec3& v) { return std::format("({:.1f}, {:.1f}, {:.1f})", v.x, v.y, v.z); }

		// ---- Ragdolls -------------------------------------------------------------------------
		// A ragdolled actor (knocked down, staggered flat, dead) is a set of loose Havok bodies; its
		// reference follows them. Moving the reference does nothing: in game a corpse stayed put
		// after SetPosition, and the engine snapped the ref back onto the bodies.

		constexpr float kRagdollClearance = 25.0f;  // units between the sphere surface and the nearest body origin

		bool IsRagdolled(RE::Actor* a) { return a->IsDead() || a->IsInRagdollState(); }

		// The actor's simulated (dynamic) bodies. Keyframed bodies are animation-driven, so an
		// actor standing up yields none.
		std::vector<RE::bhkRigidBody*> RagdollBodies(RE::Actor* a)
		{
			std::vector<RE::bhkRigidBody*> out;
			auto*                          root = a->Get3D(false);
			if (!root) {
				return out;
			}
			RE::BSVisit::TraverseScenegraphCollision(root, [&](RE::bhkNiCollisionObject* a_co) {
				auto* rb = a_co && a_co->body ? netimmerse_cast<RE::bhkRigidBody*>(a_co->body.get()) : nullptr;
				auto* hk = rb ? rb->GetRigidBody() : nullptr;
				if (hk) {
					using MT = RE::hkpMotion::MotionType;
					const auto type = hk->motion.type.get();
					if (type != MT::kKeyframed && type != MT::kFixed && type != MT::kCharacter && type != MT::kInvalid) {
						out.push_back(rb);
					}
				}
				return RE::BSVisit::BSVisitControl::kContinue;
			});
			return out;
		}

		RE::bhkWorld* WorldOf(RE::TESObjectREFR* a_ref)
		{
			auto* cell = a_ref ? a_ref->GetParentCell() : nullptr;
			return cell ? cell->GetbhkWorld() : nullptr;
		}

		// Mean body position, game units.
		Vec3 RagdollCenter(RE::Actor* a, const std::vector<RE::bhkRigidBody*>& a_bodies)
		{
			const float s = RE::bhkWorld::GetWorldScale();
			Vec3        sum{};
			auto*       world = WorldOf(a);
			if (!world) {
				return ToVec(a->GetPosition());
			}
			RE::BSReadLockGuard lock(world->worldLock);
			for (auto* rb : a_bodies) {
				RE::hkVector4 p;
				rb->GetPosition(p);
				sum = sum + ToVec(p) / s;
			}
			return sum / static_cast<float>(a_bodies.size());
		}

		// hkpEntity::Activate is protected in CommonLib; same address.
		void ActivateEntity(RE::hkpEntity* a_entity)
		{
			using func_t = void (*)(RE::hkpEntity*);
			static REL::Relocation<func_t> func{ RELOCATION_ID(60096, 60849) };
			func(a_entity);
		}

		std::string Describe(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return "<none>";
			}
			const char* name = a_ref->GetDisplayFullName();
			return std::format("{:08X} '{}'", a_ref->GetFormID(), name ? name : "");
		}

		struct RayHit
		{
			bool hit{ false };
			Vec3 point;
			Vec3 normal;
			RE::TESObjectREFR* ref{ nullptr };  // the reference that owns the hit collidable (an NPC the bolt struck)
		};

		// The LOS layer also hits character bodies, so a bolt's first ray (which starts at the
		// caster's hand) hit the caster. In game: every sphere opened at the hand.
		bool InsideBody(RE::Actor* a_actor, const Vec3& a_point)
		{
			if (!a_actor) {
				return false;
			}
			const Vec3  feet = ToVec(a_actor->GetPosition());
			const float dx = a_point.x - feet.x;
			const float dy = a_point.y - feet.y;
			return dx * dx + dy * dy < kCasterBodyRadius * kCasterBodyRadius &&
			       a_point.z > feet.z - 10.0f && a_point.z < feet.z + a_actor->GetHeight() + 20.0f;
		}

		// Line-of-sight ray through the havok world of the given cell (statics, terrain, ...),
		// ignoring a_ignore's own body: its collision group is put on the ray (havok skips pairs
		// in the same non-zero system group), and any hit still inside its capsule is stepped past.
		RayHit CastRay(RE::TESObjectCELL* a_cell, const Vec3& a_from, const Vec3& a_to, RE::Actor* a_ignore = nullptr)
		{
			RayHit out;
			auto*  world = a_cell ? a_cell->GetbhkWorld() : nullptr;
			if (!world) {
				return out;
			}
			std::uint32_t group = 0;
			if (auto* cc = a_ignore ? a_ignore->GetCharController() : nullptr) {
				RE::CFilter f;
				cc->GetCollisionFilterInfo(f);
				group = f.GetSystemGroup();
			}
			const float s = RE::bhkWorld::GetWorldScale();
			const Vec3  dir = portal::Normalized(a_to - a_from);
			Vec3        from = a_from;
			for (int attempt = 0; attempt < 4; ++attempt) {
				RE::bhkPickData pick;
				pick.rayInput.from = RE::hkVector4(from.x * s, from.y * s, from.z * s, 0.0f);
				pick.rayInput.to = RE::hkVector4(a_to.x * s, a_to.y * s, a_to.z * s, 0.0f);
				pick.ray = RE::hkVector4((a_to.x - from.x) * s, (a_to.y - from.y) * s, (a_to.z - from.z) * s, 0.0f);
				pick.rayInput.filterInfo.SetCollisionLayer(RE::COL_LAYER::kLOS);
				if (group) {
					pick.rayInput.filterInfo.SetSystemGroup(group);
				}
				{
					RE::BSReadLockGuard lock(world->worldLock);
					world->PickObject(pick);
				}
				if (!pick.rayOutput.HasHit()) {
					return out;
				}
				const Vec3 point = from + (a_to - from) * pick.rayOutput.hitFraction;
				if (InsideBody(a_ignore, point)) {
					from = point + dir * 5.0f;  // own body: continue just past it
					if (portal::Dot(a_to - from, dir) <= 0.0f) {
						return out;
					}
					continue;
				}
				out.hit = true;
				out.point = point;
				out.normal = portal::Normalized(ToVec(pick.rayOutput.normal), {});
				out.ref = RE::TESHavokUtilities::FindCollidableRef(*pick.rayOutput.rootCollidable);
				return out;
			}
			return out;
		}

		// ---- Linked portals ---------------------------------------------------------------------
		// A and B are one space seen from two places. Something that goes straight into A comes out of B
		// where it would have left the ball in A (the far side of the same chord), with no turn.

		// Its unit direction of travel from the first velocity that is long enough to mean one.
		bool TravelDir(const Vec3& a_v, const Vec3& a_alt, Vec3& a_out)
		{
			constexpr float kMinSpeed = 30.0f;  // units/s
			for (const auto& v : { a_v, a_alt }) {
				if (portal::Length(v) > kMinSpeed) {
					a_out = portal::Normalized(v);
					return true;
				}
			}
			return false;
		}

		// Where the body's centre goes in B. a_margin: how far past B's surface the centre goes; a_wallGap: how
		// close to a wall in that direction the centre may be. False when the exit is blocked right behind
		// the sphere (B hangs on a wall and the chord ends in it): the caller then uses the facing-based exit.
		// a_halfHeight > 0: a standing body that tall around its centre. The same offset from B as from A can put
		// its feet under the ground at B (A's centre 105 units above its ground, B's only 60: in game the player
		// came out 58 units under the terrain and fell out of the world), so the centre is lifted until they stand on it.
		bool LinkedExit(RE::TESObjectCELL* a_cell, const Vec3& a_pos, const Vec3& a_dir, const Vec3& a_aCenter, const Vec3& a_bCenter, float a_r, float a_margin,
			float a_wallGap, Vec3& a_out, float a_halfHeight = 0.0f)
		{
			Vec3 farPt;
			if (!portal::SphereFarPoint(a_pos, a_dir, a_aCenter, a_r, farPt)) {
				return false;
			}
			Vec3         candidate = a_bCenter + (farPt - a_aCenter) + a_dir * a_margin;
			const RayHit hit = CastRay(a_cell, a_bCenter, candidate + a_dir * a_wallGap);
			if (hit.hit) {
				const Vec3 stop = hit.point - a_dir * a_wallGap;
				if (portal::Dot(stop - a_bCenter, a_dir) < 0.3f * a_r) {
					return false;
				}
				if (portal::Dot(stop - a_bCenter, a_dir) < portal::Dot(candidate - a_bCenter, a_dir)) {
					candidate = stop;
				}
			}
			if (a_halfHeight > 0.0f) {
				constexpr float kFootGap = 4.0f;
				const Vec3      up{ 0.0f, 0.0f, 1.0f };
				// from head height (B's own height at least: that is open space) down to the feet
				const float  topZ = (std::max)(candidate.z + a_halfHeight, a_bCenter.z);
				const Vec3   top{ candidate.x, candidate.y, topZ };
				const RayHit ground = CastRay(a_cell, top, candidate - up * (a_halfHeight + kFootGap));
				if (ground.hit) {
					const float lifted = ground.point.z + kFootGap + a_halfHeight;
					if (lifted > candidate.z) {
						logger::info("[teleport] linked exit lifted {:.0f} units: the same offset would put the feet under the ground at the exit", lifted - candidate.z);
						candidate.z = lifted;
					}
				}
			}
			a_out = candidate;
			return true;
		}

		constexpr portal::Mat3 kIdentity{ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };

		Vec3 EyePosition(RE::TESObjectREFR* a_ref)
		{
			return ToVec(a_ref->GetPosition()) + Vec3{ 0.0f, 0.0f, a_ref->GetHeight() * 0.85f };
		}
	}

	Portals& Portals::Get()
	{
		static Portals p;
		return p;
	}

	double Portals::Now()
	{
		return s_clock;
	}

	bool Portals::OnCooldown(std::unordered_map<RE::FormID, double>& a_map, RE::FormID a_id) const
	{
		const auto it = a_map.find(a_id);
		return it != a_map.end() && Now() - it->second < Settings::Get().reentryCooldown;
	}

	bool Portals::LoadForms()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		for (int i = 0; i < 2; ++i) {
			_boltBase[i] = dh->LookupForm<RE::BGSProjectile>(kBoltId[i], kPluginFile);
			// Untyped lookup + As<>: the typed LookupForm<T> requires form type == T::FORMTYPE, and
			// TESBoundObject is an abstract base, so it never matched the ACTI (cost a session
			// chasing a non-existent CommonLib/1.7.104 bug on 2026-10-13).
			auto* sphere = dh->LookupForm((Settings::Get().portalCircles ? kDiscId : kSphereId)[i], kPluginFile);
			_sphereBase[i] = sphere ? sphere->As<RE::TESBoundObject>() : nullptr;
			if (!_boltBase[i] || !_sphereBase[i]) {
				logger::critical("{} records missing (is the plugin enabled?) -- Portal Spheres disabled", kPluginFile);
				return false;
			}
			// The INI MaxRange wins over the ESP value, so tuning needs no plugin rebuild.
			_boltBase[i]->data.range = Settings::Get().MaxRangeUnits();
		}
		logger::info("forms loaded; bolt range {:.0f} units, sphere radius {:.0f} units",
			Settings::Get().MaxRangeUnits(), Settings::Get().SphereRadiusUnits());
		return true;
	}

	void Portals::ApplySettings()
	{
		const auto& st = Settings::Get();
		for (auto* bolt : _boltBase) {
			if (bolt) {
				bolt->data.range = st.MaxRangeUnits();
			}
		}
		for (const auto& sphere : _spheres) {
			if (auto ref = sphere.ref.get(); sphere.active && ref) {
				ref->SetScale(st.visualScale);
				ref->SetPosition(ToNi(sphere.center - Vec3{ 0.0f, 0.0f, kVisualOrbHeight * st.visualScale }));
			}
		}
		spdlog::set_level(st.debug ? spdlog::level::info : spdlog::level::warn);
		spdlog::flush_on(st.debug ? spdlog::level::info : spdlog::level::warn);
		Boots::ApplySettings();
		Ward::Get().ApplySettings();
		Runes::ForBoth([](Runes& r) { r.ApplySettings(); });
		Roleplay::Apply();
	}

	// ---------------------------------------------------------------------------------------------
	// Lifetime
	// ---------------------------------------------------------------------------------------------

	void Portals::ResetWithoutTouching()
	{
		_spheres = {};
		_bolts.clear();
		_actorCooldown.clear();
		_projCooldown.clear();
		_projCooldownOwner.clear();
		_lastExit.clear();
		_lastActorCenter.clear();
		_pendingVelocity.clear();
		_flights.clear();
		_gate[0] = _gate[1] = nullptr;
		_clearRequested = false;
		Runes::ForBoth([](Runes& r) { r.ResetWithoutTouching(); });
	}

	void Portals::CleanupOrphans()
	{
		ResetWithoutTouching();
		const int removed = SweepStrays();
		if (removed) {
			logger::info("removed {} sphere reference(s) carried in by the save (no save persistence in v1)", removed);
		}
	}

	int Portals::SweepStrays()
	{
		if (!_sphereBase[0]) {
			return 0;
		}
		int                                    removed = 0;
		std::unordered_set<const RE::TESForm*> visuals;  // spheres, discs, ghosts, flashes
		for (const auto id : kAllVisualIds) {
			if (const auto* f = RE::TESDataHandler::GetSingleton()->LookupForm(id, kPluginFile)) {
				visuals.insert(f);
			}
		}
		RE::TES::GetSingleton()->ForEachReference([&](RE::TESObjectREFR* a_ref) {
			const auto* base = a_ref ? a_ref->GetBaseObject() : nullptr;
			if (base && visuals.contains(base) && !a_ref->IsDeleted()) {
				a_ref->Disable();
				a_ref->SetDelete(true);
				++removed;
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});
		return removed;
	}

	void Portals::Remove(Color a_color)
	{
		auto& s = S(a_color);
		if (auto ref = s.ref.get()) {
			ref->Disable();
			ref->SetDelete(true);
		}
		s = {};
	}

	void Portals::ClearAll(const char* a_reason)
	{
		const bool had = _spheres[0].active || _spheres[1].active;
		Remove(Color::kBlue);
		Remove(Color::kOrange);
		_bolts.clear();
		_lastActorCenter.clear();
		_pendingVelocity.clear();
		_lastExit.clear();
		_gate[0] = _gate[1] = nullptr;
		if (had) {
			logger::info("spheres cleared ({})", a_reason);
		}
		Runes::ForBoth([&](Runes& r) { r.ClearAll(a_reason); });
	}

	void Portals::Place(Color a_color, const Vec3& a_center, const Vec3& a_facing, RE::TESObjectREFR* a_spawnNear, const char* a_how)
	{
		Remove(a_color);  // one sphere per colour: recasting replaces the old one
		_gate[static_cast<int>(a_color)] = nullptr;  // a new sphere is an ordinary portal again

		// (not named `near`: windef.h defines that as an empty macro)
		auto* anchor = a_spawnNear ? a_spawnNear : RE::PlayerCharacter::GetSingleton();
		auto  ref = anchor->PlaceObjectAtMe(_sphereBase[static_cast<int>(a_color)], false);
		if (!ref) {
			logger::error("[place] {}: PlaceObjectAtMe failed", ColorName(a_color));
			return;
		}
		const auto ang = portal::AnglesFromDirection(a_facing);
		// The flame NIF's origin is at its base: the visible orb (Sphere04) sits 16 + 67.9 units
		// above it (BillBoardParent z + Sphere04 z, unscaled). Lower the object so the orb is
		// centred on the logical sphere -- in game the portal otherwise sat at the orb's bottom
		// edge. Keep it upright (yaw only): it is a billboard, and pitching it would swing that
		// offset sideways on floor/ceiling spheres. Facing stays logical (momentum only).
		const float scale = Settings::Get().visualScale;
		ref->SetPosition(ToNi(a_center - Vec3{ 0.0f, 0.0f, kVisualOrbHeight * scale }));
		ref->SetAngle({ 0.0f, 0.0f, ang.yaw });
		ref->SetScale(scale);

		auto& s = S(a_color);
		s.active = true;
		s.ref = ref->CreateRefHandle();
		s.center = a_center;
		s.facing = portal::Normalized(a_facing, { 0.0f, 0.0f, 1.0f });
		logger::info("[place] {} sphere at {} facing {} ({})", ColorName(a_color), Fmt(s.center), Fmt(s.facing), a_how);
		if (Paired()) {
			logger::info("[pair] live: Blue {} <-> Orange {}", Fmt(_spheres[0].center), Fmt(_spheres[1].center));
		}
	}

	void Portals::PlaceAt(Color a_color, const Vec3& a_center, const Vec3& a_facing, const char* a_how)
	{
		if (_sphereBase[0]) {
			Place(a_color, a_center, a_facing, nullptr, a_how);
		}
	}

	void Portals::OpenGate(Color a_color, const Vec3& a_center, const Vec3& a_facing, std::function<void()> a_onEnter)
	{
		if (!_sphereBase[0]) {
			return;
		}
		Place(a_color, a_center, a_facing, nullptr, "gate");
		_gate[static_cast<int>(a_color)] = std::move(a_onEnter);
	}

	// ---------------------------------------------------------------------------------------------
	// Projectiles
	// ---------------------------------------------------------------------------------------------

	void Portals::AfterProjectileUpdate(RE::Projectile* a_proj, const RE::NiPoint3& a_before)
	{
		if (!_boltBase[0] || !a_proj) {
			return;
		}
		const auto* base = a_proj->GetProjectileBase();
		for (int i = 0; i < 2; ++i) {
			if (base == _boltBase[i]) {
				HandleBolt(a_proj, static_cast<Color>(i), ToVec(a_before));
				return;
			}
		}
		if (Runes::Get().HandleProjectile(a_proj, a_before) || Runes::Traps().HandleProjectile(a_proj, a_before)) {
			return;  // a rune or trap bolt: it lays one end, after going through any sphere in its way (it calls CarryProjectile)
		}
		HandleTransit(a_proj, ToVec(a_before));
	}

	float Portals::SphereEntryDistance(const Vec3& a_a, const Vec3& a_b) const
	{
		if (!Paired() || !Settings::Get().affectProjectiles || Settings::Get().photoMode) {
			return -1.0f;
		}
		const float r = Settings::Get().SphereRadiusUnits();
		const float len = portal::Length(a_b - a_a);
		const Vec3  d = portal::Normalized(a_b - a_a, { 0.0f, 0.0f, 1.0f });
		float       best = -1.0f;
		for (const auto& sph : _spheres) {
			const Vec3  m = a_a - sph.center;
			const float c = portal::Dot(m, m) - r * r;
			if (c <= 0.0f) {
				return 0.0f;  // already inside
			}
			const float b = portal::Dot(m, d);
			const float disc = b * b - c;
			if (b >= 0.0f || disc < 0.0f) {
				continue;  // heading away, or misses
			}
			const float t = -b - std::sqrt(disc);
			if (t <= len && (best < 0.0f || t < best)) {
				best = t;
			}
		}
		return best;
	}

	void Portals::HandleBolt(RE::Projectile* a_proj, Color a_color, const Vec3& a_before)
	{
		auto [it, isNew] = _bolts.try_emplace(a_proj->GetFormID());
		auto& bolt = it->second;
		auto& rd = a_proj->GetProjectileRuntimeData();
		// Projectile FormIDs are recycled: a new bolt can get the ID of one we placed and killed
		// a frame ago, and would then be ignored as "already placed" (the cast does nothing).
		if (!isNew && (bolt.proj != a_proj || rd.distanceMoved + 1.0f < bolt.moved)) {
			bolt = {};
			isNew = true;
		}
		bolt.proj = a_proj;
		bolt.moved = rd.distanceMoved;
		if (isNew) {
			bolt.color = a_color;
			bolt.origin = a_before;
			bolt.shooter = rd.shooter;
		}
		if (bolt.placed) {
			return;
		}

		const Vec3 after = ToVec(a_proj->GetPosition());
		bolt.last = after;
		const Vec3 step = after - a_before;
		const Vec3 dir = portal::Normalized(portal::Length(step) > 0.01f ? step : ToVec(rd.linearVelocity));
		auto       shooter = bolt.shooter.get();
		const Vec3 casterPos = shooter ? EyePosition(shooter.get()) : bolt.origin;
		const float r = Settings::Get().SphereRadiusUnits();

		// 1) Surface: first static/terrain hit along this frame's step (+ a little lookahead).
		const RayHit hit = CastRay(a_proj->GetParentCell(), a_before, after + dir * kRayLookahead, shooter ? shooter->As<RE::Actor>() : nullptr);
		if (hit.hit) {
			const Vec3 facing = portal::PlacementFacing(true, hit.normal, hit.point, casterPos);
			const bool usedNormal = portal::Length(hit.normal) > 0.5f;
			Place(a_color, hit.point + facing * r, facing, a_proj, usedNormal ? "surface, hit normal" : "surface, no normal -> facing caster");
			SendThrough(a_color, hit.ref ? hit.ref->As<RE::Actor>() : nullptr, shooter.get());
			bolt.placed = true;
			a_proj->Kill();
			return;
		}

		// 2) Open air at max range.
		const float travelled = portal::Length(after - bolt.origin);
		if (travelled >= Settings::Get().MaxRangeUnits() - 1.0f || rd.distanceMoved >= rd.range - 1.0f) {
			const Vec3 facing = portal::PlacementFacing(false, {}, after, casterPos);
			Place(a_color, after, facing, a_proj, "open air at max range, facing caster");
			bolt.placed = true;
			a_proj->Kill();
		}
	}

	// The actor a bolt that ended at a_point struck (the engine kills a bolt on an actor, so we only know where).
	RE::Actor* Portals::NearestActor(const Vec3& a_point, RE::TESObjectREFR* a_origin)
	{
		RE::Actor* best = nullptr;
		float      bestD = kActorCapsuleRadius + 40.0f;  // units, horizontal distance to the actor's axis
		const float range = portal::Length(ToVec(a_origin->GetPosition()) - a_point) + 200.0f;
		RE::TES::GetSingleton()->ForEachReferenceInRange(a_origin, range, [&](RE::TESObjectREFR* a_ref) {
			auto* actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
			if (!actor || actor == a_origin || actor->IsPlayerRef()) {
				return RE::BSContainer::ForEachResult::kContinue;
			}
			const Vec3  feet = ToVec(actor->GetPosition());
			const float d = std::hypot(feet.x - a_point.x, feet.y - a_point.y);
			if (d < bestD && a_point.z > feet.z - 30.0f && a_point.z < feet.z + actor->GetHeight() + 30.0f) {
				best = actor;
				bestD = d;
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});
		return best;
	}

	// A portal opened on an NPC sends it through the other one. NPCs otherwise only teleport when they
	// MOVE into a sphere, and the sphere opens beside a stationary NPC (outside its capsule).
	void Portals::SendThrough(Color a_color, RE::Actor* a_actor, RE::TESObjectREFR* a_shooter)
	{
		if (!a_actor || a_actor == a_shooter || a_actor->IsPlayerRef() || !Paired() || _gate[static_cast<int>(a_color)] || Settings::Get().photoMode || ShouldSkipActor(a_actor)) {
			return;
		}
		logger::info("[hit] {} portal opened on {}: sending it through", ColorName(a_color), Describe(a_actor));
		if (IsRagdolled(a_actor)) {
			if (auto bodies = RagdollBodies(a_actor); !bodies.empty()) {
				TeleportRagdoll(a_actor, a_color, bodies);
			}
			return;
		}
		TeleportActor(a_actor, a_color, {});
	}

	// A projectile sent through a sphere: when it stops (an arrow sticks) or after a few seconds, log where it is
	// and how far the nearest NPC was from the line it left along. Shows whether a "miss" was the aim or the flight.
	void Portals::WatchLanding(RE::Projectile* a_proj, const Vec3& a_before)
	{
		LandWatch w;
		{
			std::scoped_lock lock(_landLock);
			const auto it = _landWatch.find(a_proj->GetFormID());
			if (it == _landWatch.end()) {
				return;
			}
			if (it->second.proj != a_proj || it->second.base != a_proj->GetProjectileBase()) {
				_landWatch.erase(it);  // a recycled FormID (the memory can be reused too: compare the base)
				return;
			}
			const Vec3 after = ToVec(a_proj->GetPosition());
			if (portal::Length(after - a_before) >= 1.0f && Now() - it->second.start < 5.0) {
				return;  // still flying
			}
			w = it->second;
			_landWatch.erase(it);
		}
		const Vec3  at = ToVec(a_proj->GetPosition());
		const Vec3  off = at - w.exit;
		const float along = portal::Dot(off, w.dir);
		const float drop = portal::Length(off - w.dir * along);
		std::string nearest = "none within 1000 units";
		float       best = 1000.0f;
		RE::TES::GetSingleton()->ForEachReferenceInRange(a_proj, 1000.0f, [&](RE::TESObjectREFR* a_ref) {
			auto* actor = a_ref ? a_ref->As<RE::Actor>() : nullptr;
			if (!actor || actor->IsPlayerRef() || actor->IsDead()) {
				return RE::BSContainer::ForEachResult::kContinue;
			}
			const Vec3  c = ToVec(actor->GetPosition()) + Vec3{ 0.0f, 0.0f, actor->GetHeight() * 0.6f };  // chest
			const float d = portal::Length(c - at);
			if (d < best) {
				best = d;
				const Vec3  rel = c - w.exit;
				const float t = portal::Dot(rel, w.dir);
				const Vec3  side = rel - w.dir * t;
				nearest = std::format("{} chest {:.0f} from where it stopped; {:.0f} along the exit line, {:.0f} off it (up/down {:+.0f})", Describe(actor), d, t,
					portal::Length(side), side.z);
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});
		logger::info("[land] projectile {} stopped at {} after {:.1f} s: {:.0f} along its exit line, {:.0f} off it (gravity drop and deflection); nearest NPC: {}",
			Describe(a_proj), Fmt(at), Now() - w.start, along, drop, nearest);
	}

	bool Portals::HandleTransit(RE::Projectile* a_proj, const Vec3& a_before)
	{
		WatchLanding(a_proj, a_before);
		if (!Paired() || !Settings::Get().affectProjectiles || Settings::Get().photoMode) {
			return false;
		}
		if (const auto own = _projCooldownOwner.find(a_proj->GetFormID());
			own != _projCooldownOwner.end() && own->second == a_proj && OnCooldown(_projCooldown, a_proj->GetFormID())) {
			return false;
		}
		const Vec3  after = ToVec(a_proj->GetPosition());
		// Arrows stuck in a wall keep updating with zero movement but a stale linearVelocity;
		// only a projectile that actually moved this frame can pass through a sphere.
		if (portal::Length(after - a_before) < 1.0f) {
			return false;
		}
		const float r = Settings::Get().SphereRadiusUnits();
		for (int i = 0; i < 2; ++i) {
			const auto& A = _spheres[i];
			const auto& B = _spheres[1 - i];
			auto& rd = a_proj->GetProjectileRuntimeData();
			// A shot fired while standing right at the ball starts INSIDE it (the bow tip is past the surface; seen in
			// game: an arrow launched 72 units from the centre of a 114-unit ball); that is not an "entry", so it used
			// to fly on out of A untouched. A moving projectile inside A that we did not just send (those are on
			// cooldown above, and leave outside B) can only have been born there, or had the sphere placed around it.
			const bool bornInside = portal::Length(a_before - A.center) <= r;
			if (!bornInside && !portal::SegmentCrossesSphere(a_before, after, A.center, r)) {
				continue;
			}
			if (bornInside) {
				logger::info("[aim] projectile {} is inside the {} ball ({:.0f} from its centre; engine distance moved {:.0f}, this step {:.0f})", Describe(a_proj),
					ColorName(static_cast<Color>(i)), portal::Length(a_before - A.center), rd.distanceMoved, portal::Length(after - a_before));
			}
			const Vec3 vIn = ToVec(rd.linearVelocity);
			const auto& st = Settings::Get();
			Vec3        exit = B.center + B.facing * (r + kProjectileClearance);
			Vec3        vOut;
			Vec3        dir, farPt;
			if (st.linkedPortals && TravelDir(after - a_before, vIn, dir) && portal::SphereFarPoint(a_before, dir, A.center, r, farPt)) {
				// Not turned, and out along the line from B's centre in its direction of travel: the see-through
				// picture is filmed from B's centre (View.cpp), so this is where the crosshair in the ball points. The
				// far end of the entry chord (as for actors) shifted the shot sideways by up to a radius and missed.
				vOut = vIn;
				// The player's own fresh shot with the crosshair on the ball: leave along the crosshair. The engine aims
				// an arrow from the bow at whatever the crosshair ray really hits, which is behind the ball (often the
				// wall or ground the sphere sits on, very close), not at what the picture shows, so near the edge of
				// the ball the arrow's direction differed from the look direction by many degrees.
				Vec3 camPos, camDir;
				auto shooter = rd.shooter.get();
				if (shooter && shooter->IsPlayerRef() && Ray::Camera(camPos, camDir)) {
					const float toA = portal::Length(A.center - camPos);
					if (rd.distanceMoved < toA + 3.0f * r && portal::SegmentCrossesSphere(camPos, camPos + camDir * (toA + 2.0f * r), A.center, r)) {
						// What the crosshair shows in the ball: the picture is a gentle glass-ball lens (View.cpp, BallColour),
						// so the pixel under the crosshair is the view along a direction tilted outward from the look
						// direction toward the rim (none at the middle, up to ~0.45 * bend tangent at the edge). Same formula.
						Vec3 aim = camDir;
						if (st.seeThrough) {
							const Vec3  oc = camPos - A.center;
							const float b = portal::Dot(oc, camDir);
							const float disc = b * b - (portal::Dot(oc, oc) - r * r);
							if (disc > 0.0f) {
								const Vec3  P = camPos + camDir * (-b - std::sqrt(disc));  // where the crosshair meets the ball
								const Vec3  N = portal::Normalized(P - A.center);
								const float ndv = std::clamp(-portal::Dot(N, camDir), 0.0f, 1.0f);
								const Vec3  tn = N + camDir * ndv;
								aim = portal::Normalized(camDir + tn * (st.seeThroughBend * 0.45f), camDir);
							}
						}
						const auto deg = [](const Vec3& p, const Vec3& q) { return std::acos(std::clamp(portal::Dot(p, q), -1.0f, 1.0f)) * 57.2958f; };
						logger::info("[aim] player's shot through the ball: leaves along what the crosshair shows ({:.1f} deg from its own flight, lens {:.1f} deg)",
							deg(dir, aim), deg(camDir, aim));
						dir = aim;
						vOut = aim * portal::Length(vIn);
					}
				}
				exit = B.center + dir * (r + kProjectileClearance);
				vOut = portal::ClampSpeed(vOut, st.MaxExitSpeedUnits());
			} else {
				const auto R = portal::ExitRotation(A.facing, B.facing, vIn, st.floorCompass);
				vOut = portal::ExitVelocity(vIn, R, B.facing, st.exitStraightOut, st.MinOutwardSpeedUnits(), st.MaxExitSpeedUnits());
			}
			const auto ang = portal::AnglesFromDirection(portal::Length(vOut) > 0.01f ? vOut : B.facing);

			// SetPosition alone does not stick for projectiles: in game the next UpdateImpl carried
			// on from the entry sphere with the new velocity (it flew back out of A). The 3D node
			// and, crucially, the collision phantom below must move too (verified 2026-10-13).
			a_proj->SetPosition(ToNi(exit));
			a_proj->SetAngle({ ang.pitch, 0.0f, ang.yaw });
			a_proj->Update3DPosition(true);
			if (auto* node = a_proj->Get3D()) {
				node->local.translate = ToNi(exit);
				RE::NiUpdateData ud{};
				node->Update(ud);
			}
			// The collision phantom (unk0E0): shape phantoms move by sweeping from their own stored
			// transform, so the projectile snaps back to wherever the phantom still is.
			if (auto* bp = rd.unk0E0; bp && bp->phantom) {
				const float s = RE::bhkWorld::GetWorldScale();
				auto&       t = bp->phantom->motionState.transform.translation;
				auto* world = a_proj->GetParentCell() ? a_proj->GetParentCell()->GetbhkWorld() : nullptr;
				if (world) {
					RE::BSWriteLockGuard lock(world->worldLock);
					t = RE::hkVector4(exit.x * s, exit.y * s, exit.z * s, 0.0f);
				}
			}
			rd.linearVelocity = ToNi(vOut);
			rd.velocity = ToNi(portal::Normalized(vOut, B.facing));  // 'velocity' holds the unit DIRECTION (seen in game: (-1,0,0.1)); speed lives in linearVelocity
			_projCooldown[a_proj->GetFormID()] = Now();
			_projCooldownOwner[a_proj->GetFormID()] = a_proj;
			{
				std::scoped_lock lock(_landLock);
				_landWatch[a_proj->GetFormID()] = { a_proj, a_proj->GetProjectileBase(), exit, portal::Normalized(vOut, B.facing), Now() };
			}

			logger::info("[teleport] projectile {} ({}) {} -> {} exit {}", Describe(a_proj),
				a_proj->GetProjectileBase() ? a_proj->GetProjectileBase()->GetFormEditorID() : "?",
				ColorName(static_cast<Color>(i)), ColorName(static_cast<Color>(1 - i)), Fmt(exit));
			logger::info("[velocity] projectile {} in {} |{:.0f}| -> out {} |{:.0f}|", Describe(a_proj), Fmt(vIn), portal::Length(vIn), Fmt(vOut),
				portal::Length(vOut));
			return true;
		}
		return false;
	}

	// ---------------------------------------------------------------------------------------------
	// Actors
	// ---------------------------------------------------------------------------------------------

	bool Portals::ShouldSkipActor(RE::Actor* a)
	{
		if (!a || a->IsDisabled() || a->IsDeleted() || !a->Is3DLoaded()) {
			return true;
		}
		const auto& st = Settings::Get();
		if (a->IsInKillMove()) {
			return true;  // always: moving an actor mid kill-move breaks the paired animation
		}
		if (a->IsPlayerRef()) {
			return a->IsDead() || (st.skipMounted && a->IsOnMount());  // otherwise the player is always eligible
		}
		if (!st.affectNPCs) {
			return true;
		}
		return (st.skipDead && a->IsDead()) ||                                                                //
		       (st.skipEssential && a->IsEssential()) ||                                                      //
		       (st.skipFollowers && a->IsPlayerTeammate()) ||                                                 //
		       (st.skipInScene && a->GetCurrentScene() != nullptr) ||                                         //
		       (st.skipParalyzed && a->AsActorValueOwner()->GetActorValue(RE::ActorValue::kParalysis) > 0.0f) ||  //
		       (st.skipMounted && (a->IsOnMount() || a->IsAMount()));
	}

	void Portals::OnFrame()
	{
		{
			// The engine's own game-time step for this frame (real time x global time multiplier).
			const float dt = RE::BSTimer::GetSingleton()->delta;
			if (dt > 0.0f) {
				s_clock += dt;
				_frameDt = std::clamp(static_cast<double>(dt), 1.0e-4, 0.25);
			}
		}
		if (_clearRequested.exchange(false)) {
			ClearAll("loading screen: cell change or fast travel");
		}

		// Bolts that the engine killed before we placed (e.g. they struck an actor): place at the
		// last known position, facing the caster.
		for (auto it = _bolts.begin(); it != _bolts.end();) {
			auto& [id, bolt] = *it;
			auto  ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
			const bool gone = !ref || ref->IsDeleted() || ref->IsDisabled();
			if (gone && !bolt.placed) {
				auto       shooter = bolt.shooter.get();
				const Vec3 casterPos = shooter ? EyePosition(shooter.get()) : bolt.origin;
				Place(bolt.color, bolt.last, portal::PlacementFacing(false, {}, bolt.last, casterPos), nullptr,
					"bolt ended without a surface (e.g. hit an actor), facing caster");
				SendThrough(bolt.color, NearestActor(bolt.last, shooter ? shooter.get() : RE::PlayerCharacter::GetSingleton()), shooter.get());
				bolt.placed = true;
			}
			it = gone ? _bolts.erase(it) : std::next(it);
		}

		ApplyPendingVelocities();
		UpdateFlights();
		ScanActors();
		Runes::ForBoth([](Runes& r) { r.OnFrame(); });

		// Prune stale cooldowns.
		const double now = Now();
		std::erase_if(_projCooldown, [&](const auto& kv) { return now - kv.second > 5.0; });
		std::erase_if(_projCooldownOwner, [&](const auto& kv) { return !_projCooldown.contains(kv.first); });
		std::erase_if(_actorCooldown, [&](const auto& kv) { return now - kv.second > 5.0; });
		std::erase_if(_lastExit, [&](const auto& kv) { return now - kv.second.time > 31.0; });

		Boots::OnFrame();  // after the scan, so a teleport this frame is already known to the fall watch
		FallKills::OnFrame();
		Focus::OnFrame();
		Spot::OnFrame();
		Rock::OnFrame();
		Pursuit::OnFrame();
		Jail::OnFrame();
		Ohniel::OnFrame();
		Fx::OnFrame();
	}

	void Portals::ScanActors()
	{
		if (!_spheres[0].active && !_spheres[1].active) {
			return;
		}
		const float r = Settings::Get().SphereRadiusUnits();
		auto*       player = RE::PlayerCharacter::GetSingleton();

		std::unordered_map<RE::FormID, ActorSample> seen;
		auto consider = [&](RE::Actor* a) {
			if (!a || seen.contains(a->GetFormID())) {
				return;
			}
			// A ragdoll is tracked by its bodies; everyone else by the middle of their capsule.
			std::vector<RE::bhkRigidBody*> bodies;
			if (a->Is3DLoaded() && IsRagdolled(a)) {
				bodies = RagdollBodies(a);
			}
			const bool ragdoll = !bodies.empty();
			const Vec3 center = ragdoll ? RagdollCenter(a, bodies) : ToVec(a->GetPosition()) + Vec3{ 0.0f, 0.0f, a->GetHeight() * 0.5f };
			seen.emplace(a->GetFormID(), ActorSample{ center, ragdoll });
			if (Settings::Get().photoMode || ShouldSkipActor(a)) {  // photo mode: still tracked, so turning it off sends nobody
				return;
			}
			const auto prevIt = _lastActorCenter.find(a->GetFormID());
			if (prevIt == _lastActorCenter.end() || prevIt->second.ragdoll != ragdoll || OnCooldown(_actorCooldown, a->GetFormID())) {
				return;  // also: the frame an actor falls into (or gets up from) ragdoll, its tracked point jumps
			}
			const Vec3 prev = prevIt->second.center;
			// Tall actors are tested at their feet and head too (portal::BodySampleOffsets).
			float     offsets[3]{};
			const int samples = ragdoll ? 1 : portal::BodySampleOffsets(a->GetHeight(), offsets);
			for (int i = 0; i < 2; ++i) {
				const auto& A = _spheres[i];
				bool        crossed = false;
				for (int k = 0; k < samples && A.active && !crossed; ++k) {
					const Vec3 dz{ 0.0f, 0.0f, offsets[k] };
					crossed = portal::SegmentCrossesSphere(prev + dz, center + dz, A.center, r);
				}
				if (!crossed) {
					continue;
				}
				// No-bounce: walking back into the sphere you just came out of does nothing for a while.
				if (const auto le = _lastExit.find(a->GetFormID()); le != _lastExit.end() && le->second.color == static_cast<Color>(i) &&
				                                                    Now() - le->second.time < Settings::Get().noBounceTime) {
					continue;
				}
				if (_gate[i]) {
					if (a->IsPlayerRef()) {
						logger::info("[gate] player entered the {} gate", ColorName(static_cast<Color>(i)));
						auto onEnter = std::exchange(_gate[i], nullptr);
						Remove(static_cast<Color>(i));  // used up; Map Portal's link reopens it when you're back
						onEnter();  // may move the player to another cell; the loading screen then clears the spheres
					}
					return;
				}
				if (!Paired()) {
					if (a->IsPlayerRef() && Now() - _lastLoneMessage > kLoneMessageInterval) {
						RE::SendHUDMessage::ShowHUDMessage("The other portal is not open.");
						_lastLoneMessage = Now();
					}
					return;
				}
				if (ragdoll) {
					TeleportRagdoll(a, static_cast<Color>(i), bodies);
				} else {
					TeleportActor(a, static_cast<Color>(i), (center - prev) / static_cast<float>(_frameDt));
				}
				// Don't record the pre-teleport position: next frame's step would run from A to B
				// and register as a crossing of B at thousands of units/s.
				seen.erase(a->GetFormID());
				return;
			}
		};

		// Only actors near a sphere: the engine's own range query, not the whole cell.
		for (const auto& sphere : _spheres) {
			auto ref = sphere.ref.get();
			if (!sphere.active || !ref || !ref->Is3DLoaded()) {
				continue;
			}
			if (portal::Length(ToVec(player->GetPosition()) - sphere.center) < r + kScanMargin) {
				consider(player);
			}
			RE::TES::GetSingleton()->ForEachReferenceInRange(ref.get(), r + kScanMargin, [&](RE::TESObjectREFR* a_ref) {
				if (auto* actor = a_ref ? a_ref->As<RE::Actor>() : nullptr) {
					consider(actor);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}
		// Remember this frame's positions; actors no longer near any sphere are forgotten. Updated
		// during the re-entry cooldown too: freezing the sample there kept the pre-teleport position,
		// and when the cooldown ended the A-to-B jump read as a crossing of B (in game: a wolf flung
		// back through at the 60 m/s cap, measured 24000 units/s).
		for (auto& [id, c] : seen) {
			_lastActorCenter[id] = c;
		}
		std::erase_if(_lastActorCenter, [&](const auto& kv) { return !seen.contains(kv.first); });
	}

	// Moves the whole ragdoll as one rigid group: rotated through the portal about its mean
	// position, placed just outside B, every body's linear and angular velocity rotated too. The
	// group's mean velocity then gets the same exit options and speed cap as a standing actor.
	void Portals::TeleportRagdoll(RE::Actor* a, Color a_from, const std::vector<RE::bhkRigidBody*>& a_bodies)
	{
		const auto& A = S(a_from);
		const auto& B = S(Other(a_from));
		const auto& st = Settings::Get();
		const float r = st.SphereRadiusUnits();
		const float s = RE::bhkWorld::GetWorldScale();
		auto*       world = WorldOf(a);
		if (!world) {
			return;
		}
		struct Body
		{
			RE::bhkRigidBody* rb;
			Vec3              pos;  // game units
			portal::Quat      rot;
			Vec3              v;  // game units / s
			Vec3              w;  // rad / s
		};
		std::vector<Body> bodies;
		Vec3              root{}, vIn{};
		Vec3              exitRoot{}, vOut{};
		{
			RE::BSWriteLockGuard lock(world->worldLock);
			for (auto* rb : a_bodies) {
				auto*         hk = rb->GetRigidBody();
				RE::hkVector4 p;
				RE::hkQuaternion q;
				rb->GetPosition(p);
				rb->GetRotation(q);
				alignas(16) float qf[4];
				_mm_store_ps(qf, q.vec.quad);
				bodies.push_back({ rb, ToVec(p) / s, { qf[0], qf[1], qf[2], qf[3] }, ToVec(hk->motion.linearVelocity) / s, ToVec(hk->motion.angularVelocity) });
				root = root + bodies.back().pos;
				vIn = vIn + bodies.back().v;
			}
			root = root / static_cast<float>(bodies.size());
			vIn = vIn / static_cast<float>(bodies.size());
			// Linked portals: out of B's far side with no turn (R = identity), when it is moving and the way is clear.
			bool linked = false;
			Vec3 dir;
			if (st.linkedPortals && TravelDir(vIn, {}, dir)) {
				float behind = 0.0f;  // how far the group reaches back from its middle, against the direction of travel
				for (const auto& b : bodies) {
					behind = std::max(behind, portal::Dot(b.pos - root, -dir));
				}
				linked = LinkedExit(a->GetParentCell(), root, dir, A.center, B.center, r, behind + kRagdollClearance, behind + 5.0f, exitRoot);
			}
			const auto         R = linked ? kIdentity : portal::ExitRotation(A.facing, B.facing, vIn, st.floorCompass);
			const portal::Quat qR = portal::QuatFromMat3(R);
			if (!linked) {
				// Push the group out far enough that every body origin clears the exit sphere.
				float depth = 0.0f;
				for (const auto& b : bodies) {
					depth = std::max(depth, portal::Dot(R * (b.pos - root), -B.facing));
				}
				exitRoot = B.center + B.facing * (r + depth + kRagdollClearance);
			}
			vOut = linked ? portal::ClampSpeed(vIn, st.MaxExitSpeedUnits())
			              : portal::ExitVelocity(vIn, R, B.facing, st.exitStraightOut, st.MinOutwardSpeedUnits(), st.MaxExitSpeedUnits());
			const Vec3 dv = vOut - R * vIn;  // keeps each body's spin/flail relative to the group

			for (const auto& b : bodies) {
				const Vec3         np = exitRoot + R * (b.pos - root);
				const portal::Quat nq = portal::Mul(qR, b.rot);
				RE::hkVector4      hp = ToHk(np * s);
				RE::hkQuaternion   hq;
				hq.vec = RE::hkVector4(nq.x, nq.y, nq.z, nq.w);
				b.rb->SetPositionAndRotation(hp, hq);
				b.rb->SetLinearVelocity(ToHk((R * b.v + dv) * s));
				b.rb->SetAngularVelocity(ToHk(R * b.w));
				if (auto* hk = b.rb->GetRigidBody()) {
					ActivateEntity(hk);  // a settled corpse is asleep and would ignore the move
				}
			}
		}

		// A living actor gets up where its ragdoll lands; restart its fall tracking at the exit.
		if (auto* cc = a->GetCharController()) {
			cc->fallStartHeight = exitRoot.z;  // game units (see TeleportActor)
			cc->fallTime = 0.0f;
		}

		_actorCooldown[a->GetFormID()] = Now();
		_lastExit[a->GetFormID()] = { Other(a_from), Now() };
		_lastActorCenter.erase(a->GetFormID());
		Boots::NotifyTeleport(a);

		logger::info("[teleport] ragdoll {} ({}, {} bodies) {} -> {} centre {} -> {}", Describe(a), a->IsDead() ? "dead" : "alive", bodies.size(),
			ColorName(a_from), ColorName(Other(a_from)), Fmt(root), Fmt(exitRoot));
		logger::info("[velocity] ragdoll {} mean in {} |{:.0f}| -> out {} |{:.0f}| (game units/s)", Describe(a), Fmt(vIn), portal::Length(vIn), Fmt(vOut),
			portal::Length(vOut));
	}

	void Portals::TeleportActor(RE::Actor* a, Color a_from, const Vec3& a_measuredVelocity)
	{
		const auto& A = S(a_from);
		const auto& B = S(Other(a_from));
		const float r = Settings::Get().SphereRadiusUnits();
		const float h = a->GetHeight();
		const float s = RE::bhkWorld::GetWorldScale();

		// Exit: the actor's body centre sits just outside B along B's facing.
		const float clearance = std::abs(B.facing.z) * h * 0.5f + (1.0f - std::abs(B.facing.z)) * kActorCapsuleRadius;
		Vec3        exitCenter = B.center + B.facing * (r + clearance + kActorClearance);
		Vec3        feet = exitCenter - Vec3{ 0.0f, 0.0f, h * 0.5f };

		auto* cc = a->GetCharController();
		Vec3  vIn{};
		if (cc) {
			RE::hkVector4 hv;
			cc->GetLinearVelocityImpl(hv);
			vIn = ToVec(hv) / s;  // havok units -> game units
		}
		// Fall back to the measured motion only for an actor that is genuinely airborne while the
		// controller reports (near) nothing. A grounded actor with ~0 controller velocity was moved
		// by a script or console: in game a `setpos` nudge into a sphere was read as 4364 units/s
		// and launched the player 54 m up. Real falls read correctly from the controller.
		const char* vSource = "controller";
		if (cc && cc->context.currentState == RE::hkpCharacterStateType::kInAir &&
			portal::Length(vIn) < 0.25f * portal::Length(a_measuredVelocity) && portal::Length(a_measuredVelocity) > 50.0f) {
			vIn = a_measuredVelocity;
			vSource = "measured (controller read ~0)";
		}
		const auto& st = Settings::Get();
		// Linked portals: out of B's far side, still heading the same way (no turn), when it is moving and the way
		// is clear; a body that is not moving (hit by a portal where it stands) leaves along B's facing as before.
		bool linked = false;
		{
			Vec3 dir;
			if (st.linkedPortals && TravelDir(vIn, a_measuredVelocity, dir)) {
				const float margin = std::abs(dir.z) * h * 0.5f + (1.0f - std::abs(dir.z)) * kActorCapsuleRadius;
				Vec3        out;
				if (LinkedExit(a->GetParentCell(), ToVec(a->GetPosition()) + Vec3{ 0.0f, 0.0f, h * 0.5f }, dir, A.center, B.center, r, margin + kActorClearance, margin, out, h * 0.5f)) {
					linked = true;
					exitCenter = out;
					feet = out - Vec3{ 0.0f, 0.0f, h * 0.5f };
				}
			}
		}
		const auto R = linked ? kIdentity : portal::ExitRotation(A.facing, B.facing, vIn, st.floorCompass);
		const Vec3 vOut = linked ? portal::ClampSpeed(vIn, st.MaxExitSpeedUnits())
		                         : portal::ExitVelocity(vIn, R, B.facing, st.exitStraightOut, st.MinOutwardSpeedUnits(), st.MaxExitSpeedUnits());

		// Fall damage: restart fall tracking at the exit. fallStartHeight is in GAME units on 1.7.104
		// (README: it read exactly the jump height). This used to guess the unit by comparing the field
		// with the current height, but a stale value from an earlier fall elsewhere could make it pick
		// Havok units: in game (2026-10-16, a rune exit) the fall start became -19.4 instead of -1359.8,
		// and a 4 m drop counted as 23 m and killed the player through Long Fall Boots.
		if (cc) {
			logger::info("[fall] actor {} before reset: z {:.1f} fallStartHeight {:.2f} fallTime {:.3f} state {}", Describe(a), a->GetPosition().z,
				cc->fallStartHeight, cc->fallTime, static_cast<int>(cc->context.currentState));
			cc->fallStartHeight = feet.z;
			cc->fallTime = 0.0f;
		}

		// Turn the actor with the portal (yaw only), so walking in forward walks out forward. With an
		// outward exit option on, a wall exit instead turns you to face out of the wall.
		const float yaw = a->GetAngleZ();
		Vec3        fwd = R * Vec3{ std::sin(yaw), std::cos(yaw), 0.0f };
		if (st.floorCompass && portal::CompassPair(A.facing, B.facing)) {
			fwd = { std::sin(yaw), std::cos(yaw), 0.0f };  // floor/ceiling pair: keep facing the same compass way
		}
		if ((st.exitStraightOut || st.minOutwardSpeed > 0.0f) && std::abs(B.facing.z) < 0.7f) {
			fwd = B.facing;
		}
		a->SetPosition(ToNi(feet), true);  // Actor overload: also moves the character controller
		if (!linked && std::hypot(fwd.x, fwd.y) > 0.3f) {
			a->SetHeading(std::atan2(fwd.x, fwd.y));  // (linked: no turn, the heading stays)
		}

		_actorCooldown[a->GetFormID()] = Now();
		_lastExit[a->GetFormID()] = { Other(a_from), Now() };
		_lastActorCenter.erase(a->GetFormID());
		Boots::NotifyTeleport(a);
		_flights[a->GetFormID()] = { .start = Now(), .carry = Vec3{ vOut.x, vOut.y, 0.0f }, .vz = vOut.z };

		logger::info("[teleport] actor {} {} -> {} feet {} {}", Describe(a), ColorName(a_from), ColorName(Other(a_from)), Fmt(feet), linked ? "(linked: far side, no turn)" : "(facing)");
		if (!cc) {
			logger::warn("[velocity] actor {}: no character controller -- teleported without momentum (limitation)", Describe(a));
			return;
		}
		logger::info("[velocity] actor {} in {} |{:.0f}| ({}; measured {} |{:.0f}|) -> out {} |{:.0f}| (game units/s)", Describe(a), Fmt(vIn), portal::Length(vIn),
			vSource, Fmt(a_measuredVelocity), portal::Length(a_measuredVelocity), Fmt(vOut), portal::Length(vOut));
		if (portal::Length(vOut) > 1.0f) {
			_pendingVelocity[a->GetFormID()] = { vOut, kVelocityFrames };
		}
	}

	void Portals::StartFall(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return;
		}
		if (auto* cc = a_actor->GetCharController()) {
			cc->fallTime = 0.0f;
			cc->context.currentState = RE::hkpCharacterStateType::kInAir;
		}
		_flights[a_actor->GetFormID()] = { .start = Now(), .carry = Vec3{}, .vz = 0.0f };
		logger::info("[flight] {} dropped (no exit velocity)", Describe(a_actor));
	}

	void Portals::ForgetActor(RE::Actor* a_actor)
	{
		if (a_actor) {
			_lastActorCenter.erase(a_actor->GetFormID());
			_actorCooldown[a_actor->GetFormID()] = Now();
		}
	}

	float Portals::CalmRagdoll(RE::Actor* a_actor, float a_maxSpeed)
	{
		auto  bodies = a_actor ? RagdollBodies(a_actor) : std::vector<RE::bhkRigidBody*>{};
		auto* world = WorldOf(a_actor);
		if (bodies.empty() || !world) {
			return -1.0f;
		}
		const float          s = RE::bhkWorld::GetWorldScale();
		float                fastest = 0.0f;
		RE::BSWriteLockGuard lock(world->worldLock);
		for (auto* rb : bodies) {
			auto* hk = rb->GetRigidBody();
			if (!hk) {
				continue;
			}
			const Vec3  v = ToVec(hk->motion.linearVelocity) / s;
			const float speed = portal::Length(v);
			fastest = std::max(fastest, speed);
			if (speed > a_maxSpeed) {
				rb->SetLinearVelocity(ToHk(v * (a_maxSpeed / speed) * s));
				rb->SetAngularVelocity(ToHk(ToVec(hk->motion.angularVelocity) * 0.25f));
			}
		}
		return fastest;
	}

	bool Portals::RagdollCentre(RE::Actor* a_actor, Vec3& a_out)
	{
		auto bodies = a_actor ? RagdollBodies(a_actor) : std::vector<RE::bhkRigidBody*>{};
		if (bodies.empty()) {
			return false;
		}
		a_out = RagdollCenter(a_actor, bodies);
		return true;
	}

	void Portals::ShiftRagdoll(RE::Actor* a_actor, const Vec3& a_delta)
	{
		auto  bodies = a_actor ? RagdollBodies(a_actor) : std::vector<RE::bhkRigidBody*>{};
		auto* world = WorldOf(a_actor);
		if (bodies.empty() || !world) {
			return;
		}
		const float          s = RE::bhkWorld::GetWorldScale();
		RE::BSWriteLockGuard lock(world->worldLock);
		for (auto* rb : bodies) {
			RE::hkVector4    p;
			RE::hkQuaternion q;
			rb->GetPosition(p);
			rb->GetRotation(q);
			RE::hkVector4 np = ToHk(ToVec(p) + a_delta * s);
			rb->SetPositionAndRotation(np, q);
			rb->SetLinearVelocity(ToHk(Vec3{}));
			rb->SetAngularVelocity(ToHk(Vec3{}));
			if (auto* hk = rb->GetRigidBody()) {
				ActivateEntity(hk);
			}
		}
	}

	// After an exit, the character controller fights the flight in two ways (measured in game with a
	// 10 Hz trace of the player's controller):
	//  * in-air steering damps any horizontal speed the actor isn't steering into: 90% of a 680 u/s
	//    sideways exit was gone 0.13 s later;
	//  * ~1.0 s after the teleport, if the actor is ABOVE fallStartHeight (which the teleport reset to
	//    the exit height), the state flips from InAir to OnGround with NO support flag, and the "on
	//    ground" push holds it up, sinking at 11.3 u/s, for ~5.5 s. Seen today at the top of a floor
	//    exit arc and, in the v1 logs, mid-rise at 3281 u/s. A vanilla jump never rises for 1 s.
	// So until the actor really lands (kSupport set): fallStartHeight follows the highest point
	// reached (as for a real jump; fall damage then counts from the apex), the horizontal exit
	// velocity is held, and a support-less OnGround is put back to InAir with the flight's own
	// vertical velocity. Hitting something that kills the horizontal speed (a wall) ends the hold.
	void Portals::UpdateFlights()
	{
		constexpr double kMaxFlight = 10.0;  // s
		constexpr double kLogInterval = 0.25;
		const float      s = RE::bhkWorld::GetWorldScale();
		const double     now = Now();
		for (auto it = _flights.begin(); it != _flights.end();) {
			auto& [id, f] = *it;
			auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
			auto* cc = a ? a->GetCharController() : nullptr;
			if (!cc || now - f.start > kMaxFlight) {
				it = _flights.erase(it);
				continue;
			}
			if (_pendingVelocity.contains(id)) {  // the exit velocity is still being applied
				++it;
				continue;
			}
			RE::hkVector4 hv;
			cc->GetLinearVelocityImpl(hv);
			const Vec3 v = ToVec(hv) / s;
			const int  state = static_cast<int>(cc->context.currentState);
			const bool supported = cc->flags.all(RE::CHARACTER_FLAGS::kSupport);
			if (now - f.lastLog >= kLogInterval || state != f.lastState) {
				logger::info("[flight] {} t+{:.2f} z {:.1f} v {} state {} flags {:08X} boost {:.2f}", Describe(a), now - f.start, a->GetPosition().z, Fmt(v),
					state, cc->flags.underlying(), f.boost);
				f.lastLog = now;
				f.lastState = state;
			}
			if (supported) {
				// Fall damage is the engine's, from fallStartHeight (kept at the apex above); the
				// Long Fall Boots' perk multiplies it like any other landing.
				logger::info("[flight] {} landed after {:.2f} s; {}", Describe(a), now - f.start, Boots::Describe(a));
				it = _flights.erase(it);
				continue;
			}
			// Fall start = highest point so far (game units, see TeleportActor).
			if (const float z = a->GetPosition().z; z > cc->fallStartHeight) {
				cc->fallStartHeight = z;
			}
			// Vertical: trust the engine while it says InAir (and learn its gravity); on a false
			// OnGround, continue the arc ourselves.
			const double dt = f.lastTime > 0.0 ? now - f.lastTime : 0.0;
			f.lastTime = now;
			float vz = v.z;
			if (cc->context.currentState == RE::hkpCharacterStateType::kOnGround) {
				vz = f.vz - f.gravity * static_cast<float>(dt);
				cc->context.currentState = RE::hkpCharacterStateType::kInAir;  // "on ground" with nothing under it
				logger::info("[flight] {} t+{:.2f} false OnGround (no support): kept in the air, vz {:.0f}", Describe(a), now - f.start, vz);
			} else if (dt > 0.001 && f.vz > v.z) {
				const float g = (f.vz - v.z) / static_cast<float>(dt);
				if (g > 300.0f && g < 3000.0f) {
					f.gravity = g;
				}
			}
			f.vz = vz;
			// Horizontal: the engine's in-air steering damps whatever is set before it integrates, so a
			// set 988 u/s moved the player at ~690 (in game). Measure the ACTUAL horizontal speed from the
			// position change and adapt a multiplier until it matches the carried exit speed. The same
			// measurement detects a wall: actual speed under half the carry -> release.
			const Vec3  pos = ToVec(a->GetPosition());
			const float carryLen = portal::Length(f.carry);
			if (carryLen > 1.0f && f.hasLastPos && dt > 0.001) {
				const Vec3  dir = f.carry / carryLen;
				const Vec3  step = pos - f.lastPos;
				const float actual = portal::Dot(Vec3{ step.x, step.y, 0.0f }, dir) / static_cast<float>(dt);
				if (actual < 0.5f * carryLen && now - f.start > 0.15) {
					logger::info("[flight] {} horizontal speed blocked after {:.2f} s (actual {:.0f} of {:.0f}); releasing", Describe(a), now - f.start, actual,
						carryLen);
					f.carry = {};
				} else if (actual > 1.0f) {
					f.boost = std::clamp(f.boost * std::sqrt(carryLen / actual), 1.0f, 2.5f);  // sqrt: damped correction, no oscillation
				}
			}
			f.lastPos = pos;
			f.hasLastPos = true;
			cc->SetLinearVelocityImpl(RE::hkVector4(f.carry.x * f.boost * s, f.carry.y * f.boost * s, vz * s, 0.0f));
			++it;
		}
	}

	// Exit velocity is applied on the frames AFTER the move (the move itself resets the
	// controller), then read back once to log whether the engine kept it.
	void Portals::ApplyPendingVelocities()
	{
		const float s = RE::bhkWorld::GetWorldScale();
		for (auto it = _pendingVelocity.begin(); it != _pendingVelocity.end();) {
			auto& [id, pv] = *it;
			auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
			auto* cc = a ? a->GetCharController() : nullptr;
			if (!cc) {
				it = _pendingVelocity.erase(it);
				continue;
			}
			if (pv.framesLeft > 0) {
				cc->context.currentState = RE::hkpCharacterStateType::kInAir;
				cc->SetLinearVelocityImpl(RE::hkVector4(pv.velocity.x * s, pv.velocity.y * s, pv.velocity.z * s, 0.0f));
				--pv.framesLeft;
				++it;
				continue;
			}
			RE::hkVector4 hv;
			cc->GetLinearVelocityImpl(hv);
			const Vec3  now = ToVec(hv) / s;
			const float kept = portal::Dot(now, pv.velocity) / std::max(1.0f, portal::Dot(pv.velocity, pv.velocity));
			if (kept > 0.5f) {
				logger::info("[velocity] actor {} momentum held ({:.0f}% of exit velocity one frame later)", Describe(a), kept * 100.0f);
			} else {
				logger::warn("[velocity] actor {} momentum NOT held ({:.0f}%): engine overrode the controller velocity", Describe(a), kept * 100.0f);
			}
			it = _pendingVelocity.erase(it);
		}
	}
}
