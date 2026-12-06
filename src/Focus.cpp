#include "Focus.h"

#include "Fx.h"
#include "Portals.h"
#include "Ray.h"
#include "Settings.h"

#include <mutex>

namespace ps::Focus
{
	using portal::Vec3;
	using Ray::ToNi;
	using Ray::ToVec;

	namespace
	{
		constexpr auto       kPluginFile = "PortalSpheres.esp"sv;
		constexpr RE::FormID kGhostId = 0x833;                     // ACTI PS_PortalSphereGhost (purple)
		constexpr RE::FormID kPortalSpellId[2] = { 0x800, 0x801 };  // SPEL Blue / Orange Portal: their cost is the placement cost
		constexpr RE::FormID kRuneSpellId[4] = { 0x859, 0x85A, 0x86E, 0x86F };  // SPEL Blue / Orange Rune, Portal Trap: Mouth / Tail: aim mode too (colour = index % 2)
		// The Slow Time shout's own screen effect (VoiceSlowTimeEffect's magicImodScript properties).
		constexpr RE::FormID kImodIntro = 0x0486F7;
		constexpr RE::FormID kImodStatic = 0x0486F4;
		constexpr RE::FormID kImodOutro = 0x0440D4;

		constexpr float kMinDistance = 120.0f;  // units from the camera
		constexpr float kWheelStep = 1.12f;
		constexpr float kKeyRate = 2.5f;  // holding W / S: the distance grows / shrinks by this factor per real second
		// Mouse button codes in ButtonEvent::idCode (device kMouse), keyboard DirectInput scan codes.
		constexpr std::uint32_t kMouseLeft = 0, kMouseRight = 1, kWheelUp = 8, kWheelDown = 9;
		constexpr std::uint32_t kKeyEsc = 0x01, kKeyR = 0x13, kKeyW = 0x11, kKeyS = 0x1F;

		// The keyboard key bound to Shout in the player's own controls (Z by default). Focus tests the shout key by
		// this key code (2026-12-03): with Focus's controls locked, the press arrives without its "Shout" event name,
		// so Z never closed Focus (Esc did: it is tested by key).
		std::uint32_t ShoutKey()
		{
			auto* cm = RE::ControlMap::GetSingleton();
			auto* ue = RE::UserEvents::GetSingleton();
			return cm && ue ? cm->GetMappedKey(ue->shout, RE::INPUT_DEVICE::kKeyboard) : RE::ControlMap::kInvalid;
		}

