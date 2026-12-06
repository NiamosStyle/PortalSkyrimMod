#!/usr/bin/env python3
"""Reflection Ward test harness: drive a live test from the outside, record it, collect the evidence.

Needs the game running with a save loaded and DevBench (localhost REST, port 8920 on SE/AE), ffmpeg 8.1+
with gfxcapture (window capture), and the Portal Spheres DLL built with the trace support
(docs/WARD_BEAMS.md "Test harness").

    python tools/wardtest.py status
    python tools/wardtest.py spawn fire --spell flames --dist 4      # an attacker 4 m in front, Flames only, frozen
    python tools/wardtest.py run --seconds 6 --reaim 2 --strafe right
    python tools/wardtest.py sheet testruns/<run> --start 1 --end 3 --fps 10
    python tools/wardtest.py clear                                   # remove the attacker, reset test controls

Every run writes testruns/<stamp>/: video.mkv (the game window), sheet.jpg (timestamped frames),
log.txt (PortalSpheres.log lines from the run), samples.csv (health/Magicka/positions every 0.25 s),
summary.txt. The DLL's test controls live in PortalSpheres_Test.ini next to the log; `run` writes it,
`clear` deletes it.
"""
from __future__ import annotations

import argparse
import csv
import datetime as dt
import json
import math
import os
import shutil
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RUNS = ROOT / "testruns"
STATE = RUNS / "state.json"
PORT = int(os.environ.get("DEVBENCH_PORT", "8920"))
BASE = f"http://127.0.0.1:{PORT}"
LOG_DIR = Path(os.environ.get("PS_LOG_DIR", Path.home() / "Documents/My Games/Skyrim Special Edition/SKSE"))
LOG = LOG_DIR / "PortalSpheres.log"
TEST_INI = LOG_DIR / "PortalSpheres_Test.ini"
GAME_EXE = "SkyrimSE.exe"
TEMP_LIMIT = float(os.environ.get("PS_GPU_TEMP_LIMIT", "85"))

# Skyrim.esm forms, checked 2026-11-24 (docs/WARD_BEAMS.md).
ATTACKERS = {
    "fire": "0x1E7CD",     # LvlWarlockFire
    "storm": "0x1E7CF",    # LvlWarlockShock
    "frost": "0x1E7CE",    # LvlWarlockFrost
    "archer": "0x1E79E",   # LvlBanditMissile
    "draugr": "0x1E7AD",   # LvlDraugrMelee2HMale
    "dragon": "0x1CA03",   # EncDragon01Fire (outdoors only)
}
# PortalSpheresTest.esp (test-esp-yaml/, never shipped): purpose-built attackers, each with exactly one attack,
# WarlockFaction / BanditFaction / DraugrFaction, Very Aggressive + Foolhardy. Spawned by local FormID.
TEST_PLUGIN = "PortalSpheresTest.esp"
TEST_ACTORS = {
    "flames": 0x800, "frostbite": 0x801, "sparks": 0x802, "firebolt": 0x803, "lightning": 0x804,
    "chain": 0x805, "thunderbolt": 0x806, "archer": 0x807, "shout": 0x808, "bigbolt": 0x80A,
}
SPELLS = {
    "flames": "0x12FCD",
    "firebolt": "0x12FD0",
    "sparks": "0x2DD2A",
    "lightning": "0x2DD29",
    "chain": "0xBB96B",
    "thunderbolt": "0x10F7EE",
    "force": "0x13E09",    # VoiceUnrelentingForce1
}


# ------------------------------------------------------------------------------------------------
# DevBench
# ------------------------------------------------------------------------------------------------

class DevBenchError(RuntimeError):
    pass


def tool(name: str, body: dict | None = None, timeout: float = 10.0) -> dict:
    data = json.dumps(body or {}).encode()
    req = urllib.request.Request(f"{BASE}/api/tool/{name}", data=data, headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read() or b"{}")
    except urllib.error.HTTPError as e:
        raise DevBenchError(f"{name}: HTTP {e.code}: {e.read()[:400]!r}") from None
    except urllib.error.URLError as e:
        raise DevBenchError(f"DevBench not reachable on {BASE} ({e.reason}); is the game running with a save loaded?") from None


