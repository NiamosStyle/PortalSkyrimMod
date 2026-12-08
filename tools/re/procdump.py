"""Save a running SkyrimSE.exe's image (the code as loaded in memory) to a file. READ-ONLY: it opens the process
with PROCESS_VM_READ | PROCESS_QUERY_INFORMATION only and writes nothing to it.

Why: the 1.5.97 exe is encrypted on disk (Steam's wrapper; its .text has entropy 8.0), so its code can only be read
once the game has unpacked itself. The output has the in-memory layout (offset = RVA), the same layout as
pefile's get_memory_mapped_image(), so tools/re/sk.py-style analysis works on it unchanged.

  python -I tools/re/procdump.py <exe path of the running game> <out.bin>

The dump is the game's own code: keep it OUT of this repository.
"""
import ctypes
import ctypes.wintypes as wt
import struct
import sys

PROCESS_QUERY_INFORMATION, PROCESS_VM_READ = 0x0400, 0x0010
k32 = ctypes.WinDLL("kernel32", use_last_error=True)
psapi = ctypes.WinDLL("psapi", use_last_error=True)
k32.OpenProcess.restype = wt.HANDLE
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
psapi.EnumProcessModulesEx.argtypes = [wt.HANDLE, ctypes.POINTER(ctypes.c_void_p), wt.DWORD, ctypes.POINTER(wt.DWORD), wt.DWORD]
psapi.GetModuleFileNameExW.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.LPWSTR, wt.DWORD]


def processes():
    arr = (wt.DWORD * 4096)()
    got = wt.DWORD()
    psapi.EnumProcesses(arr, ctypes.sizeof(arr), ctypes.byref(got))
    return arr[: got.value // 4]


def main_module(h):
    mods = (ctypes.c_void_p * 1)()
    need = wt.DWORD()
    if not psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3):
        return None, ""
    buf = ctypes.create_unicode_buffer(1024)
    psapi.GetModuleFileNameExW(h, mods[0], buf, 1024)
    return mods[0], buf.value


def read(h, addr, size):
    buf = ctypes.create_string_buffer(size)
    got = ctypes.c_size_t()
    ok = k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, size, ctypes.byref(got))
    return buf.raw[: got.value] if ok else None


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    want = sys.argv[1].replace("/", "\\").lower()
    for pid in processes():
        h = k32.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, False, pid)
        if not h:
            continue
        base, path = main_module(h)
        if base and path.lower() == want:
            break
        k32.CloseHandle(h)
    else:
        sys.exit(f"no running process with the exe {sys.argv[1]}")
    head = read(h, base, 0x1000)
    pe = struct.unpack_from("<I", head, 0x3C)[0]
    size_of_image = struct.unpack_from("<I", head, pe + 0x50)[0]
    out = bytearray(size_of_image)
    missing = 0
    for page in range(0, size_of_image, 0x1000):
        data = read(h, base + page, 0x1000)
        if data is None:
            missing += 1
        else:
            out[page:page + len(data)] = data
    k32.CloseHandle(h)
    open(sys.argv[2], "wb").write(out)
    print(f"pid {pid}, base {base:#x}, image {size_of_image:#x} bytes, {missing} unreadable page(s) left as zeros -> {sys.argv[2]}")


if __name__ == "__main__":
    main()
