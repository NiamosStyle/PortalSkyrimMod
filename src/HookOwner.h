#pragma once

namespace ps::HookOwner
{
	// When an engine function or call site we want to patch does not hold the bytes we expect, it has
	// usually been patched already by another SKSE plugin: a jump or call into that plugin's code, often
	// through a relay page (an absolute jump in memory no DLL owns). Describe() follows those jumps (up
	// to a few, checking each read) and names the DLL the code ends in, so a player's log says which mod
	// got there first instead of only "unexpected bytes" (2026-12-10: a 1.5.97 report showed only the bytes).
	//
	// a_at: the address holding the unexpected instruction. Returns text for a log line, e.g.
	// "a jump to 0x7ff7af960ef8 -> 0x7ffd1a2b3c40, in SomeMod.dll (+0x3c40)", or a description of why the
	// owner can't be named. Read-only: it never writes to memory.
	std::string Describe(std::uintptr_t a_at);

	// The DLL or EXE holding a_addr as "Name.dll (+0x1234)", or "memory no DLL owns" (for a function pointer,
	// e.g. a virtual function table entry another mod replaced).
	std::string ModuleOf(std::uintptr_t a_addr);
}