def form(x: str) -> dict:
    return {"form": x}


def call(script: str, fn: str, args: list | None = None, self_form: str | None = None, quiet: bool = False):
    body = {"action": "call", "script": script, "function": fn, "args": args or []}
    if self_form:
        body["self"] = form(self_form)
    try:
        return tool("papyrus", body).get("returned")
    except DevBenchError:
        if quiet:
            return None
        raise


def health() -> dict:
    try:
        with urllib.request.urlopen(f"{BASE}/api/health", timeout=3) as r:
            return json.loads(r.read())
    except (urllib.error.URLError, OSError) as e:
        raise DevBenchError(f"DevBench not reachable on {BASE} ({e}); is the game running with a save loaded?") from None


def key(action: str, k: str, **extra) -> dict:
    return tool("input", {"action": action, "device": "keyboard", "key": k, **extra})


def fid(ref) -> str | None:
    if isinstance(ref, dict):
        return ref.get("formId")
    return None


def pos(ref: str) -> tuple[float, float, float]:
    return tuple(call("ObjectReference", f"GetPosition{a}", [], ref) for a in "XYZ")  # type: ignore[return-value]


# ------------------------------------------------------------------------------------------------
# State, temperature
# ------------------------------------------------------------------------------------------------

def load_state() -> dict:
    try:
        return json.loads(STATE.read_text())
    except (OSError, ValueError):
        return {}


def save_state(s: dict) -> None:
    RUNS.mkdir(exist_ok=True)
    STATE.write_text(json.dumps(s, indent=2))


def gpu_temp() -> float | None:
    try:
        out = subprocess.run(["nvidia-smi", "--query-gpu=temperature.gpu", "--format=csv,noheader,nounits"],
                             capture_output=True, text=True, timeout=5).stdout.strip()
        return float(out.splitlines()[0])
    except (OSError, ValueError, IndexError, subprocess.TimeoutExpired):
        return None


def write_test_ini(trace: bool, reaim: int) -> None:
    # Keep controls this tool doesn't own (e.g. XPTrace = 1, set by hand for an XP test).
    keep = []
    if TEST_INI.exists():
        for line in TEST_INI.read_text(encoding="utf-8", errors="replace").splitlines():
            key = line.split("=", 1)[0].strip()
            if "=" in line and key not in ("EchoTrace", "EchoReaim") and not line.lstrip().startswith((";", "#")):
                keep.append(line)
    TEST_INI.write_text(f"; written by tools/wardtest.py {dt.datetime.now():%Y-%m-%d %H:%M:%S}\n"
                        f"EchoTrace = {1 if trace else 0}\nEchoReaim = {reaim}\n"
                        + "".join(k + "\n" for k in keep))


# ------------------------------------------------------------------------------------------------
# Recording
# ------------------------------------------------------------------------------------------------

def ffmpeg() -> str:
    exe = shutil.which("ffmpeg") or str(Path.home() / "AppData/Local/Microsoft/WinGet/Links/ffmpeg.exe")
    if not Path(exe).exists() and not shutil.which(exe):
        sys.exit("ffmpeg not found (winget install Gyan.FFmpeg)")
    return exe


