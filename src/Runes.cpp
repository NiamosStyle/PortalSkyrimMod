#include "Runes.h"

#include "Boots.h"
#include "Ray.h"
#include "Settings.h"

namespace ps
{
	using portal::Vec3;
	using Ray::ToNi;
	using Ray::ToVec;

	namespace
	{
		constexpr auto kPluginFile = "PortalSpheres.esp"sv;
		// Local FormIDs in PortalSpheres.esp. Keep in sync with esp-yaml/.
		constexpr Runes::Kind kRuneKind{ "[rune]",
			{ 0x859, 0x85A },  // SPEL PS_BlueRune / PS_OrangeRune
			{ 0x85D, 0x85E },  // PROJ PS_BlueRuneProjectile / PS_OrangeRuneProjectile
			{ 0x85F, 0x860 },  // ACTI PS_RuneBlue / PS_RuneOrange
			{ 0, 0 },          // no effects
			0, 0.0,
			"A rune needs a surface to rest on.", "The other rune is not laid.", false };
		constexpr Runes::Kind kTrapKind{ "[trap]",
			{ 0x86E, 0x86F },  // SPEL PS_PortalTrapMouth / PS_PortalTrapTail
			{ 0x872, 0x873 },  // PROJ PS_PortalTrapMouthProjectile / PS_PortalTrapTailProjectile
			{ 0x85F, 0x860 },  // ACTI Mouth: PS_RuneBlue, the plain black disc (user, 2026-11-20); Tail: PS_RuneOrange (2026-11-28; was the spiral 87B)
			{ 0x888, 0x88A },  // ACTI PS_PortalTrapWispsFrost / PS_PortalTrapWispsTail (tools/make_trap_wisps.py): the Frost Rune's wisps,
			                   // looped; Mouth blue flowing inward, Tail orange flowing outward (V offset 0 -> -1), same everything else
			7, 2.0 / 7,        // 7 copies evenly through the 2 s loop: a constant inflow (user, 2026-11-20). Two copies (Frost +
			                   // Ash 1 s apart) blinked; 8 at 0.25 s still blinked a little, user asked for a bit more spacing.
			                   // Keep count x interval = 2 s (the loop) or the spacing goes uneven. ACTI 889 (Ash) unused for now.
			"A portal trap needs a surface to rest on.", "The other end of the trap is not laid.", true };

		constexpr float  kMeshRadius = 32.2f;      // Cylinder02's radius in RuneBlue/RuneOrange.nif at scale 1
		constexpr float  kSurfaceLift = 0.5f;      // units off the surface, against flicker
		constexpr float  kRayLookahead = 40.0f;    // units past the bolt's frame step, as for the portal bolts
		constexpr float  kTouch = 12.0f;           // units of slack in the touch test
		constexpr float  kCapsuleRadius = 30.0f;   // approx. horizontal half-width of a humanoid
		constexpr float  kWallClearance = 45.0f;   // body axis this far out from a wall rune on exit
		constexpr float  kCeilingGap = 15.0f;      // head this far under a ceiling rune on exit
		constexpr float  kStandStep = 30.0f;       // ground at most this far under the exit point: stand, don't fall
		constexpr float  kScanMargin = 300.0f;     // actor search radius beyond the rune radius
		constexpr double kMessageInterval = 2.0;   // s between "other rune" messages
		constexpr float  kWispRingRadius = 81.4f;  // the outer wisp ring's radius at the END of the reversed loop, scale 1
		                                           // (101.8 mesh x 0.8 shape scale): scaled so it closes onto the disc's rim

		std::string Fmt(const Vec3& v) { return std::format("({:.1f}, {:.1f}, {:.1f})", v.x, v.y, v.z); }

		std::string Describe(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return "<none>";
			}
			const char* name = a_ref->GetDisplayFullName();
			return std::format("{:08X} '{}'", a_ref->GetFormID(), name ? name : "");
		}

