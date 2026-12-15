#include "Ward.h"

#include "Settings.h"

#include <filesystem>
#include <fstream>

// The ward-hit event is only forward-declared in CommonLib. Layout = the Papyrus OnWardHit arguments
// (target, caster, spell, status), as used by Papyrus extenders; checked live by logging (target must
// be the player, status 0..2) before anything trusts it. docs/WARD_BEAMS.md difficulty 9.
namespace RE
{
	struct TESMagicWardHitEvent
	{
		TESObjectREFR* target;  // 00 the warded actor
		TESObjectREFR* caster;  // 08 who cast the spell at it
		FormID         spell;   // 10
		std::uint32_t  status;  // 14 0 friendly, 1 absorbed, 2 broken
	};
	static_assert(sizeof(TESMagicWardHitEvent) == 0x18);
}

namespace ps
{
	using ward::Vec3;

	namespace
	{
		constexpr auto kPluginFile = "PortalSpheres.esp"sv;
		// Local FormIDs in PortalSpheres.esp (ESL range). Keep in sync with esp-yaml/.
		constexpr RE::FormID kSpellId = 0x850;   // SPEL PS_ReflectionWard
		constexpr RE::FormID kEffectId = 0x851;  // MGEF PS_ReflectionWardEffect
		// Skyrim.esm SNDR MAGWardTestDeflectSD: the vanilla ward's own "deflect" sound.
		constexpr RE::FormID kDeflectSoundId = 0x03D11B;

		// Ward centre relative to the actor's MagicEffectsNode, which is where the vanilla ward art
		// (Magic\WardBodyFX.nif, AttachT -> MagicEffectsNode) hangs. A sphere fitted to the NIF's
		// c_wardShield shell sits ~7 units in front of and ~11 above that node (README, "Ward shape").
		constexpr float kCenterForward = 7.0f;
		constexpr float kCenterUp = 11.0f;
		constexpr float kFallbackCenterHeight = 88.0f;  // units above the feet at scale 1, if the node is missing

		constexpr float kLookahead = 1.5f;        // predicted step x this, to cover frame-time jitter
		constexpr float kClearance = 10.0f;       // units outside the (inflated) ward where a reflected projectile restarts
		constexpr float kMaxProjRadius = 40.0f;   // cap on the projectile collision radius added to the ward
		constexpr float kMinSpeed = 50.0f;        // units/s; slower "projectiles" are not in flight
		constexpr std::uint64_t kPruneEvery = 600;  // frames
		constexpr std::uint64_t kForgetAfter = 120; // frames without an update

		// Streams, beams and breath (docs/WARD_BEAMS.md, Method 1).
		constexpr RE::FormID kXMarkerId = 0x00003B;   // Skyrim.esm XMarker: the exit portal's invisible caster
		// Ward strength in the record (PS_ReflectionWard effect 851) that the spell cost is calibrated for: the
		// cost stays what it was at 60 (= vanilla Steadfast Ward) when the record is raised (user, 2026-11-25).
		constexpr float      kCostReferenceMagnitude = 60.0f;
		constexpr double     kStreamGap = 0.35;       // s without an absorbed hit -> the echo stream stops
		constexpr double     kOneShotGap = 0.2;       // s between one-shot echoes
		constexpr double     kOneShotShow = 0.6;      // s the orange portal stays open after a one-shot echo
		constexpr double     kReaimEvery = 0.4;       // s between beam re-casts toward a moving attacker
		constexpr float      kReaimCos = 0.990f;      // re-aim a beam once the attacker is ~8 degrees off
		constexpr float      kExitBeside = 105.0f;      // exit portal: 1.5 m to the attacker's right (as the player sees it)...
		constexpr float      kExitTowardPlayer = 20.0f; // ...and a little toward the player, so it fires across and away
		constexpr float      kEchoClearance = 40.0f;    // margin for the stream's width beyond the ward radius

		Vec3         ToVec(const RE::NiPoint3& p) { return { p.x, p.y, p.z }; }
		RE::NiPoint3 ToNi(const Vec3& v) { return { v.x, v.y, v.z }; }
		portal::Vec3 ToPortal(const Vec3& v) { return { v.x, v.y, v.z }; }  // the Fx visuals use the portal maths type
		std::string  Fmt(const Vec3& v) { return std::format("({:.1f}, {:.1f}, {:.1f})", v.x, v.y, v.z); }

		std::string Describe(RE::TESObjectREFR* a_ref)
		{
			if (!a_ref) {
				return "<none>";
			}
			const char* name = a_ref->GetDisplayFullName();
			return std::format("{:08X} '{}'", a_ref->GetFormID(), name ? name : "");
		}

		const char* BaseName(RE::Projectile* a_proj)
		{
			const auto* base = a_proj->GetProjectileBase();
			const char* id = base ? base->GetFormEditorID() : nullptr;
			return id && *id ? id : "?";
		}

		RE::bhkWorld* WorldOf(RE::TESObjectREFR* a_ref)
		{
			auto* cell = a_ref ? a_ref->GetParentCell() : nullptr;
			return cell ? cell->GetbhkWorld() : nullptr;
		}

		// The ward dome's centre: the MagicEffectsNode of the caster's third-person skeleton, plus
		// the vanilla shell's offset. Falls back to a fixed chest height if the node is missing.
		Vec3 WardCenter(RE::Actor* a_actor, const Vec3& a_facing)
		{
			Vec3 flat = ward::Normalized({ a_facing.x, a_facing.y, 0.0f }, { 0.0f, 1.0f, 0.0f });
			if (auto* root = a_actor->Get3D(false)) {
				if (auto* node = root->GetObjectByName("MagicEffectsNode"sv)) {
					return ToVec(node->world.translate) + flat * kCenterForward + Vec3{ 0.0f, 0.0f, kCenterUp };
				}
			}
			return ToVec(a_actor->GetPosition()) + Vec3{ 0.0f, 0.0f, kFallbackCenterHeight * a_actor->GetScale() };
		}

		// Moves an in-flight projectile and gives it a new velocity. Recipe verified in game for
		// Portal Spheres (1.7.104): SetPosition alone does not stick, because the next UpdateImpl
		// sweeps on from the Havok collision phantom (unk0E0), which must be moved too, in Havok
		// units, under the world's write lock. 'velocity' holds the unit DIRECTION; the speed vector
		// is 'linearVelocity'. The phantom's collision group is changed under the same lock.
		void MoveProjectile(RE::Projectile* a_proj, const Vec3& a_pos, const Vec3& a_vel, std::optional<std::uint32_t> a_group)
		{
			auto&      rd = a_proj->GetProjectileRuntimeData();
			const Vec3 dir = ward::Normalized(a_vel);
			const float pitch = -std::asin(std::clamp(dir.z, -1.0f, 1.0f));
			const float yaw = std::atan2(dir.x, dir.y);

			a_proj->SetPosition(ToNi(a_pos));
			a_proj->SetAngle({ pitch, 0.0f, yaw });
			a_proj->Update3DPosition(true);
			if (auto* node = a_proj->Get3D()) {
				node->local.translate = ToNi(a_pos);
				RE::NiUpdateData ud{};
				node->Update(ud);
			}
			if (auto* bp = rd.unk0E0; bp && bp->phantom) {
				if (auto* world = WorldOf(a_proj)) {
					const float          s = RE::bhkWorld::GetWorldScale();
					RE::BSWriteLockGuard lock(world->worldLock);
					bp->phantom->motionState.transform.translation = RE::hkVector4(a_pos.x * s, a_pos.y * s, a_pos.z * s, 0.0f);
					if (a_group) {
						bp->phantom->collidable.broadPhaseHandle.collisionFilterInfo.SetSystemGroup(*a_group);
					}
				}
			}
			rd.linearVelocity = ToNi(a_vel);
			rd.velocity = ToNi(dir);
		}

