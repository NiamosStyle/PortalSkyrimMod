#pragma once

namespace ps::View
{
	// See-through portals: while both spheres are open and one is in view, the world is rendered a
	// second time from the matching camera at the other sphere (through the engine's own cull and
	// accumulator calls, into the main HDR target), the picture is kept in a private texture, and after
	// the real world pass a circle at the sphere shows that texture.
	//
	// Engine entry points are Address Library ids with their first bytes checked before hooking; a
	// mismatch (another game version) leaves the feature off and says so in the log.
	// Everything runs on the game's render thread (the main thread).
	//
	// The technique (the order of engine calls, and which ids) was worked out by Riftweaver
	// (Geotide/Riftweaver, GPL-3); this is an independent implementation of it. See docs/SEE-THROUGH.md.
	bool Install();  // kDataLoaded: hooks the frame, the world pass and the camera build. False = off.

	// Community Shaders is loaded (checked once): the picture's fog needs it. The menu greys the fog option out without it.
	bool CommunityShadersLoaded();
}