class Recorder:
    """gfxcapture of the game window only, half size, 30 fps. Hardware H.264 when it works."""

    def __init__(self, out: Path, width: int = 1280, fps: int = 30):
        self.out = out
        self.width = width
        self.fps = fps
        self.proc: subprocess.Popen | None = None
        self.started = 0.0
        self.encoder = ""

    def _spawn(self, encoder: str) -> subprocess.Popen:
        # window_exe is a regex, but [ ] , ; are filtergraph syntax: the bare name (its '.' matches itself too) is fine.
        src = f"gfxcapture=window_exe={GAME_EXE}:capture_cursor=0:max_framerate={self.fps}"
        vf = f"hwdownload,format=bgra,scale={self.width}:-2,format=yuv420p"
        enc = ["-c:v", "h264_nvenc", "-preset", "p2", "-cq", "28"] if encoder == "nvenc" else \
              ["-c:v", "h264_amf", "-quality", "speed"] if encoder == "amf" else \
              ["-c:v", "libx264", "-preset", "ultrafast", "-crf", "26"]
        log = open(self.out.with_suffix(".ffmpeg.log"), "w")
        return subprocess.Popen([ffmpeg(), "-hide_banner", "-y", "-f", "lavfi", "-i", src, "-vf", vf, *enc, str(self.out)],
                                stdin=subprocess.PIPE, stdout=log, stderr=log)

    def start(self) -> None:
        for encoder in ("nvenc", "amf", "x264"):
            self.proc = self._spawn(encoder)
            self.started = time.time()
            time.sleep(1.2)
            if self.proc.poll() is None:
                self.encoder = encoder
                return
        raise RuntimeError(f"ffmpeg could not record (see {self.out.with_suffix('.ffmpeg.log')})")

    def stop(self) -> None:
        if not self.proc or self.proc.poll() is not None:
            return
        try:
            self.proc.stdin.write(b"q")  # type: ignore[union-attr]
            self.proc.stdin.flush()      # type: ignore[union-attr]
        except OSError:
            pass
        try:
            self.proc.wait(timeout=8)
        except subprocess.TimeoutExpired:
            self.proc.kill()


def contact_sheet(video: Path, out: Path, start: float = 0.0, end: float | None = None, fps: float = 4, width: int = 480, cols: int = 4) -> Path:
    """Timestamped frames in a grid (time since the video started, top-left of each frame)."""
    span = (end - start) if end is not None else 6.0
    rows = max(1, math.ceil(span * fps / cols))
    vf = (f"fps={fps},scale={width}:-2,"
          f"drawtext=fontfile='C\\:/Windows/Fonts/arial.ttf':text='%{{pts\\:flt\\:{start}}}':"
          f"x=6:y=6:fontsize=18:fontcolor=yellow:box=1:boxcolor=black@0.6,"
          f"tile={cols}x{rows}")
    subprocess.run([ffmpeg(), "-hide_banner", "-loglevel", "error", "-y", "-ss", str(start), "-t", str(span), "-i", str(video),
                    "-vf", vf, "-frames:v", "1", "-update", "1", str(out)], check=False)
    return out


# ------------------------------------------------------------------------------------------------
# Commands
# ------------------------------------------------------------------------------------------------

def player_frame() -> tuple[float, float, float, float]:
    x, y, z = pos("0x14")
    a = call("ObjectReference", "GetAngleZ", [], "0x14")
    return x, y, z, a


def cmd_status(_args) -> None:
    h = health()
    print(f"DevBench: pid {h.get('pid')} exe {h.get('exe')} frame {h.get('frame')}")
    x, y, z, a = player_frame()
    print(f"player at ({x:.0f}, {y:.0f}, {z:.0f}) facing {a:.1f} deg; health {call('Actor', 'GetActorValue', ['Health'], '0x14'):.0f}, "
          f"Magicka {call('Actor', 'GetActorValue', ['Magicka'], '0x14'):.0f}")
    st = load_state()
    if st.get("attacker"):
        a_id = st["attacker"]
        print(f"attacker {a_id}: health {call('Actor', 'GetActorValue', ['Health'], a_id, quiet=True)}, "
              f"dead {call('Actor', 'IsDead', [], a_id, quiet=True)}, distance {call('ObjectReference', 'GetDistance', [form('0x14')], a_id, quiet=True)}")
    print(f"GPU {gpu_temp()} C; test controls: {TEST_INI.read_text().strip() if TEST_INI.exists() else '(none)'}")


