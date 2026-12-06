"""READ-ONLY extractor for Skyrim SE BSA (version 105). Usage:
    python -I bsa_extract.py <archive.bsa> <outdir> <substring> [<substring> ...]
Extracts every file whose path contains any substring (case-insensitive)."""
import os, struct, sys
import lz4.frame

def main(arc, outdir, needles):
    needles = [n.lower() for n in needles]
    with open(arc, 'rb') as f:
        magic, ver, foff, aflags, nfold, nfile, folnamelen, filnamelen, fileflags = struct.unpack('<4sIIIIIIIH', f.read(34))
        f.read(2)
        assert magic == b'BSA\0' and ver == 105, (magic, ver)
        compressed_default = bool(aflags & 0x4)
        embed_names = bool(aflags & 0x100)
        folders = [struct.unpack('<QIIQ', f.read(24)) for _ in range(nfold)]
        entries = []  # (folder, size, offset)
        for _h, cnt, _p, _o in folders:
            nlen = f.read(1)[0]
            fname = f.read(nlen).rstrip(b'\0').decode('cp1252')
            for _ in range(cnt):
                _fh, size, off = struct.unpack('<QII', f.read(16))
                entries.append((fname, size, off))
        names = f.read(filnamelen).split(b'\0')
        hits = 0
        for (folder, size, off), nm in zip(entries, names):
            path = folder + '\\' + nm.decode('cp1252')
            if not any(n in path.lower() for n in needles):
                continue
            comp = compressed_default ^ bool(size & 0x40000000)
            size &= 0x3FFFFFFF
            f.seek(off)
            if embed_names:
                bl = f.read(1)[0]; f.read(bl); size -= bl + 1
            if comp:
                orig = struct.unpack('<I', f.read(4))[0]
                data = lz4.frame.decompress(f.read(size - 4))
                assert len(data) == orig, (path, len(data), orig)
            else:
                data = f.read(size)
            dst = os.path.join(outdir, *path.split('\\'))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, 'wb') as o:
                o.write(data)
            hits += 1
            print(f'{path}\t{len(data)}')
        print(f'# {hits} file(s) from {os.path.basename(arc)}', file=sys.stderr)

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2], sys.argv[3:])
