#pragma once

namespace ps::Menu
{
	// Adds the "Portal Spheres" pages to SKSE Menu Framework (F1 in game) if it is installed.
	// Call at kPostLoad: the framework's header caches its DLL lookups on first use, and SKSE
	// loads PortalSpheres.dll before SKSEMenuFramework.dll (alphabetical).
	void Register();
}
