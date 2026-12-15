#include "Rock.h"

#include "Fx.h"
#include "Portals.h"
#include "Ray.h"
#include "Settings.h"

#include <xmmintrin.h>

namespace ps::Rock
{
	using portal::Vec3;
	using Ray::ToNi;
	using Ray::ToVec;

	namespace
	{
		constexpr auto       kPluginFile = "PortalSpheres.esp"sv;
		constexpr RE::FormID kSpellId = 0x867, kEffectId = 0x868, kRockId = 0x86A, kStrikeId = 0x86C;

		// Seconds are game time (Portals::Now), so the aim-mode slow-down stretches them like the physics.
		constexpr double kMissWindow = 2.0;      // a bolt that has not landed this long after the cast missed
		constexpr double kLoadTimeout = 1.5;     // the stone's 3D never loaded: give up
		constexpr double kHoldTime = 0.25;       // the portal opens, then the stone is let go
		constexpr double kMaxFall = 2.0;         // after release, stop watching
		constexpr double kRestTime = 1.5;        // how long the stone stays on the ground after it has come down
		constexpr float  kPortalAbove = 200.0f;  // portal centre above the target's head at most: a longer fall, by gravity alone
		constexpr float  kPortalMin = 90.0f;     // ... and at least
		constexpr float  kViewUp = 0.349f;       // radians (20 deg) above the look direction: the portal is kept inside the view, or the player sees nothing
		constexpr float  kPortalScale = 1.8f;    // x VisualScale (0.5 by default) = a circle about as wide as the stone; 0.4 was invisible in game
		constexpr int    kAlarmTries = 5;
		constexpr double kAlarmLead = 0.15;      // the assault alarm is sent this long before the damage lands
		constexpr double kOpenTime = 0.35;       // the portal is open this long before the stone appears in it
		constexpr float  kPortalSeconds = 1.8f;
		constexpr float  kHitRadius = 110.0f;    // horizontal: the target's body plus the stone's
		constexpr float  kHeadMargin = 75.0f;    // the stone counts as arrived when its centre is this far above the head or lower: it rests ~60 above a head (its own radius)

		RE::SpellItem*      g_spell{};
		RE::SpellItem*      g_strike{};  // hidden: a hostile effect with no damage, cast on the target so the engine sees an attack
		RE::EffectSetting*  g_effect{};
		RE::TESBoundObject* g_rock{};

		enum class Phase
		{
			kOpening,  // the portal is open; the stone does not exist yet
			kLoading,  // placed, waiting for its 3D
			kHeld,     // keyframed in the air under the portal
			kFalling,  // released
		};

		struct Drop
		{
			RE::ObjectRefHandle rock;
			RE::ObjectRefHandle target;
			Phase               phase{ Phase::kOpening };
			Vec3                portal;        // centre of the portal; the stone appears here
			double              since{ 0.0 };  // when the current phase began
			float               damage{ 0.0f };
			bool                hit{ false };
			double              hitAt{ 0.0 };
			double              damageAt{ 0.0 };
			int                 alarmTries{ 0 };
			bool                alarmDone{ false };
			bool                damaged{ false };
			bool                dual{ false };  // the damage already includes the dual-cast factor
			double              lastLog{ -1.0 };
		};
		std::vector<Drop> g_drops;

		struct Pending
		{
			double deadline;  // no landing by then = a missed bolt
			bool   dual;      // the cast was a dual cast
		};
		std::vector<Pending> g_pending;  // casts whose bolt has not landed yet
		std::vector<double> g_early;    // landings that arrived before their cast event

		RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

		void Refund()
		{
			if (!g_spell) {
				return;
			}
			auto* player = Player();
			player->AsActorValueOwner()->RestoreActorValue(RE::ActorValue::kMagicka, g_spell->CalculateMagickaCost(player));
			RE::SendHUDMessage::ShowHUDMessage("The stone found nothing to fall on.");
			logger::info("[stone] bolt missed: Magicka refunded");
		}

		void Delete(RE::TESObjectREFR* a_ref)
		{
			if (a_ref) {
				a_ref->Disable();
				a_ref->SetDelete(true);
			}
		}

		float Magnitude()
		{
			return g_spell && !g_spell->effects.empty() ? g_spell->effects[0]->effectItem.magnitude : 0.0f;
		}


