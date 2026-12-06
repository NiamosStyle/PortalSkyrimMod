"""Rebuilds data/Sound/FX/PortalSpheres/OhnielScream.xwm from your own copy of Skyrim.

The scream is a vanilla voice line (Bethesda's file, so it is not stored in this repo): the audio part of
  sound/voice/skyrim.esm/maleeventoned/dialoguegeneric__00017703_1.fuz  in  Skyrim - Voices_en0.bsa
A .fuz is 'FUZE', version, lip-data size, the lip data, then the .xwm audio; this keeps only the audio.

Usage:  python -I tools/make_scream.py "<game>/Data/Skyrim - Voices_en0.bsa" data/Sound/FX/PortalSpheres/OhnielScream.xwm
"""
import hashlib
import os
import struct
import sys

FOLDER = r"sound\voice\skyrim.esm\maleeventoned"
NAME = "dialoguegeneric__00017703_1.fuz"
EXPECT_SHA256 = "a5f2383b55c9b1af42badd2f3ed7d92fd6e88b018973ca730f955790d624e78f"  # of the .xwm this mod ships


def read_entry(arc):
    with open(arc, "rb") as f:
        magic, ver, _foff, aflags, nfold, _nfile, _folnamelen, filnamelen, _fileflags = struct.unpack("<4sIIIIIIIH", f.read(34))
        f.read(2)
        if magic != b"BSA\0" or ver != 105:
            sys.exit(f"not a Skyrim SE archive (version {ver})")
        if aflags & 0x4 or aflags & 0x100:
            sys.exit("unexpected archive flags (compressed or embedded names); the vanilla voice archive has neither")
        folders = [struct.unpack("<QIIQ", f.read(24)) for _ in range(nfold)]
        entries = []
        for _h, cnt, _p, _o in folders:
            n = f.read(1)[0]
            folder = f.read(n).rstrip(b"\0").decode("cp1252")
            for _ in range(cnt):
                _fh, size, off = struct.unpack("<QII", f.read(16))
                entries.append((folder, size & 0x3FFFFFFF, off))
        names = f.read(filnamelen).split(b"\0")
        for (folder, size, off), nm in zip(entries, names):
            if folder.lower() == FOLDER and nm.decode("cp1252").lower() == NAME:
                f.seek(off)
                return f.read(size)
    sys.exit(f"{FOLDER}\\{NAME} not found in {arc}")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    fuz = read_entry(sys.argv[1])
    magic, _ver, lip = struct.unpack_from("<4sII", fuz, 0)
    if magic != b"FUZE":
        sys.exit("not a .fuz file")
    xwm = fuz[12 + lip:]
    digest = hashlib.sha256(xwm).hexdigest()
    os.makedirs(os.path.dirname(os.path.abspath(sys.argv[2])), exist_ok=True)
    with open(sys.argv[2], "wb") as out:
        out.write(xwm)
    print(f"wrote {sys.argv[2]} ({len(xwm)} bytes){'' if digest == EXPECT_SHA256 else ' -- WARNING: differs from the shipped file'}")


if __name__ == "__main__":
    main()
