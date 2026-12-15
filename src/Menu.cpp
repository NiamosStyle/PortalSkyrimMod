#include "Menu.h"

#include "Ohniel.h"
#include "Portals.h"
#include "Settings.h"
#include "View.h"

#include <SKSEMenuFramework.h>

namespace ps::Menu
{
	namespace
	{
		namespace ui = ImGuiMCP;

		// The menu draws on the render thread; the portal logic reads Settings on the main
		// thread. So the menu edits this copy and hands each change over as an SKSE task.
		Settings g_draft;

		void Commit(bool a_save)
		{
			SKSE::GetTaskInterface()->AddTask([draft = g_draft, a_save]() mutable {
				draft.Sanitize();
				Settings::Get() = draft;
				Portals::Get().ApplySettings();
				if (a_save) {
					Settings::Get().Save();
				}
			});
		}

		void Tooltip(const char* a_text) { ui::SetItemTooltip("%s", a_text); }

		void Check(const char* a_label, bool* a_value, const char* a_tooltip)
		{
			if (ui::Checkbox(a_label, a_value)) {
				Commit(true);
			}
			Tooltip(a_tooltip);
		}

		// Applied live while dragging, written to the INI when the drag ends.
		void Slider(const char* a_label, float* a_value, float a_min, float a_max, const char* a_format, const char* a_tooltip)
		{
			if (ui::SliderFloat(a_label, a_value, a_min, a_max, a_format)) {
				Commit(false);
			}
			if (ui::IsItemDeactivatedAfterEdit()) {
				Commit(true);
			}
			Tooltip(a_tooltip);
		}

		void __stdcall RenderBehaviour()
		{
			ui::SeparatorText("Who uses the spheres");
			Check("Affect NPCs", &g_draft.affectNPCs, "Enemies, animals and townsfolk can use the spheres. You always can.");
			Check("Affect projectiles", &g_draft.affectProjectiles, "Arrows and missile spells (Firebolt, Fireball...) pass through.");
			Check("Photo mode (nothing goes through)", &g_draft.photoMode, "For screenshots: you, NPCs, arrows and spells pass into the spheres without being sent anywhere. Portals still open and show the other side.");

			ui::SeparatorText("Don't teleport...");
			if (!g_draft.affectNPCs) {
				ui::TextDisabled("(NPCs are off, so these only matter when \"Affect NPCs\" is on)");
			}
			Check("Corpses", &g_draft.skipDead, "Dead bodies are left where they are.");
			Check("Essential actors", &g_draft.skipEssential, "Quest-essential NPCs are never teleported.");
			Check("Followers", &g_draft.skipFollowers, "Followers and other player teammates stay with you.");
			Check("Paralyzed actors", &g_draft.skipParalyzed, "Actors under paralysis are left alone.");
			Check("Actors in a scene", &g_draft.skipInScene, "NPCs in a scripted scene (quest dialogue, events) are left alone.");
			Check("Riders and mounts", &g_draft.skipMounted, "Riders, horses, and you while mounted.");
			ui::TextDisabled("Actors in a kill-move are always left alone.");

			ui::SeparatorText("How you come out");
			Check("Linked portals (one shared space)", &g_draft.linkedPortals,
				"The two spheres are one space seen from two places: walk into A and you walk out of B on the far side, still heading the same way, not turned. "
				"The view in a sphere is the world around the other sphere seen from where you stand. Off: the old rule, you leave B along the way it faces (the options below then apply).");
			ui::TextWrapped(
				"Your motion relative to the entry sphere carries over to the exit sphere: "
				"falling or running straight in launches you straight out, and walking across a sphere sideways brings "
				"you out moving sideways along the exit's surface.");
			Check("Floor & ceiling spheres keep your compass direction", &g_draft.floorCompass,
				"Between two floor (or ceiling) spheres you keep heading the same way: run north into one, leave the other still heading north. "
				"Off: the turn depends on each floor's slight tilt, which can look random.");
			Check("Always exit straight out", &g_draft.exitStraightOut,
				"Whatever direction you enter from, leave straight out of the exit sphere at your entry speed. "
				"Wall exits turn you to face out of the wall.");
			Slider("Minimum push out (m/s)", &g_draft.minOutwardSpeed, 0.0f, 30.0f, g_draft.minOutwardSpeed > 0.0f ? "%.1f" : "off",
				"Guarantee at least this much speed away from the exit sphere, keeping any sideways motion. 0 = off.");
			Slider("No-bounce time (s)", &g_draft.noBounceTime, 0.0f, 10.0f, g_draft.noBounceTime > 0.0f ? "%.1f" : "off",
				"After you leave a sphere, going back into that same sphere does nothing for this long. Stops floor-to-floor loops. 0 = off.");
		}

