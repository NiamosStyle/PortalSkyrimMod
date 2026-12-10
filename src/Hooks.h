#pragma once

namespace ps::Hooks
{
	// vtable hooks (no trampoline needed):
	//   PlayerCharacter::Update      (0xAD) -> per-frame actor scan, cleanup, momentum
	//   MissileProjectile::UpdateImpl (0xAB) -> portal bolts + magic projectiles in transit
	//   ArrowProjectile::UpdateImpl   (0xAB) -> arrows in transit
	void Install();

	// kPostLoadGame / kNewGame (once a session): are our skill-XP hooks still ours? A mod that patches
	// AddSkillExperience or replaces the UseSkill vtable entry AFTER us is logged by name (2026-12-10: a report
	// of a crash whenever another mod's skill system levelled a skill; not reproduced with vanilla calls).
	void CheckSkillHooks();
}