def strip_spells(actor: str, keep: str | None) -> list[str]:
    """Remove every spell the attacker can cast except `keep` (SKSE spell lists: actor, base, leveled base)."""
    removed = []
    seen = set()
    sources = [("Actor", actor)]
    base = fid(call("Actor", "GetActorBase", [], actor, quiet=True))
    lvl = fid(call("Actor", "GetLeveledActorBase", [], actor, quiet=True))
    for b in (base, lvl):
        if b:
            sources.append(("ActorBase", b))
    for script, ref in sources:
        n = call(script, "GetSpellCount", [], ref, quiet=True) or 0
        for i in range(int(n)):
            sp = fid(call(script, "GetNthSpell", [i], ref, quiet=True))
            if sp and sp not in seen:
                seen.add(sp)
    for sp in sorted(seen):
        if keep and int(sp, 16) == int(keep, 16):
            continue
        if call("Actor", "RemoveSpell", [form(sp)], actor, quiet=True):
            removed.append(sp)
    if keep:
        call("Actor", "AddSpell", [form(keep), False], actor, quiet=True)
        # RemoveSpell does not unequip: a removed Firebolt stayed in the right hand and was cast (2026-11-24).
        for hand in (0, 1):
            call("Actor", "EquipSpell", [form(keep), hand], actor, quiet=True)
    return removed


def place_in_front(ref: str, dist_m: float, side_m: float) -> None:
    x, y, z, a = player_frame()
    r = math.radians(a)
    fx, fy = math.sin(r), math.cos(r)
    rx, ry = math.cos(r), -math.sin(r)
    d, s = dist_m * 70.0, side_m * 70.0
    call("ObjectReference", "SetPosition", [x + fx * d + rx * s, y + fy * d + ry * s, z], ref)
    face = (math.degrees(math.atan2(x - (x + fx * d + rx * s), y - (y + fy * d + ry * s)))) % 360
    call("ObjectReference", "SetAngle", [0, 0, face], ref)
    # A frozen actor's body only follows SetPosition while its AI runs: blink it on.
    call("Actor", "EnableAI", [True], ref)
    time.sleep(0.15)
    call("Actor", "EnableAI", [False], ref)
    call("Actor", "StopCombat", [], ref)


def cmd_spawn(args) -> None:
    if args.kind.startswith("t:"):  # a purpose-built test attacker: nothing to strip
        local = TEST_ACTORS[args.kind[2:]]
        base = fid(call("Game", "GetFormFromFile", [local, TEST_PLUGIN]))
        if not base:
            sys.exit(f"{TEST_PLUGIN} not loaded (enable 'Portal Spheres Test' in MO2)")
        args.spell, args.strip = None, False
    else:
        base = ATTACKERS.get(args.kind, args.kind)
    ref = fid(call("ObjectReference", "PlaceAtMe", [form(base), 1, False, False], "0x14"))
    if not ref:
        sys.exit("PlaceAtMe failed")
    call("Actor", "EnableAI", [False], ref)
    place_in_front(ref, args.dist, args.side)
    keep = SPELLS.get(args.spell, args.spell) if args.spell else None
    removed = strip_spells(ref, keep) if (keep or args.strip) else []
    if args.health:
        call("Actor", "SetActorValue", ["Health", args.health], ref)
    st = load_state()
    st.update({"attacker": ref, "kind": args.kind, "spell": args.spell, "keep": keep, "dist": args.dist, "side": args.side})
    if "home" not in st or args.new_home:
        x, y, z, a = player_frame()
        st["home"] = [x, y, z, a]
    save_state(st)
    print(f"attacker {ref} ({args.kind}) {args.dist} m ahead, {args.side} m right; frozen, pinned; "
          f"spells removed {removed or 'none'}{', kept ' + args.spell if keep else ''}; "
          f"distance {call('ObjectReference', 'GetDistance', [form('0x14')], ref):.0f}")


def console(cmd: str) -> list[str]:
    return tool("console", {"command": cmd, "capture": True}).get("lines", [])


def go_home(st: dict) -> None:
    """Player back to the spot saved at spawn. Papyrus SetPosition on the player did not move it (2026-11-24);
    the console's setpos does."""
    x, y, z, a = st["home"]
    for c in (f"player.setpos x {x:.1f}", f"player.setpos y {y:.1f}", f"player.setpos z {z:.1f}", f"player.setangle z {a:.1f}"):
        console(c)
    time.sleep(0.3)