		void __stdcall RenderPowers()
		{
			ui::SeparatorText("Aiming portal spells");
			Check("Slow time while aiming", &g_draft.aimSlowTime,
				"Holding a charged Blue or Orange Portal spell slows time and shows where the bolt will open. Let go to fire. Like the archery perk Steady Hand.");
			Slider("Aiming time speed", &g_draft.aimTimeScale, 0.1f, 1.0f, "%.2f", "How fast time runs while you hold a portal spell. 0.30 = under a third.");

			ui::SeparatorText("Portal Focus");
			Slider("Focus Magicka per second", &g_draft.focusMagickaPerSecond, 0.0f, 50.0f, g_draft.focusMagickaPerSecond > 0.0f ? "%.1f" : "off",
				"Magicka drained each real second while Portal Focus is open. 0 = no drain. Placing a portal still costs its normal Magicka.");
			Slider("Focus time limit (s)", &g_draft.focusMaxSeconds, 5.0f, 120.0f, "%.0f", "Real seconds before Portal Focus closes on its own.");

			ui::SeparatorText("Reflection Ward");
			Check("Reflect spells", &g_draft.wardReflectSpells, "Missile spells: Firebolt, Fireball, Ice Spike, Ice Spear... (streams and beams: see below).");
			Check("Reflect arrows and bolts", &g_draft.wardReflectArrows, "Arrows and crossbow bolts.");
			Check("Also from non-hostile actors", &g_draft.wardReflectNonHostile,
				"Off: a follower's stray arrow or a non-hostile NPC's spell passes through as usual. On: everything is reflected.");
			Slider("Ward radius (m)", &g_draft.wardRadius, 0.3f, 3.0f, "%.2f", "Radius of the reflecting dome around your chest. 1.0 matches the vanilla ward.");
			Slider("Ward coverage (degrees)", &g_draft.wardCoverageAngle, 10.0f, 180.0f, "%.0f", "How far round it reaches from where you look. 90 = front half.");
			Slider("Ward Magicka cost multiplier", &g_draft.wardMagickaCostMult, 0.0f, 5.0f, "%.2f", "Multiplies the ward's Magicka per second. 1 = vanilla Steadfast Ward.");
			Slider("Magicka per reflection", &g_draft.wardMagickaPerReflect, 0.0f, 100.0f, g_draft.wardMagickaPerReflect > 0.0f ? "%.0f" : "off",
				"Extra Magicka taken each time a projectile is reflected. 0 = off.");
			Slider("Conjuration XP per reflection", &g_draft.wardSkillXPPerReflect, 0.0f, 50.0f, "%.1f", "Skill experience for each reflected projectile.");
			Slider("Ward portal size", &g_draft.wardPortalScale, 0.2f, 3.0f, "%.2f", "Size of the portal circle in front of you while the ward is up.");
			Slider("Ward strength base", &g_draft.wardStrengthBase, 0.0f, 300.0f, "%.0f",
				"Strength = base + per skill x Conjuration: the biggest single spell hit the ward stops. Next cast. Cost unchanged.");
			Slider("Ward strength per Conjuration", &g_draft.wardStrengthPerSkill, 0.0f, 3.0f, "%.2f", "Strength added per point of Conjuration.");
			Check("Deflect sound", &g_draft.wardPlaySound, "Play the vanilla ward deflect sound when something is sent back.");
			Check("Send streams and beams back", &g_draft.wardEchoStreams,
				"Flames, Sparks, Lightning Bolt and dragon breath stop at the ward and come back out of an orange portal beside whoever cast them. Shouts are only blocked.");

			ui::SeparatorText("Other powers");
			Slider("Reach range (m)", &g_draft.reachRange, 5.0f, 60.0f, "%.0f", "How far Reach Through and Long Reach can reach.");
			Slider("Rune radius (m)", &g_draft.runeRadius, 0.3f, 2.0f, "%.2f", "Size of the Blue and Orange Rune discs. Touching a disc sends you to the other one. New runes only.");
			Slider("Conjuration XP per Hollow Body pass-through", &g_draft.hollowBodySkillXP, 0.0f, 50.0f, "%.1f",
				"Skill experience each time a hit passes through you. Casting Hollow Body gives none. Its chance is the spell's: 50%, 100% dual cast.");
			Check("Immersive Roleplay", &g_draft.immersiveRoleplay,
				"You are turning into the Spot: Hollow Body's spots stay on you all the time, and people now and then say you look sick. "
				"A hidden disease with no effect does that; shrines, potions and spells can't cure it. Hollow Body still works as before.");
			Check("Survival Mode: allow Map Portal and Return to Anchor", &g_draft.survivalAllowsTravel,
				"With Survival Mode on, Map Portal and Return to Anchor work even though fast travel is off. "
				"They then also ignore quests that lock fast travel: switch this off during such a quest. Without Survival Mode it does nothing.");
			Slider("Conjuration XP per Falling Stone hit", &g_draft.fallingStoneSkillXP, 0.0f, 100.0f, "%.1f",
				"Skill experience when a Falling Stone comes down on its target. Casting it, or missing, gives none. 0 = none.");
			Slider("Conjuration XP per fall kill", &g_draft.fallKillXP, 0.0f, 100.0f, "%.1f",
				"Skill experience when an NPC that went through a portal dies from the fall. Arrows, spells and blades don't count. 0 = none.");
			Slider("Extra XP per victim level", &g_draft.fallKillXPPerLevel, 0.0f, 5.0f, "%.2f", "Added for each level of the NPC that died.");

			// The tomes are only on Ohniel, so a fall that never happens locks the whole mod. This is the way out.
			ui::SeparatorText("Spell tomes (the falling wizard)");
			const auto status = Ohniel::GetStatus();
			switch (status) {
			case Ohniel::Status::kNoGame:
				ui::TextDisabled("Load a game to use this.");
				break;
			case Ohniel::Status::kUnavailable:
				ui::TextDisabled("His records are missing (is PortalSpheres.esp enabled?).");
				break;
			case Ohniel::Status::kWaiting:
				ui::TextWrapped("He has not fallen in this game yet.");
				break;
			case Ohniel::Status::kRequested:
				ui::TextWrapped("On his way: he arrives in front of you once it is safe (not in combat, not during the Helgen intro, menus closed).");
				break;
			case Ohniel::Status::kHappened:
				ui::TextWrapped("He has already fallen (or been brought to you) in this game.");
				break;
			}
			if (status == Ohniel::Status::kWaiting) {
				if (ui::Button("Bring me his body now")) {
					SKSE::GetTaskInterface()->AddTask([] { Ohniel::RequestDelivery(); });
				}
				Tooltip("Skips the scene. His body, with every spell tome, comes out of a portal in front of you after you close this menu.");
			}
			Check("Always skip the fall", &g_draft.ohnielSkipFall,
				"In every game where he has not fallen yet, his body comes to you as soon as it is safe, instead of falling near Riverwood. Saved to the INI as SkipOhnielFall.");
		}