		// Where the stone really is. Its NiNode only follows the physics while the engine draws it: a stone that
		// fell outside the camera's view (the portal opened above the top of the screen, 2026-10-19) never moved
		// in the node, so the hit test never fired and the target was never hurt. The rigid body's own position is
		// always current. Returns false (node position instead) when the body can't be reached.
		bool StoneCenter(RE::TESObjectREFR* a_rock, Vec3& a_out)
		{
			auto* node = a_rock->Get3D();
			if (!node) {
				return false;
			}
			auto* co = node->GetCollisionObject();
			auto* rb = co ? co->GetRigidBody() : nullptr;
			auto* cell = a_rock->GetParentCell();
			auto* world = cell ? cell->GetbhkWorld() : nullptr;
			if (rb && world) {
				RE::BSReadLockGuard lock(world->worldLock);
				RE::hkVector4       p;
				rb->GetPosition(p);
				alignas(16) float f[4];
				_mm_store_ps(f, p.quad);
				const float s = RE::bhkWorld::GetWorldScale();
				a_out = { f[0] / s, f[1] / s, f[2] / s };
				return true;
			}
			a_out = ToVec(node->world.translate);
			return false;
		}

		bool Alive(RE::Actor* a_actor) { return a_actor && !a_actor->IsDead() && !a_actor->IsDisabled() && !a_actor->IsDeleted(); }

		void Spawn(RE::Actor* a_target, bool a_dual)
		{
			const Vec3 feet = ToVec(a_target->GetPosition());
			const float head = feet.z + a_target->GetHeight();
			float       portalZ = head + kPortalAbove;
			// Keep the portal on screen: no higher than kViewUp above where the camera looks, at the target's distance.
			Vec3 cam, dir;
			if (Ray::Camera(cam, dir)) {
				const float dist = std::max(std::sqrt((feet.x - cam.x) * (feet.x - cam.x) + (feet.y - cam.y) * (feet.y - cam.y)), 150.0f);
				const float elev = std::asin(std::clamp(dir.z, -1.0f, 1.0f)) + kViewUp;
				portalZ = std::min(portalZ, cam.z + dist * std::tan(std::min(elev, 1.2f)));
			}
			portalZ = std::max(portalZ, head + kPortalMin);
			const Vec3 portal{ feet.x, feet.y, portalZ };

			Fx::Flash(Fx::Kind::kDiscBlue, portal, kPortalScale, kPortalSeconds);
			const float damage = Magnitude() * (a_dual ? DualFactor() : 1.0f);
			g_drops.push_back({ .target = a_target->CreateRefHandle(), .portal = portal, .since = Portals::Now(), .damage = damage, .dual = a_dual });
			logger::info("[stone] target on landing: health {:.1f}, in combat {}, hostile to player {}", a_target->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth),
				a_target->IsInCombat(), a_target->IsHostileToActor(Player()));
			logger::info("[stone] portal over {:08X} '{}' at z {:.0f}, damage {:.0f}{}", a_target->GetFormID(), a_target->GetDisplayFullName() ? a_target->GetDisplayFullName() : "", portal.z,
				damage, a_dual ? " (dual cast)" : "");
		}

		// The portal has been open long enough: the stone appears in it.
		bool PlaceStone(Drop& d)
		{
			auto  targetPtr = d.target.get();
			auto* target = targetPtr ? targetPtr->As<RE::Actor>() : nullptr;
			if (!target) {
				return false;
			}
			auto ref = target->PlaceObjectAtMe(g_rock, false);
			if (!ref) {
				logger::warn("[stone] PlaceObjectAtMe failed");
				return false;
			}
			// Before its 3D loads a plain SetPosition is enough (as Fx::Spawn does).
			ref->SetPosition(ToNi(d.portal));
			d.rock = ref->CreateRefHandle();
			d.phase = Phase::kLoading;
			d.since = Portals::Now();
			logger::info("[stone] stone {:08X} appears in the portal", ref->GetFormID());
			return true;
		}