		// The first effect's projectile: Flame (Flames, breath), Beam (Sparks, Lightning Bolt), Cone (shouts)...
		RE::BGSProjectile* SpellProjectile(RE::SpellItem* a_spell)
		{
			for (auto* e : a_spell->effects) {
				if (e && e->baseEffect && e->baseEffect->data.projectileBase) {
					return e->baseEffect->data.projectileBase;
				}
			}
			return nullptr;
		}

		// Where the echo aims: the attacker's chest (a dragon has no human spine node: 60% of its height).
		Vec3 AimPoint(RE::Actor* a_actor)
		{
			if (auto* root = a_actor->Get3D(false)) {
				if (auto* node = root->GetObjectByName("NPC Spine2 [Spn2]"sv)) {
					return ToVec(node->world.translate);
				}
			}
			return ToVec(a_actor->GetPosition()) + Vec3{ 0.0f, 0.0f, a_actor->GetHeight() * 0.6f };
		}

		class WardHitSink final : public RE::BSTEventSink<RE::TESMagicWardHitEvent>
		{
		public:
			static WardHitSink* Get()
			{
				static WardHitSink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicWardHitEvent* a_event, RE::BSTEventSource<RE::TESMagicWardHitEvent>*) override
			{
				if (a_event) {
					Ward::Get().QueueWardHit(a_event->target, a_event->caster, a_event->spell, a_event->status);
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		void PlayDeflectSound(RE::BGSSoundDescriptorForm* a_sound, const Vec3& a_at)
		{
			auto* audio = RE::BSAudioManager::GetSingleton();
			if (!a_sound || !audio) {
				return;
			}
			RE::BSSoundHandle handle;
			if (audio->GetSoundHandle(handle, a_sound) && handle.IsValid()) {
				handle.SetPosition(ToNi(a_at));
				handle.Play();
			}
		}
	}

	Ward& Ward::Get()
	{
		static Ward w;
		return w;
	}

	bool Ward::LoadForms()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		_spell = dh ? dh->LookupForm<RE::SpellItem>(kSpellId, kPluginFile) : nullptr;
		_effect = dh ? dh->LookupForm<RE::EffectSetting>(kEffectId, kPluginFile) : nullptr;
		_sound = RE::TESForm::LookupByID<RE::BGSSoundDescriptorForm>(kDeflectSoundId);
		if (!_spell || !_effect) {
			logger::warn("[ward] {} records not found (spell {}, effect {}): Reflection Ward is off", kPluginFile, static_cast<const void*>(_spell),
				static_cast<const void*>(_effect));
			return false;
		}
		_vanillaBaseCost = _effect->data.baseCost;
		if (auto* item = WardEffectItem()) {
			// The engine works out each effect's cost once, at load, and keeps it (Effect::cost): changing the base
			// cost later did nothing (2026-11-25: strength 100 drained ~39 Magicka/s, vs ~19 at 60). So remember it
			// and set the cost itself.
			_loadItemCost = item->cost;
			_loadItemMagnitude = std::max(item->effectItem.magnitude, 1.0f);
		}
		_loadCosts.clear();
		for (auto* e : _spell->effects) {
			_loadCosts.push_back(e ? e->cost : 0.0f);
		}
		if (!_sound) {
			logger::warn("vanilla deflect sound {:06X} not found; reflections will be silent", kDeflectSoundId);
		}
		if (auto* src = RE::ScriptEventSourceHolder::GetSingleton()) {
			src->AddEventSink<RE::TESMagicWardHitEvent>(WardHitSink::Get());
		}
		ApplySettings();
		logger::info("forms: spell {:08X} '{}', effect {:08X} (base cost {:.2f})", _spell->GetFormID(), _spell->GetFullName(), _effect->GetFormID(),
			_vanillaBaseCost);
		return true;
	}

	// The spell's cost is auto-calculated from its effects, as for vanilla Steadfast Ward, so scaling the
	// effect's base cost scales the Magicka per second. Auto-calc grows with magnitude^1.1 (vanilla Greater
	// Ward, 80, costs more than Steadfast, 60). The ward's strength changes with Conjuration (SetWardStrength);
	// it is not meant to cost more, so the base cost is scaled to what the spell costs at 60, whatever the strength.
	void Ward::ApplySettings()
	{
		const auto& st = Settings::Get();
		if (_effect) {
			ApplyWardCost();
		}
		logger::info("settings: MagickaCostMult {:.2f}, ward strength {:.0f} + {:.2f} x Conjuration; WardRadius {:.2f} m, CoverageAngle {:.0f} deg, spells {}, arrows {}",
			st.wardMagickaCostMult, st.wardStrengthBase, st.wardStrengthPerSkill, st.wardRadius, st.wardCoverageAngle, st.wardReflectSpells, st.wardReflectArrows);
	}

	RE::Effect* Ward::WardEffectItem() const
	{
		if (_spell && _effect) {
			for (auto* e : _spell->effects) {
				if (e && e->baseEffect == _effect) {
					return e;
				}
			}
		}
		return nullptr;
	}

	void Ward::ApplyWardCost()
	{
		auto*       item = WardEffectItem();
		const float mult = Settings::Get().wardMagickaCostMult;
		const float mag = item ? std::max(item->effectItem.magnitude, 1.0f) : kCostReferenceMagnitude;
		_effect->data.baseCost = _vanillaBaseCost * mult * std::pow(kCostReferenceMagnitude / mag, 1.1f);
		if (item && _loadItemCost > 0.0f) {
			// What this effect cost at load (record magnitude), brought back to what it costs at 60, whatever the strength.
			item->cost = _loadItemCost * mult * std::pow(kCostReferenceMagnitude / _loadItemMagnitude, 1.1f);
		}
		// The other effects (the vanilla ward armor effect) back to their load cost; Immersive Roleplay may have scaled them.
		for (std::uint32_t i = 0; i < _spell->effects.size() && i < _loadCosts.size(); ++i) {
			if (auto* e = _spell->effects[i]; e && e != item) {
				e->cost = _loadCosts[i];
			}
		}
		// Immersive Roleplay: what the player actually pays (after Conjuration skill and perks) is set to a flat amount per
		// second by scaling every effect's cost. Effect::cost is what the engine reads (it ignores later base-cost changes).
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (Settings::Get().immersiveRoleplay && player) {
			constexpr float kImmersiveCostPerSecond = 5.0f;
			const float     now = _spell->CalculateMagickaCost(player);
			if (now > 0.0f) {
				const float f = kImmersiveCostPerSecond / now;
				for (auto* e : _spell->effects) {
					if (e) {
						e->cost *= f;
					}
				}
			}
			const float after = _spell->CalculateMagickaCost(player);
			if (std::abs(after - _lastImmersiveCost) > 0.05f) {
				logger::info("[ward] Immersive Roleplay cost: {:.2f} Magicka/s for you (was {:.2f} before scaling)", after, now);
				_lastImmersiveCost = after;
			}
		} else {
			_lastImmersiveCost = -1.0f;
		}
	}