		void __stdcall RenderTuning()
		{
			ui::SeparatorText("Spheres");
			Slider("Max exit speed (m/s)", &g_draft.maxExitSpeed, 1.0f, 150.0f, "%.0f", "Fastest anything (you, NPCs, arrows, spells) can leave a sphere.");
			Slider("Re-entry cooldown (s)", &g_draft.reentryCooldown, 0.0f, 3.0f, "%.2f", "Before the same actor or projectile can use a sphere again.");
			Slider("Bolt range (m)", &g_draft.maxRange, 5.0f, 200.0f, "%.0f", "How far the portal bolt flies before opening a sphere in open air.");
			Slider("Sphere radius (m)", &g_draft.sphereRadius, 0.3f, 3.0f, "%.2f", "How close you have to get to enter a sphere (0.9 = 1.8 m across).");
			Slider("Visual size", &g_draft.visualScale, 0.25f, 2.0f, "%.2f", "Size of the flame effect only. Applies to open spheres immediately.");

			ui::SeparatorText("Long Fall Boots");
			Slider("Fall damage reduction (%)", &g_draft.longFallReduction, 0.0f, 100.0f, "%.0f%%",
				"How much fall damage the Long Fall Boots remove while worn, for you and NPCs. 75 = take a quarter, 100 = none. "
				"Applies at once, portal flights included.");

			ui::SeparatorText("Other");
			Check("Portals look like circles (restart)", &g_draft.portalCircles,
				"Portals look like flat circles (dark disc and swirl, always facing you) instead of glowing spheres. Takes effect after restarting the game.");
			Slider("Glass-ball bend", &g_draft.seeThroughBend, 0.0f, 1.0f, "%.2f", "How much the portal bends the view like a crystal ball. 0 = a flat window.");
			Slider("Shimmer strength", &g_draft.shimmerStrength, 0.0f, 0.3f, "%.3f", "A heat-haze shimmer in the portal's picture. 0 = crystal clear.");
			Slider("Shimmer speed", &g_draft.shimmerSpeed, 0.0f, 5.0f, "%.2f", "How fast the shimmer moves.");
			Slider("Shimmer ripple size", &g_draft.shimmerSize, 1.0f, 30.0f, "%.1f", "How many ripples cross the ball. More = finer.");
			Slider("Shimmer: clear centre", &g_draft.shimmerClearCentre, 0.0f, 1.0f, "%.2f", "0 = even across the ball. 1 = still in the middle, strongest at the rim.");
			Slider("Shimmer colour fringe", &g_draft.shimmerFringe, 0.0f, 1.0f, "%.2f", "A faint rainbow edge along the ripples. 0 = none.");
			Slider("Glass glint", &g_draft.seeThroughGlint, 0.0f, 2.0f, "%.2f", "The shine high on a see-through ball (painted on, not the real sun). 0 = none, 1.2 = the old bright spot.");
			Slider("Sun glint", &g_draft.seeThroughSunGlint, 0.0f, 3.0f, "%.2f", "The real sun shining on a see-through ball: follows the sun, fades with clouds, none at night or indoors. 0 = off.");
			// Without Community Shaders the fog is never applied (View), so the box is greyed out rather than showing a tick
			// that does nothing (user, 2026-12-03); the setting itself is kept for when CS is back.
			{
				const bool cs = View::CommunityShadersLoaded();
				ui::BeginDisabled(!cs);
				Check(cs ? "Fog in the picture" : "Fog in the picture (needs Community Shaders)", &g_draft.seeThroughFog,
					cs ? "The picture gets the same distance haze and weather fog as the real view. Off: the picture is drawn without fog. Applies at once." :
						 "Community Shaders is not loaded, so the picture is drawn without fog (the plain game's fog darkened it). Your setting is kept for when Community Shaders is back.");
				ui::EndDisabled();
			}
			Check("Tunnel: a portal inside a portal", &g_draft.seeThroughTunnel,
				"The other portal, seen inside a portal, is a see-through ball too and shows your previous frame, so two portals facing each other make a tunnel. Applies at once.");
			Check("See through portals (restart)", &g_draft.seeThrough,
				"Look into a portal and see the other side. The world is drawn a second time, which costs framerate while a portal is in view. Takes effect after restarting the game.");
			Check("Leave skills alone (restart)", &g_draft.noSkills,
				"Portal Spheres installs no skill-experience hooks and gives no skill experience of its own (fall kills, Falling Stone, Hollow Body, Reflection Ward), "
				"so it can't clash with a skill or levelling mod. Casting the spells still trains Conjuration as any spell does. Takes effect after restarting the game. "
				"Reset to defaults keeps this choice.");
			ui::SeparatorText("Bug testing: DO NOT TOUCH UNLESS YOU KNOW WHAT YOU ARE DOING");
			Check("Take turns (one picture per frame)", &g_draft.seeThroughAlternate,
				"With both balls on screen, each ball's picture is made every other frame, in turn. Fixes trees and ground going missing in one ball, and halves the cost. Leave it on: off brings the bug back. Applies at once.");
			Check("See-through debug marks", &g_draft.seeThroughDebug,
				"Diagnostics for screenshots. Yellow frame: the area the ball's picture was rendered for. Red: the ball looks outside that area. Green: nothing was drawn there. Also logs both cameras once a second. Applies at once.");
			Check("Debug log", &g_draft.debug, "Log every placement, teleport and velocity change to SKSE/PortalSpheres.log.");
			ui::Spacing();
			if (ui::Button("Reset all settings to defaults")) {
				const bool noSkills = g_draft.noSkills;  // a compatibility choice, not tuning: a reset must not turn the hooks back on
				g_draft = Settings{};
				g_draft.noSkills = noSkills;
				Commit(true);
			}
			ui::TextDisabled("Settings are saved to Data/SKSE/Plugins/PortalSpheres.ini.");
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			logger::info("SKSE Menu Framework not installed; settings come from the INI only");
			return;
		}
		g_draft = Settings::Get();
		SKSEMenuFramework::SetSection("Portal Spheres");
		SKSEMenuFramework::AddSectionItem("Behaviour", RenderBehaviour);
		SKSEMenuFramework::AddSectionItem("Powers", RenderPowers);
		SKSEMenuFramework::AddSectionItem("Tuning", RenderTuning);
		logger::info("settings pages added to SKSE Menu Framework");
	}
}
