"""Builds dist/PortalSpheres-<version>.zip for Nexus, laid out as the game's Data folder.

Usage:  python -I tools/make_release.py <version> <OhnielScream.xwm>
  The scream is a vanilla voice line, not in the repo: pass the one tools/make_scream.py wrote (it is checked by hash).
Contents: PortalSpheres.esp, SKSE/Plugins/PortalSpheres.dll (build/release, so build first) + .ini, meshes/, textures/,
Sound/FX/PortalSpheres/OhnielScream.xwm, "README Portal.md", "CHANGELOG Portal.md", "LICENSE Portal.txt" (unique names:
Protean ships README.md/CHANGELOG.md/LICENSE.txt, and MO2 flagged the clash).
"""
import hashlib
import os
import re
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCREAM_SHA256 = "a5f2383b55c9b1af42badd2f3ed7d92fd6e88b018973ca730f955790d624e78f"


def sha(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest()


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    version, scream = sys.argv[1], sys.argv[2]
    cmake = open(os.path.join(ROOT, "CMakeLists.txt"), encoding="utf-8").read()
    m = re.search(r"project\(\s*PortalSpheres\s+VERSION\s+([\d.]+)", cmake)
    if not m or m.group(1) != version:
        sys.exit(f"CMakeLists.txt version is {m.group(1) if m else '?'}, not {version}: the DLL would carry the wrong version")
    if sha(scream) != SCREAM_SHA256:
        sys.exit("the scream file is not the expected vanilla line (run tools/make_scream.py)")
    dll = os.path.join(ROOT, "build", "release", "PortalSpheres.dll")
    if not os.path.isfile(dll):
        sys.exit("build first: build/release/PortalSpheres.dll is missing")
    # the plugin must load on 1.5.97 too: header 1.70, new FormIDs 0x800-0xFFF (tools/check_plugin_version.py)
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from check_plugin_version import check
    problems, summary = check(os.path.join(ROOT, "data", "PortalSpheres.esp"))
    print(summary)
    if problems:
        sys.exit("\n".join(problems))

    files = []  # (source, path in zip)
    data = os.path.join(ROOT, "data")
    for dirpath, _dirs, names in os.walk(data):
        for n in sorted(names):
            src = os.path.join(dirpath, n)
            files.append((src, os.path.relpath(src, data).replace(os.sep, "/")))
    files.append((dll, "SKSE/Plugins/PortalSpheres.dll"))
    files.append((scream, "Sound/FX/PortalSpheres/OhnielScream.xwm"))
    files.append((os.path.join(ROOT, "README.md"), "README Portal.md"))
    files.append((os.path.join(ROOT, "CHANGELOG.md"), "CHANGELOG Portal.md"))
    files.append((os.path.join(ROOT, "LICENSE"), "LICENSE Portal.txt"))

    names = [z for _s, z in files]
    if len(names) != len(set(names)):
        sys.exit("duplicate path in the zip")
    os.makedirs(os.path.join(ROOT, "dist"), exist_ok=True)
    out = os.path.join(ROOT, "dist", f"PortalSpheres-{version}.zip")
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for src, arc in sorted(files, key=lambda f: f[1]):
            z.write(src, arc)
    # read it back: every file present and byte-identical
    with zipfile.ZipFile(out) as z:
        for src, arc in files:
            if hashlib.sha256(z.read(arc)).hexdigest() != sha(src):
                sys.exit(f"readback mismatch: {arc}")
    print(f"{out}: {len(files)} files, {os.path.getsize(out) / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