		bool IsFloor(const Vec3& n) { return n.z > 0.7f; }
		bool IsCeiling(const Vec3& n) { return n.z < -0.7f; }
	}

	Runes& Runes::Get()
	{
		static Runes r(kRuneKind);
		return r;
	}

	Runes& Runes::Traps()
	{
		static Runes r(kTrapKind);
		return r;
	}

	bool Runes::LoadForms()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		for (int i = 0; i < 2; ++i) {
			_boltBase[i] = dh->LookupForm<RE::BGSProjectile>(_k.bolt[i], kPluginFile);
			auto* disc = dh->LookupForm(_k.disc[i], kPluginFile);  // untyped + As<>: see Portals::LoadForms
			_discBase[i] = disc ? disc->As<RE::TESBoundObject>() : nullptr;
			_spell[i] = dh->LookupForm<RE::SpellItem>(_k.spell[i], kPluginFile);
			if (const auto id = _k.fx[i]) {
				auto* fx = dh->LookupForm(id, kPluginFile);
				_fxBase[i] = fx ? fx->As<RE::TESBoundObject>() : nullptr;
				if (!_fxBase[i]) {
					logger::warn("{} effect {:03X} missing: laid without it", _k.tag, id);
				}
			}
		}
		const bool ok = _boltBase[0] && _boltBase[1] && _discBase[0] && _discBase[1];
		if (!ok) {
			logger::error("{} records missing: disabled", _k.tag);
			_boltBase[0] = _boltBase[1] = nullptr;
			return false;
		}
		ApplySettings();
		logger::info("{} forms loaded", _k.tag);
		return true;
	}

	void Runes::ApplySettings()
	{
		for (auto* bolt : _boltBase) {
			if (bolt) {
				bolt->data.range = Settings::Get().MaxRangeUnits();
			}
		}
	}

	void Runes::ResetWithoutTouching()
	{
		_runes = {};
		_bolts.clear();
		_disarmed.clear();
	}

	void Runes::Remove(Color a_color)
	{
		auto& r = _runes[static_cast<int>(a_color)];
		auto drop = [](RE::ObjectRefHandle& a_h) {
			if (auto ref = a_h.get()) {
				ref->Disable();
				ref->SetDelete(true);
			}
		};
		drop(r.ref);
		for (auto& h : r.fx) {
			drop(h);
		}
		r = {};
	}

	void Runes::ClearAll(const char* a_reason)
	{
		const bool had = _runes[0].active || _runes[1].active;
		Remove(Color::kBlue);
		Remove(Color::kOrange);
		_bolts.clear();
		_disarmed.clear();
		if (had) {
			logger::info("{} cleared ({})", _k.tag, a_reason);
		}
	}

	// ---- Casting -----------------------------------------------------------------------------

	bool Runes::HandleProjectile(RE::Projectile* a_proj, const RE::NiPoint3& a_before)
	{
		if (!_boltBase[0] || !a_proj) {
			return false;
		}
		const auto* base = a_proj->GetProjectileBase();
		int         idx = -1;
		for (int i = 0; i < 2; ++i) {
			if (base == _boltBase[i]) {
				idx = i;
			}
		}
		if (idx < 0) {
			return false;
		}
		auto& rd = a_proj->GetProjectileRuntimeData();
		auto [it, isNew] = _bolts.try_emplace(a_proj->GetFormID());
		auto& bolt = it->second;
		if (!isNew && (bolt.proj != a_proj || rd.distanceMoved + 1.0f < bolt.moved)) {  // a recycled FormID
			bolt = {};
			isNew = true;
		}
		if (isNew) {
			bolt.color = static_cast<Color>(idx);
			bolt.shooter = rd.shooter;
		}
		bolt.proj = a_proj;
		bolt.moved = rd.distanceMoved;
		if (bolt.done) {
			return true;
		}
		const Vec3 before = ToVec(a_before);
		// Through the portal spheres like any other projectile: carried, it flies on from the other sphere and
		// lays its rune where it lands from there.
		if (Portals::Get().CarryProjectile(a_proj, before)) {
			bolt.last = ToVec(a_proj->GetPosition());
			logger::info("{} {} rune bolt went through a sphere", _k.tag, ColorName(bolt.color));
			return true;
		}
		const Vec3 after = ToVec(a_proj->GetPosition());
		bolt.last = after;
		const Vec3 step = after - before;
		const Vec3 dir = portal::Normalized(portal::Length(step) > 0.01f ? step : ToVec(rd.linearVelocity), { 0.0f, 1.0f, 0.0f });
		auto       shooter = bolt.shooter.get();

		const auto hit = Ray::Cast(a_proj->GetParentCell(), before, after + dir * kRayLookahead, shooter ? shooter->As<RE::Actor>() : nullptr,
			RE::COL_LAYER::kLOS);
		// The lookahead reaches a surface behind a sphere the bolt has not entered yet (a sphere on a wall): the
		// bolt goes into the sphere next frame, so no rune on the wall behind it. Entered this step but not
		// carried (just came out of a sphere), it lays its rune as usual.
		if (hit.hit) {
			const float entry = Portals::Get().SphereEntryDistance(before, after + dir * kRayLookahead);
			if (entry > portal::Length(step) && entry < portal::Length(hit.point - before)) {
				return true;
			}
		}
		if (hit.hit) {
			if (hit.ref && hit.ref->As<RE::Actor>()) {
				Fail(bolt.color, shooter.get(), "hit someone, not a surface");
			} else {
				Place(bolt.color, hit.point, portal::Normalized(hit.normal, -dir));
			}
			bolt.done = true;
			a_proj->Kill();
			return true;
		}
		if (rd.distanceMoved >= rd.range - 1.0f) {
			Fail(bolt.color, shooter.get(), "no surface within range");
			bolt.done = true;
			a_proj->Kill();
		}
		return true;
	}

	void Runes::Fail(Color a_color, RE::TESObjectREFR* a_shooter, const char* a_why)
	{
		logger::info("{} {} rune not laid: {}", _k.tag, ColorName(a_color), a_why);
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (a_shooter != player) {
			return;
		}
		RE::SendHUDMessage::ShowHUDMessage(_k.needSurface);
		if (auto* spell = _spell[static_cast<int>(a_color)]) {
			player->AsActorValueOwner()->RestoreActorValue(RE::ActorValue::kMagicka, spell->CalculateMagickaCost(player));
		}
	}

	void Runes::Place(Color a_color, const Vec3& a_point, const Vec3& a_normal)
	{
		Remove(a_color);  // one rune per colour: recasting replaces the old one
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto  ref = player->PlaceObjectAtMe(_discBase[static_cast<int>(a_color)], false);
		if (!ref) {
			logger::error("{} {}: PlaceObjectAtMe failed", _k.tag, ColorName(a_color));
			return;
		}
		const Vec3 n = portal::Normalized(a_normal, { 0.0f, 0.0f, 1.0f });
		// The disc lies in the mesh's XY plane (its up is +Z). Pitch (X, positive tips the mesh's +Y
		// down, the convention portal::AnglesFromDirection uses) by acos(n.z) tips +Z toward +Y, then
		// yaw turns that toward n: a floor rune needs no turn, a ceiling rune is flipped, a wall rune
		// is stood on its edge facing out.
		ref->SetPosition(ToNi(a_point + n * kSurfaceLift));
		ref->SetAngle({ std::acos(std::clamp(n.z, -1.0f, 1.0f)), 0.0f, std::atan2(n.x, n.y) });  // a first guess; KeepOriented decides
		ref->SetScale(Settings::Get().RuneRadiusUnits() / kMeshRadius);

		auto& r = _runes[static_cast<int>(a_color)];
		r.active = true;
		r.ref = ref->CreateRefHandle();
		r.center = a_point;
		r.normal = n;
		// The effects (trap wisps): geometry only, so the reference's own scale is safe. (World-space PARTICLES are not:
		// a scaled reference put them at position / scale, 2000 units off, 2026-11-20. Keep particles out of these.)
		if (auto* base = _fxBase[static_cast<int>(a_color)]) {
			for (int i = 0; i < std::min(_k.fxCount, kMaxFx); ++i) {
				if (auto fx = player->PlaceObjectAtMe(base, false)) {
					fx->SetPosition(ToNi(a_point + n * kSurfaceLift));
					fx->SetAngle(ref->GetAngle());
					fx->SetScale(Settings::Get().RuneRadiusUnits() / kWispRingRadius);
					r.fx[i] = fx->CreateRefHandle();
				}
			}
		}
		logger::info("{} {} rune at {} normal {} ({})", _k.tag, ColorName(a_color), Fmt(a_point), Fmt(n),
			IsFloor(n) ? "floor" : (IsCeiling(n) ? "ceiling" : "wall"));
		// Laid under someone: they must step off it first.
		ForEachActorNear([&](RE::Actor* a) {
			if (Touching(a, r)) {
				_disarmed.insert(a->GetFormID());
			}
		});
	}

	// The angle guess in Place was wrong for walls in game: wall runes were invisible (the disc is
	// single-sided and its glow sits on its +Z side, so both ended up facing into the wall), while
	// ceiling runes, a plain flip either way, showed. So once the 3D is loaded the disc's rotation is
	// written directly: columns are the local axes in world space (NiMatrix3::GetVectorY is the
	// camera's forward in Ray::Camera), with column Z = the surface normal. Checked every frame and
	// rewritten if anything (a 3D reload) puts it back.
	// Writes the rotation with local +Z along a_normal into a reference's loaded 3D (as KeepOriented does for the
	// disc). Used for the trap particles, whose emitter, bomb and gravity all hang off that rotation.
	static void Turn(RE::TESObjectREFR* a_ref, const Vec3& a_normal)
	{
		auto* node = a_ref ? a_ref->Get3D() : nullptr;
		if (!node) {
			return;
		}
		const auto z0 = node->world.rotate.GetVectorZ();
		if (portal::Dot(Vec3{ z0.x, z0.y, z0.z }, a_normal) > 0.995f) {
			return;
		}
		const Vec3 z = a_normal;
		const Vec3 x = portal::Normalized(portal::Cross(std::abs(z.z) > 0.9f ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 0.0f, 0.0f, 1.0f }, z), { 1.0f, 0.0f, 0.0f });
		const Vec3 y = portal::Cross(z, x);
		auto&      m = node->local.rotate.entry;
		m[0][0] = x.x, m[1][0] = x.y, m[2][0] = x.z;
		m[0][1] = y.x, m[1][1] = y.y, m[2][1] = y.z;
		m[0][2] = z.x, m[1][2] = z.y, m[2][2] = z.z;
		RE::NiUpdateData ud{};
		node->Update(ud);
	}

	// Starts an effect copy's mBegin (reversed and set to LOOP by tools/make_trap_wisps.py) once its 3D is loaded: a
	// placed ACTI plays nothing by itself. Copy 0 starts at once, copy i fxInterval * i s after copy 0, so the copies are
	// spread evenly through the loop. A rebuilt 3D (cell reload) has no animation running, so a new 3D restarts its
	// loop, and a restarted copy 0 restarts the others (to keep the spacing).
	void Runes::Loop(Rune& r, int a_slot)
	{
		auto  fx = r.fx[a_slot].get();
		auto* root = fx ? fx->Get3D() : nullptr;
		if (!root) {
			return;
		}
		const double now = Portals::Now();
		if (a_slot > 0) {
			if (!r.fxLooping[0] || now - r.fxStartedAt[0] < _k.fxInterval * a_slot) {
				return;
			}
			if (r.fxLooping[a_slot] == root && r.fxStartedAt[a_slot] >= r.fxStartedAt[0]) {
				return;
			}
		} else if (r.fxLooping[0] == root) {
			return;
		}
		r.fxLooping[a_slot] = root;
		r.fxStartedAt[a_slot] = now;
		auto* ctrl = root->GetControllers();
		auto* manager = ctrl ? ctrl->AsNiControllerManager() : nullptr;
		auto* seq = manager ? manager->GetSequenceByName("mBegin"sv) : nullptr;
		if (!seq) {
			logger::warn("{} effect {}: no mBegin sequence, not animated", _k.tag, a_slot + 1);
			return;
		}
		fx->PlayAnimation(manager, seq, seq);
		logger::info("{} effect {} loop started", _k.tag, a_slot + 1);  // one line per copy per cast
	}

	void Runes::KeepOriented(Rune& r)
	{
		for (int i = 0; i < std::min(_k.fxCount, kMaxFx); ++i) {
			Turn(r.fx[i].get().get(), r.normal);
			Loop(r, i);
		}
		auto  ref = r.ref.get();
		auto* node = ref ? ref->Get3D() : nullptr;
		if (!node) {
			return;
		}
		const auto z0 = node->world.rotate.GetVectorZ();
		const float dot = portal::Dot(Vec3{ z0.x, z0.y, z0.z }, r.normal);
		if (dot > 0.995f) {
			if (!r.oriented) {
				logger::info("{} disc +Z already along the normal (dot {:.3f})", _k.tag, dot);
				r.oriented = true;
			}
			return;
		}
		const Vec3 z = r.normal;
		const Vec3 x = portal::Normalized(portal::Cross(std::abs(z.z) > 0.9f ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 0.0f, 0.0f, 1.0f }, z), { 1.0f, 0.0f, 0.0f });
		const Vec3 y = portal::Cross(z, x);
		auto&      m = node->local.rotate.entry;
		m[0][0] = x.x, m[1][0] = x.y, m[2][0] = x.z;
		m[0][1] = y.x, m[1][1] = y.y, m[2][1] = y.z;
		m[0][2] = z.x, m[1][2] = z.y, m[2][2] = z.z;
		RE::NiUpdateData ud{};
		node->Update(ud);
		const auto z1 = node->world.rotate.GetVectorZ();
		logger::info("{} disc +Z was ({:.2f}, {:.2f}, {:.2f}), dot {:.3f} with normal {}: rotation written, now ({:.2f}, {:.2f}, {:.2f})", _k.tag, z0.x, z0.y, z0.z, dot,
			Fmt(r.normal), z1.x, z1.y, z1.z);
		r.oriented = true;
	}

	// ---- Touching and sending ---------------------------------------------------------------

	// The actor's body as a vertical line from feet to head (horizontal capsule radius ~30): take the
	// point on it nearest the rune's height, and see whether it lies on the disc. Floor rune: feet on
	// it. Ceiling rune: head up against it. Wall rune: body against it, at its height.
	bool Runes::Touching(RE::Actor* a, const Rune& r) const
	{
		const Vec3  feet = ToVec(a->GetPosition());
		const float h = a->GetHeight();
		const Vec3  p{ feet.x, feet.y, std::clamp(r.center.z, feet.z, feet.z + h) };
		const Vec3  d = p - r.center;
		const float along = portal::Dot(d, r.normal);
		const float lateral = portal::Length(d - r.normal * along);
		const float reach = (1.0f - std::abs(r.normal.z)) * kCapsuleRadius + kTouch;
		return along > -kTouch && along < reach && lateral < Settings::Get().RuneRadiusUnits();
	}

	template <class F>
	void Runes::ForEachActorNear(F&& a_fn)
	{
		std::unordered_set<RE::FormID> seen;
		auto* player = RE::PlayerCharacter::GetSingleton();
		const float range = Settings::Get().RuneRadiusUnits() + kScanMargin;
		for (const auto& r : _runes) {
			auto ref = r.ref.get();
			if (!r.active || !ref) {
				continue;
			}
			if (portal::Length(ToVec(player->GetPosition()) - r.center) < range && seen.insert(player->GetFormID()).second) {
				a_fn(player);
			}
			RE::TES::GetSingleton()->ForEachReferenceInRange(ref.get(), range, [&](RE::TESObjectREFR* a_ref) {
				if (auto* a = a_ref ? a_ref->As<RE::Actor>() : nullptr; a && seen.insert(a->GetFormID()).second) {
					a_fn(a);
				}
				return RE::BSContainer::ForEachResult::kContinue;
			});
		}
	}

	void Runes::OnFrame()
	{
		// Bolts the engine killed before they laid a rune (they struck someone): the cast failed.
		for (auto it = _bolts.begin(); it != _bolts.end();) {
			auto& [id, bolt] = *it;
			auto       ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
			const bool gone = !ref || ref->IsDeleted() || ref->IsDisabled();
			if (gone && !bolt.done) {
				Fail(bolt.color, bolt.shooter.get().get(), "the bolt ended before it reached a surface");
				bolt.done = true;
			}
			it = gone ? _bolts.erase(it) : std::next(it);
		}
		if (!_runes[0].active && !_runes[1].active) {
			_disarmed.clear();
			return;
		}
		for (auto& r : _runes) {
			if (r.active) {
				KeepOriented(r);
			}
		}

		std::unordered_set<RE::FormID> nearby;
		std::vector<std::pair<RE::Actor*, Color>> toSend;
		ForEachActorNear([&](RE::Actor* a) {
			nearby.insert(a->GetFormID());
			if (Portals::ShouldSkipActor(a) || a->IsDead() || a->IsInRagdollState()) {
				return;  // a ragdoll is not standing on anything
			}
			int touching = -1;
			for (int i = 0; i < 2; ++i) {
				if (_runes[i].active && (!_k.oneWay || i == 0) && Touching(a, _runes[i])) {  // one way: a Tail is never an entrance
					touching = i;
				}
			}
			const auto id = a->GetFormID();
			if (touching < 0) {
				_disarmed.erase(id);  // stepped off: armed again
				return;
			}
			if (_disarmed.contains(id)) {
				return;
			}
			_disarmed.insert(id);
			if (!Paired()) {
				if (a->IsPlayerRef() && Portals::Now() - _lastMessage > kMessageInterval) {
					RE::SendHUDMessage::ShowHUDMessage(_k.otherMissing);
					_lastMessage = Portals::Now();
				}
				return;
			}
			toSend.emplace_back(a, static_cast<Color>(touching));
		});
		std::erase_if(_disarmed, [&](RE::FormID id) { return !nearby.contains(id); });  // far from every rune: not on one
		for (auto [a, from] : toSend) {
			Send(a, from);
		}
	}

	void Runes::Send(RE::Actor* a, Color a_from)
	{
		const auto& B = _runes[static_cast<int>(Other(a_from))];
		const Vec3  n = B.normal;
		const float h = a->GetHeight();
		auto        bref = B.ref.get();
		auto*       cell = bref ? bref->GetParentCell() : a->GetParentCell();

		Vec3  feet;
		float heading = a->GetAngleZ();
		bool  drop = false;
		Vec3  probe;  // where to look straight down for ground (wall and ceiling exits)
		if (IsFloor(n)) {
			feet = B.center + Vec3{ 0.0f, 0.0f, 1.0f };  // standing on it, heading kept
		} else if (IsCeiling(n)) {
			feet = B.center - Vec3{ 0.0f, 0.0f, h + kCeilingGap };  // drop out of it, heading kept
			probe = B.center - Vec3{ 0.0f, 0.0f, 2.0f };
			drop = true;
		} else {
			const Vec3 out = portal::Normalized(Vec3{ n.x, n.y, 0.0f }, { 0.0f, 1.0f, 0.0f });
			feet = B.center + out * kWallClearance - Vec3{ 0.0f, 0.0f, h * 0.5f };  // body centred on the rune
			probe = B.center + out * kWallClearance;
			heading = std::atan2(out.x, out.y);  // step out facing away from the wall
			drop = true;
		}
		if (drop) {
			// Ground close under the exit point (or above where the feet would be: a rune low on a
			// wall): stand on it. Otherwise fall from the exit like any drop.
			const auto down = Ray::Cast(cell, probe, probe - Vec3{ 0.0f, 0.0f, 5000.0f }, a, RE::COL_LAYER::kLOS);
			if (down.hit && down.point.z > feet.z - kStandStep) {
				feet.z = down.point.z;
				drop = false;
			}
		}

		const Vec3 from = ToVec(a->GetPosition());
		a->SetPosition(ToNi(feet), true);  // Actor overload: also moves the character controller
		a->SetHeading(heading);
		if (auto* cc = a->GetCharController()) {
			cc->SetLinearVelocityImpl(RE::hkVector4(0.0f, 0.0f, 0.0f, 0.0f));  // no momentum through a rune
			cc->fallStartHeight = feet.z;  // fall damage counts from the exit; game units (see Portals::TeleportActor)
			cc->fallTime = 0.0f;
		}
		Portals::Get().ForgetActor(a);
		Boots::NotifyTeleport(a);
		if (drop) {
			Portals::Get().StartFall(a);
		}
		_disarmed.insert(a->GetFormID());  // standing on (or just under) the exit rune: step off first
		logger::info("{} {} {} -> {}: {} -> feet {} ({}{})", _k.tag, Describe(a), ColorName(a_from), ColorName(Other(a_from)), Fmt(from), Fmt(feet),
			IsFloor(n) ? "floor" : (IsCeiling(n) ? "ceiling" : "wall"), drop ? ", falling" : "");
	}
}