	// Ward strength = base + perSkill x Conjuration (user, 2026-11-25). Written into the SPELL RECORD (in memory;
	// records are not saved), never into a running ward: the engine holds WardPower at the record's magnitude
	// while the ward is up, and a single hit above it breaks the ward (vanilla rule, measured 2026-11-25). Writing
	// the RUNNING effect's numbers corrupted WardPower, so this is only ever called while no ward is up; the next
	// cast picks it up, and the magic menu's "Negates up to <mag> points" shows it.
	void Ward::SetWardStrength(RE::PlayerCharacter* a_player)
	{
		auto* item = WardEffectItem();
		if (!item || !a_player) {
			return;
		}
		const auto& st = Settings::Get();
		const float skill = a_player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kConjuration);
		// Immersive Roleplay: no skill limit. No single hit comes near this, so nothing breaks the ward while Magicka lasts
		// (cost: ApplyWardCost calibrates it to strength 60 whatever the strength, and Immersive Roleplay sets it to 5/s).
		constexpr float kImmersiveStrength = 100000.0f;
		const float     strength = st.immersiveRoleplay ? kImmersiveStrength :
		                                                  std::round(std::max(1.0f, st.wardStrengthBase + st.wardStrengthPerSkill * skill));
		if (item->effectItem.magnitude == strength) {
			if (st.immersiveRoleplay) {
				ApplyWardCost();  // keeps the flat cost right as Conjuration and perks change (cheap; ward is down)
			}
			return;
		}
		const float was = item->effectItem.magnitude;
		item->effectItem.magnitude = strength;
		ApplyWardCost();
		logger::info("[ward] strength {:.0f} -> {:.0f} (Conjuration {:.0f}); effect cost {:.2f} (at load {:.2f} for strength {:.0f}), spell cost {:.1f}", was,
			strength, skill, item->cost, _loadItemCost, _loadItemMagnitude, _spell->CalculateMagickaCost(nullptr));
	}

	void Ward::Reset()
	{
		_state = {};
		_disc = {};  // references don't survive a load; forget without touching
		{
			std::scoped_lock lock(_tracksLock);
			_tracks.clear();
		}
		_reflectedThisCast = 0;
		_echo = {};
		_oneShotLast.clear();
		_emitter = {};
		_exitDisc = {};
		_trace.clear();
		_prepared.clear();
		{
			std::scoped_lock lock(_xpLock);
			_xpDebts.clear();
		}
		_wardFlags = 0xFFFFFFFF;
		_handState[0] = _handState[1] = -1;
		_blockedSinceLog = 0.0f;
		std::scoped_lock lock(_hitsLock);
		_hits.clear();
	}

	// ---------------------------------------------------------------------------------------------
	// Once per frame: is the ward up, and where is it?
	// ---------------------------------------------------------------------------------------------

	void Ward::OnPlayerUpdate(RE::PlayerCharacter* a_player)
	{
		++_frame;
		if (_frame % kPruneEvery == 0) {
			Prune();
		}
		const auto now = std::chrono::steady_clock::now();
		const double dt = _lastTick.time_since_epoch().count() ? std::min(std::chrono::duration<double>(now - _lastTick).count(), 0.25) : 0.0;
		_lastTick = now;
		_clock += dt;
		PollTestFile();
		if (_test.xp && a_player) {
			WatchSkillMeters(a_player);
		} else {
			_meterSeen = false;
		}

		auto*      target = a_player ? a_player->AsMagicTarget() : nullptr;
		const bool active = _effect && target && !a_player->IsDead() && target->HasMagicEffect(_effect);
		if (_test.trace && a_player) {
			TraceWardEffect(a_player);
		}
		if (!active) {
			if (_state.active) {
				if (_test.trace && a_player) {
					LogWardEnd(a_player);
				}
				logger::info("[ward] down ({} reflected during this cast)", _reflectedThisCast);
				StopEcho("ward down");
				_exitDisc.Hide();
				DropEmitter();
			}
			if (a_player) {
				DropWardPower(a_player);
				SetWardStrength(a_player);  // only while no ward is up
			}
			_state.active = false;
			_disc.Hide();
			{
				std::scoped_lock lock(_hitsLock);
				_hits.clear();
			}
			return;
		}

		const auto& st = Settings::Get();
		const Vec3  facing = ward::DirectionFromAngles(a_player->GetAngleX(), a_player->GetAngleZ());
		_state.cap.facing = facing;
		_state.cap.center = WardCenter(a_player, facing);
		_state.cap.radius = st.WardRadiusUnits();
		_state.cap.cosHalfAngle = ward::CosHalfAngleFromDegrees(st.wardCoverageAngle);
		RE::CFilter filter{};
		a_player->GetCollisionFilterInfo(filter);
		_state.group = filter.GetSystemGroup();

		if (!_state.active) {
			_reflectedThisCast = 0;
			logger::info("[ward] up: centre {} facing {} radius {:.0f} units, half-angle {:.0f} deg, caster collision group {:#x}", Fmt(_state.cap.center),
				Fmt(facing), _state.cap.radius, st.wardCoverageAngle, _state.group);
		}
		_state.active = true;
		// The portal circle: at the front of the ward, a little inside the reflecting surface.
		_disc.Show(Fx::Kind::kDiscBlue, ToPortal(_state.cap.center + facing * (_state.cap.radius * 0.6f)), st.wardPortalScale);

		HoldWardPower(a_player);
		HandleWardHits(a_player);
		UpdateEcho(a_player, dt);
	}

	void Ward::Prune()
	{
		std::scoped_lock lock(_tracksLock);
		std::erase_if(_tracks, [this](const auto& kv) { return _frame - kv.second.seen > kForgetAfter; });
	}

	// ---------------------------------------------------------------------------------------------
	// Projectiles
	// ---------------------------------------------------------------------------------------------

	bool Ward::Eligible(RE::Projectile* a_proj, bool a_arrow, RE::PlayerCharacter* a_player) const
	{
		const auto& st = Settings::Get();
		if (a_arrow ? !st.wardReflectArrows : !st.wardReflectSpells) {
			return false;
		}
		if (a_proj->IsDeleted() || a_proj->IsDisabled()) {
			return false;
		}
		auto& rd = a_proj->GetProjectileRuntimeData();
		if (!rd.impacts.empty()) {
			return false;  // already hit something this frame
		}
		// Our own projectiles -- including every projectile already reflected, since a reflection
		// makes the caster its shooter -- are never reflected.
		const auto shooter = rd.shooter.get();
		if (shooter.get() == a_player) {
			return false;
		}
		if (auto em = _emitter.get(); em && shooter.get() == em.get()) {
			return false;  // the exit portal's own echo
		}
		// Beneficial spells (a follower's Heal Other...) pass through.
		if (!a_arrow && rd.spell && !rd.spell->IsHostile()) {
			return false;
		}
		// Projectiles from actors who are not hostile to the caster pass through (a follower's stray
		// arrow), unless ReflectNonHostile. Non-actor shooters (traps) and unknown shooters reflect.
		if (!st.wardReflectNonHostile) {
			if (auto* a = shooter ? shooter->As<RE::Actor>() : nullptr) {
				const bool targetsMe = a->GetActorRuntimeData().currentCombatTarget.get().get() == a_player;
				const bool hostile = !a->IsPlayerTeammate() && (targetsMe || a->IsHostileToActor(a_player));
				if (!hostile) {
					return false;
				}
			}
		}
		return true;
	}

