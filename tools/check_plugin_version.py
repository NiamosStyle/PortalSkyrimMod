"""Refuses a plugin that would not load on Skyrim SE 1.5.97 (or any game before 1.6.1130).

Two things break old games, and neither shows on a new one, because 1.6.1130 and later read both:
  1. the header version (HEDR) is 1.71 instead of 1.70 -- newer xEdit / Creation Kit builds can save it that way;
  2. an ESL-flagged plugin gives a new record a FormID outside 0x800-0xFFF -- 1.71 allows 0x000-0x7FF too.

  python -I tools/check_plugin_version.py <plugin.esp> [...]     exit 1 on any problem
Release scripts import check() and stop before zipping.
"""
import struct
import sys

HEDR_OLD = 1.70           # the version every game since 1.5 reads
ESL_LOW, ESL_HIGH = 0x800, 0xFFF


def check(path):
    """Returns a list of problems (empty = the plugin is safe for old games) and a one-line summary."""
    b = open(path, "rb").read()
    if b[:4] != b"TES4":
        return [f"{path}: not a plugin (no TES4 header)"], ""
    hdr_size = struct.unpack_from("<I", b, 4)[0]
    flags = struct.unpack_from("<I", b, 8)[0]
    end = 24 + hdr_size

    # walk the header's subrecords: HEDR (version) and the master list
    version, masters, o = None, 0, 24
    while o < end:
        sub, size = b[o:o + 4], struct.unpack_from("<H", b, o + 4)[0]
        if sub == b"HEDR":
            version = struct.unpack_from("<f", b, o + 6)[0]
        elif sub == b"MAST":
            masters += 1
        o += 6 + size

    problems = []
    if version is None:
        problems.append(f"{path}: no HEDR in the header")
    elif abs(version - HEDR_OLD) > 0.001:
        problems.append(f"{path}: header version is {version:.2f}, must be {HEDR_OLD:.2f} -- "
                        "1.5.97 and other games before 1.6.1130 can crash on it (re-save it as 1.70)")

    # every record this plugin adds: its FormID's top byte equals the number of masters
    ids = []

    def walk(o, stop):
        while o < stop:
            tag, size = b[o:o + 4], struct.unpack_from("<I", b, o + 4)[0]
            if tag == b"GRUP":
                walk(o + 24, o + size)
                o += size
            else:
                fid = struct.unpack_from("<I", b, o + 12)[0]
                if fid >> 24 == masters:
                    ids.append(fid & 0xFFFFFF)
                o += 24 + size
        if o != stop:  # a size that does not add up: the file was misread, so the FormID list cannot be trusted
            raise ValueError(f"record sizes overrun a group end ({o:#x} != {stop:#x})")

    try:
        walk(end, len(b))
    except (ValueError, struct.error) as e:
        return [f"{path}: could not read the records ({e})"], ""
    esl = bool(flags & 0x200)
    if esl:
        bad = sorted(i for i in ids if not ESL_LOW <= i <= ESL_HIGH)
        if bad:
            shown = ", ".join(f"{i:#05x}" for i in bad[:10]) + (" ..." if len(bad) > 10 else "")
            problems.append(f"{path}: {len(bad)} new record(s) outside {ESL_LOW:#x}-{ESL_HIGH:#x}, "
                            f"which games before 1.6.1130 cannot use: {shown}")
    span = f"{min(ids):#x}-{max(ids):#x}" if ids else "none"
    summary = f"{path}: HEDR {version:.2f}, ESL {esl}, {len(ids)} new records, FormIDs {span}"
    return problems, summary


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    failed = False
    for p in sys.argv[1:]:
        problems, summary = check(p)
        print(summary)
        for line in problems:
            print("  PROBLEM:", line)
        failed |= bool(problems)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