def set_camera(spec: str) -> None:
    """Third-person orbit round the player (DevBench 'orbit': gameplay input still reaches the player, unlike
    the free camera, which swallowed the ward). The idle vanity camera ends an orbit, so switch it off first."""
    yaw, pitch, zoom = (float(v) for v in spec.split(","))
    console('setini "fAutoVanityModeDelay:Camera" 99999')
    tool("camera", {"action": "setPov", "pov": "third"})
    tool("camera", {"action": "orbit", "yawDeg": yaw, "pitchDeg": pitch, "zoom": zoom})


def cmd_home(_args) -> None:
    st = load_state()
    if "home" not in st:
        sys.exit("no home spot saved (spawn saves one)")
    go_home(st)
    print("player at home:", st["home"])


def cmd_place(args) -> None:
    st = load_state()
    ref = args.ref or st.get("attacker")
    if not ref:
        sys.exit("no attacker (spawn one)")
    place_in_front(ref, args.dist, args.side)
    print(f"{ref} moved: {args.dist} m ahead, {args.side} m right")


def cmd_clear(_args) -> None:
    st = load_state()
    if st.get("attacker"):
        call("ObjectReference", "Disable", [False], st["attacker"], quiet=True)
        call("ObjectReference", "Delete", [], st["attacker"], quiet=True)
        print(f"attacker {st['attacker']} removed")
    st.pop("attacker", None)
    save_state(st)
    if TEST_INI.exists():
        TEST_INI.unlink()
        print("test controls removed")


