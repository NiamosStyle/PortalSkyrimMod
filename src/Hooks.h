#pragma once

namespace ps::Hooks
{
	// vtable hooks (no trampoline needed):
	//   PlayerCharacter::Update      (0xAD) -> per-frame actor scan, cleanup, momentum
	//   MissileProjectile::UpdateImpl (0xAB) -> portal bolts + magic projectiles in transit
	//   ArrowProjectile::UpdateImpl   (0xAB) -> arrows in transit
	void Install();
}
