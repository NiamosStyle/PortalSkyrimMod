#pragma once

namespace ps
{
	// Values from Data/SKSE/Plugins/PortalSpheres.ini. Distances in the INI are metres; the
	// *Units accessors convert to game units (1 m ~= 70 units).
	//
	// Threading: read and written on the main thread only. The settings menu edits its own copy
	// and hands it over through an SKSE task (see Menu.cpp).
	struct Settings
	{
		static constexpr float kUnitsPerMeter = 70.0f;

		// Tuning
		float maxExitSpeed{ 60.0f };    // m/s
		float reentryCooldown{ 0.5f };  // s
		float maxRange{ 60.0f };        // m
		float sphereRadius{ 1.63f };    // m (user's tested value, 2026-12-05)
		float visualScale{ 0.5f };     // reference scale applied to the sphere NIF (tuning knob)
		bool  debug{ false };
		bool  seeThroughDebug{ false };  // draw the rendered area and mark missing pixels on the balls, log the cameras once a second; live
		bool  seeThroughFog{ true };        // the picture gets the same fog as the real view (the engine adds fog after drawing, so pictures had none); live
		bool  seeThroughAlternate{ true };  // both balls on screen: one picture per frame, in turn (the second picture of a frame can lose objects); live
		bool  seeThroughTunnel{ false };  // the other portal, seen in a portal, is a see-through ball too (it shows your previous frame: a tunnel); live
		bool  seeThrough{ true };      // portals show the view from the other side (a second world render); read at load (restart)
		float seeThroughBend{ 0.2f };  // 0 = a flat window, 1 = full glass-ball refraction; live
		// Shimmer in the see-through picture (a heat-haze ripple, 2026-11-28); all live
		float shimmerStrength{ 0.0f };    // how far the picture is pushed, as a fraction of the ball's size; 0 = off
		float shimmerSpeed{ 0.0f };        // how fast the ripple moves
		float shimmerSize{ 1.0f };         // ripples across the ball (more = finer)
		float shimmerClearCentre{ 0.0f };  // 0 = even everywhere, 1 = still in the middle, strongest at the rim
		float shimmerFringe{ 0.99f };       // red and blue pulled apart along the ripple (a faint colour fringe); 0 = none
		float seeThroughGlint{ 0.04f };    // the painted glass glint on a see-through ball (was 1.2: read as sun glare); 0.04 (user's tested value, 2026-12-05); live
		float seeThroughSunGlint{ 1.2f };  // the REAL sun's glint: on the brightest vanilla day (SkyrimClear); x the weather's sun glare vs that day, none at night / indoors; 0 = off; live
		bool  portalCircles{ false };  // main portals use the disc meshes (circle) instead of the spheres; read at load (restart)
		// No skill interaction (user, 2026-12-15): the skill-XP hooks (UseSkill, AddSkillExperience) are not installed
		// and the mod grants no XP of its own, so nothing here can clash with a skill mod. Hooks: read at load (restart);
		// the grants check it live. The engine's own cast XP for the Conjuration spells is untouched.
		bool  noSkills{ false };

		// Who and what uses the spheres (the player always can, unless riding and skipMounted)
		bool affectNPCs{ true };
		bool photoMode{ false };  // for screenshots: nothing goes through; portals still place and render; live
		bool affectProjectiles{ true };

		// NPC skip rules (true = that kind of actor is NOT teleported)
		bool skipDead{ false };
		bool skipEssential{ true };
		bool skipFollowers{ true };
		bool skipParalyzed{ false };
		bool skipInScene{ true };
		bool skipMounted{ true };  // riders and mounts, including the player on a horse

		// Linked portals: the two spheres are one space seen from two places. Walk into A and you walk out of B
		// on the far side, still heading the same way, not turned. false = the old rule: leave B along its facing.
		bool linkedPortals{ true };

		// Optional exit behaviours (all off = the original flat-portal rule)
		bool  exitStraightOut{ false };  // leave straight out of B's facing at the entry speed
		float minOutwardSpeed{ 0.0f };   // m/s; 0 = off
		float noBounceTime{ 0.0f };      // s; 0 = off. Re-entering the sphere you just left does nothing for this long
		bool  floorCompass{ true };      // floor/ceiling pairs keep the compass heading (off = axes from the floor's tilt, v1 rule)

		// Long Fall Boots: percent of fall damage removed while worn (0..100). Pushed into the boots'
		// perk entry (Mod Falling Damage, Multiply Value) at load and on every change.
		float longFallReduction{ 99.0f };

