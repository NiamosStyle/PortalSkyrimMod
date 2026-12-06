import struct, pefile, pickle, os, sys
from capstone import *
EXE = r"C:\Games\steamapps\common\Skyrim Special Edition\SkyrimSE.exe"
LIB = os.path.expandvars(r"%LOCALAPPDATA%\ModOrganizer\Skyrim Special Edition\mods\Address Library All in One\SKSE\Plugins\versionlib-1-7-104-0.bin")
HERE = os.path.dirname(os.path.abspath(__file__))
def load_lib():
    d = open(LIB, "rb").read()
    ver = struct.unpack_from("<4i", d, 4); cnt, = struct.unpack_from("<I", d, 0x5c)
    arr = struct.unpack_from(f"<{cnt}I", d, 0x60)
    return ver, {i: o for i, o in enumerate(arr) if o}
VER, ID2OFF = load_lib()
OFF2ID = {v: k for k, v in ID2OFF.items()}
pe = pefile.PE(EXE, fast_load=True)
IMG = pe.get_memory_mapped_image()
BASE = 0x140000000
md = Cs(CS_ARCH_X86, CS_MODE_64); md.detail = False
def name(off):
    i = OFF2ID.get(off)
    return f"id{i}" if i is not None else ""
def dis(off, size=0x400, stop_ret=False):
    for ins in md.disasm(IMG[off:off+size], BASE + off):
        extra = ""
        import re
        m = re.search(r"0x14[0-9a-f]{7}", ins.op_str)
        if m:
            t = int(m.group(0), 16) - BASE
            n = name(t)
            if n: extra = "   ; " + n
        m = re.search(r"rip ([+-]) (0x[0-9a-f]+)", ins.op_str)
        if m:
            t = ins.address + ins.size + (int(m.group(2), 16) * (1 if m.group(1) == "+" else -1)) - BASE
            extra = f"   ; -> {t:#x} {name(t)}"
        print(f"{ins.address-BASE:#09x}  {ins.mnemonic} {ins.op_str}{extra}")
        if stop_ret and ins.mnemonic in ("ret", "int3"): break
if __name__ == "__main__":
    print(VER, len(ID2OFF))
    a = sys.argv[1]
    off = ID2OFF[int(a[2:])] if a.startswith("id") else int(a, 16)
    print(hex(off)); dis(off, int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x200)