	// Before the engine moves the projectile this frame: if its predicted step crosses the ward,
	// reflect it now, so the engine's own movement/collision for this frame starts from outside the
	// ward with the mirrored velocity. Reflecting after the update would be too late: the engine
	// processes impacts inside UpdateImpl, so a fast arrow would already have hit the caster.
	void Ward::BeforeProjectileUpdate(RE::Projectile* a_proj, float a_delta, bool a_arrow)
	{
		if (!_state.active || !a_proj) {
			return;
		}
		PrepareEchoProjectile(a_proj);  // a one-shot echo (Firebolt back at the mage) must not hit the player either
		// Only projectiles seen moving in their previous update: stuck arrows keep updating with a
		// stale non-zero linearVelocity (KNOWLEDGEBASE.local.md), and must never be pulled out of a wall.
		{
			std::scoped_lock lock(_tracksLock);
			const auto       it = _tracks.find(a_proj->GetFormID());
			if (it == _tracks.end() || it->second.proj != a_proj || !it->second.moved) {
				return;
			}
		}
		auto& rd = a_proj->GetProjectileRuntimeData();
		const Vec3 v = ToVec(rd.linearVelocity);
		if (ward::Length(v) < kMinSpeed) {
			return;
		}
		const Vec3 p0 = ToVec(a_proj->GetPosition());
		const Vec3 p1 = p0 + ward::PredictedStep(v, a_delta, kLookahead);
		if (TryReflect(a_proj, p0, p1, a_arrow, "predicted")) {
			logger::info("[reflect]   engine frame delta {:.4f} s, probe {:.0f} units", a_delta, ward::Length(p1 - p0));
		}
	}

	// After the engine's update: record whether the projectile moved (for the stuck-arrow test), and
	// catch any projectile whose actual step crossed the ward without being predicted (first frame
	// of flight, a frame-time spike, gravity curving an arrow in).
	void Ward::AfterProjectileUpdate(RE::Projectile* a_proj, const RE::NiPoint3& a_before, bool a_arrow)
	{
		if (!a_proj) {
			return;
		}
		const Vec3 before = ToVec(a_before);
		const Vec3 after = ToVec(a_proj->GetPosition());
		const bool moved = ward::Length(after - before) >= 1.0f;
		{
			std::scoped_lock lock(_tracksLock);
			_tracks[a_proj->GetFormID()] = { a_proj, moved, _frame };
		}

		if (_state.active && moved) {
			TryReflect(a_proj, before, after, a_arrow, "caught after move");
		}
	}

	bool Ward::TryReflect(RE::Projectile* a_proj, const Vec3& a_p0, const Vec3& a_p1, bool a_arrow, const char* a_phase)
	{
		const auto* base = a_proj->GetProjectileBase();
		const float projRadius = base ? std::clamp(base->data.collisionRadius, 0.0f, kMaxProjRadius) : 0.0f;
		const ward::Hit hit = ward::SegmentEntersCap(_state.cap, a_p0, a_p1, projRadius);
		if (!hit.hit) {
			return false;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !Eligible(a_proj, a_arrow, player)) {
			return false;
		}

		auto&            rd = a_proj->GetProjectileRuntimeData();
		const Vec3       vIn = ToVec(rd.linearVelocity);
		ward::Bounce     b = ward::BounceOff(hit, vIn, kClearance);
		const auto       oldShooterHandle = rd.shooter;
		const auto       oldShooter = oldShooterHandle.get();
		// Back at whoever sent it, not a mirror bounce: off the curved ward a mirror sent Firebolts far
		// too high or too low (user, 2026-11-23). Same speed. Out of the orange portal BESIDE the shooter,
		// like the echoed streams and beams (user, 2026-11-25), unless the shooter is too close for a clear
		// shot from there: then straight back off the blue circle, as before (the restart point stays
		// outside the ward). No living actor shooter (a trap): straight back the mirror way.
		bool fromExit = false;
		if (auto* attacker = oldShooter ? oldShooter->As<RE::Actor>() : nullptr; attacker && !attacker->IsDead()) {
			if (EchoClear(attacker)) {
				b.position = ExitPointFor(attacker);
				fromExit = true;
			}
			b.velocity = ward::Normalized(AimPoint(attacker) - b.position, b.velocity) * ward::Length(vIn);
		}

		// Move + mirror, and put the projectile in the caster's collision group: a projectile does
		// not collide with bodies of its own group, which is what stops a shot hitting its shooter.
		// Keeping the attacker's group would let it fly straight through the attacker.
		MoveProjectile(a_proj, b.position, b.velocity, _state.group ? std::optional<std::uint32_t>{ _state.group } : std::nullopt);

		// The reflected projectile is now the caster's: its hit is credited to the caster (damage,
		// aggro, crime, kill credit), as in Elden Parry's projectile parry. desiredTarget points back
		// at the attacker; auto-aim/always-hit (both tied to the original target) are cleared so the
		// flight is the straight line set above.
		rd.shooter = player->GetHandle();
		a_proj->SetActorCause(player->GetActorCause());
		rd.desiredTarget = oldShooterHandle;
		rd.flags.reset(RE::Projectile::Flags::kAutoAim, RE::Projectile::Flags::kAlwaysHit);
		if (auto* spell = rd.spell ? rd.spell->As<RE::SpellItem>() : nullptr; spell && spell->GetAssociatedSkill() == RE::ActorValue::kDestruction) {
			BookXPDebt(RE::ActorValue::kDestruction, spell->GetFormID());
		} else if (a_arrow) {
			BookXPDebt(RE::ActorValue::kArchery, 0);  // measured 2026-11-28: 9 arrows sent back = +502 Archery XP
		}

		++_reflectedThisCast;
		// It goes into the blue circle and comes back out of the orange portal (beside the shooter, or here).
		if (fromExit) {
			Fx::Flash(Fx::Kind::kDiscBlue, ToPortal(hit.point), 0.3f, 0.35f);
			Fx::Flash(Fx::Kind::kDiscOrange, ToPortal(b.position), Settings::Get().wardPortalScale, 0.6f);
		} else {
			Fx::Flash(Fx::Kind::kDiscOrange, ToPortal(hit.point), 0.3f, 0.35f);
		}
		const auto& st = Settings::Get();
		if (st.wardPlaySound) {
			PlayDeflectSound(_sound, hit.point);
		}
		if (st.wardSkillXPPerReflect > 0.0f && !st.immersiveRoleplay && !st.noSkills) {  // Immersive Roleplay: no XP
			player->AddSkillExperience(RE::ActorValue::kConjuration, st.wardSkillXPPerReflect);
		}
		if (st.wardMagickaPerReflect > 0.0f) {
			player->AsActorValueOwner()->DamageActorValue(RE::ActorValue::kMagicka, st.wardMagickaPerReflect);
		}

		logger::info("[reflect] {} {} ({}) from {} -- {}: hit {} normal {} (projectile radius {:.0f})", a_arrow ? "arrow" : "missile",
			Describe(a_proj), BaseName(a_proj), Describe(oldShooter.get()), a_phase, Fmt(hit.point), Fmt(hit.normal), projRadius);
		logger::info("[reflect]   velocity in {} |{:.0f}| -> out {} |{:.0f}|, restart at {} ({}), shooter -> player, group -> {:#x}", Fmt(vIn),
			ward::Length(vIn), Fmt(b.velocity), ward::Length(b.velocity), Fmt(b.position), fromExit ? "exit portal beside the shooter" : "the ward",
			_state.group);
		return true;
	}

	// ---------------------------------------------------------------------------------------------
	// Streams, beams and breath: absorb (WardPower) + echo from an orange exit portal
	// ---------------------------------------------------------------------------------------------