		// Everything Focus switches off; looking (and the console) stay on. Sneaking stays on too: switching that
		// control off makes the engine stand the player up (as DisablePlayerControls does), and Focus is for sneaking.
		constexpr auto kLockedControls = static_cast<RE::UserEvents::USER_EVENT_FLAG>(
			static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kMovement) | static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kActivate) |
			static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kMenu) | static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kPOVSwitch) |
			static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kFighting) |
			static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kMainFour) | static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kWheelZoom) |
			static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kJumping) | static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kVATS));

		enum class Facing
		{
			kTowardMe,
			kUp,    // a floor portal: you come out going up
			kDown,  // a ceiling portal
			kWall,  // faces back toward you, level
			kCount
		};
		constexpr const char* kFacingName[] = { "toward you", "up (a floor portal)", "down (a ceiling portal)", "level, toward you (a wall portal)" };

		enum class Action
		{
			kBlue,
			kOrange,
			kNearer,
			kFurther,
			kFacing,
			kClose
		};

		struct State
		{
			bool                active{ false };
			float               prevMult{ 1.0f };
			std::uint32_t       disabledControls{ 0 };
			RE::ObjectRefHandle ghost;
			float               distance{ 350.0f };
			Facing              facing{ Facing::kTowardMe };
			double              elapsed{ 0.0 };  // real seconds
			bool                placed[2]{};
			Vec3                center;
			Vec3                normal;  // facing of the placement
			bool                valid{ false };
			int                 passed{ 0 };  // thin barriers the ghost is behind (for the log)
			RE::ActorHandle     target;       // the NPC the crosshair is on; a portal placed now sends it through
			int                 multLogFrames{ 0 };
		};
		State g;

		// Aim mode (Steady Hand style): while a Blue/Orange Portal spell is held charged, time slows and a
		// ghost shows where the bolt will open; releasing fires it and time returns. Vanilla analogue:
		// the Archery perk Steady Hand (BowSpeedBonus slows time while the bow is zoomed in).
		struct AimState
		{
			bool      active{ false };
			float     prevMult{ 1.0f };
			double    held{ 0.0 };  // real seconds the spell has been held
			Fx::Ghost ghost;
			int       lastState[2]{ -1, -1 };
			bool      lastValid{ true };
			RE::NiNode* lastParent{ nullptr };  // diagnostics only (compared, never dereferenced)
		};
		AimState g_aim;
		constexpr double kAimDelay = 0.2;  // real s of holding before time slows (a quick click just fires)

		RE::TESBoundObject*        g_ghostBase{ nullptr };
		RE::SpellItem*             g_portalSpell[2]{};
		RE::SpellItem*             g_runeSpell[4]{};
		RE::TESImageSpaceModifier* g_imod[3]{};  // intro, static, outro

		std::mutex          g_inputLock;
		std::vector<Action> g_input;
		// Whether each hand's attack button (Left / Right Attack/Block, whatever it is bound to) is held:
		// aim mode needs it, so an unnamed caster state can never slow time while a spell just sits in hand.
		std::atomic<bool> g_attackHeld[2]{};  // [0] left hand, [1] right hand (MagicSystem::CastingSource order)
		// Focus: whether W (or whatever Forward is bound to) / S (Back) is held. Movement is locked during Focus, so
		// these keys move the ghost instead, for as long as they are held (the wheel's alternative).
		std::atomic<bool> g_pushHeld{ false }, g_pullHeld{ false };

		class InputSink : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			static InputSink* Get()
			{
				static InputSink s;
				return &s;
			}

			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (!a_event) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto* ue = RE::UserEvents::GetSingleton();
				for (auto* e = *a_event; e; e = e->next) {
					if (auto* b = e->AsButtonEvent()) {
						const auto& ev = b->QUserEvent();
						if (ev == ue->leftAttack) g_attackHeld[0] = b->IsPressed();
						else if (ev == ue->rightAttack) g_attackHeld[1] = b->IsPressed();
					}
				}
				if (!g.active && !g_aim.active) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto& shout = ue->shout;
				// The look handler turns the camera on slowed game time (in game: aiming was useless at
				// x0.1). This sink is prepended, so it sees mouse moves before PlayerControls: scale them
				// by 1 / multiplier and the view turns at real-time speed (times FocusLookSpeed).
				const float mult = RE::BSTimer::QGlobalTimeMultiplier();
				const float boost = mult > 0.01f ? Settings::Get().focusLookSpeed / mult : 1.0f;
				std::scoped_lock lock(g_inputLock);
				for (auto* e = *a_event; e; e = e->next) {
					if (e->GetEventType() == RE::INPUT_EVENT_TYPE::kMouseMove) {
						auto* m = static_cast<RE::MouseMoveEvent*>(e);
						m->mouseInputX = static_cast<std::int32_t>(std::lround(m->mouseInputX * boost));
						m->mouseInputY = static_cast<std::int32_t>(std::lround(m->mouseInputY * boost));
						continue;
					}
					if (!g.active) {
						continue;  // aim mode only needs the look boost; clicks belong to the game
					}
					auto* b = e->AsButtonEvent();
					if (!b) {
						continue;
					}
					const auto code = b->GetIDCode();
					if (b->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
						const auto& ev = b->QUserEvent();
						if (code == kKeyW || ev == ue->forward) g_pushHeld = b->IsPressed();
						else if (code == kKeyS || ev == ue->back) g_pullHeld = b->IsPressed();
					}
					if (!b->IsDown()) {
						continue;
					}
					if (b->GetDevice() == RE::INPUT_DEVICE::kMouse) {
						if (code == kMouseLeft) g_input.push_back(Action::kBlue);
						else if (code == kMouseRight) g_input.push_back(Action::kOrange);
						else if (code == kWheelUp) g_input.push_back(Action::kFurther);
						else if (code == kWheelDown) g_input.push_back(Action::kNearer);
					} else if (b->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
						if (code == kKeyEsc) g_input.push_back(Action::kClose);
						else if (code == kKeyR) g_input.push_back(Action::kFacing);
						else if (code == ShoutKey() || b->QUserEvent() == shout) {
								logger::info("[focus] shout key {:#x} (event '{}'): close", code, b->QUserEvent().c_str());
								g_input.push_back(Action::kClose);
							}
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		RE::PlayerCharacter* Player() { return RE::PlayerCharacter::GetSingleton(); }

		float Magicka() { return Player()->AsActorValueOwner()->GetActorValue(RE::ActorValue::kMagicka); }
		void  SpendMagicka(float a_amount)
		{
			if (a_amount > 0.0f) {
				Player()->AsActorValueOwner()->DamageActorValue(RE::ActorValue::kMagicka, a_amount);
			}
		}

		void SetTime(float a_mult) { RE::BSTimer::GetSingleton()->SetGlobalTimeMultiplier(a_mult, true); }

		void Exit(const char* a_reason)
		{
			if (!g.active) {
				return;
			}
			g.active = false;
			SetTime(g.prevMult > 0.0f ? g.prevMult : 1.0f);
			if (g.disabledControls) {
				RE::ControlMap::GetSingleton()->ToggleControls(static_cast<RE::UserEvents::USER_EVENT_FLAG>(g.disabledControls), true, false);
			}
			if (auto ghost = g.ghost.get()) {
				ghost->Disable();
				ghost->SetDelete(true);
			}
			if (g_imod[0]) RE::ImageSpaceModifierInstanceForm::Stop(g_imod[0]);
			if (g_imod[1]) RE::ImageSpaceModifierInstanceForm::Stop(g_imod[1]);
			if (g_imod[2]) RE::ImageSpaceModifierInstanceForm::Trigger(g_imod[2], 1.0f, nullptr);
			{
				std::scoped_lock lock(g_inputLock);
				g_input.clear();
			}
			g_pushHeld = false;
			g_pullHeld = false;
			logger::info("[focus] closed ({}) after {:.1f} s real; time multiplier restored to {:.2f}", a_reason, g.elapsed, g.prevMult);
			g = State{};
		}

		void Aim();

		void EndAim(const char* a_reason)
		{
			if (!g_aim.active) {
				g_aim.held = 0.0;
				return;
			}
			SetTime(g_aim.prevMult > 0.0f ? g_aim.prevMult : 1.0f);
			g_aim.ghost.Hide();
			g_aim.active = false;
			g_aim.held = 0.0;
			logger::info("[aim] ended ({}); time multiplier restored to {:.2f}", a_reason, g_aim.prevMult);
		}

		// Which portal (or rune) colour the player is holding charged, if any.
		struct Held
		{
			Color color;
			bool  rune;
		};

		std::optional<Held> HeldPortal()
		{
			auto* player = Player();
			for (const auto src : { RE::MagicSystem::CastingSource::kLeftHand, RE::MagicSystem::CastingSource::kRightHand }) {
				auto* caster = player->GetMagicCaster(src);
				if (!caster || !caster->currentSpell) {
					continue;
				}
				const int  hand = static_cast<int>(src);
				const auto state = caster->state.get();
				if (Settings::Get().debug && static_cast<int>(state) != g_aim.lastState[hand]) {
					g_aim.lastState[hand] = static_cast<int>(state);
					logger::info("[aim] hand {} caster state {} spell {:08X}", hand, static_cast<int>(state), caster->currentSpell->GetFormID());
				}
				using S = RE::MagicCaster::State;
				const bool holding = g_attackHeld[hand] && (state == S::kUnk01 || state == S::kUnk02 || state == S::kReady || state == S::kUnk04 || state == S::kCharging);
				for (int i = 0; i < 2; ++i) {
					if (holding && caster->currentSpell == g_portalSpell[i]) {
						return Held{ static_cast<Color>(i), false };
					}
					if (holding && ((g_runeSpell[i] && caster->currentSpell == g_runeSpell[i]) || (g_runeSpell[i + 2] && caster->currentSpell == g_runeSpell[i + 2]))) {
						return Held{ static_cast<Color>(i), true };
					}
				}
			}
			return std::nullopt;
		}

		void UpdateAim(float a_real)
		{
			const auto& st = Settings::Get();
			auto*       player = Player();
			if (!st.aimSlowTime || g.active || player->IsDead()) {
				EndAim("off");
				return;
			}
			const auto held = HeldPortal();
			if (!held) {
				EndAim("released");
				return;
			}
			g_aim.held += a_real;
			if (!g_aim.active && g_aim.held >= kAimDelay) {
				g_aim.active = true;
				g_aim.prevMult = RE::BSTimer::QGlobalTimeMultiplier();
				SetTime(st.aimTimeScale);
				logger::info("[aim] {} {} held: time x{:.2f}", ColorName(held->color), held->rune ? "rune" : "portal", st.aimTimeScale);
			}
			if (!g_aim.active) {
				return;
			}
			if (std::abs(RE::BSTimer::QGlobalTimeMultiplierTarget() - st.aimTimeScale) > 0.001f) {
				SetTime(st.aimTimeScale);
			}
			// Where the bolt will open: the first surface along the crosshair within the bolt's range,
			// else open air at the end of its range (the same rules as Portals::HandleBolt).
			Vec3 cam, dir;
			if (!Ray::Camera(cam, dir)) {
				return;
			}
			const float r = st.SphereRadiusUnits();
			const float range = st.MaxRangeUnits();
			const auto  hit = Ray::Cast(player->GetParentCell(), cam, cam + dir * range, player, RE::COL_LAYER::kLOS);
			// A rune needs a surface (Runes::HandleProjectile): where the cast would fail, show nothing.
			const bool valid = !held->rune || (hit.hit && !(hit.ref && hit.ref->As<RE::Actor>()));
			if (valid != g_aim.lastValid) {  // diagnostics: the rune preview did not come back in game
				g_aim.lastValid = valid;
				auto  gref = g_aim.ghost.Ref();
				auto* node = gref ? gref->Get3D() : nullptr;
				logger::info("[aim] preview {}: ray {} ref {:08X} at {:.0f} units; ghost ref {:08X} 3D {} culled {} disabled {}", valid ? "VALID" : "none",
					hit.hit ? "hit" : "miss", hit.ref ? hit.ref->GetFormID() : 0, hit.hit ? portal::Length(hit.point - cam) : 0.0f,
					gref ? gref->GetFormID() : 0, node != nullptr, node ? node->GetAppCulled() : false, gref ? gref->IsDisabled() : false);
			}
			if (!valid) {
				g_aim.ghost.Conceal(cam);
				return;
			}
			Vec3 center = cam + dir * range;
			if (hit.hit) {
				center = hit.point + portal::PlacementFacing(true, hit.normal, hit.point, cam) * r;
			}
			g_aim.ghost.Show(Fx::Kind::kPurple, center, 1.0f);
			// Diagnostics: interiors file each object under a room (roombound) node; in game the rune
			// preview vanished at a doorway and never came back, outside it was fine.
			if (auto gref = g_aim.ghost.Ref()) {
				auto* node = gref->Get3D();
				auto* parent = node ? node->parent : nullptr;
				if (parent != g_aim.lastParent) {
					g_aim.lastParent = parent;
					logger::info("[aim] preview node now under '{}' (3D {}, culled {}) at ({:.0f}, {:.0f}, {:.0f})", parent ? parent->name.c_str() : "<none>",
						node != nullptr, node ? node->GetAppCulled() : false, center.x, center.y, center.z);
				}
			}
		}

		void Enter()
		{
			auto* player = Player();
			if (!g_ghostBase || player->IsDead()) {
				return;
			}
			if (Magicka() < 1.0f) {
				RE::SendHUDMessage::ShowHUDMessage("You don't have enough Magicka to focus.");
				return;
			}
			const auto& st = Settings::Get();
			g = State{};
			g.active = true;
			g.prevMult = RE::BSTimer::QGlobalTimeMultiplier();
			g.distance = st.FocusStartDistanceUnits();

			// Only switch off controls that are on now, and give back exactly those.
			auto*       cm = RE::ControlMap::GetSingleton();
			const auto  enabled = cm->GetRuntimeData().enabledControls.underlying();
			g.disabledControls = enabled & static_cast<std::uint32_t>(kLockedControls);
			cm->ToggleControls(static_cast<RE::UserEvents::USER_EVENT_FLAG>(g.disabledControls), false, false);

			SetTime(st.focusTimeScale);
			g.multLogFrames = 3;
			// Straight to the steady grey look. Not the shout's intro (MAGSlowTimeIntroImod): it is a flash (brightness
			// +1.5, contrast +0.5, blur 3) meant to fade in a fraction of a second, but screen effects run on game time,
			// and at x0.1 it blinded for seconds outdoors in daylight (in game, Nov 18).
			if (g_imod[1]) {
				RE::ImageSpaceModifierInstanceForm::Trigger(g_imod[1], 1.0f, nullptr);
			}
			if (auto ghost = player->PlaceObjectAtMe(g_ghostBase, false)) {
				ghost->SetScale(st.visualScale);
				g.ghost = ghost->CreateRefHandle();
				Aim();  // move it out in front before its 3D loads, so it never appears around the player
			}
			g_pushHeld = false;  // a key held from before Focus opened doesn't count until pressed again
			g_pullHeld = false;
			RE::SendHUDMessage::ShowHUDMessage("Portal Focus: left click blue, right click orange, W/S or wheel further/nearer, R facing. Shout or Esc when done.");
			logger::info("[focus] open: time x{:.2f} (was {:.2f}), controls off {:08X} (of enabled {:08X}), magicka {:.0f}", st.focusTimeScale, g.prevMult,
				g.disabledControls, enabled, Magicka());
		}

		// The wheel can push the ghost through a thin barrier (a portcullis, bars, a grate, a door): in
		// game it stuck on the Bleak Falls Barrow portcullis however far it was scrolled. A surface is a
		// thin barrier when a ray cast back toward the camera from kMaxBarrier behind it meets its far
		// face. A thick wall or solid rock never qualifies: from inside a solid the ray finds nothing,
		// or only the front face itself (thickness ~0), so the ghost still snaps onto it as before.
		constexpr float kMaxBarrier = 64.0f;  // units (~0.9 m)
		constexpr float kMinBarrier = 2.0f;   // units: thinner is a single sheet (a cave wall) seen from behind
		constexpr int   kMaxBarriers = 3;

		bool FarSide(RE::TESObjectCELL* a_cell, const Vec3& a_front, const Vec3& a_dir, RE::Actor* a_player, Vec3& a_far)
		{
			const auto back = Ray::Cast(a_cell, a_front + a_dir * kMaxBarrier, a_front - a_dir, a_player, RE::COL_LAYER::kLOS);
			if (!back.hit || portal::Dot(back.point - a_front, a_dir) < kMinBarrier) {
				return false;
			}
			a_far = back.point;
			return true;
		}

		// Where the ghost is this frame: along the crosshair, snapped onto the first surface in the way
		// (unless the wheel pushed it past that surface and the surface is a thin barrier).
		void Aim()
		{
			auto* player = Player();
			Vec3  cam, dir;
			g.valid = false;
			if (!Ray::Camera(cam, dir)) {
				return;
			}
			const auto& st = Settings::Get();
			const float r = st.SphereRadiusUnits();
			g.distance = std::clamp(g.distance, kMinDistance + r, st.MaxRangeUnits());
			const Vec3 aimAt = cam + dir * g.distance;
			auto*      cell = player->GetParentCell();
			Vec3       from = cam;
			Ray::Hit   hit;
			int        passed = 0;
			float      thickness = 0.0f;
			for (;;) {
				hit = Ray::Cast(cell, from, aimAt + dir * r, player, RE::COL_LAYER::kLOS);
				Vec3 farSide;
				// Through it only once the whole ghost fits behind it; until then it sits on the front.
				if (!hit.hit || passed >= kMaxBarriers || !FarSide(cell, hit.point, dir, player, farSide) || portal::Dot(farSide - cam, dir) + r > g.distance) {
					break;
				}
				thickness = portal::Dot(farSide - hit.point, dir);
				from = farSide + dir;
				++passed;
			}
			if (passed != g.passed) {
				g.passed = passed;
				logger::info("[focus] ghost {} {} barrier(s) (last {:.0f} units thick) at {:.0f} units", passed ? "past" : "back in front of", passed, thickness, g.distance);
			}
			g.target = {};
			if (hit.hit) {
				if (auto* actor = hit.ref ? hit.ref->As<RE::Actor>() : nullptr) {
					g.target = actor->GetHandle();
				}
				const Vec3 n = portal::PlacementFacing(true, hit.normal, hit.point, cam);
				g.center = hit.point + n * r;
				g.normal = n;
			} else {
				g.center = aimAt;
				switch (g.facing) {
				case Facing::kUp:
					g.normal = { 0.0f, 0.0f, 1.0f };
					break;
				case Facing::kDown:
					g.normal = { 0.0f, 0.0f, -1.0f };
					break;
				case Facing::kWall:
					g.normal = portal::Normalized(Vec3{ -dir.x, -dir.y, 0.0f }, { 0.0f, -1.0f, 0.0f });
					break;
				default:
					g.normal = portal::Normalized(cam - aimAt);
					break;
				}
			}
			g.valid = true;
			if (auto ghost = g.ghost.get()) {
				// SetPosition alone moves the reference but not its loaded 3D: in game the ghost's model
				// stayed where it was created, around the player. Push the move to the node too (as
				// Portals::HandleTransit does for projectiles).
				const auto pos = ToNi(g.center - Vec3{ 0.0f, 0.0f, Portals::kOrbHeight * st.visualScale });
				ghost->SetPosition(pos);
				ghost->Update3DPosition(true);
				if (auto* node = ghost->Get3D()) {
					node->local.translate = pos;
					RE::NiUpdateData ud{};
					node->Update(ud);
				}
			}
		}

		void PlacePortal(Color a_color)
		{
			if (!g.valid) {
				return;
			}
			auto*       spell = g_portalSpell[static_cast<int>(a_color)];
			const float cost = spell ? spell->CalculateMagickaCost(Player()) : 0.0f;
			if (Magicka() < cost) {
				RE::SendHUDMessage::ShowHUDMessage("You don't have enough Magicka to open a portal.");
				return;
			}
			SpendMagicka(cost);
			Portals::Get().PlaceAt(a_color, g.center, g.normal, "Portal Focus");
			if (auto target = g.target.get()) {
				Portals::Get().SendThrough(a_color, target.get(), Player());
			}
			g.placed[static_cast<int>(a_color)] = true;
			logger::info("[focus] placed {} for {:.0f} magicka", ColorName(a_color), cost);
			if (Settings::Get().focusExitAfterBoth && g.placed[0] && g.placed[1]) {
				Exit("both placed");
			}
		}
	}

	void LoadForms()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		auto* ghost = dh->LookupForm(kGhostId, kPluginFile);
		g_ghostBase = ghost ? ghost->As<RE::TESBoundObject>() : nullptr;
		for (int i = 0; i < 2; ++i) {
			g_portalSpell[i] = dh->LookupForm<RE::SpellItem>(kPortalSpellId[i], kPluginFile);
			g_runeSpell[i] = dh->LookupForm<RE::SpellItem>(kRuneSpellId[i], kPluginFile);
			g_runeSpell[i + 2] = dh->LookupForm<RE::SpellItem>(kRuneSpellId[i + 2], kPluginFile);
		}
		const RE::FormID imods[3] = { kImodIntro, kImodStatic, kImodOutro };
		for (int i = 0; i < 3; ++i) {
			g_imod[i] = RE::TESForm::LookupByID<RE::TESImageSpaceModifier>(imods[i]);
		}
		logger::info("[focus] forms: ghost {}, spells {}/{}, slow-time screen effects {}/{}/{}", g_ghostBase != nullptr, g_portalSpell[0] != nullptr,
			g_portalSpell[1] != nullptr, g_imod[0] != nullptr, g_imod[1] != nullptr, g_imod[2] != nullptr);
	}

	void Install()
	{
		if (auto* idm = RE::BSInputDeviceManager::GetSingleton()) {
			idm->PrependEventSink<RE::InputEvent*>(InputSink::Get());  // before PlayerControls: see the look boost
		}
	}

	bool Active() { return g.active; }

	void Toggle()
	{
		if (g.active) {
			Exit("power cast again");
		} else {
			Enter();
		}
	}

	void Cancel(const char* a_reason)
	{
		Exit(a_reason);
		EndAim(a_reason);
	}

	void OnFrame()
	{
		UpdateAim(std::clamp(RE::BSTimer::GetSingleton()->realTimeDelta, 0.0f, 0.25f));
		if (!g.active) {
			return;
		}
		auto*       player = Player();
		const auto& st = Settings::Get();
		if (player->IsDead()) {
			Exit("player died");
			return;
		}
		auto*       timer = RE::BSTimer::GetSingleton();
		const float real = std::clamp(timer->realTimeDelta, 0.0f, 0.25f);
		if (RE::UI::GetSingleton()->GameIsPaused()) {
			return;  // console or a pausing menu: the clock and the drain wait
		}
		g.elapsed += real;

		// Keep the multiplier where we set it (and log what the engine really did, first frames only).
		const float mult = RE::BSTimer::QGlobalTimeMultiplier();
		if (g.multLogFrames > 0) {
			--g.multLogFrames;
			logger::info("[focus] time multiplier now {:.3f}, target {:.3f}", mult, RE::BSTimer::QGlobalTimeMultiplierTarget());
		}
		if (std::abs(RE::BSTimer::QGlobalTimeMultiplierTarget() - st.focusTimeScale) > 0.001f) {
			SetTime(st.focusTimeScale);
		}

		SpendMagicka(st.focusMagickaPerSecond * real);
		if (Magicka() <= 0.5f && st.focusMagickaPerSecond > 0.0f) {
			RE::SendHUDMessage::ShowHUDMessage("Your focus breaks: out of Magicka.");
			Exit("out of magicka");
			return;
		}
		if (g.elapsed >= st.focusMaxSeconds) {
			Exit("time limit");
			return;
		}

		std::vector<Action> actions;
		{
			std::scoped_lock lock(g_inputLock);
			actions.swap(g_input);
		}
		for (const auto a : actions) {
			switch (a) {
			case Action::kFurther:
				g.distance *= kWheelStep;
				break;
			case Action::kNearer:
				g.distance /= kWheelStep;
				break;
			case Action::kFacing:
				g.facing = static_cast<Facing>((static_cast<int>(g.facing) + 1) % static_cast<int>(Facing::kCount));
				RE::SendHUDMessage::ShowHUDMessage(std::format("Open-air portals face {}.", kFacingName[static_cast<int>(g.facing)]).c_str());
				break;
			default:
				break;
			}
		}
		if (g_pushHeld != g_pullHeld) {
			const float step = std::pow(kKeyRate, real);
			g.distance = g_pushHeld ? g.distance * step : g.distance / step;
		}
		Aim();
		for (const auto a : actions) {
			if (!g.active) {
				break;
			}
			switch (a) {
			case Action::kBlue:
				PlacePortal(Color::kBlue);
				break;
			case Action::kOrange:
				PlacePortal(Color::kOrange);
				break;
			case Action::kClose:
				Exit("closed by the player");
				break;
			default:
				break;
			}
		}
	}
}
