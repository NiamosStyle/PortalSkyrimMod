#include "HookOwner.h"

namespace ps::HookOwner
{
	namespace
	{
		// True when [a_addr, a_addr + a_len) is committed, readable memory (no guard page).
		bool Readable(std::uintptr_t a_addr, std::size_t a_len)
		{
			MEMORY_BASIC_INFORMATION mbi{};
			if (VirtualQuery(reinterpret_cast<LPCVOID>(a_addr), &mbi, sizeof(mbi)) != sizeof(mbi) || mbi.State != MEM_COMMIT) {
				return false;
			}
			if ((mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0 || mbi.Protect == 0) {
				return false;
			}
			const auto end = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
			return a_addr + a_len <= end || Readable(end, a_addr + a_len - end);
		}

		// The DLL or EXE that holds a_addr, as "Name.dll (+0x1234)"; empty when no module does.
		std::string ModuleAt(std::uintptr_t a_addr, HMODULE* a_module = nullptr)
		{
			HMODULE mod = nullptr;
			if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
					reinterpret_cast<LPCWSTR>(a_addr), &mod) ||
				!mod) {
				return {};
			}
			if (a_module) {
				*a_module = mod;
			}
			wchar_t path[MAX_PATH]{};
			GetModuleFileNameW(mod, path, MAX_PATH);
			return std::format("{} (+{:#x})", std::filesystem::path(path).filename().string(), a_addr - reinterpret_cast<std::uintptr_t>(mod));
		}

		// Where the jump or call at a_at goes; 0 when it is not one we know. Handles the forms hook
		// libraries write: E9/E8 rel32 (SKSE trampolines, MinHook, Detours, CommonLib write_branch/call),
		// EB rel8, FF 25 [rip+disp32] (absolute jump through a pointer: relay pages), and
		// mov rax/r11, imm64 + jmp rax/r11.
		std::uintptr_t Follow(std::uintptr_t a_at)
		{
			if (!Readable(a_at, 14)) {
				return 0;
			}
			const auto* p = reinterpret_cast<const std::uint8_t*>(a_at);
			std::int32_t rel{};
			switch (p[0]) {
			case 0xE9:
			case 0xE8:
				std::memcpy(&rel, p + 1, 4);
				return a_at + 5 + static_cast<std::intptr_t>(rel);
			case 0xEB:
				return a_at + 2 + static_cast<std::int8_t>(p[1]);
			case 0xFF:
				if (p[1] == 0x25) {
					std::memcpy(&rel, p + 2, 4);
					const auto slot = a_at + 6 + static_cast<std::intptr_t>(rel);
					if (!Readable(slot, 8)) {
						return 0;
					}
					std::uintptr_t dest{};
					std::memcpy(&dest, reinterpret_cast<const void*>(slot), 8);
					return dest;
				}
				return 0;
			case 0x48:  // mov rax, imm64 ; jmp rax
				if (p[1] == 0xB8 && p[10] == 0xFF && p[11] == 0xE0) {
					std::uintptr_t dest{};
					std::memcpy(&dest, p + 2, 8);
					return dest;
				}
				return 0;
			case 0x49:  // mov r11, imm64 ; jmp r11
				if (p[1] == 0xBB && p[10] == 0x41 && p[11] == 0xFF && p[12] == 0xE3) {
					std::uintptr_t dest{};
					std::memcpy(&dest, p + 2, 8);
					return dest;
				}
				return 0;
			default:
				return 0;
			}
		}
	}

	std::string ModuleOf(std::uintptr_t a_addr)
	{
		const auto owner = ModuleAt(a_addr);
		return owner.empty() ? std::format("{:#x} (memory no DLL owns)", a_addr) : owner;
	}

	std::string JumpOwner(std::uintptr_t a_at)
	{
		if (!Readable(a_at, 5) || reinterpret_cast<const std::uint8_t*>(a_at)[0] != 0xE9) {
			return {};
		}
		const auto     gameBase = REL::Module::get().base();
		std::uintptr_t at = Follow(a_at);
		for (int hop = 0; hop < 4 && at != 0; ++hop) {
			HMODULE    mod = nullptr;
			const auto owner = ModuleAt(at, &mod);
			if (!owner.empty()) {
				return reinterpret_cast<std::uintptr_t>(mod) == gameBase ? std::string{} : owner;
			}
			at = Follow(at);  // a relay page: one more step
		}
		return {};
	}

	std::string Describe(std::uintptr_t a_at)
	{
		const auto first = Follow(a_at);
		if (first == 0) {
			return "not a jump or call another mod would write: the game code itself differs (a different game version, or a mod that rewrote the function)";
		}
		const auto     gameBase = REL::Module::get().base();
		std::string    text = std::format("a {} to {:#x}", reinterpret_cast<const std::uint8_t*>(a_at)[0] == 0xE8 ? "call" : "jump", first);
		std::uintptr_t at = first;
		for (int hop = 0; hop < 4; ++hop) {
			HMODULE    mod = nullptr;
			const auto owner = ModuleAt(at, &mod);
			if (!owner.empty() && reinterpret_cast<std::uintptr_t>(mod) != gameBase) {
				return std::format("{}, in {}", text, owner);
			}
			if (!owner.empty()) {
				// Into the game's own code: a relay that jumps back, or the patch only skips ahead.
				return std::format("{}, into the game's own code ({}): no other mod's code found", text, owner);
			}
			const auto next = Follow(at);  // not in any module: a relay page; one more step
			if (next == 0) {
				return std::format("{}, into code no DLL owns (a mod's own allocated code): the mod can't be named", text);
			}
			text += std::format(" -> {:#x}", next);
			at = next;
		}
		return std::format("{} (stopped after 5 jumps): the mod can't be named", text);
	}
}
