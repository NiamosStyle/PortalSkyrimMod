#include "Settings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <span>

namespace ps
{
	Settings& Settings::Get()
	{
		static Settings s;
		return s;
	}

	namespace
	{
		std::string Trim(std::string s)
		{
			const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
			s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
			s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
			return s;
		}

		std::string Lower(std::string s)
		{
			std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		bool ParseBool(const std::string& a_value)
		{
			const auto v = Lower(a_value);
			return v == "true" || v == "1" || v == "yes" || v == "on";
		}

		// One table drives reading and writing, so the two can't drift apart.
		struct FloatKey
		{
			const char* key;
			float Settings::*field;
			const char* comment;
		};
		struct BoolKey
		{
			const char* key;
			bool Settings::*field;
			const char* comment;
		};

		constexpr FloatKey kTuning[] = {
			{ "MaxExitSpeed", &Settings::maxExitSpeed, "Fastest anything (player, NPC, arrow, spell) can leave a sphere, m/s." },
			{ "ReentryCooldown", &Settings::reentryCooldown, "Seconds before the same actor or projectile can use a sphere again." },
			{ "MaxRange", &Settings::maxRange, "How far the portal bolt flies before opening a sphere in open air, m. Overrides the ESP value." },
			{ "SphereRadius", &Settings::sphereRadius, "Sphere radius used for entry detection, m (0.9 = 1.8 m diameter)." },
			{ "VisualScale", &Settings::visualScale, "Size of the flame visual relative to the vanilla summon portal. Visual only." },
			{ "SeeThroughBend", &Settings::seeThroughBend, "How much a portal bends the view like a glass ball: 0 = a flat window, 1 = strong. Applies at once." },
			{ "ShimmerStrength", &Settings::shimmerStrength, "Shimmer in a portal's picture: how far the ripple pushes the view, as a fraction of the ball's size (0 = off, crystal clear). Applies at once." },
			{ "ShimmerSpeed", &Settings::shimmerSpeed, "How fast the shimmer moves. Applies at once." },
			{ "ShimmerSize", &Settings::shimmerSize, "How many shimmer ripples cross the ball (more = finer). Applies at once." },
			{ "ShimmerClearCentre", &Settings::shimmerClearCentre, "0 = the shimmer is even across the ball; 1 = still in the middle, strongest at the rim. Applies at once." },
			{ "ShimmerFringe", &Settings::shimmerFringe, "A faint colour fringe along the shimmer (red and blue pulled apart); 0 = none. Applies at once." },
			{ "SeeThroughGlint", &Settings::seeThroughGlint, "The glass glint high on a see-through ball (a painted highlight, not the real sun); 0 = none, 1.2 = the old bright spot. Applies at once." },
			{ "SeeThroughSunGlint", &Settings::seeThroughSunGlint, "The real sun's glint on a see-through ball: where the sun really is, as bright as the weather lets it shine; none at night, indoors or under heavy cloud. 0 = off. Applies at once." },
		};
		constexpr BoolKey kTuningBools[] = {
			{ "Debug", &Settings::debug, "DO NOT TOUCH UNLESS YOU KNOW WHAT YOU ARE DOING (bug testing). true = log placement, pairing, every teleport and velocity transform to SKSE/PortalSpheres.log" },
			{ "SeeThroughDebug", &Settings::seeThroughDebug,
				"DO NOT TOUCH UNLESS YOU KNOW WHAT YOU ARE DOING (bug testing). true = see-through diagnostics: a yellow frame around the area each ball's picture was rendered for, red where a ball looks outside that area, green where the picture has nothing drawn, and the cameras logged once a second to SKSE/PortalSpheres.log. Applies at once." },
			{ "SeeThroughAlternate", &Settings::seeThroughAlternate,
				"DO NOT TOUCH UNLESS YOU KNOW WHAT YOU ARE DOING (bug workaround: false brings the bug back). true = with both balls on screen, only one ball's picture is made per frame, in turn; the other shows its picture from the frame before. Fixes trees and ground going missing in one ball (docs/CULL-BUG.md) and halves the cost. Applies at once." },
			{ "SeeThroughFog", &Settings::seeThroughFog,
				"true = a portal's picture gets the same fog as the real view (distance haze, weather fog). Off = the picture is drawn without fog, as before. Needs Community Shaders: without it the picture is never fogged (the plain game's fog differs). Applies at once." },
			{ "SeeThroughTunnel", &Settings::seeThroughTunnel,
				"true = the other portal, seen inside a portal, is a see-through ball too and shows your previous frame, so two portals facing each other make a tunnel (each level lags one frame). Applies at once." },
			{ "NoSkills", &Settings::noSkills,
				"true = Portal Spheres leaves skills alone: it installs no skill-experience hooks and gives no skill experience of its own (fall kills, Falling Stone, Hollow Body, Reflection Ward). Use it if another skill or levelling mod clashes with Portal Spheres. Casting the spells still trains Conjuration as any spell does, and a spell the ward sends back can train Destruction or Archery. Takes effect after a restart." },
			{ "SeeThrough", &Settings::seeThrough,
				"true = you see the other side through an open portal (the world is drawn a second time from the other portal; costs framerate). Takes effect after a restart." },
			{ "PortalCircles", &Settings::portalCircles,
				"true = portals look like flat circles (dark disc + swirl) instead of glowing spheres. Takes effect after a restart." },
		};
		constexpr BoolKey kWho[] = {
			{ "AffectNPCs", &Settings::affectNPCs, "Other actors (enemies, animals, townsfolk) can use the spheres. The player always can." },
			{ "AffectProjectiles", &Settings::affectProjectiles, "Arrows and missile spells (Firebolt, Fireball...) pass through the spheres." },
			{ "PhotoMode", &Settings::photoMode, "For screenshots. true = nothing goes through the spheres (you, NPCs, arrows, spells): walk into one and stay inside it. Portals still open and show the other side. Applies at once." },
			{ "SkipDead", &Settings::skipDead, "Corpses are NOT teleported." },
			{ "SkipEssential", &Settings::skipEssential, "Essential actors are NOT teleported." },
			{ "SkipFollowers", &Settings::skipFollowers, "Followers / player teammates are NOT teleported." },
			{ "SkipParalyzed", &Settings::skipParalyzed, "Paralyzed actors are NOT teleported." },
			{ "SkipInScene", &Settings::skipInScene, "Actors in a scripted scene are NOT teleported." },
			{ "SkipMounted", &Settings::skipMounted, "Riders and mounts (including you on a horse) are NOT teleported." },
		};
		constexpr BoolKey kLinkBools[] = {
			{ "LinkedPortals", &Settings::linkedPortals,
				"true = the two spheres are one space seen from two places: walk into A and you walk out of B on the far side, still heading the same way (no turn), and the view in a sphere is the world around the other one seen from where you stand. false = the old rule: you leave B along the way it faces." },
		};
		constexpr BoolKey kExitBools[] = {
			{ "ExitStraightOut", &Settings::exitStraightOut,
				"true = always leave straight out of the exit sphere at your entry speed, whatever direction you entered from." },
			{ "FloorKeepsCompass", &Settings::floorCompass,
				"true = between floor/ceiling spheres you keep heading the same compass direction. false = v1 rule (turn depends on each floor's slight tilt)." },
		};
		constexpr FloatKey kExitFloats[] = {
			{ "MinOutwardSpeed", &Settings::minOutwardSpeed, "m/s. Guarantee at least this much speed away from the exit sphere (0 = off)." },
			{ "NoBounceTime", &Settings::noBounceTime,
				"Seconds. After leaving a sphere, walking back into that same sphere does nothing for this long (0 = off). Stops floor-to-floor loops." },
		};
		constexpr FloatKey kBoots[] = {
			{ "LongFallBootsReduction", &Settings::longFallReduction,
				"Percent of fall damage the Long Fall Boots remove while worn, player and NPCs (0-100; 75 = take a quarter)." },
		};
		constexpr FloatKey kFocus[] = {
			{ "FocusTimeScale", &Settings::focusTimeScale, "Speed of time while Portal Focus is open (0.1 = a tenth; the Slow Time shout uses 0.3 to 0.1)." },
			{ "FocusMagickaPerSecond", &Settings::focusMagickaPerSecond, "Magicka drained per real second while Portal Focus is open." },
			{ "FocusMaxSeconds", &Settings::focusMaxSeconds, "Real seconds before Portal Focus closes on its own." },
			{ "FocusStartDistance", &Settings::focusStartDistance, "m. Where the ghost sphere starts in front of you each time." },
			{ "AimTimeScale", &Settings::aimTimeScale, "Speed of time while you hold a charged portal spell (with AimSlowTime on)." },
			{ "FocusLookSpeed", &Settings::focusLookSpeed, "How fast the view turns while Portal Focus is open, relative to normal (1 = as usual, despite the slowed time)." },
		};
		constexpr BoolKey kFocusBools[] = {
			{ "AimSlowTime", &Settings::aimSlowTime,
				"true = holding a charged Blue or Orange Portal spell slows time and shows where the bolt will open, like the archery perk Steady Hand." },
			{ "FocusExitAfterBoth", &Settings::focusExitAfterBoth, "true = Portal Focus closes by itself once you have placed both colours." },
		};
		constexpr FloatKey kPowers[] = {
			{ "ReachRange", &Settings::reachRange, "m. How far Reach Through and Long Reach can reach." },
			{ "RuneRadius", &Settings::runeRadius, "m. Radius of the Blue and Orange Rune discs. Touching a disc sends you to the other one." },
			{ "HollowBodySkillXP", &Settings::hollowBodySkillXP,
				"Conjuration skill experience each time Hollow Body passes a hit through you (0 = none). Casting it gives none. The pass-through chance is the spell's own: 50%, 100% dual cast." },
			{ "FallingStoneSkillXP", &Settings::fallingStoneSkillXP,
				"Conjuration skill experience when a Falling Stone actually comes down on its target (0 = none). Casting it, or missing, gives none." },
		};
		constexpr BoolKey kPowersBools[] = {
			{ "ImmersiveRoleplay", &Settings::immersiveRoleplay,
				"true = you are turning into the Spot: Hollow Body's spots stay on you all the time, and people say you look sick (a hidden disease with no effect; cures can't remove it)." },
			{ "SurvivalAllowsTravel", &Settings::survivalAllowsTravel,
				"true = with Survival Mode on, Map Portal and Return to Anchor work even though fast travel is off. They then also ignore quests that lock fast travel: set false during such a quest. Without Survival Mode this does nothing. Applies at once." },
		};
		constexpr FloatKey kFallKills[] = {
			{ "FallKillXP", &Settings::fallKillXP,
				"Conjuration skill experience when an NPC that went through a portal dies from the fall (0 = none). Needs no killer: arrows, spells and blades don't count." },
			{ "FallKillXPPerLevel", &Settings::fallKillXPPerLevel, "Extra Conjuration experience per level of the NPC that died (a level 20 victim adds 40 at 2.0)." },
		};
		constexpr BoolKey kOhnielBools[] = {
			{ "SkipOhnielFall", &Settings::ohnielSkipFall,
				"true = skip the falling wizard's scene. In any game where it has not happened yet, his body (with every spell tome) comes out of a portal in front of you as soon as it is safe: not in combat, not during the Helgen intro. Use this if the fall never happens for you." },
		};
		constexpr FloatKey kWard[] = {
			{ "WardRadius", &Settings::wardRadius,
				"Radius of Reflection Ward's reflecting dome around your chest, m. 1.0 matches the vanilla ward (WardBodyFX.nif)." },
			{ "CoverageAngle", &Settings::wardCoverageAngle,
				"How far round the dome reaches, degrees from where you look. 90 = hemisphere (front half), 180 = full sphere." },
			{ "MagickaCostMult", &Settings::wardMagickaCostMult, "Multiplies the ward's Magicka per second. 1 = same as vanilla Steadfast Ward; 0 = free." },
			{ "MagickaPerReflect", &Settings::wardMagickaPerReflect, "Extra Magicka taken each time a projectile is reflected (0 = off)." },
			{ "SkillXPPerReflect", &Settings::wardSkillXPPerReflect, "Conjuration skill experience per reflected projectile (0 = none)." },
			{ "WardPortalScale", &Settings::wardPortalScale, "Size of the portal circle that hangs in front of you while the ward is up (visual only)." },
			{ "StrengthBase", &Settings::wardStrengthBase,
				"Ward strength = StrengthBase + StrengthPerSkill x Conjuration: the biggest single spell hit it stops; a stronger one breaks it (vanilla Steadfast Ward = 60). Takes effect on the next cast. The Magicka cost does not change with it." },
			{ "StrengthPerSkill", &Settings::wardStrengthPerSkill, "Ward strength added per point of Conjuration (see StrengthBase)." },
		};
		constexpr BoolKey kWardBools[] = {
			{ "ReflectSpells", &Settings::wardReflectSpells,
				"Reflect missile spells (Firebolt, Fireball, Ice Spike, Ice Spear... any 'Missile' projectile; beams like Lightning Bolt are not)." },
			{ "ReflectArrows", &Settings::wardReflectArrows, "Reflect arrows and crossbow bolts." },
			{ "ReflectNonHostile", &Settings::wardReflectNonHostile,
				"Also reflect projectiles from actors who are NOT hostile to you (e.g. a follower's stray arrow). Off = those pass through as usual." },
			{ "PlaySound", &Settings::wardPlaySound, "Play the vanilla ward deflect sound when a projectile is reflected." },
			{ "EchoStreams", &Settings::wardEchoStreams,
				"Streams, beams and breath (Flames, Sparks, Lightning Bolt, dragon breath) stop at the ward and come back out of an orange portal beside whoever cast them. Shouts are only blocked." },
		};
	}