		// Papyrus Actor.SendAssaultAlarm on the victim: the engine's own assault report. It records the assault
		// crime against the player when the victim was peaceful (live test 2026-10-19: a calm guard 0 -> 40 bounty,
		// and he turned hostile; on an already-hostile guard it adds nothing, the vanilla rule). Casting a spell or
		// dealing damage from the plugin does not raise it, unlike a real Flames projectile.
		bool SendAssaultAlarm(RE::Actor* a_victim)
		{
			auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			auto* policy = vm ? vm->GetObjectHandlePolicy1() : nullptr;
			if (!policy) {
				logger::warn("[stone] no Papyrus VM: the assault alarm was not sent");
				return false;
			}
			const auto                                       handle = policy->GetHandleForObject(a_victim->GetFormType(), a_victim);
			// A plain DispatchMethodCall(handle, "Actor", ...) failed every time on a peaceful guard (2026-10-19): the
			// actor has no script object bound. Find it, or create and bind one, and call the method on that.
			RE::BSTSmartPointer<RE::BSScript::Object> object;
			bool                                      found = vm->FindBoundObject(handle, "Actor", object);
			if (!found || !object) {
				if (!vm->CreateObject("Actor", object) || !object) {
					logger::warn("[stone] could not create a Papyrus Actor object");
					return false;
				}
				vm->BindObject(object, handle, false);
			}
			RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
			const bool                                               ok = vm->DispatchMethodCall(object, "SendAssaultAlarm", RE::MakeFunctionArguments(), none);
			logger::info("[stone] Actor.SendAssaultAlarm: object {} -> {}", found ? "already bound" : "created and bound", ok ? "dispatched" : "FAILED");
			return ok;
		}

		// Sends the alarm; the first try on an actor the script system has not bound yet failed in game (2026-10-19), so
		// it is retried on the next frames. The damage is scheduled kAlarmLead after the alarm gets through (or after the
		// last try, so a failing alarm never costs the damage).
		void TryAlarm(Drop& a_drop, RE::Actor* a_target)
		{
			if (SendAssaultAlarm(a_target)) {
				logger::info("[stone] assault alarm sent on try {}", a_drop.alarmTries + 1);
				a_drop.alarmDone = true;
				a_drop.damageAt = Portals::Now() + kAlarmLead;
			} else if (++a_drop.alarmTries >= kAlarmTries) {
				logger::warn("[stone] the assault alarm could not be dispatched after {} tries: damage only", a_drop.alarmTries);
				a_drop.alarmDone = true;
				a_drop.damageAt = Portals::Now();
			}
		}

