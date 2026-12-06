#pragma once

namespace ps::Focus
{
	// Portal Focus (lesser power PS_PortalFocus): time slows to Settings::focusTimeScale, the player
	// can only look around, and a ghost sphere follows the crosshair. Left click places blue, right
	// click orange, the wheel moves the ghost nearer/further, R cycles the open-air facing, the shout
	// key or Esc closes it. Can drain Magicka per real second (default none); closes on its own after focusMaxSeconds.
	//
	// Engine mechanisms: BSTimer::SetGlobalTimeMultiplier (the Slow Time shout's multiplier),
	// ControlMap::ToggleControls (the cutscene control lock), the Slow Time shout's image-space
	// modifiers, and an InputEvent sink for the clicks. All state is main-thread only.

	void LoadForms();  // kDataLoaded
	void Install();    // kDataLoaded: input sink

	void Toggle();                       // the power was cast
	void Cancel(const char* a_reason);   // death, loading screen, game load: close and restore everything
	[[nodiscard]] bool Active();

	void OnFrame();  // from Portals::OnFrame (PlayerCharacter::Update)
}