def cmd_run(args) -> None:
    st = load_state()
    attacker = args.attacker or st.get("attacker")
    if not attacker:
        sys.exit("no attacker: spawn one first")
    t0 = gpu_temp()
    if t0 is not None and t0 >= TEMP_LIMIT:
        sys.exit(f"GPU already at {t0} C (limit {TEMP_LIMIT}); let it cool first")

    if args.manual:
        # No pin either: a pinned attacker cannot turn to follow a player who moves (it stood facing away and
        # never cast, 2026-11-24).
        args.no_ward, args.strafe, args.home, args.cam, args.pin = True, None, False, "", False
        args.place = args.place if args.place is not None else -1  # -1: leave the attacker where it is
    # Same start every run: player home, attacker back in front with its one spell in both hands, camera.
    if args.home and "home" in st:
        go_home(st)
    dist = args.place if args.place is not None else st.get("dist")
    if dist is not None and dist >= 0:
        place_in_front(attacker, dist, args.side if args.side is not None else st.get("side", 0.0))
    if st.get("keep"):
        for hand in (0, 1):  # the AI re-equips base spells (a removed Firebolt came back, 2026-11-24)
            call("Actor", "EquipSpell", [form(st["keep"]), hand], attacker, quiet=True)
    if args.cam:
        set_camera(args.cam)

    run = RUNS / dt.datetime.now().strftime("%Y%m%d-%H%M%S")
    run.mkdir(parents=True)
    write_test_ini(not args.no_trace, args.reaim)
    time.sleep(0.7)  # the DLL re-reads the controls twice a second
    log_start = LOG.stat().st_size if LOG.exists() else 0

    rec = None
    if not args.no_video:
        rec = Recorder(run / "video.mkv", width=args.width)
        rec.start()
    t_start = time.time()
    events: list[tuple[float, str]] = []

    def ev(text: str) -> None:
        events.append((time.time() - (rec.started if rec else t_start), text))

    samples = []
    stop_reason = "time"
    try:
        hold = int(args.seconds * 1000 + 5000)  # the wake-up wait comes out of this too
        if not args.no_ward:
            r = key("down", "mouseLeft", maxHoldMs=hold)
            ev(f"ward button down (lease {r.get('maxHoldMs', hold)} ms)")
        time.sleep(args.lead)
        if args.manual:  # the user raises the ward: wait for it (up to 60 s), then wake the attacker
            effect = fid(call("Game", "GetFormFromFile", [0x851, "PortalSpheres.esp"]))
            print("waiting for the user to raise Reflection Ward...", flush=True)
            t_wait = time.time()
            while time.time() - t_wait < 60 and not call("Actor", "HasMagicEffect", [form(effect)], "0x14", quiet=True):
                time.sleep(0.2)
            ev("user's ward is up" if time.time() - t_wait < 60 else "gave up waiting for the ward")
        cast_spell = SPELLS.get(args.cast, args.cast) if args.cast else None
        cast_done, cast_next, cast_marker = 0, args.cast_at, None
        if cast_spell:
            # Scripted casts (2026-11-24): the AI never chose Thunderbolt, and an awake attacker walks into melee.
            # The attacker stays frozen; it is turned to face the player before each Spell.Cast at the player.
            ev(f"scripted casts: {args.cast} ({cast_spell}) x{args.cast_count} every {args.cast_every} s, attacker frozen")
        else:
            # Wake the attacker unpinned: pinned (SetDontMove) it cannot turn to face the player, never gets line of
            # sight and only "searches" (2026-11-24). Pin it once it sees the player, if asked.
            call("Actor", "SetDontMove", [False], attacker, quiet=True)
            call("Actor", "EnableAI", [True], attacker)
            call("Actor", "StartCombat", [form("0x14")], attacker)
            ev("attacker AI on, combat started")
            t_wake = time.time()
            while time.time() - t_wake < 4.0:
                if call("Actor", "GetCombatState", [], attacker, quiet=True) == 1 and call("Actor", "HasLOS", [form("0x14")], attacker, quiet=True):
                    ev("attacker in combat with line of sight")
                    break
                time.sleep(0.2)
            else:
                ev("attacker still has no line of sight after 4 s")
            if args.pin:
                call("Actor", "SetDontMove", [True], attacker, quiet=True)
                ev("attacker pinned")
        strafe_on = False
        slid: set[int] = set()
        t_run = time.time()
        while time.time() - t_run < args.seconds - args.lead:
            t = time.time() - t_run
            if cast_spell and cast_done < args.cast_count and t >= cast_next:
                # A frozen NPC's Spell.Cast fires wherever its body aims (all 3 Lightning Bolts missed, 2026-11-24).
                # Fire from an XMarker 50 units in front of the attacker's chest instead, BLAMED on the attacker:
                # RemoteCast from a marker aims at the target (the echo does the same).
                ax, ay, az = pos(attacker)
                px, py, _, _ = player_frame()
                dx, dy = px - ax, py - ay
                dl = math.hypot(dx, dy) or 1.0
                if not cast_marker:
                    cast_marker = fid(call("ObjectReference", "PlaceAtMe", [form("0x3B"), 1, False, False], attacker))
                call("ObjectReference", "SetPosition", [ax + dx / dl * 50, ay + dy / dl * 50, az + 100], cast_marker, quiet=True)
                call("Spell", "RemoteCast", [form(cast_marker), form(attacker), form("0x14")], cast_spell)
                cast_done += 1
                cast_next += args.cast_every
                ev(f"scripted cast {cast_done}/{args.cast_count}: {args.cast} at the player ({math.hypot(px - ax, py - ay) / 70:.1f} m)")
            if args.strafe and not strafe_on and t >= args.strafe_at:
                key("down", "d" if args.strafe == "right" else "a", maxHoldMs=int(args.strafe_for * 1000))
                strafe_on = True
                ev(f"player strafes {args.strafe} for {args.strafe_for} s")
            if args.slide and t >= args.slide_at:
                # move the attacker sideways a step at a time
                step = args.slide / max(1, args.slide_steps)
                n = min(int((t - args.slide_at) / args.slide_every), args.slide_steps - 1)
                if len(slid) <= n:  # every step that is due, even if sampling made us late
                    slid.add(len(slid))
                    ax, ay, az = pos(attacker)
                    _, _, _, pa = player_frame()
                    rr = math.radians(pa)
                    call("ObjectReference", "SetPosition", [ax + math.cos(rr) * step * 70, ay - math.sin(rr) * step * 70, az], attacker)
                    ev(f"attacker slid {step:+.1f} m (step {len(slid)}/{args.slide_steps})")
            s = {"t": round(time.time() - (rec.started if rec else t_start), 2)}
            s["att_hp"] = call("Actor", "GetActorValue", ["Health"], attacker, quiet=True)
            s["att_x"], s["att_y"], _ = pos(attacker)
            s["pl_x"], s["pl_y"], s["pl_z"] = (round(v, 1) for v in pos("0x14"))
            s["pl_hp"] = call("Actor", "GetActorValue", ["Health"], "0x14")
            s["pl_mg"] = call("Actor", "GetActorValue", ["Magicka"], "0x14")
            samples.append(s)
            if len(samples) % 4 == 0:
                tc = gpu_temp()
                if tc is not None and tc >= TEMP_LIMIT:
                    stop_reason = f"GPU {tc} C"
                    break
            time.sleep(0.2)
    finally:
        call("Actor", "EnableAI", [False], attacker, quiet=True)
        call("ObjectReference", "InterruptCast", [], attacker, quiet=True)
        ev("attacker AI off")
        try:
            tool("input", {"action": "releaseAll", "device": "keyboard"})
        except DevBenchError:
            pass
        ev("ward button released")
        time.sleep(0.6)
        if rec:
            rec.stop()

    # Evidence
    lines = []
    if LOG.exists():
        with open(LOG, "rb") as f:
            f.seek(log_start)
            lines = f.read().decode("utf-8", "replace").splitlines()
    (run / "log.txt").write_text("\n".join(lines), encoding="utf-8")
    with open(run / "samples.csv", "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["t", "att_hp", "att_x", "att_y", "pl_x", "pl_y", "pl_z", "pl_hp", "pl_mg"])
        w.writeheader()
        w.writerows(samples)
    (run / "events.txt").write_text("\n".join(f"{t:6.2f}  {e}" for t, e in events))
    if rec and (run / "video.mkv").exists():
        contact_sheet(run / "video.mkv", run / "sheet.jpg", 0, args.seconds + 1.5, fps=args.sheet_fps)

    def count(tag: str) -> int:
        return sum(tag in l for l in lines)
    hp = [s["att_hp"] for s in samples if isinstance(s.get("att_hp"), (int, float))]
    summary = [
        f"run {run.name}: attacker {attacker} ({st.get('kind')}, {st.get('spell')}), {args.seconds} s, reaim {args.reaim}, "
        f"strafe {args.strafe or '-'}, slide {args.slide or 0} m; stopped by {stop_reason}",
        f"video: {'none' if not rec else rec.encoder}; GPU {t0} -> {gpu_temp()} C",
        f"attacker health {hp[0] if hp else '?'} -> {hp[-1] if hp else '?'}; player Magicka "
        f"{samples[0]['pl_mg'] if samples else '?'} -> {samples[-1]['pl_mg'] if samples else '?'}",
        f"streams/one-shots absorbed {count('[ward hit] ')} (new spell or attacker), broken/friendly hits "
        f"{sum('[ward hit] raw' in l and not l.rstrip().endswith('status 1') for l in lines)}, "
        f"echo casts {count('[echo] ') - count('[echo] stream') - count('caster marker')}, re-aims {count('re-aim (mode')}, "
        f"ward ended {count('[ward] down')}x (last should be the release), reflects {count('[reflect] missile') + count('[reflect] arrow')}, "
        f"echo projectile lines {count('[trace] echo')}, echo impacts {sum('IMPACT' in l and '[trace] echo' in l for l in lines)}, "
        f"attack impacts {sum('IMPACT' in l and '[trace] attack' in l for l in lines)}",
        "events:", *[f"  {t:6.2f}  {e}" for t, e in events],
    ]
    (run / "summary.txt").write_text("\n".join(summary))
    print("\n".join(summary))
    print(f"evidence in {run}")


def cmd_sheet(args) -> None:
    run = Path(args.run)
    out = run / f"sheet_{args.start:g}-{args.end:g}.jpg"
    contact_sheet(run / "video.mkv", out, args.start, args.end, fps=args.fps, width=args.width, cols=args.cols)
    print(out)


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status").set_defaults(fn=cmd_status)

    s = sub.add_parser("spawn", help="place an attacker in front of the player, frozen and pinned")
    s.add_argument("kind", help=f"t:<{'|'.join(TEST_ACTORS)}> (test plugin, preferred), {', '.join(ATTACKERS)} or a base FormID")
    s.add_argument("--spell", help=f"keep only this spell: {', '.join(SPELLS)} or a FormID")
    s.add_argument("--strip", action="store_true", help="remove all spells even without --spell")
    s.add_argument("--dist", type=float, default=5.0, help="metres in front")
    s.add_argument("--side", type=float, default=0.0, help="metres to the right (negative = left)")
    s.add_argument("--health", type=float, help="set the attacker's health")
    s.add_argument("--new-home", action="store_true", help="save the player's current spot as the run start")
    s.set_defaults(fn=cmd_spawn)

    sub.add_parser("home", help="player back to the saved start spot").set_defaults(fn=cmd_home)

    s = sub.add_parser("place", help="move the attacker relative to the player")
    s.add_argument("--dist", type=float, default=5.0)
    s.add_argument("--side", type=float, default=0.0)
    s.add_argument("--ref")
    s.set_defaults(fn=cmd_place)

    s = sub.add_parser("run", help="hold the ward, let the attacker fight, record and collect")
    s.add_argument("--seconds", type=float, default=6.0)
    s.add_argument("--lead", type=float, default=0.8, help="seconds of ward before the attacker wakes")
    s.add_argument("--reaim", type=int, default=2, choices=[0, 1, 2, 3])
    s.add_argument("--home", action=argparse.BooleanOptionalAction, default=True, help="player back to the saved spot first")
    s.add_argument("--place", type=float, help="attacker distance in m (default: the spawn distance)")
    s.add_argument("--side", type=float, help="attacker metres to the right")
    s.add_argument("--cam", default="90,50,1", help="orbit camera 'yaw,pitch,zoom' (yaw 0 behind, 90 side); '' = leave it")
    s.add_argument("--strafe", choices=["left", "right"])
    s.add_argument("--strafe-at", type=float, default=2.0)
    s.add_argument("--strafe-for", type=float, default=1.5)
    s.add_argument("--slide", type=float, default=0.0, help="metres to slide the attacker sideways during the run")
    s.add_argument("--slide-at", type=float, default=2.0)
    s.add_argument("--slide-steps", type=int, default=6)
    s.add_argument("--slide-every", type=float, default=0.3)
    s.add_argument("--attacker")
    s.add_argument("--pin", action=argparse.BooleanOptionalAction, default=True,
                   help="pin the attacker (SetDontMove) once it sees the player (default on)")
    s.add_argument("--no-ward", action="store_true")
    s.add_argument("--manual", action="store_true",
                   help="the user drives the player: no ward hold, no strafe, no player reset, camera left alone")
    s.add_argument("--cast", help="keep the attacker frozen and make it Spell.Cast this at the player "
                   "(flames, firebolt, sparks, lightning, chain, thunderbolt, force or a FormID)")
    s.add_argument("--cast-at", type=float, default=1.0, help="seconds into the run of the first scripted cast")
    s.add_argument("--cast-every", type=float, default=3.0)
    s.add_argument("--cast-count", type=int, default=3)
    s.add_argument("--no-video", action="store_true")
    s.add_argument("--no-trace", action="store_true")
    s.add_argument("--width", type=int, default=1280)
    s.add_argument("--sheet-fps", type=float, default=2.0)
    s.set_defaults(fn=cmd_run)

    s = sub.add_parser("sheet", help="contact sheet of part of a run's video")
    s.add_argument("run")
    s.add_argument("--start", type=float, default=0.0)
    s.add_argument("--end", type=float, default=4.0)
    s.add_argument("--fps", type=float, default=8.0)
    s.add_argument("--width", type=int, default=400)
    s.add_argument("--cols", type=int, default=5)
    s.set_defaults(fn=cmd_sheet)

    s = sub.add_parser("clear", help="remove the attacker and the test controls")
    s.set_defaults(fn=cmd_clear)

    args = p.parse_args()
    try:
        args.fn(args)
    except DevBenchError as e:
        sys.exit(str(e))


if __name__ == "__main__":
    main()