	// The ward effect is Accumulate Magnitude on WardPower (as Steadfast Ward), so the engine absorbs
	// Flames, Sparks, Lightning Bolt and dragon breath at it. While the ward is up the engine holds WardPower
	// at the effect's accumulated magnitude (the record's 100, scaled by skill) through the TEMPORARY modifier;
	// a bonus of our own is simply cancelled (2026-11-25: +5000 permanent read back as 60, temp -4940).
	//  - A single hit above that magnitude BREAKS the ward, as in vanilla. The only clean lever is the
	//    record's magnitude (PS_ReflectionWard: 100, user's choice 2026-11-25; vanilla wards are 40/60/80).
	//    Writing the running effect's numbers from here corrupted WardPower (-9940 left after the ward); never again.
	//  - Many small hits (Sparks) drain the DAMAGE modifier until it breaks (vanilla Sparks broke Steadfast
	//    Ward over and over). The user wants it never to wear out while held and to cost only its normal
	//    upkeep (2026-11-25), so whatever the hits took is put back every frame, free.
	void Ward::HoldWardPower(RE::PlayerCharacter* a_player)
	{
		constexpr auto av = RE::ActorValue::kWardPower;
		auto*          avo = a_player->AsActorValueOwner();
		const float    damage = a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, av);  // <= 0
		if (damage < 0.0f) {
			avo->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, av, -damage);
			_blockedSinceLog += -damage;
		}
		if (_blockedSinceLog > 0.0f && _clock - _lastPowerLog >= 1.0) {
			logger::info("[ward power] blocked {:.1f} in the last {:.1f} s; WardPower {:.1f}", _blockedSinceLog, _clock - _lastPowerLog,
				avo->GetActorValue(av));
			_blockedSinceLog = 0.0f;
			_lastPowerLog = _clock;
		}
		if (_test.trace && _clock - _lastStrengthLog >= 0.25) {  // the charge-up curve (trace only)
			_lastStrengthLog = _clock;
			logger::info("[trace] ward strength: WardPower {:.1f} (perm {:.1f} temp {:.1f} damage {:.1f}), effect magnitude {:.1f}", avo->GetActorValue(av),
				a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kPermanent, av), a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, av),
				damage, _wardMagnitude);
		}
	}

	// Ward down (or not up): clean up what older builds could leave on the character, saved with it.
	// Builds up to 2026-11-25 06:42 added +5000 PERMANENT WardPower while the ward was up; the 06:42 build
	// could leave a large TEMPORARY modifier (-9940 seen). Vanilla never gives WardPower a permanent modifier,
	// and with no ward up its temporary one is 0, so anything this large is ours.
	void Ward::DropWardPower(RE::PlayerCharacter* a_player)
	{
		constexpr auto  av = RE::ActorValue::kWardPower;
		constexpr float kLeftover = 1000.0f;
		auto*           avo = a_player->AsActorValueOwner();
		if (const float perm = a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kPermanent, av); std::abs(perm) > kLeftover) {
			avo->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kPermanent, av, -perm);
			logger::warn("[ward power] leftover permanent WardPower {:.1f} (older build, from a save?) removed", perm);
		}
		if (const float temp = a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, av); std::abs(temp) > kLeftover) {
			avo->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, av, -temp);
			logger::warn("[ward power] leftover temporary WardPower {:.1f} (older build, from a save?) removed", temp);
		}
	}

	void Ward::QueueWardHit(RE::TESObjectREFR* a_target, RE::TESObjectREFR* a_caster, RE::FormID a_spell, std::uint32_t a_status)
	{
		static std::uint32_t logged = 0;
		auto*                player = RE::PlayerCharacter::GetSingleton();
		// Every friendly (0) or broken (2) hit on the player is logged, not only the first 40: an unexplained
		// ward drop (2026-11-24) might be the engine breaking the ward.
		if (logged < 40 || (a_target == player && a_status != 1)) {
			++logged;
			logger::info("[ward hit] raw: target {} (player {}), caster {}, spell {:08X}, status {}", static_cast<const void*>(a_target),
				a_target == player ? "yes" : "no", static_cast<const void*>(a_caster), a_spell, a_status);
		}
		if (!player || a_target != player) {
			return;
		}
		if (a_caster == player) {
			// The player's own spell hit the ward: in practice our echo (blamed on the player). Status 2 here is
			// what broke the ward on 2026-11-24. Never echoed; logged always, so it cannot hide.
			logger::info("[ward hit] the player's OWN spell {:08X} hit the ward, status {} ({})", a_spell, a_status,
				a_status == 2 ? "BROKEN" : a_status == 1 ? "absorbed" : "friendly");
			// Where everything was (the exit-beside-the-attacker placement should make this impossible). Read off
			// the main thread: good enough for a log line.
			logger::info("[ward hit]   player {}, ward centre {}, exit portal {}, last echo aimed at {} ({:.2f} s ago)", Fmt(ToVec(player->GetPosition())),
				Fmt(_state.cap.center), Fmt(_exitPoint), Fmt(_echo.aimedAt), _clock - _echo.lastCast);
			return;
		}
		if (a_status > 2) {
			logger::warn("[ward hit] status {} out of range: the event layout guess is wrong, echo ignored", a_status);
			return;
		}
		WardHit h;
		h.caster = a_caster ? a_caster->CreateRefHandle() : RE::ObjectRefHandle{};
		h.spell = a_spell;
		h.status = a_status;
		std::scoped_lock lock(_hitsLock);
		if (_hits.size() < 64) {
			_hits.push_back(h);
		}
	}

	void Ward::HandleWardHits(RE::PlayerCharacter* a_player)
	{
		std::vector<WardHit> hits;
		{
			std::scoped_lock lock(_hitsLock);
			hits.swap(_hits);
		}
		const auto& st = Settings::Get();
		for (const auto& h : hits) {
			auto*      spell = RE::TESForm::LookupByID<RE::SpellItem>(h.spell);
			const auto casterRef = h.caster.get();
			auto*      attacker = casterRef ? casterRef->As<RE::Actor>() : nullptr;
			auto*      proj = spell ? SpellProjectile(spell) : nullptr;
			const bool conc = spell && spell->GetCastingType() == RE::MagicSystem::CastingType::kConcentration;
			const bool same = _echo.running && _echo.spell == spell && _echo.attacker.get().get() == attacker;
			if (!same) {
				logger::info("[ward hit] {:08X} '{}' ({}, {}) from {} status {}", h.spell, spell ? spell->GetFullName() : "?",
					conc ? "concentration" : "one-shot",
					proj ? (proj->IsFlamethrower() ? "flame" : proj->IsBeam() ? "beam" : proj->IsCone() ? "cone" : "other") : "no projectile",
					Describe(casterRef.get()), h.status);
			}
			if (!st.wardEchoStreams || h.status == 0 || !spell || !spell->IsHostile() || !attacker || attacker == a_player || attacker->IsDead()) {
				continue;
			}
			if (proj && proj->IsCone()) {
				continue;  // shouts are blocked, never sent back (user, 2026-11-23)
			}
			if (conc) {
				if (same) {
					_echo.lastHit = _clock;
					continue;
				}
				if (_echo.running) {
					StopEcho("a different stream");
				}
				if (CastEcho(a_player, spell, attacker)) {
					_echo.running = true;
					_echo.spell = spell;
					_echo.attacker = attacker->CreateRefHandle();
					_echo.lastHit = _clock;
					_echo.xpSeconds = 0.0f;
				}
			} else if (auto& last = _oneShotLast[spell->GetFormID()]; !_echo.running && _clock - last >= kOneShotGap) {
				last = _clock;  // per spell: a Chain Lightning right after a Lightning Bolt still goes back
				if (CastEcho(a_player, spell, attacker) && st.wardSkillXPPerReflect > 0.0f && !st.immersiveRoleplay && !st.noSkills) {
					a_player->AddSkillExperience(RE::ActorValue::kConjuration, st.wardSkillXPPerReflect);
				}
			}
		}
	}

	// The orange exit portal opens BESIDE THE ATTACKER (user's choice, 2026-11-24): kExitBeside units to its
	// right as the player sees it, at chest height, kExitTowardPlayer back toward the player, firing across
	// at it. The echo then never comes near the player's ward. It must not: a spell from a non-actor caster
	// (our marker) BREAKS the ward on contact, whatever its size and blame (status 1 then 2 in one frame;
	// proven 2026-11-24 with marker-cast Lightning Bolts). Anything that carries past the attacker goes
	// sideways and slightly away from the player.
	Vec3 Ward::ExitPointFor(RE::Actor* a_attacker) const
	{
		const Vec3 aim = AimPoint(a_attacker);
		const Vec3 toAtt = ward::Normalized({ aim.x - _state.cap.center.x, aim.y - _state.cap.center.y, 0.0f }, { 0.0f, 1.0f, 0.0f });
		const Vec3 right{ toAtt.y, -toAtt.x, 0.0f };
		return aim + right * kExitBeside - toAtt * kExitTowardPlayer;
	}

	// The echo leaves the exit sideways; the line through the attacker passes the ward centre at about the
	// attacker's flat distance. Closer than the ward plus a margin for the stream's width = no clear shot.
	bool Ward::EchoClear(RE::Actor* a_attacker) const
	{
		const Vec3  aim = AimPoint(a_attacker);
		const float flat = std::hypot(aim.x - _state.cap.center.x, aim.y - _state.cap.center.y);
		return flat >= _state.cap.radius + kEchoClearance;
	}

	// Echo projectiles (shooter = our exit marker) go in the player's collision group, as reflected missiles
	// do, so they never collide with the player or the player's ward. Once per projectile, before its update.
	void Ward::PrepareEchoProjectile(RE::Projectile* a_proj)
	{
		if (!a_proj || !_state.active || !_state.group) {
			return;
		}
		const auto em = _emitter.get();
		auto&      rd = a_proj->GetProjectileRuntimeData();
		if (!em || rd.shooter.get().get() != em.get()) {
			return;
		}
		// Checked on EVERY update, not once per object: after an interrupt + re-cast the engine re-launches the
		// same flame object (same pointer and FormID) and its group is reset; a once-only check let one
		// re-launched stream break the ward (2026-11-24). Cheap: the lock is taken only when it differs.
		auto* bp = rd.unk0E0;
		if (!bp || !bp->phantom) {
			if (_test.trace && _prepared.insert(a_proj).second) {
				logger::info("[trace] echo projectile {:08X} {}: NO phantom, collision group not set", a_proj->GetFormID(), BaseName(a_proj));
			}
			return;
		}
		auto& filter = bp->phantom->collidable.broadPhaseHandle.collisionFilterInfo;
		if (filter.GetSystemGroup() == _state.group) {
			return;
		}
		if (auto* world = WorldOf(a_proj)) {
			RE::BSWriteLockGuard lock(world->worldLock);
			filter.SetSystemGroup(_state.group);
		}
		if (_test.trace) {
			logger::info("[trace] echo projectile {:08X} {} (living {:.2f} s): collision group -> {:#x} (the player's)", a_proj->GetFormID(),
				BaseName(a_proj), rd.livingTime, _state.group);
		}
		if (_prepared.size() > 256) {
			_prepared.clear();
		}
	}

	RE::TESObjectREFR* Ward::Emitter(RE::PlayerCharacter* a_player)
	{
		if (auto em = _emitter.get()) {
			return em.get();
		}
		auto* base = RE::TESForm::LookupByID<RE::TESBoundObject>(kXMarkerId);
		if (!base || !a_player->GetParentCell()) {
			return nullptr;
		}
		auto ref = a_player->PlaceObjectAtMe(base, false);
		if (!ref) {
			logger::warn("[echo] could not place the exit portal's caster marker");
			return nullptr;
		}
		_emitter = ref->CreateRefHandle();
		logger::info("[echo] caster marker {:08X} placed", ref->GetFormID());
		return ref.get();
	}

	void Ward::DropEmitter()
	{
		if (auto em = _emitter.get()) {
			if (auto* mc = em->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
				mc->InterruptCast(false);
			}
			em->Disable();
			em->SetDelete(true);
		}
		_emitter = {};
	}

	bool Ward::CastEcho(RE::PlayerCharacter* a_player, RE::SpellItem* a_spell, RE::Actor* a_attacker)
	{
		auto* em = Emitter(a_player);
		auto* mc = em ? em->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) : nullptr;
		if (!mc) {
			logger::warn("[echo] no magic caster on the marker; '{}' not sent back", a_spell->GetFullName());
			return false;
		}
		if (!EchoClear(a_attacker)) {
			if (_clock - _lastTooCloseLog >= 1.0) {
				_lastTooCloseLog = _clock;
				logger::info("[echo] '{}' not sent back: {} is too close to the ward for a clear shot", a_spell->GetFullName(), Describe(a_attacker));
			}
			return false;
		}
		const Vec3 exit = ExitPointFor(a_attacker);
		_exitPoint = exit;
		em->SetPosition(ToNi(exit));
		// Blame = the player: damage, aggression, crime and kill credit are yours (verified live with
		// Spell.RemoteCast from an XMarker: GetKiller = player).
		if (Settings::Get().immersiveRoleplay) {
			const auto      until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
			std::scoped_lock lock(_xpLock);
			auto it = std::find_if(_echoNoXP.begin(), _echoNoXP.end(), [&](const XPDebt& d) { return d.object == a_spell->GetFormID(); });
			if (it != _echoNoXP.end()) {
				it->until = until;
			} else {
				_echoNoXP.push_back({ .skill = a_spell->GetAssociatedSkill(), .object = a_spell->GetFormID(), .until = until });
			}
		}
		mc->CastSpellImmediate(a_spell, false, a_attacker, 1.0f, false, 0.0f, a_player);
		_echo.lastCast = _clock;
		_echo.aimedAt = ToVec(a_attacker->GetPosition());
		_echo.castFrom = exit;
		_echo.shownUntil = _clock + kOneShotShow;
		logger::info("[echo] '{}' ({:08X}) cast from {} at {}", a_spell->GetFullName(), a_spell->GetFormID(), Fmt(exit), Describe(a_attacker));
		return true;
	}

	void Ward::StopEcho(const char* a_why)
	{
		if (!_echo.running) {
			return;
		}
		if (auto em = _emitter.get()) {
			if (auto* mc = em->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
				mc->InterruptCast(false);
			}
		}
		logger::info("[echo] stream '{}' stopped ({})", _echo.spell ? _echo.spell->GetFullName() : "?", a_why);
		_echo.running = false;
		_echo.spell = nullptr;
		_echo.attacker = {};
	}

	void Ward::UpdateEcho(RE::PlayerCharacter* a_player, double a_delta)
	{
		if (_echo.running) {
			const auto attRef = _echo.attacker.get();
			auto*      attacker = attRef ? attRef->As<RE::Actor>() : nullptr;
			if (!attacker || attacker->IsDead()) {
				StopEcho("attacker gone");
			} else if (_clock - _echo.lastHit > kStreamGap) {
				StopEcho("the stream ended");
			} else if (!EchoClear(attacker)) {
				StopEcho("attacker too close to the ward");  // restarts on a later absorbed hit once it backs off
			} else {
				const Vec3 exit = ExitPointFor(attacker);  // the portal follows the attacker
				_exitPoint = exit;
				if (auto em = _emitter.get()) {
					em->SetPosition(ToNi(exit));
				}
				_echo.shownUntil = std::max(_echo.shownUntil, _clock + 0.2);
				const auto& st = Settings::Get();
				_echo.xpSeconds += static_cast<float>(a_delta);
				while (_echo.xpSeconds >= 1.0f) {
					_echo.xpSeconds -= 1.0f;
					if (st.wardSkillXPPerReflect > 0.0f && !st.immersiveRoleplay && !st.noSkills) {  // Immersive Roleplay: no XP
						a_player->AddSkillExperience(RE::ActorValue::kConjuration, st.wardSkillXPPerReflect);
					}
				}
				// A stream or beam keeps the direction its cast started with (S2 spike: turning the caster
				// or moving the target did nothing; re-casting re-aims, with a brief gap). Steering the
				// flame projectile itself did not move the fire you see (in game 2026-11-23: the stream
				// is one relaunched object, drawn from the caster's aim). So re-cast when the attacker moves.
				auto* proj = _echo.spell ? SpellProjectile(_echo.spell) : nullptr;
				// Test control 'reaim' (docs/WARD_BEAMS.md "Test harness") picks how: 1 re-cast as is,
				// 2 interrupt first, 3 interrupt and re-cast from a fresh marker. Also re-aims when the exit
				// portal itself moved (you walked), not only when the attacker did.
				if (_test.reaim > 0 && proj && (proj->IsBeam() || proj->IsFlamethrower()) && _clock - _echo.lastCast >= kReaimEvery) {
					const Vec3  was = ward::Normalized(_echo.aimedAt - _echo.castFrom);
					const Vec3  is = ward::Normalized(ToVec(attacker->GetPosition()) - exit);
					const float moved = ward::Length(exit - _echo.castFrom);
					if (ward::Dot(was, is) < kReaimCos || moved > 40.0f) {
						if (_test.trace) {
							logger::info("[trace] re-aim (mode {}): aim off by {:.1f} deg, exit moved {:.0f} units", _test.reaim,
								std::acos(std::clamp(ward::Dot(was, is), -1.0f, 1.0f)) * 57.2958f, moved);
						}
						if (_test.reaim >= 2) {
							if (auto em = _emitter.get()) {
								if (auto* mc = em->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
									mc->InterruptCast(false);
								}
							}
						}
						if (_test.reaim == 3) {
							DropEmitter();
						}
						CastEcho(a_player, _echo.spell, attacker);
					}
				}
			}
		}

		if (_clock < _echo.shownUntil) {
			_exitDisc.Show(Fx::Kind::kDiscOrange, ToPortal(_exitPoint), Settings::Get().wardPortalScale);
		} else {
			_exitDisc.Hide();
		}
	}

	// ---------------------------------------------------------------------------------------------
	// Test harness support (docs/WARD_BEAMS.md "Test harness"). Off unless PortalSpheres_Test.ini
	// exists next to the log and says so.
	// ---------------------------------------------------------------------------------------------

	// One grant to drop: the hit of a missile or arrow the ward just sent back (one grant per hit, measured 2026-11-28:
	// 21 bolts sent back -> 21 Firebolt grants, each one frame later). Expires after 3 s (a miss).
	void Ward::BookXPDebt(RE::ActorValue a_skill, RE::FormID a_object)
	{
		const auto now = std::chrono::steady_clock::now();
		std::scoped_lock lock(_xpLock);
		std::erase_if(_xpDebts, [&](const XPDebt& d) { return d.until < now; });
		if (_xpDebts.size() < 64) {
			_xpDebts.push_back({ a_skill, a_object, now + std::chrono::seconds(3) });
		}
	}

	bool Ward::FilterSkillXP(const char* a_via, RE::ActorValue a_skill, float a_points, RE::TESForm* a_object, const void* a_ret)
	{
		bool        block = false;
		std::size_t left = 0;
		if (Settings::Get().immersiveRoleplay && a_object) {
			// Immersive Roleplay: no XP of any kind from what the ward echoes (beams, streams, breath re-cast as yours).
			// Every grant naming a spell echoed in the last 3 s is dropped, not just one per echo.
			const auto now = std::chrono::steady_clock::now();
			std::scoped_lock lock(_xpLock);
			std::erase_if(_echoNoXP, [&](const XPDebt& d) { return d.until < now; });
			block = std::any_of(_echoNoXP.begin(), _echoNoXP.end(), [&](const XPDebt& d) { return d.object == a_object->GetFormID(); });
		}
		if (!block && (a_skill == RE::ActorValue::kDestruction || a_skill == RE::ActorValue::kArchery)) {
			const auto now = std::chrono::steady_clock::now();
			const auto obj = a_object ? a_object->GetFormID() : 0;
			std::scoped_lock lock(_xpLock);
			std::erase_if(_xpDebts, [&](const XPDebt& d) { return d.until < now; });
			const auto it = std::find_if(_xpDebts.begin(), _xpDebts.end(),
				[&](const XPDebt& d) { return d.skill == a_skill && (d.object == 0 || d.object == obj); });
			if (it != _xpDebts.end()) {
				_xpDebts.erase(it);
				block = true;
			}
			left = _xpDebts.size();
		}
		if (block || _test.xp) {  // XPTrace: every skill (arrows the ward sends back may train Archery)
			// Caller as module+offset: the game's own XP paths vs ours (FallKills, Ward, Rock... call AddSkillExperience).
			std::string caller = "?";
			HMODULE     mod = nullptr;
			if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
					reinterpret_cast<LPCWSTR>(a_ret), &mod) && mod) {
				char name[MAX_PATH]{};
				GetModuleFileNameA(mod, name, MAX_PATH);
				caller = std::format("{}+{:X}", std::filesystem::path(name).filename().string(),
					reinterpret_cast<std::uintptr_t>(a_ret) - reinterpret_cast<std::uintptr_t>(mod));
			}
			logger::info("[xp] {} {} {:+.2f} via {} (caller {}, object {:08X} {}){}", block ? "BLOCKED" : "grant",
				RE::ActorValueList::GetActorValueName(a_skill), a_points, a_via, caller, a_object ? a_object->GetFormID() : 0,
				a_object ? a_object->GetName() : "", block ? std::format(": something the ward sent back ({} still booked)", left) : std::string{});
		}
		return block;
	}

	// The independent check on the XP hooks: the player's actual skill meters. Every change here must
	// match an [xp] grant line in the same frame; a meter change with no grant line = an XP path the hooks miss.
	void Ward::WatchSkillMeters(RE::PlayerCharacter* a_player)
	{
		auto* skills = a_player->GetInfoRuntimeData().skills;
		if (!skills || !skills->data) {
			return;
		}
		// All 18 skills (PlayerSkills order = actor values 6..23: One-handed .. Enchanting).
		for (int i = 0; i < kSkillCount; ++i) {
			const auto& sd = skills->data->skills[i];
			if (_meterSeen && (sd.level != _meter[i][0] || sd.xp != _meter[i][1])) {
				logger::info("[xp] meter {} level {:.0f} xp {:.2f} -> level {:.0f} xp {:.2f} / {:.2f}",
					RE::ActorValueList::GetActorValueName(static_cast<RE::ActorValue>(6 + i)), _meter[i][0], _meter[i][1], sd.level, sd.xp,
					sd.levelThreshold);
			}
			_meter[i][0] = sd.level;
			_meter[i][1] = sd.xp;
		}
		if (!_meterSeen) {
			logger::info("[xp] meter watch on (all skills): Archery level {:.0f}, Conjuration level {:.0f}, Destruction level {:.0f}, Restoration level {:.0f}",
				_meter[2][0], _meter[13][0], _meter[14][0], _meter[16][0]);
		}
		_meterSeen = true;
	}

	void Ward::PollTestFile()
	{
		if (_clock < _testNextCheck) {
			return;
		}
		_testNextCheck = _clock + 0.5;
		const auto dir = SKSE::log::log_directory();
		if (!dir) {
			return;
		}
		const auto      path = *dir / "PortalSpheres_Test.ini";
		std::error_code ec;
		const auto      stamp = std::filesystem::last_write_time(path, ec);
		if (ec) {
			if (_testFileSeen) {
				_testFileSeen = false;
				_test = {};
				logger::info("[test] {} gone: test controls back to defaults", path.filename().string());
			}
			return;
		}
		if (_testFileSeen && stamp == _testStamp) {
			return;
		}
		_testFileSeen = true;
		_testStamp = stamp;
		TestControls t;
		std::ifstream in(path);
		std::string   line;
		while (std::getline(in, line)) {
			const auto eq = line.find('=');
			if (eq == std::string::npos || line.starts_with(';') || line.starts_with('#')) {
				continue;
			}
			auto trim = [](std::string s) {
				const auto b = s.find_first_not_of(" \t\r");
				const auto e = s.find_last_not_of(" \t\r");
				return b == std::string::npos ? std::string{} : s.substr(b, e - b + 1);
			};
			const std::string key = trim(line.substr(0, eq));
			const std::string val = trim(line.substr(eq + 1));
			try {
				if (key == "EchoTrace") {
					t.trace = val == "1" || val == "true";
				} else if (key == "EchoReaim") {
					t.reaim = std::clamp(std::stoi(val), 0, 3);
				} else if (key == "XPTrace") {
					t.xp = val == "1" || val == "true";
				}
			} catch (...) {
				logger::warn("[test] bad value '{}' for {}", val, key);
			}
		}
		_test = t;
		logger::info("[test] controls: EchoTrace {}, EchoReaim {}, XPTrace {}", _test.trace, _test.reaim, _test.xp);
	}

	// The ward's own ActiveEffect (flags, elapsed time) and both hands' caster states, logged when they
	// change: to see what ends the ward (docs/WARD_BEAMS.md, the 2026-11-24 drops right after an echo).
	void Ward::TraceWardEffect(RE::PlayerCharacter* a_player)
	{
		std::uint32_t flags = 0xFFFFFFFF;
		float         elapsed = 0.0f;
		if (auto* list = a_player->AsMagicTarget()->GetActiveEffectList()) {
			for (auto* ae : *list) {
				if (ae && ae->GetBaseObject() == _effect) {
					flags = ae->flags.underlying();
					elapsed = ae->elapsedSeconds;
					_wardMagnitude = ae->magnitude;
					break;
				}
			}
		}
		if (flags != _wardFlags) {
			logger::info("[trace] ward effect flags {:#x} -> {:#x} (elapsed {:.2f} s, last echo cast {:.2f} s ago)", _wardFlags, flags,
				flags == 0xFFFFFFFF ? _wardElapsed : elapsed, _clock - _echo.lastCast);
			_wardFlags = flags;
		}
		_wardElapsed = elapsed;
		for (int hand = 0; hand < 2; ++hand) {
			auto*     caster = a_player->GetMagicCaster(static_cast<RE::MagicSystem::CastingSource>(hand));
			const int state = caster ? static_cast<int>(caster->state.get()) : -1;
			if (state != _handState[hand]) {
				logger::info("[trace] hand {} caster state {} -> {} spell {:08X} (last echo cast {:.2f} s ago)", hand, _handState[hand], state,
					caster && caster->currentSpell ? caster->currentSpell->GetFormID() : 0, _clock - _echo.lastCast);
				_handState[hand] = state;
			}
		}
	}

	void Ward::LogWardEnd(RE::PlayerCharacter* a_player)
	{
		auto* avo = a_player->AsActorValueOwner();
		auto* as = a_player->AsActorState();
		logger::info("[trace] ward ended: Magicka {:.1f}, WardPower {:.1f} (perm {:.1f} temp {:.1f} damage {:.1f}), effect magnitude last frame {:.1f}, "
					 "staggered {}, knock state {}, last echo cast {:.2f} s ago, echo running {}",
			avo->GetActorValue(RE::ActorValue::kMagicka), avo->GetActorValue(RE::ActorValue::kWardPower),
			a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kPermanent, RE::ActorValue::kWardPower),
			a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kWardPower),
			a_player->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, RE::ActorValue::kWardPower), _wardMagnitude, as->IsStaggered(),
			static_cast<int>(as->GetKnockState()), _clock - _echo.lastCast, _echo.running);
	}

	// Every Flame/Beam projectile from the exit marker ("echo") or from an actor fighting the player
	// ("attack"): first sight, then every 0.1 s, and its first impact. Capped per projectile.
	void Ward::TraceProjectile(RE::Projectile* a_proj, const char* a_kind)
	{
		if (!_test.trace || !a_proj) {
			return;
		}
		auto*      player = RE::PlayerCharacter::GetSingleton();
		auto&      rd = a_proj->GetProjectileRuntimeData();
		const auto shooter = rd.shooter.get();
		const auto em = _emitter.get();
		const char* role = nullptr;
		if (em && shooter.get() == em.get()) {
			role = "echo";
		} else if (auto* a = shooter ? shooter->As<RE::Actor>() : nullptr; a && player && a != player &&
				   a->GetActorRuntimeData().currentCombatTarget.get().get() == player) {
			role = "attack";
		} else if (shooter && shooter->Is(RE::FormType::Reference) && rd.spell && _echo.spell == rd.spell) {
			role = "echo?";  // a marker that is no longer ours (dropped by re-aim mode 3), still casting
		}
		if (!role) {
			return;
		}
		auto& t = _trace[a_proj->GetFormID()];
		if (t.proj != a_proj) {
			t = {};
			t.proj = a_proj;
		}
		if (t.lines >= 200) {
			return;
		}
		const bool impact = !rd.impacts.empty();
		if (!(t.lastLog < 0.0 || _clock - t.lastLog >= 0.1 || (impact && !t.impactLogged))) {
			return;
		}
		std::string hitText;
		if (impact && !t.impactLogged) {
			t.impactLogged = true;
			if (auto* id = rd.impacts.front()) {
				hitText = std::format(" IMPACT on {} at ({:.0f}, {:.0f}, {:.0f})", Describe(id->collidee.get().get()), id->desiredTargetLoc.x,
					id->desiredTargetLoc.y, id->desiredTargetLoc.z);
			}
		}
		const auto target = rd.desiredTarget.get();
		logger::info("[trace] {} {} {:08X} {} {}: pos {} dir {} speed {:.0f} moved {:.0f} life {:.2f} target {}{}", role, a_kind,
			a_proj->GetFormID(), t.lastLog < 0.0 ? "NEW" : "   ", BaseName(a_proj), Fmt(ToVec(a_proj->GetPosition())), Fmt(ToVec(rd.velocity)),
			ward::Length(ToVec(rd.linearVelocity)), rd.distanceMoved, rd.livingTime, Describe(target.get()), hitText);
		t.lastLog = _clock;
		++t.lines;
		if (_trace.size() > 512) {
			std::erase_if(_trace, [this](const auto& kv) { return _clock - kv.second.lastLog > 5.0; });
		}
	}
}