	void Settings::Sanitize()
	{
		maxExitSpeed = std::clamp(maxExitSpeed, 0.0f, 500.0f);
		reentryCooldown = std::clamp(reentryCooldown, 0.0f, 10.0f);
		maxRange = std::clamp(maxRange, 1.0f, 500.0f);
		sphereRadius = std::clamp(sphereRadius, 0.1f, 10.0f);
		visualScale = std::clamp(visualScale, 0.05f, 10.0f);
		seeThroughBend = std::isnan(seeThroughBend) ? 0.2f : std::clamp(seeThroughBend, 0.0f, 1.0f);
		shimmerStrength = std::isnan(shimmerStrength) ? 0.0f : std::clamp(shimmerStrength, 0.0f, 0.3f);
		shimmerSpeed = std::isnan(shimmerSpeed) ? 0.0f : std::clamp(shimmerSpeed, 0.0f, 5.0f);
		shimmerSize = std::isnan(shimmerSize) ? 1.0f : std::clamp(shimmerSize, 1.0f, 30.0f);
		shimmerClearCentre = std::isnan(shimmerClearCentre) ? 0.0f : std::clamp(shimmerClearCentre, 0.0f, 1.0f);
		shimmerFringe = std::isnan(shimmerFringe) ? 0.99f : std::clamp(shimmerFringe, 0.0f, 1.0f);
		seeThroughGlint = std::isnan(seeThroughGlint) ? 0.04f : std::clamp(seeThroughGlint, 0.0f, 2.0f);
		seeThroughSunGlint = std::isnan(seeThroughSunGlint) ? 1.2f : std::clamp(seeThroughSunGlint, 0.0f, 3.0f);
		minOutwardSpeed = std::clamp(minOutwardSpeed, 0.0f, 100.0f);
		noBounceTime = std::clamp(noBounceTime, 0.0f, 30.0f);
		longFallReduction = std::isnan(longFallReduction) ? 99.0f : std::clamp(longFallReduction, 0.0f, 100.0f);
		focusTimeScale = std::isnan(focusTimeScale) ? 0.1f : std::clamp(focusTimeScale, 0.02f, 1.0f);
		focusMagickaPerSecond = std::clamp(focusMagickaPerSecond, 0.0f, 500.0f);
		focusMaxSeconds = std::clamp(focusMaxSeconds, 1.0f, 300.0f);
		focusStartDistance = std::clamp(focusStartDistance, 1.0f, 100.0f);
		aimTimeScale = std::isnan(aimTimeScale) ? 0.3f : std::clamp(aimTimeScale, 0.05f, 1.0f);
		focusLookSpeed = std::isnan(focusLookSpeed) ? 1.0f : std::clamp(focusLookSpeed, 0.1f, 5.0f);
		reachRange = std::clamp(reachRange, 2.0f, 200.0f);
		runeRadius = std::isnan(runeRadius) ? 0.75f : std::clamp(runeRadius, 0.3f, 3.0f);
		const auto fix = [](float& v, float lo, float hi, float def) { v = std::isfinite(v) ? std::clamp(v, lo, hi) : def; };
		fix(wardRadius, 0.3f, 5.0f, 1.0f);
		fix(wardCoverageAngle, 10.0f, 180.0f, 90.0f);
		fix(wardMagickaCostMult, 0.0f, 10.0f, 1.0f);
		fix(wardMagickaPerReflect, 0.0f, 500.0f, 0.0f);
		fix(wardSkillXPPerReflect, 0.0f, 100.0f, 5.0f);
		fix(wardPortalScale, 0.2f, 4.0f, 1.0f);
		fix(wardStrengthBase, 0.0f, 1000.0f, 60.0f);
		fix(wardStrengthPerSkill, 0.0f, 10.0f, 1.0f);
		fix(hollowBodySkillXP, 0.0f, 100.0f, 10.0f);
		fix(fallingStoneSkillXP, 0.0f, 500.0f, 41.0f);
		fix(fallKillXP, 0.0f, 500.0f, 41.0f);
		fix(fallKillXPPerLevel, 0.0f, 20.0f, 2.0f);
	}