		// The stone has come down on the target. The assault alarm goes first, while the target is still peaceful;
		// the damage follows kAlarmLead later (ApplyDamage), because the damage turns the target hostile and an alarm
		// that arrives after that records nothing.
		void Strike(Drop& a_drop, RE::Actor* a_target)
		{
			a_drop.hit = true;
			a_drop.hitAt = Portals::Now();
			logger::info("[stone] hit {:08X}: health {:.1f}, in combat {}, hostile to player {}", a_target->GetFormID(),
				a_target->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth), a_target->IsInCombat(), a_target->IsHostileToActor(Player()));
			TryAlarm(a_drop, a_target);
		}

		// Deals the damage with a real hostile health-damage spell (0x86C, magnitude 40 in the plugin) cast on the
		// target with the player as the caster: the engine applies the damage, aggression and kill credit. Actor::
		// DoDamage and an empty hostile effect both dealt the damage but raised no bounty. Then the XP.
		void ApplyDamage(Drop& a_drop, RE::Actor* a_target)
		{
			a_drop.damaged = true;
			auto*       player = Player();
			const float before = a_target->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
			if (g_strike) {
				if (auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
					// A single cast keeps the strike spell's own magnitude (0 = no override); a dual cast overrides it.
					caster->CastSpellImmediate(g_strike, true, a_target, 1.0f, false, a_drop.dual ? a_drop.damage : 0.0f, player);
				}
			} else {
				a_target->DoDamage(a_drop.damage, player, false);  // the hidden spell is missing: damage only
			}
			if (!a_target->IsDead() && !a_target->IsInCombat()) {
				a_target->StartCombat(player);
			}
			const float after = a_target->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
			// No separate stagger: the stone's own collision knocks the target over (an extra AIProcess::KnockExplosion
			// push changed nothing at any strength, tested 2026-10-19).
			if (const float xp = Settings::Get().fallingStoneSkillXP; xp > 0.0f && !Settings::Get().noSkills) {
				player->AddSkillExperience(RE::ActorValue::kConjuration, xp);
			}
			logger::info("[stone] damage cast on {:08X}: {:.0f} asked, health {:.1f} -> {:.1f} (read at once; the engine applies it a moment later), in combat {}", a_target->GetFormID(),
				a_drop.damage, before, after, a_target->IsInCombat());
		}

		// True when the drop is finished and its stone has been deleted.
		bool Step(Drop& d)
		{
			const double now = Portals::Now();
			if (d.phase == Phase::kOpening) {
				return now - d.since >= kOpenTime && !PlaceStone(d);
			}
			auto  rockPtr = d.rock.get();
			auto* rock = rockPtr.get();
			if (!rock) {
				return true;
			}
			if (d.phase == Phase::kLoading) {
				if (rock->Get3D()) {
					rock->SetMotionType(RE::hkpMotion::MotionType::kKeyframed, true);
					logger::info("[stone] stone {:08X} 3D loaded after {:.2f}s: held", rock->GetFormID(), now - d.since);
					d.phase = Phase::kHeld;
					d.since = now;
				} else if (now - d.since > kLoadTimeout) {
					logger::warn("[stone] the stone's 3D never loaded; dropped");
					Delete(rock);
					return true;
				}
				return false;
			}
			if (d.phase == Phase::kHeld) {
				if (now - d.since >= kHoldTime) {
					rock->SetMotionType(RE::hkpMotion::MotionType::kDynamic, true);
					logger::info("[stone] stone {:08X} released", rock->GetFormID());
					d.phase = Phase::kFalling;
					d.since = now;
				}
				return false;
			}

			// Falling.
			auto  targetPtr = d.target.get();
			auto* target = targetPtr ? targetPtr->As<RE::Actor>() : nullptr;
			Vec3       c{};
			const bool fromBody = StoneCenter(rock, c);
			if (!d.hit && rock->Get3D() && Alive(target)) {
				const Vec3  feet = ToVec(target->GetPosition());
				const float dx = c.x - feet.x, dy = c.y - feet.y;
				if (c.z <= feet.z + target->GetHeight() + kHeadMargin && c.z >= feet.z - 20.0f && dx * dx + dy * dy <= kHitRadius * kHitRadius) {
					logger::info("[stone] stone {:08X} reached the target after {:.2f}s (stone z {:.0f}, horizontal {:.0f})", rock->GetFormID(), now - d.since, c.z, std::sqrt(dx * dx + dy * dy));
					Strike(d, target);
				}
			}
			if (d.hit && !d.alarmDone && Alive(target)) {
				TryAlarm(d, target);
			}
			if (d.hit && d.alarmDone && !d.damaged && now >= d.damageAt) {
				if (Alive(target)) {
					ApplyDamage(d, target);
				} else {
					d.damaged = true;
				}
			}
			if (target && rock->Get3D() && now - d.lastLog >= 0.2) {
				d.lastLog = now;
				const Vec3 feet = ToVec(target->GetPosition());
				logger::info("[stone] t+{:.2f}s: stone z {:.0f} ({}; node z {:.0f}) (target feet z {:.0f}, head {:.0f}), horizontal {:.0f}, target health {:.1f}, in combat {}", now - d.since, c.z,
					fromBody ? "body" : "node", ToVec(rock->Get3D()->world.translate).z, feet.z, feet.z + target->GetHeight(),
					std::sqrt((c.x - feet.x) * (c.x - feet.x) + (c.y - feet.y) * (c.y - feet.y)), target->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth), target->IsInCombat());
			}
			const bool done = now - d.since > kMaxFall;
			if (d.hit ? now - d.hitAt > kRestTime : done) {
				if (!d.hit) {
					logger::info("[stone] the target was not under the stone: no damage");
				}
				Delete(rock);
				return true;
			}
			return false;
		}
	}

	void LoadForms()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		g_spell = dh->LookupForm<RE::SpellItem>(kSpellId, kPluginFile);
		g_effect = dh->LookupForm<RE::EffectSetting>(kEffectId, kPluginFile);
		g_strike = dh->LookupForm<RE::SpellItem>(kStrikeId, kPluginFile);
		auto* rock = dh->LookupForm(kRockId, kPluginFile);
		g_rock = rock ? rock->As<RE::TESBoundObject>() : nullptr;
		if (g_spell && g_effect && g_rock) {
			logger::info("[stone] Falling Stone loaded (damage {:.0f}, strike spell {})", Magnitude(), g_strike != nullptr);
		} else {
			logger::warn("[stone] Falling Stone records are missing from {} (spell {}, effect {}, stone {})", kPluginFile, g_spell != nullptr, g_effect != nullptr, g_rock != nullptr);
			g_spell = nullptr;
			g_strike = nullptr;
			g_effect = nullptr;
			g_rock = nullptr;
		}
	}

	bool IsSpell(RE::FormID a_spell) { return g_spell && a_spell == g_spell->GetFormID(); }
	bool IsEffect(RE::FormID a_effect) { return g_effect && a_effect == g_effect->GetFormID(); }

	// The game's own dual-cast factor (fMagicDualCastingEffectivenessBase, 2.2 in vanilla), the number vanilla
	// applies to effects with Power Affects Magnitude. Falling Stone applies it itself because the damage is dealt
	// by a separate spell, not by the cast one.
	float DualFactor()
	{
		const auto* setting = RE::GameSettingCollection::GetSingleton()->GetSetting("fMagicDualCastingEffectivenessBase");
		return setting && setting->GetFloat() > 0.0f ? setting->GetFloat() : 2.2f;
	}

	namespace
	{
		// The last spell a hand of the player's was casting, and whether it was a dual cast, refreshed every frame
		// while a caster is busy. The game clears its dual-cast flags as soon as the cast is released: measured
		// 2026-11-19, a dual Firebolt read dual on both flags through charge and release (state 4), and 166 ms later,
		// in the cast event, both casters were idle and every flag read false. So the event asks this record instead.
		struct LastCast
		{
			RE::FormID                            spell{ 0 };
			bool                                  dual{ false };
			std::chrono::steady_clock::time_point at{};
		};
		std::mutex g_lastCastLock;  // written on the main thread, read from the event threads
		LastCast   g_lastCast;
		constexpr auto kLastCastWindow = std::chrono::milliseconds(1500);  // release -> cast event / effect landing

		void TrackCasting()
		{
			auto* player = Player();
			if (!player) {
				return;
			}
			const bool process = player->IsDualCasting();
			for (const auto source : { RE::MagicSystem::CastingSource::kLeftHand, RE::MagicSystem::CastingSource::kRightHand }) {
				auto* caster = player->GetMagicCaster(source);
				if (!caster || !caster->currentSpell || caster->state.get() == RE::MagicCaster::State::kNone) {
					continue;
				}
				std::scoped_lock lock(g_lastCastLock);
				g_lastCast = { caster->currentSpell->GetFormID(), process || caster->GetIsDualCasting(), std::chrono::steady_clock::now() };
				return;
			}
		}
	}

	bool WasDualCast(RE::FormID a_spell)
	{
		LastCast last;
		{
			std::scoped_lock lock(g_lastCastLock);
			last = g_lastCast;
		}
		const auto age = std::chrono::steady_clock::now() - last.at;
		const bool recent = last.spell == a_spell && age <= kLastCastWindow;
		logger::info("[dualcast] spell {:08X}: {} (last busy caster: spell {:08X}, dual {}, {} ms ago)", a_spell, recent && last.dual ? "dual cast" : "single cast",
			last.spell, last.dual, std::chrono::duration_cast<std::chrono::milliseconds>(age).count());
		return recent && last.dual;
	}

	void OnCast(bool a_dual)
	{
		const double now = Portals::Now();
		logger::info("[stone] cast{}", a_dual ? " (dual cast)" : "");
		std::erase_if(g_early, [&](double t) { return now - t > 1.0; });
		if (!g_early.empty()) {  // its bolt landed before this event arrived: its drop is already falling
			g_early.erase(g_early.begin());
			if (a_dual) {
				for (auto it = g_drops.rbegin(); it != g_drops.rend(); ++it) {
					if (!it->damaged && !it->dual) {
						it->dual = true;
						it->damage *= DualFactor();
						logger::info("[stone] landing came before the cast event: damage raised to {:.0f} (dual cast)", it->damage);
						break;
					}
				}
			}
			return;
		}
		g_pending.push_back({ now + kMissWindow, a_dual });
	}

	void OnLanded(RE::ObjectRefHandle a_target)
	{
		if (!g_rock) {
			return;
		}
		bool dual = false;
		if (!g_pending.empty()) {
			dual = g_pending.front().dual;
			g_pending.erase(g_pending.begin());
		} else {
			g_early.push_back(Portals::Now());
		}
		auto  ref = a_target.get();
		auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
		if (Alive(actor)) {
			Spawn(actor, dual);
		}
	}

	void OnFrame()
	{
		TrackCasting();
		const double now = Portals::Now();
		while (!g_pending.empty() && now >= g_pending.front().deadline) {
			g_pending.erase(g_pending.begin());
			Refund();
		}
		std::erase_if(g_drops, [](Drop& d) { return Step(d); });
	}

	void Reset()
	{
		g_drops.clear();
		g_pending.clear();
		g_early.clear();
	}
}