		// Portal Focus (lesser power): slowed time while placing portals by hand
		float focusTimeScale{ 0.1f };         // global time multiplier while open (vanilla Slow Time: 0.3 .. 0.1)
		float focusMagickaPerSecond{ 0.0f };   // drained per REAL second while open (0 = none)
		float focusMaxSeconds{ 30.0f }; // REAL seconds before it closes on its own
		float focusStartDistance{ 5.0f };      // m: where the ghost sphere starts each time
		bool  focusExitAfterBoth{ true };     // close automatically once both colours were placed this time
		float focusLookSpeed{ 1.0f };          // camera turn speed while open, relative to normal (mouse input is scaled up to undo the slow time)
		bool  aimSlowTime{ true };             // holding a charged Blue/Orange Portal spell slows time and previews the landing (Steady Hand style)
		float aimTimeScale{ 0.3f };            // global time multiplier while aiming

		// Spot powers
		float reachRange{ 30.0f };         // m: Reach Through and Long Reach
		float runeRadius{ 0.75f };         // m: Blue/Orange Rune disc (touching it sends you)
		float hollowBodySkillXP{ 10.0f };  // Conjuration skill uses per hit passed through (the chance is the spell's magnitude)
		bool  immersiveRoleplay{ false };  // Hollow Body's spots stay on and the player counts as diseased (see Roleplay.h); live
		bool  survivalAllowsTravel{ true };  // Survival Mode on: Map Portal + Return to Anchor skip the fast-travel lock (Survival's AND quests'); live
		float fallingStoneSkillXP{ 41.0f };  // Conjuration skill uses when a Falling Stone lands on its target (= one vanilla Firebolt hit)

		// Fall kills: an NPC that went through a portal and dies from the fall trains the player's Conjuration
		// by fallKillXP + level * fallKillXPPerLevel skill uses (see FallKills.h). 0 + 0 = off.
		float fallKillXP{ 41.0f };  // = one vanilla Firebolt hit (41 skill points)
		float fallKillXPPerLevel{ 2.0f };

		// Ohniel, the falling wizard who carries every spell tome. true = skip the fall: in any game where he
		// has not fallen yet, his body comes out of a portal in front of the player once it is safe (see Ohniel.h).
		bool ohnielSkipFall{ false };

		// Reflection Ward (folded in from the ReflectionWard mod; its INI keys are unchanged, under [Ward])
		float wardRadius{ 1.0f };             // m; the vanilla ward dome (c_wardShield in WardBodyFX.nif) is ~1.0 m
		float wardCoverageAngle{ 90.0f };     // degrees from the facing direction; 90 = hemisphere
		float wardMagickaCostMult{ 1.0f };    // multiplies the spell's Magicka per second (1 = vanilla Steadfast Ward)
		float wardMagickaPerReflect{ 0.0f };  // extra Magicka per reflected projectile (0 = off)
		float wardSkillXPPerReflect{ 5.0f };  // Conjuration skill uses per reflected projectile
		float wardPortalScale{ 1.0f };        // size of the portal circle shown in front of the ward (visual only)
		float wardStrengthBase{ 60.0f };      // ward strength = base + perSkill x Conjuration: the biggest single spell hit it stops
		float wardStrengthPerSkill{ 1.0f };   // (user, 2026-11-25: 60 + skill)
		bool  wardReflectSpells{ true };
		bool  wardReflectArrows{ true };
		bool  wardReflectNonHostile{ false };
		bool  wardPlaySound{ true };
		bool  wardEchoStreams{ true };            // streams, beams and breath are absorbed and cast back from an orange portal beside the attacker

		[[nodiscard]] float WardRadiusUnits() const { return wardRadius * kUnitsPerMeter; }
		[[nodiscard]] float FocusStartDistanceUnits() const { return focusStartDistance * kUnitsPerMeter; }
		[[nodiscard]] float ReachRangeUnits() const { return reachRange * kUnitsPerMeter; }
		[[nodiscard]] float RuneRadiusUnits() const { return runeRadius * kUnitsPerMeter; }

		[[nodiscard]] float MaxExitSpeedUnits() const { return maxExitSpeed * kUnitsPerMeter; }
		[[nodiscard]] float MaxRangeUnits() const { return maxRange * kUnitsPerMeter; }
		[[nodiscard]] float SphereRadiusUnits() const { return sphereRadius * kUnitsPerMeter; }
		[[nodiscard]] float MinOutwardSpeedUnits() const { return minOutwardSpeed * kUnitsPerMeter; }

		static Settings& Get();
		void             Load();
		bool             Save() const;  // rewrites the INI (comments regenerated)
		void             Sanitize();    // clamp every value into its valid range

		static constexpr auto kPath = "Data/SKSE/Plugins/PortalSpheres.ini";
	};
}