	// Minimal key=value reader (sections ignored, ';' and '#' comments). Plain file I/O so it reads
	// through MO2's virtual filesystem like any other Data/ file.
	void Settings::Load()
	{
		std::ifstream in(kPath);
		if (!in) {
			logger::warn("{} not found; using defaults", kPath);
			return;
		}

		std::string line;
		while (std::getline(in, line)) {
			line = Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') {
				continue;
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const auto key = Lower(Trim(line.substr(0, eq)));
			auto       value = Trim(line.substr(eq + 1));
			if (const auto c = value.find_first_of(";#"); c != std::string::npos) {
				value = Trim(value.substr(0, c));
			}

			bool known = false;
			try {
				for (const auto& tbl : { std::span<const FloatKey>(kTuning), std::span<const FloatKey>(kExitFloats), std::span<const FloatKey>(kBoots),
						 std::span<const FloatKey>(kFocus), std::span<const FloatKey>(kPowers), std::span<const FloatKey>(kFallKills), std::span<const FloatKey>(kWard) }) {
					for (const auto& k : tbl) {
						if (key == Lower(k.key)) {
							this->*k.field = std::stof(value);
							known = true;
						}
					}
				}
				for (const auto& tbl : { std::span<const BoolKey>(kTuningBools), std::span<const BoolKey>(kWho), std::span<const BoolKey>(kLinkBools), std::span<const BoolKey>(kExitBools),
						 std::span<const BoolKey>(kFocusBools), std::span<const BoolKey>(kPowersBools), std::span<const BoolKey>(kOhnielBools), std::span<const BoolKey>(kWardBools) }) {
					for (const auto& k : tbl) {
						if (key == Lower(k.key)) {
							this->*k.field = ParseBool(value);
							known = true;
						}
					}
				}
			} catch (const std::exception&) {
				logger::warn("ini: bad value '{}' for '{}', keeping default", value, key);
				continue;
			}
			if (!known) {
				logger::warn("ini: unknown key '{}'", key);
			}
		}
		Sanitize();
	}

	// Rewrites the whole file from the key tables (the settings menu calls this after a change).
	bool Settings::Save() const
	{
		std::string out = "; Portal Spheres settings. Distances in metres (1 m ~= 70 game units).\n"
		                  "; Also editable in game: SKSE Menu Framework (F1) > Portal Spheres.\n\n[General]\n";
		const auto f = [&](const FloatKey& k) { out += std::format("; {}\n{} = {:g}\n", k.comment, k.key, this->*k.field); };
		const auto b = [&](const BoolKey& k) { out += std::format("; {}\n{} = {}\n", k.comment, k.key, (this->*k.field) ? "true" : "false"); };
		for (const auto& k : kTuning) f(k);
		for (const auto& k : kTuningBools) b(k);
		out += "\n[Who]\n";
		for (const auto& k : kWho) b(k);
		out += "\n[Link]\n";
		for (const auto& k : kLinkBools) b(k);
		out += "\n[Exit]\n; With these at their defaults, exits follow the original rule: your motion relative to the\n"
		       "; entry sphere is carried over to the exit sphere (a sideways entry leaves sideways).\n";
		for (const auto& k : kExitBools) b(k);
		for (const auto& k : kExitFloats) f(k);
		out += "\n[Boots]\n";
		for (const auto& k : kBoots) f(k);
		out += "\n[Focus]\n";
		for (const auto& k : kFocus) f(k);
		for (const auto& k : kFocusBools) b(k);
		out += "\n[Powers]\n";
		for (const auto& k : kPowers) f(k);
		for (const auto& k : kPowersBools) b(k);
		out += "\n[FallKills]\n";
		for (const auto& k : kFallKills) f(k);
		out += "\n[Ohniel]\n; The falling wizard who carries every spell tome.\n";
		for (const auto& k : kOhnielBools) b(k);
		out += "\n[Ward]\n; Reflection Ward (Conjuration). A portal circle in front of you sends spells and arrows back.\n";
		for (const auto& k : kWard) f(k);
		for (const auto& k : kWardBools) b(k);

		std::ofstream file(kPath, std::ios::trunc);
		if (!file) {
			logger::error("could not write {}", kPath);
			return false;
		}
		file << out;
		return static_cast<bool>(file);
	}
}
