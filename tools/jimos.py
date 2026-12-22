#!/usr/bin/env python3
"""jimos: one command for working on JimOS (issue #29).

Targets: the simulator (jimos-sim, the whole OS on this computer, headless) and the device (over USB, libusb). Not every verb reaches every target yet.

usage:
  jimos check [--device [--full] [--modules]] [--all]
                                           the gates, run before every commit (tools/check.py; --help says
                                           what each tier runs): --device too when core/ changed, --all at
                                           milestones and before a release. There is no CI
  jimos worktree NAME | --remove NAME      a git worktree for a parallel agent: ../jimos-NAME on branch
                                           lane/NAME (tools/worktree.py; docs/parallel.md)
  jimos bootstrap [--clean]                build the Blackfin toolchain into .cache/toolchain
                                           (tools/bootstrap-toolchain.sh; finished steps are skipped)

  jimos sim [--watch] [--record OUT.mp4] [--frameless] [--do "CMDS"] [jimos-sim options]
                                           the simulator. It, ui and screenshot load the modules `jimos module
                                           push --target sim` put in build/host/sim-modules (`jimos test` never
                                           does). At a terminal, with no --do: in real time, its commands typed,
                                           `jimos watch --target sim` attaching a window. --watch: that, with a
                                           window (SDL2; closing it ends the simulator). --record without
                                           --watch: the session of --do or stdin as a video, on the simulator's
                                           virtual clock, so it is quick and the same every time (needs ffmpeg).
                                           Otherwise the commands from --do or stdin (or --script FILE), on the
                                           virtual clock. --frameless: the screen alone at 4x
  jimos ui [--do "CMDS"]                   what is on screen as JSON, after the commands
  jimos screenshot OUT.png [--bezel] [--do "CMDS"]
                                           the screen as a PNG, after the commands; --bezel dims what the
                                           unit's bezel hides (outside the safe area)
  jimos screenshot OUT.png --target device
                                           what a running jimos-os image shows (E64, vendor request 7; reads
                                           only), about 1,600 requests
  jimos watch [--target device|sim] [--record OUT.mp4] [--for SECONDS] [--frameless]
              [--no-sound] [--no-screen] [--do "CMDS"] [--keys]
                                           the unit (or a running `jimos sim`) live in a window (SDL2): its
                                           screen in the website's drawing of the unit, the keys lit as pressed,
                                           its sound played; a click, the wheel or the computer's keys (--keys
                                           lists them) play it. Until Ctrl-C, the window closes or --for passes.
                                           --record: kept as a video too, as the window shows it (needs
                                           ffmpeg). --no-screen: no window (without --record, the sound alone,
                                           the unit asked for no screen stream); --no-sound: none played.
                                           --do: commands meanwhile. --frameless: the screen alone
  jimos test [--update-goldens] [NAME...]  the core's simulator sessions, tests/ui (all, or the NAMEd ones)
                                           A module's sessions are in its folder: jimos module test DIR
  jimos sdk export [DIR]                   the module SDK (default build/sdk): build a module in its own folder,
                                           anywhere (tools/jimos_sdk.py; docs/modules.md)
  jimos sdk package                        the SDK as a download for this computer, into build/sdk-package/

  jimos login [--no-browser] | --token     this computer approved on jimos.biz (the module registry), its token saved
                                           in ~/.config/jimos/registry.json; logout forgets it, whoami says whose
  jimos publish DIR... | --official        module folders to the registry (--official: web/registry/official.json)
  jimos yank|unyank ID VERSION             a release out of the registry's listings, or back (tools/jimos_registry.py;
                                           `jimos login --help`; --registry URL for another)
  jimos run IMAGE.ldr [--target device]
                                           run an image from RAM on a unit running jimos-os (E45; SAFETY.md
                                           S5): built and safety-checked first (refused if either fails),
                                           packaged and checked (S2), then sent over USB and started.
                                           Nothing is installed: the next power-on runs the installed image.
  jimos log [--target device] [--once | --for SECONDS] [--json]
                                           a running JimOS image's log (jimos-os, E37): new lines as they
                                           come until Ctrl-C; --once: what is there now, then exit; --for N:
                                           follow for N seconds, then exit (for agents).
                                           Target device by default (USB).
                                           In the simulator the log is jimos-sim's stderr.

  jimos do "CMDS" [--target device]
                                           input events to a running jimos-os image over USB (E61; SAFETY.md
                                           S5's developer commands): down NAME, up NAME, tap NAME [MS],
                                           turn ENC N, wait MS (names as jim/input.h's: c4, f3#, synth, enc1)

  jimos record OUT.jss [--for SECONDS] [--no-setup] [--target device]
                                           a bug heard on the unit made a simulator session (issue #106): the keys
                                           pressed and the encoders turned on it, read from its log at their times,
                                           until Ctrl-C, --for passes or the unit restarts; the setup it last saved
                                           (live/setup, read only) beside it as OUT.setup, put in the store first
                                           (--no-setup: the defaults). `jimos sim --script OUT.jss` replays it; add
                                           expect lines and it is a test. Start from a mode key (the mode on screen
                                           is saved only with a change), and touch nothing for 5 s before (a change
                                           is saved once it settles)

  jimos perf read LOG.txt | capture RUN.json [--for SECONDS] | sim | diff BEFORE.json AFTER.json
                                           the core's performance as numbers to compare (E373; tools/perf.py,
                                           `jimos perf --help`): the unit's 10 s report lines (read from its
                                           log; nothing is sent to it) or the simulator's cycle benchmark, as a
                                           run; diff: two runs side by side

  jimos clock [--target device|sim] [--json]
                                           the unit's date and time (E278, vendor request 16; reads only), the
                                           computer's, and how far apart they are (read as the unit's second
                                           changes, so to a few hundredths of a second)
  jimos clock set ["YYYY-MM-DD HH:MM:SS"] [--target device|sim]
                                           set the unit's clock (SAFETY.md S5's developer commands, S11): to the
                                           time given, or without one to this computer's local time now; then
                                           read it back as `jimos clock` does. The unit keeps the time as it is
                                           given: it has no time zone and no daylight saving, so it is local
                                           time as of the set. A real date, 2011-01-01 to 2099-09-18. Only this
                                           command (and the unit's own clock page) sets the clock: nothing does
                                           it as a side effect. --target sim: the simulator's pretend clock,
                                           for tests

  jimos crash [--target device] [--elf IMAGE.elf] [--json]
                                           the last crash a running jimos-os image found (E69, vendor request
                                           8; reads only): its cause, registers and stack, addresses resolved
                                           with the ELF of the image that crashed (found by its identity in
                                           build/bfin-sim/platform/op1, or --elf)

  jimos ls [PATH] [--json] | pull PATH OUT | push FILE PATH | rm PATH [--target device]
                                           a running jimos-os image's files (ADR 0011, vendor requests 9-12;
                                           SAFETY.md S5): a directory's entries; a file into OUT (never
                                           overwritten); FILE written as PATH, atomically (the old one stays
                                           unless all of it arrived with its CRC), waiting until it is on the
                                           NAND; a file or an empty directory removed. Paths from the root
                                           ("samples/kick.wav"); TE-BOOT's /OP1_vdk.ldr and /samsung.dat refused
  jimos backup OUT.tar [--all] [--target device]
                                           every file of a running jimos-os image into a tar archive (reads
                                           only), but /OP1_vdk.ldr (TE-BOOT's copy of the firmware) unless --all
  jimos restore IN.tar|DIR [--target device]
                                           a backup's files (or a directory tree's) pushed back, each as push
                                           does; TE-BOOT's files left as they are

  jimos device [status [--json] | claim [--for MINUTES] [--note TEXT] [--wait MINUTES] | release [--force]]
                                           who holds the unit (docs/parallel.md, tools/device_lock.py). Every
                                           --target device command above takes the claim, or renews it, for
                                           15 minutes; it is refused while another holder ($JIMOS_AGENT, or
                                           the checkout's directory name) has it. claim: hold it longer, with
                                           a note (--wait: until the unit is free, at most MINUTES);
                                           release: give it back (--force: the owner breaks a claim).
                                           status also says what image was last run on the unit. Working
                                           alone, you never need these: the claim is taken for you

  jimos module list|info|test|check|build|new|push|install|remove ...
                                           the modules (ADR 0016; docs/modules.md): list [--json], info DIR|ID
                                           [--json], test DIR [--device] (exactly its tests), check DIR [--device]
                                           (module.json against the descriptor, layering, tests), build DIR (both
                                           targets, checks, then the .jmod), new NAME [--kind KIND] [DIR] (a working
                                           module to start from), push|install|remove --target sim|device; usage:
                                           jimos module help

CMDS are simulator commands separated by ';', for example "press drum; turn enc1 5; down help".
Each command builds what it needs first (cmake --build --preset host). Exit status, every command (issue #108):
0 ok; 1 a test or expectation failed, or the unit (or the registry) refused or didn't answer; 2 bad usage or a
build failure. --json, for tools and agents: ui (always JSON), log, ls, crash, clock, device status, module list
and info, perf's runs (files). The rest print text for people, and their exit status is what to read.
"""
from __future__ import annotations

import importlib.util
import io
import json
import os
import re
import signal
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# In the module SDK (tools/jimos_sdk.py) this file is DIR/tools/jimos.py beside DIR/sdk.json, run by `jimos` (bin/jimos):
# the SDK's simulator, nothing built, and the folder sdk.json names (or DIR/sim-modules) watched
IN_SDK = (ROOT / "sdk.json").exists()
SIM = ROOT / "host" / "sim" / "jimos-sim" if IN_SDK else \
    ROOT / "build" / "host" / "platform" / "sim" / ("jimos-sim.exe" if os.name == "nt" else "jimos-sim")
STAGE = ROOT / "host" / "sim" / "jimos-stage" if IN_SDK else \
    ROOT / "build" / "host" / "platform" / "host" / "stage" / ("jimos-stage.exe" if os.name == "nt" else "jimos-stage")
WATCH_WINDOW = ROOT / "host" / "sim" / "jimos-watch" if IN_SDK else \
    ROOT / "build" / "host" / "platform" / "host" / "stage" / ("jimos-watch.exe" if os.name == "nt" else "jimos-watch")
SESSIONS = ROOT / "tests" / "ui"


def build() -> None:
    if IN_SDK:
        return
    if not (ROOT / "build" / "host" / "CMakeCache.txt").exists():
        run_quiet(["cmake", "--preset", "host"])
    run_quiet(["cmake", "--build", "--preset", "host", "--target", "jimos-sim", "jimos-stage"])


def build_window() -> None:
    """jimos-watch, the window: built when SDL2 is found (platform/host/stage/CMakeLists.txt); looked for again, in
    case it was installed since."""
    if IN_SDK:
        return
    build()
    target = ["cmake", "--build", "--preset", "host", "--target", "jimos-watch"]
    if subprocess.run(target, cwd=ROOT, capture_output=True).returncode != 0:
        run_quiet(["cmake", "--preset", "host"])
        if subprocess.run(target, cwd=ROOT, capture_output=True).returncode != 0:
            sys.exit(tool("stage_window").SDL_HINT)


def usage(text: str) -> None:
    """Bad usage, or a build failure: said, and exit status 2 (a refusal or a failure on the way is 1, issue #108)."""
    print(text, file=sys.stderr)
    sys.exit(2)


def run_quiet(cmd: list[str]) -> None:
    done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout + done.stderr)
        usage(f"jimos: build failed: {' '.join(cmd)}")


WATCH = ["--modules", str(ROOT / json.loads((ROOT / "sdk.json").read_text()).get("sim_modules", "sim-modules"))
         if IN_SDK else str(ROOT / "build" / "host" / "sim-modules")]  # where `module push --target sim` puts them


def sim_with(commands: str, extra: list[str]) -> int:
    """ui, screenshot: one session of the simulator, with the modules pushed to it as `jimos sim` has them (the
    sessions of `jimos test` have none: a golden never depends on what was pushed)."""
    script = "\n".join(c.strip() for c in commands.split(";")) + "\n" + "\n".join(extra) + "\n"
    return subprocess.run([str(SIM), *WATCH], input=script, text=True, cwd=os.getcwd()).returncode


def take_do(args: list[str]) -> tuple[str, list[str]]:
    if "--do" in args:
        i = args.index("--do")
        if i + 1 >= len(args):
            usage("jimos: --do needs the commands, for example --do \"press drum; turn enc1 5\"")
        return args[i + 1], args[:i] + args[i + 2:]
    return "", args


def test(args: list[str]) -> int:
    update = "--update-goldens" in args
    names = [a for a in args if not a.startswith("-")]
    sessions = sorted(SESSIONS.glob("*.jss"))
    if names:
        sessions = [s for s in sessions if s.stem in names]
        missing = set(names) - {s.stem for s in sessions}
        if missing:
            usage(f"jimos: no session {', '.join(sorted(missing))} in {SESSIONS.relative_to(ROOT)}")
    failed = []
    for session in sessions:
        cmd = [str(SIM), "--script", str(session.relative_to(ROOT))] + (["--update-goldens"] if update else [])
        done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        status = "ok" if done.returncode == 0 else "FAIL"
        print(f"{status:4} {session.relative_to(ROOT)}")
        if done.returncode != 0 or update:
            sys.stdout.write("".join("     " + line + "\n" for line in done.stdout.splitlines()))
        if done.returncode != 0:
            failed.append(session.stem)
            log = done.stderr.splitlines()[-10:]
            if log:
                print("     last log lines:")
                sys.stdout.write("".join("       " + line + "\n" for line in log))
    print(f"{len(sessions) - len(failed)} of {len(sessions)} sessions passed")
    return 1 if failed else 0


LOG_REQUEST = 3
LINE = re.compile(r"^\[\s*(\d+)\.(\d{3})\] (\w+)\s+([^:]+): (.*)$")


def tool(name: str):
    """A sibling tool as a module (python -I does not put this directory on the path)."""
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def option(args: list[str], name: str, default: str) -> str:
    if name in args:
        i = args.index(name)
        if i + 1 < len(args):
            return args[i + 1]
        usage(f"jimos: {name} needs a value")
    return default


def positional(args: list[str], dashes: str = "-") -> list[str]:
    """The arguments that are neither options nor the value of --target."""
    values = (option(args, "--target", ""),)
    return [a for a in args if not a.startswith(dashes) and a not in values]


def connect(verb: str, args: list[str], hint: str = ""):
    """A running jimos-os image's vendor requests, on the unit (over USB: tools/op1_usb.py's Device, which takes or
    renews the unit's claim before it opens anything), as two functions:
    read(request, at): up to 64 bytes from the image, `at` going in the request's value and index;
    send(request, value, index, data): a developer command (SAFETY.md S5); raises OSError when refused."""
    target = option(args, "--target", "device")
    if target == "device":
        dev = tool("op1_usb").Device(f"jimos {verb}")
        return (lambda request, at: dev.vendor_in(request, 64, at & 0xFFFF, at >> 16)), dev.vendor_out
    usage(f"jimos: {verb} --target device{hint}")


def log(args: list[str]) -> int:
    once, as_json = "--once" in args, "--json" in args
    until = time.monotonic() + float(option(args, "--for", "0")) if "--for" in args else None
    read, _ = connect("log", args, " (in the simulator the log is jimos-sim's stderr)")

    def emit(line: str) -> None:
        if not as_json:
            print(line, flush=True)
            return
        m = LINE.match(line)
        if m:
            record = {"t": int(m[1]) * 1000 + int(m[2]), "level": m[3], "module": m[4], "text": m[5]}
        else:
            record = {"text": line}
        print(json.dumps(record), flush=True)

    pos, partial = 0, ""
    try:
        while True:
            reply = read(LOG_REQUEST, pos)
            if len(reply) < 4:
                sys.exit(f"jimos: short log reply {reply.hex()} (is the image jimos-os, E37 or later?)")
            start = int.from_bytes(reply[:4], "little")
            data = reply[4:].decode("ascii", errors="replace")
            if start > pos:
                emit(f"[... {start - pos} bytes overwritten before they were read]")
            elif start < pos:
                emit("[... the device restarted with a new log]")
                partial = ""
            pos = start + len(reply) - 4
            partial += data
            *lines, partial = partial.split("\n")
            for line in lines:
                emit(line)
            if until is not None and time.monotonic() >= until:
                return 0
            if not data:
                if once:
                    return 0
                time.sleep(0.1)
    except KeyboardInterrupt:
        return 0
    except OSError as e:
        sys.exit(f"jimos: log: {e}")


SCREEN_REQUEST, SCREEN_SIZE = 7, 0xFFFFFFFF  # E64: hal_op1.c's comment
STREAM_REQUEST, STREAM_ENDPOINT, STREAM_HEADER = 14, 0x87, 16  # E188: the screen stream (hal_op1.c's copy_begin)


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    """An 8-bit RGB PNG, unfiltered."""
    def chunk(kind: bytes, data: bytes) -> bytes:
        return len(data).to_bytes(4, "big") + kind + data + zlib.crc32(kind + data).to_bytes(4, "big")
    rows = b"".join(b"\0" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))
    ihdr = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes((8, 2, 0, 0, 0))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(rows, 9))
                     + chunk(b"IEND", b""))


def stream_frame(dev, seconds: float = 3.0) -> tuple[int, int, bytes] | None:
    """One whole frame from the unit's screen stream (E188): the frame shown last, copied between two presents, so
    never part of the next (issue #129). Width, height and the pixels column by column; None if none came (an image
    before E188). The stream is stopped again after it."""
    dev.claim(0)
    dev.vendor_out(STREAM_REQUEST, 1, 0, b"")
    try:
        pending, until = b"", time.monotonic() + seconds
        while time.monotonic() < until:
            pending += dev.bulk_in(STREAM_ENDPOINT, STREAM_HEADER + 320 * 160 * 2 + 512, 200)
            start = pending.find(b"JSCR")
            if start < 0:
                pending = pending[-3:]  # a frame cut off by a stream stopped before: wait for the next start
                continue
            pending = pending[start:]
            if len(pending) < STREAM_HEADER:
                continue
            width, height = struct.unpack("<HH", pending[12:16])
            if len(pending) >= STREAM_HEADER + width * height * 2:
                return width, height, pending[STREAM_HEADER:STREAM_HEADER + width * height * 2]
        return None
    finally:
        dev.vendor_out(STREAM_REQUEST, 0, 0, b"")


def screenshot_target(out: str, args: list[str]) -> int:
    """The screen of a running jimos-os image on the unit, column by column, as a PNG: one whole frame from its screen
    stream; from request 7 if the image has none (read while it may be redrawn: it can mix two frames)."""
    if option(args, "--target", "device") != "device":
        usage("jimos: screenshot --target device")
    dev = tool("op1_usb").Device("jimos screenshot")
    started = time.monotonic()
    try:
        got = stream_frame(dev)
    except OSError:
        got = None
    if got:
        width, height, data = got
    else:
        print("jimos: screenshot: no screen stream (an image before E188?): read as shown, which can mix two frames",
              file=sys.stderr)
        width, height, data = screen_read(lambda request, at: dev.vendor_in(request, 64, at & 0xFFFF, at >> 16))
    rgb = bytearray(width * height * 3)
    for x in range(width):
        for y in range(height):
            at = (x * height + y) * 2
            v = data[at] | data[at + 1] << 8
            r, g, b = v >> 11, (v >> 5) & 0x3F, v & 0x1F
            o = (y * width + x) * 3
            rgb[o:o + 3] = bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    write_png(Path(out), width, height, bytes(rgb))
    print(f"jimos: {out}: {width}x{height} in {time.monotonic() - started:.1f} s")
    return 0


def screen_read(read) -> tuple[int, int, bytes]:
    """The screen as shown, by request 7 (E64), 64 bytes at a time."""
    try:
        size = read(SCREEN_REQUEST, SCREEN_SIZE)
    except OSError as e:
        sys.exit(f"jimos: screenshot: {e} (is the image jimos-os, E64 or later?)")
    if len(size) != 4:
        sys.exit(f"jimos: screenshot: odd size reply {size.hex()}")
    width, height = int.from_bytes(size[:2], "little"), int.from_bytes(size[2:], "little")
    total, data = width * height * 2, bytearray()
    while len(data) < total:
        part = read(SCREEN_REQUEST, len(data))
        if not part:
            sys.exit(f"jimos: screenshot: empty reply at {len(data)}")
        data += part
    return width, height, bytes(data)


CRASH_REQUEST, CRASH_SIZE = 8, 256  # E69: platform/op1/src/crash.h's record
CRASH_KINDS = {1: "exception", 2: "hardware error", 3: "no clean restart (a hang, or the power)",
               4: "the audio stopped for 2 s"}
EXCAUSES = {0x21: "undefined instruction", 0x22: "illegal instruction combination", 0x23: "data access violation",
            0x24: "misaligned data access", 0x25: "unrecoverable event", 0x26: "data CPLB miss",
            0x27: "data CPLB multiple hits", 0x28: "watchpoint", 0x2A: "misaligned instruction fetch",
            0x2B: "instruction access violation", 0x2C: "instruction CPLB miss",
            0x2D: "instruction CPLB multiple hits", 0x2E: "supervisor resource in user mode"}
BFIN_BIN = ROOT / ".cache/toolchain/bfin/bin"


def crash(args: list[str]) -> int:
    """The crash record of a running jimos-os image, decoded, with addresses resolved against the ELF."""
    read, _ = connect("crash", args)
    data = bytearray()
    try:
        while len(data) < CRASH_SIZE:
            part = read(CRASH_REQUEST, len(data))
            if not part:
                break
            data += part
    except OSError as e:
        sys.exit(f"jimos: crash: {e} (is the image jimos-os, E69 or later?)")
    if len(data) != CRASH_SIZE:
        sys.exit(f"jimos: crash: {len(data)} bytes, not {CRASH_SIZE}")
    w = [int.from_bytes(data[i:i + 4], "little") for i in range(0, CRASH_SIZE, 4)]
    as_json = "--json" in args
    if w[0] != 0x4A435231 or w[63] != (~sum(w[:63])) & 0xFFFFFFFF:
        print(json.dumps({"recorded": False}) if as_json else "jimos: no crash recorded (no valid record)")
        return 0
    kind, r, p = w[1], w[2:10], w[10:16]
    sp, fp, astat, rets, retx, reti, retn, seqstat = w[16:24]
    pc, uptime, identity, shown, count, dcplb, icplb = w[24:31]
    stack = w[31:63]

    elf = option(args, "--elf", "")
    candidates = [Path(elf)] if elf else sorted((ROOT / "build/bfin-sim/platform/op1").glob("*.elf"),
                                                 key=lambda e: e.name != "jimos-os.elf")
    elf_path = None
    for e in candidates:
        nm = subprocess.run([str(BFIN_BIN / "bfin-elf-nm"), str(e)], capture_output=True, text=True)
        if any(line.split()[-1] == "_jim_crash_handle" and int(line.split()[0], 16) == identity
               for line in nm.stdout.splitlines() if line.strip()):
            elf_path = e
            break
    if elf_path is None and elf:
        print(f"jimos: warning: {elf} is not the build that crashed (identity {identity:08X}); names may be wrong")
        elf_path = Path(elf)

    symbols: list[tuple[int, str]] = []
    if elf_path is not None:
        nm = subprocess.run([str(BFIN_BIN / "bfin-elf-nm"), "-n", str(elf_path)], capture_output=True, text=True)
        for line in nm.stdout.splitlines():
            parts = line.split()
            if len(parts) == 3 and parts[1] in "Tt":
                symbols.append((int(parts[0], 16), parts[2].lstrip("_")))

    def where(addr: int) -> str:
        """The function holding `addr` (the nearest code symbol at or below it, within 64 KB), or ''."""
        best = None
        for at, name in symbols:
            if at > addr:
                break
            best = (at, name)
        return f"  {best[1]}+{addr - best[0]:#x}" if best and addr - best[0] < 0x10000 else ""

    what = CRASH_KINDS.get(kind, f"kind {kind}")
    if kind == 1:
        what += f": {EXCAUSES.get(seqstat & 0x3F, f'EXCAUSE {seqstat & 0x3F:#04x}')}"
    elif kind == 2:
        what += f": HWERRCAUSE {(seqstat >> 14) & 0x1F:#04x}"
    if as_json:
        def at(addr: int) -> str | None:
            return where(addr).strip() or None
        record = {"recorded": True, "kind": kind, "what": what, "uptime_s": uptime / 1000, "in_a_row": count,
                  "shown": bool(shown), "image": elf_path.name if elf_path else None, "identity": f"{identity:08X}",
                  "pc": f"{pc:08X}", "pc_at": at(pc)}
        if kind in (1, 2):
            record.update({"rets": f"{rets:08X}", "rets_at": at(rets), "retx": f"{retx:08X}", "reti": f"{reti:08X}",
                           "retn": f"{retn:08X}", "seqstat": f"{seqstat:08X}", "astat": f"{astat:08X}",
                           "r": [f"{v:08X}" for v in r], "p": [f"{v:08X}" for v in p], "sp": f"{sp:08X}",
                           "fp": f"{fp:08X}", "dcplb_fault": f"{dcplb:08X}", "icplb_fault": f"{icplb:08X}",
                           "stack": [{"offset": i * 4, "value": f"{v:08X}", "at": at(v)} for i, v in enumerate(stack)]})
        print(json.dumps(record, indent=2))
        return 0
    print(f"crash: {what}")
    print(f"  after {uptime / 1000:.1f} s; {count} in a row within 10 s of start; "
          f"{'already shown' if shown else 'not shown yet'}")
    print(f"  image: {elf_path.name if elf_path else 'unknown build'} (identity {identity:08X})")
    print(f"  PC    {pc:08X}{where(pc)}")
    if kind in (1, 2):
        print(f"  RETS  {rets:08X}{where(rets)}")
        print(f"  RETX  {retx:08X}  RETI {reti:08X}  RETN {retn:08X}  SEQSTAT {seqstat:08X}  ASTAT {astat:08X}")
        print("  " + "  ".join(f"R{i} {v:08X}" for i, v in enumerate(r)))
        print("  " + "  ".join(f"P{i} {v:08X}" for i, v in enumerate(p)) + f"  SP {sp:08X}  FP {fp:08X}")
        print(f"  DCPLB fault {dcplb:08X}  ICPLB fault {icplb:08X}")
        print("  stack (from SP), code addresses resolved:")
        for i, v in enumerate(stack):
            name = where(v)
            if name or i < 8:
                print(f"    SP+{i * 4:3d}  {v:08X}{name}")
    return 0


CHUNK_REQUEST, RUN_REQUEST, RUN_VALUE = 4, 5, 0x7E57
CHUNK = 56  # bytes a request (the unit takes 64; 56 since E45)


def run(args: list[str]) -> int:
    paths = positional(args)
    if len(paths) != 1:
        usage("jimos: run IMAGE.ldr [--target device]")
    target = option(args, "--target", "device")
    if target == "device":
        tool("device_lock").guard("jimos run")  # before a build that can take minutes (docs/parallel.md)
    # Build first and check the safety rules: an image left over from an earlier build is never sent by mistake (E59:
    # a failed build behind a pipe sent the previous image twice).
    for step in (["cmake", "--build", "--preset", "bfin-sim"], [sys.executable, "-I", "tools/check_safety.py"]):
        done = subprocess.run(step, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if done.returncode != 0:
            sys.exit(f"jimos: REFUSED, {' '.join(step[:3])} failed:\n{done.stdout.strip()[-2000:]}")
    mkpkg = tool("mkpkg")
    package = ROOT / "build" / "pkg" / "RAMRUN.OP1"
    if mkpkg.build(paths[0], str(package)) != 0:
        return 2
    blob, image = mkpkg.check(str(package))
    _, request_out = connect("run", args)

    def send(request: int, value: int, index: int, data: bytes) -> None:
        status = request_out(request, value, index, data)
        if status:
            raise OSError(f"request {request}: status {status}")

    # E202: twice a send that took 30-56 s (4-6 s as a rule) was followed by a unit that never came back on USB, with
    # no crash recorded. That is full speed's pace for these control transfers: say what the link is before sending.
    link = getattr(getattr(request_out, "__self__", None), "speed", lambda: "")()
    if link and link != "high":
        print(f"jimos: warning: the USB link is at {link} speed, not high: the send will be slow, and after such a "
              "send the unit has not come back on USB (E202). Replug the cable, or another port, for high speed.",
              file=sys.stderr)
    started = time.monotonic()
    for offset in range(0, len(image), CHUNK):
        send(CHUNK_REQUEST, offset & 0xFFFF, offset >> 16, image[offset:offset + CHUNK])
    try:
        send(RUN_REQUEST, RUN_VALUE, 0, len(image).to_bytes(4, "little") + zlib.crc32(image).to_bytes(4, "little"))
    except OSError as error:  # E361: an image in standby refuses (a warm start would drive the unpowered panel)
        sys.exit(f"jimos: the unit refused to run it ({error}): is its power switch off (standby)? Switch it on, "
                 "then run again (E361)")
    if target == "device":  # what the unit runs now, for the next holder (docs/parallel.md)
        head = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL, text=True).stdout.strip()
        dirty = subprocess.run(["git", "status", "--porcelain", "--untracked-files=no"], cwd=ROOT,
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.strip()
        tool("device_lock").guard("jimos run", image=f"{Path(paths[0]).name} from {ROOT.name} at {head or '?'}"
                                  + (" with changes" if dirty else "") + time.strftime(", %H:%M"))
    print(f"jimos: sent {len(image)} bytes in {time.monotonic() - started:.1f} s"
          f"{f' at {link} speed' if link else ''} and started it; "
          f"`jimos log --target {target}` once it reconnects")
    return 0


STORE_IN, STORE_PATH, STORE_COMMAND, STORE_DATA = 9, 10, 11, 12  # ADR 0011: platform/op1/src/store_usb.h
STATUS_AT = 0xFFFFFFFF
LIST, READ, WRITE, END, REMOVE, ABORT = 1, 2, 3, 4, 5, 6
PROTECTED = ("OP1_vdk.ldr", "samsung.dat")  # TE-BOOT's: the unit never writes or removes them


class Store:
    """A running jimos-os image's files over USB (store_usb.h): paths from the root, '/'-separated."""

    def __init__(self, verb: str, args: list[str]) -> None:
        self.read, self.request_out = connect(verb, args)

    def send(self, request: int, at: int, data: bytes = b"") -> bool:
        """A request out: True if taken, False if refused (the unit raises OSError)."""
        try:
            return not self.request_out(request, at & 0xFFFF, at >> 16, data)
        except OSError:
            return False

    def status(self) -> dict:
        reply = self.read(STORE_IN, STATUS_AT)
        if len(reply) != 32:
            sys.exit(f"jimos: odd storage status {reply.hex()} (is the image jimos-os with ADR 0011's storage?)")
        words = [int.from_bytes(reply[i:i + 4], "little") for i in range(0, 32, 4)]
        result = words[0] - (1 << 32) if words[0] >= 1 << 31 else words[0]
        keys = ("view", "taken", "flags", "total", "free", "bad", "reserve")
        return {"result": result, **dict(zip(keys, words[1:]))}

    def command(self, path: str, what: int, data: bytes = b"") -> int:
        """The path, then a command on it: 0, or the refusal (-1 none or refused, -2 not ready, -3 busy)."""
        raw = path.strip("/").encode()
        if len(raw) > 255:
            usage(f"jimos: {path}: a path of at most 255 bytes")
        for at in range(0, max(len(raw), 1), CHUNK):
            if not self.send(STORE_PATH, at, raw[at:at + CHUNK]):
                return -1
        if self.send(STORE_COMMAND, what, data):
            return 0
        return self.status()["result"] or -1

    def view(self, length: int) -> bytes:
        data = bytearray()
        while len(data) < length:
            part = self.read(STORE_IN, len(data))
            if not part:
                break
            data += part
        return bytes(data)

    def list(self, path: str) -> list[tuple[str, int, bool]]:
        """A directory's entries: (name, size, is_dir)."""
        for _ in range(100):
            r = self.command(path, LIST)
            if r != -2:
                break
            time.sleep(0.2)  # mounting
        if r:
            sys.exit(f"jimos: {path or '/'}: refused ({r})")
        data, entries, at = self.view(self.status()["view"]), [], 0
        while at + 6 <= len(data):
            n = data[at + 5]
            entries.append((data[at + 6:at + 6 + n].decode("utf-8", "replace"),
                            int.from_bytes(data[at + 1:at + 5], "little"), bool(data[at])))
            at += 6 + n
        return entries

    def pull(self, path: str) -> bytes:
        r = self.command(path, READ)
        if r:
            raise OSError(f"{path}: no such file ({r})")
        size = self.status()["view"]
        data = self.view(size)
        if len(data) != size:
            raise OSError(f"{path}: cut short at {len(data)} of {size} bytes")
        return data

    def push(self, path: str, body: bytes) -> None:
        """A file written whole: the old one stays unless all of it arrived with its CRC."""
        if self.command(path, WRITE, len(body).to_bytes(4, "little") + zlib.crc32(body).to_bytes(4, "little")):
            raise OSError(f"{path}: refused (a protected file, a bad name, no room, or busy)")
        at, waits = 0, 0
        while at < len(body):
            if self.send(STORE_DATA, at, body[at:at + CHUNK]):
                at = min(at + CHUNK, len(body))
                continue
            now = self.status()  # its queue full: it says what it took; on from there
            if now["result"] != -3 or not now["flags"] & 4 or waits > 3000:
                self.send(STORE_COMMAND, ABORT)
                raise OSError(f"{path}: refused at byte {at} (no room?)")
            at, waits = now["taken"], waits + 1
            time.sleep(0.01)
        if not self.send(STORE_COMMAND, END):
            raise OSError(f"{path}: refused at its end (a CRC that doesn't match)")
        deadline = time.monotonic() + 600
        while time.monotonic() < deadline:
            now = self.status()
            if not now["flags"] & 2:
                if now["result"]:
                    raise OSError(f"{path}: not written ({now['result']})")
                return
            time.sleep(0.05)
        raise OSError(f"{path}: not written within 10 minutes")

    def walk(self, path: str = "") -> list[tuple[str, int]]:
        """Every file under `path`: (its path, its size)."""
        files = []
        for name, size, is_dir in self.list(path):
            full = f"{path}/{name}" if path else name
            files += self.walk(full) if is_dir else [(full, size)]
        return files


def ls(args: list[str]) -> int:
    paths = positional(args)
    store = Store("ls", args)
    entries = store.list(paths[0] if paths else "")
    if "--json" in args:
        print(json.dumps([{"name": n, "size": None if d else size, "dir": bool(d)} for n, size, d in entries], indent=2))
        return 0
    for name, size, is_dir in entries:
        print(f"{name}/" if is_dir else f"{name}  {size}")
    return 0


def pull(args: list[str]) -> int:
    paths = positional(args)
    if len(paths) != 2:
        usage("jimos: pull PATH OUT [--target device]")
    out = Path(paths[1])
    if out.exists():
        sys.exit(f"jimos: pull: {out} exists (never overwritten)")
    try:
        data = Store("pull", args).pull(paths[0])
    except OSError as e:
        sys.exit(f"jimos: pull: {e}")
    out.write_bytes(data)
    print(f"jimos: {paths[0]}: {len(data)} bytes")
    return 0


def push(args: list[str]) -> int:
    paths = positional(args)
    if len(paths) != 2:
        usage("jimos: push FILE PATH [--target device]")
    body = Path(paths[0]).read_bytes()
    started = time.monotonic()
    try:
        Store("push", args).push(paths[1], body)
    except OSError as e:
        sys.exit(f"jimos: push: {e}")
    print(f"jimos: {paths[1]}: {len(body)} bytes in {time.monotonic() - started:.1f} s, on the NAND")
    return 0


def rm(args: list[str]) -> int:
    paths = positional(args)
    if len(paths) != 1:
        usage("jimos: rm PATH [--target device]")
    if Store("rm", args).command(paths[0], REMOVE):
        sys.exit(f"jimos: rm: {paths[0]}: refused (none, protected, or a directory not empty)")
    return 0


def backup(args: list[str]) -> int:
    paths = positional(args)
    if len(paths) != 1:
        usage("jimos: backup OUT.tar [--all] [--target device]")
    out = Path(paths[0])
    if out.exists():
        sys.exit(f"jimos: backup: {out} exists; choose a new name (a backup is never overwritten)")
    store, started = Store("backup", args), time.monotonic()
    files = [(p, s) for p, s in store.walk() if "--all" in args or p != "OP1_vdk.ldr"]
    partial = out.with_name(out.name + ".partial")
    total = 0
    try:
        with tarfile.open(partial, "w") as tar:
            for path, size in files:
                data = store.pull(path)
                info = tarfile.TarInfo(path)
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
                total += len(data)
                print(f"  {path} ({len(data)} bytes)")
    except OSError as e:
        partial.unlink(missing_ok=True)
        sys.exit(f"jimos: backup: {e}")
    partial.rename(out)
    print(f"jimos: {out}: {len(files)} files, {total} bytes in {time.monotonic() - started:.1f} s")
    return 0


def backup_files(source: Path) -> list[tuple[str, bytes]]:
    """A backup's files: a tar archive (jimos backup's) or a directory tree."""
    if source.is_dir():
        return [(p.relative_to(source).as_posix(), p.read_bytes()) for p in sorted(source.rglob("*")) if p.is_file()]
    with tarfile.open(source) as tar:
        files = []
        for member in tar.getmembers():
            if member.isfile():
                name = member.name.lstrip("/")
                if ".." in name.split("/"):
                    raise ValueError(f"{member.name}: a path out of the archive")
                files.append((name, tar.extractfile(member).read()))
        return files


def restore(args: list[str]) -> int:
    paths = positional(args)
    if len(paths) != 1:
        usage("jimos: restore IN.tar|DIR [--target device]")
    try:
        files = backup_files(Path(paths[0]))
    except (OSError, ValueError, tarfile.TarError) as e:
        sys.exit(f"jimos: restore: {paths[0]}: {e}")
    store, started = Store("restore", args), time.monotonic()
    restored = 0
    for path, body in files:
        if path in PROTECTED:
            print(f"  {path}: TE-BOOT's, left as it is")
            continue
        try:
            store.push(path, body)
        except OSError as e:
            sys.exit(f"jimos: restore: {e}")
        restored += 1
        print(f"  {path} ({len(body)} bytes)")
    print(f"jimos: {restored} files restored in {time.monotonic() - started:.1f} s, on the NAND")
    return 0


INPUT_REQUEST = 6  # E61: value 0 down, 1 up, 2 turn; index the turn's detents; data the name


def do(args: list[str]) -> int:
    rest = positional(args, "--")
    if len(rest) != 1:
        usage('jimos: do "down c4; wait 300; up c4; tap e4; turn enc1 5" [--target device]')
    _, send = connect("do", args)

    def event(action: int, name: str, detents: int = 0) -> None:
        try:
            send(INPUT_REQUEST, action, detents & 0xFF, name.encode("ascii"))
        except OSError as error:
            sys.exit(f"jimos: do: the device refused {name!r} ({error}): an unknown name, or an image before E61")

    for command in (c.strip() for c in rest[0].split(";")):
        words = command.split()
        if not words:
            continue
        verb, operands = words[0], words[1:]
        if verb in ("down", "up") and len(operands) == 1:
            event(0 if verb == "down" else 1, operands[0])
        elif verb == "tap" and len(operands) in (1, 2):
            event(0, operands[0])
            time.sleep(int(operands[1]) / 1000 if len(operands) == 2 else 0.08)
            event(1, operands[0])
        elif verb == "turn" and len(operands) == 2 and -128 <= int(operands[1]) <= 127:
            event(2, operands[0], int(operands[1]))
        elif verb == "wait" and len(operands) == 1:
            time.sleep(int(operands[0]) / 1000)
        else:
            usage(f"jimos: do: unknown command {command!r} (down, up, tap, turn, wait)")
    return 0


RECORD_USAGE = "record OUT.jss [--for SECONDS] [--no-setup] [--target device]"
KEY_LINE = re.compile(r"^(\S+) (down|up)$")             # core/os/src/os.c's log_key
TURN_LINE = re.compile(r"^(enc[1-4]) turned ([+-]\d+)$")  # platform/op1/src/keys.c's log_turns


def input_event(line: str) -> tuple[int, str] | None:
    """A log line of a key or a turn as (its time on the unit in ms, the simulator's command), or None."""
    m = LINE.match(line.strip())
    if not m or m[4] != "input":
        return None
    ms = int(m[1]) * 1000 + int(m[2])
    key, turn = KEY_LINE.match(m[5]), TURN_LINE.match(m[5])
    if key:
        return ms, f"{key[2]} {key[1]}"
    if turn:
        return ms, f"turn {turn[1]} {int(turn[2])}"
    return None


def session_of(events: list[tuple[int, str]], setup: str | None, header: list[str]) -> str:
    """A simulator session (tests/ui's .jss) of the unit's input: the setup put in the store first, then each event
    at its time, the first at once."""
    lines = [f"# {h}" for h in header]
    if setup:
        lines += [f"store put {setup} live/setup", "wait 1s                                     # the setup restored"]
    last = events[0][0] if events else 0
    for ms, command in events:
        if ms > last:
            lines.append(f"wait {ms - last}ms")
        lines.append(command)
        last = ms
    lines += ["wait 1s", "# The bug: add what should hold here (expect ui, expect screen, expect log, expect audio)", ""]
    return "\n".join(lines)


def record(args: list[str]) -> int:
    """jimos record: the keys pressed and the encoders turned on the unit, as the log has them, into a session the
    simulator replays (issue #106); the setup the unit last saved beside it, put in the store first."""
    seconds, rest = take_value(args, "--for")
    no_setup, rest = take_flag(rest, "--no-setup")
    target, rest = take_value(rest, "--target")
    if len(rest) != 1 or not rest[0].endswith(".jss") or rest[0].startswith("-") or (target or "device") != "device":
        usage(f"jimos: {RECORD_USAGE}")
    try:
        limit = float(seconds) if seconds else None
    except ValueError:
        usage(f"jimos: {RECORD_USAGE}")
    out = Path(rest[0])
    setup_file = out.with_suffix(".setup")
    for path in (out, setup_file):
        if path.exists():
            sys.exit(f"jimos: record: {path} exists; choose a new name (a recording is never overwritten)")
    store = Store("record", ["--target", "device"])
    setup = None
    if not no_setup:
        try:
            setup = store.pull("live/setup")
        except OSError:
            print("jimos: record: the unit has no saved setup: the replay starts from the defaults")
    read = store.read
    pos, partial, lost, restarted = 0, "", 0, False

    def follow() -> list[str]:
        """The log's whole lines since `pos`."""
        nonlocal pos, partial, lost, restarted
        lines = []
        while True:
            reply = read(LOG_REQUEST, pos)
            if len(reply) < 4:
                sys.exit(f"jimos: record: short log reply {reply.hex()} (is the image jimos-os?)")
            start = int.from_bytes(reply[:4], "little")
            if start < pos:  # a new log: the unit restarted (a crash?); what came before is kept
                restarted = True
                return lines
            if start > pos and pos:
                lost += start - pos
            pos = start + len(reply) - 4
            partial += reply[4:].decode("ascii", errors="replace")
            *got, partial = partial.split("\n")
            lines += got
            if len(reply) <= 4:
                return lines

    events: list[tuple[int, str]] = []
    try:
        follow()  # the log up to now: only what comes next counts
        partial = ""
        print("jimos: recording the unit's keys and encoders; Ctrl-C" + (f" or {limit:g} s" if limit else "") +
              " to stop", flush=True)
        started = time.monotonic()
        while not restarted and (limit is None or time.monotonic() - started < limit):
            for line in follow():
                event = input_event(line)
                if event:
                    events.append(event)
            time.sleep(0.02)
    except KeyboardInterrupt:
        pass
    except OSError as e:
        sys.exit(f"jimos: record: {e}")
    span = (events[-1][0] - events[0][0]) / 1000 if events else 0
    header = [
        f"Recorded on the unit by `jimos record` on {time.strftime('%Y-%m-%d %H:%M')}: {len(events)} key events "
        f"and turns over {span:.1f} s (issue #106).",
        f"Replay: jimos sim --script {out.name}; a failing test: add expect lines at the end and keep it with the "
        "tests (tests/ui, or a module's tests), its .setup beside it.",
        "It carries the keys and the encoders at their times on the unit (a turn summed over up to 100 ms), and the "
        "setup as the unit last saved it (a change is saved about 4 s after it settles). Not: samples, tapes, presets,",
        "MIDI, the volume knob, the jacks or the battery: put files in with `store put`, set the rest with the "
        "simulator's commands (volume, jack, battery, midi).",
    ]
    if restarted:
        header.append("The unit restarted at the end of this (`jimos crash --target device` says if it crashed).")
    if lost:
        header.append(f"WARNING: {lost} bytes of the unit's log were overwritten before they were read: "
                      "events may be missing.")
    out.write_text(session_of(events, setup_file.name if setup is not None else None, header))
    if setup is not None:
        setup_file.write_bytes(setup)
    print(f"jimos: {out}: {len(events)} events over {span:.1f} s" +
          (f", the setup in {setup_file}" if setup is not None else "") + f"; replay: jimos sim --script {out}")
    if restarted:
        print("jimos: record: the unit restarted, which ended the recording (`jimos crash` says if it crashed)")
    if lost:
        print(f"jimos: record: {lost} bytes of the log were lost before they were read: events may be missing",
              file=sys.stderr)
        return 1
    return 0


CLOCK_REQUEST, CLOCK_VALUE = 16, 0x7E57  # E278: platform/op1/src/os_main.c's comment
CLOCK_FIRST, CLOCK_LAST = "2011-01-01 00:00:00", "2099-09-18 23:59:59"  # jim/date.h: what the clock's day count holds
CLOCK_FORMAT = "%Y-%m-%d %H:%M:%S"


def clock_time(text: str):
    """A time for the unit's clock from "YYYY-MM-DD HH:MM:SS" (or with a T between), or exit: a real date and time
    in the range the unit's clock holds. The unit checks it again."""
    import datetime
    try:
        when = datetime.datetime.strptime(text.replace("T", " "), CLOCK_FORMAT)
    except ValueError:
        usage(f'jimos: clock set: {text!r} is not a date and time ("YYYY-MM-DD HH:MM:SS", a real date)')
    if not CLOCK_FIRST <= when.strftime(CLOCK_FORMAT) <= CLOCK_LAST:
        usage(f"jimos: clock set: {text} is outside what the unit's clock holds ({CLOCK_FIRST} to {CLOCK_LAST})")
    return when


def clock_report(unit, computer, is_set: bool, what: str = "unit", as_json: bool = False, set_to=None) -> None:
    """The unit's time, the computer's at that moment, and the difference (--json: as one object)."""
    apart = (unit - computer).total_seconds()
    if as_json:
        print(json.dumps({what: unit.strftime(CLOCK_FORMAT), "set": is_set,
                          "computer": computer.strftime(CLOCK_FORMAT) + f".{computer.microsecond // 10000:02d}",
                          "apart_s": round(apart, 2), "set_to": set_to.strftime(CLOCK_FORMAT) if set_to else None},
                         indent=2))
        return
    how = "the same" if abs(apart) < 0.05 else f"{abs(apart):.2f} s {'ahead of' if apart > 0 else 'behind'} the computer"
    if abs(apart) >= 120:
        days, rest = divmod(int(abs(apart)), 86400)
        how = (f"{days} days " if days else "") + f"{rest // 3600} h {rest % 3600 // 60} min " + \
              ("ahead of" if apart > 0 else "behind") + " the computer"
    print(f"{what:<9} {unit.strftime(CLOCK_FORMAT)}" + ("" if is_set else "  (never set, as far as it can tell)"))
    print(f"computer  {computer.strftime(CLOCK_FORMAT)}.{computer.microsecond // 10000:02d}  (local time)")
    print(f"the {what} is {how}")


def clock_sim(when, as_json: bool = False) -> int:
    """--target sim: the simulator's pretend clock, set through the core as the unit's USB command goes."""
    import datetime
    build()
    script = (f"clock set {when.strftime(CLOCK_FORMAT)}\nwait 300ms\n" if when else "") + "clock show\n"
    done = subprocess.run([str(SIM)], input=script, text=True, capture_output=True, cwd=os.getcwd())
    shown = re.search(r"^clock (\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) (set|not-set)$", done.stdout, re.M)
    if done.returncode != 0 or not shown:
        sys.stderr.write(done.stderr)
        sys.exit("jimos: clock: the simulator has no clock to show" if done.returncode == 0 else "jimos: clock: jimos-sim failed")
    unit = datetime.datetime.strptime(shown[1], CLOCK_FORMAT)
    if when and "the clock set to " + when.strftime(CLOCK_FORMAT) not in done.stderr:
        print("jimos: clock set: the simulator's core refused it", file=sys.stderr)
        return 1
    if when and not as_json:
        print(f"set to    {when.strftime(CLOCK_FORMAT)}  (the simulator's virtual clock ran 0.3 s since)")
    clock_report(unit, datetime.datetime.now(), shown[2] == "set", "simulator", as_json, when)
    return 0


def clock(args: list[str]) -> int:
    """jimos clock, jimos clock set [TIME]: the unit's real-time clock (E278)."""
    import datetime
    rest = positional(args)
    as_json = "--json" in args
    setting = rest[:1] == ["set"]
    given = " ".join(rest[1:]) if setting else ""
    if (rest and not setting) or len(rest) > 3:
        usage('jimos: clock [--target device|sim], or clock set ["YYYY-MM-DD HH:MM:SS"] [--target ...]')
    when = clock_time(given) if given else None
    if option(args, "--target", "device") == "sim":
        return clock_sim(when if when or not setting else datetime.datetime.now().replace(microsecond=0), as_json)
    read, send = connect("clock", args, "|sim")

    def reading() -> tuple:
        try:
            reply = read(CLOCK_REQUEST, 0)
        except OSError as error:
            sys.exit(f"jimos: clock: the unit didn't answer ({error}): is the image jimos-os, E278 or later?")
        if len(reply) < 8:
            sys.exit(f"jimos: clock: short reply {bytes(reply).hex()} (is the image jimos-os, E278 or later?)")
        year, flags = reply[0] | reply[1] << 8, reply[7]
        try:
            unit = datetime.datetime(year, reply[2], reply[3], reply[4], reply[5], reply[6])
        except ValueError:
            sys.exit(f"jimos: clock: the unit's clock reads no real date ({bytes(reply[:7]).hex()})")
        return unit, flags

    def at_its_tick() -> tuple:
        """The unit's time read just as its second changes, and the computer's then: the two compared to the few
        hundredths of a second a request takes, not to the whole second the unit's clock shows."""
        first, flags = reading()
        until = time.monotonic() + 1.5
        while time.monotonic() < until:
            before = datetime.datetime.now()
            unit, flags = reading()
            after = datetime.datetime.now()
            if unit != first:
                return unit, before + (after - before) / 2, flags
            time.sleep(0.01)
        return first, datetime.datetime.now(), flags  # a clock that doesn't tick: as read

    if setting:
        if not when:  # the computer's time now: sent as its next second begins
            now = datetime.datetime.now()
            time.sleep(1.0 - now.microsecond / 1e6)
            when = datetime.datetime.now().replace(microsecond=0)
        data = bytes([when.year & 0xFF, when.year >> 8, when.month, when.day, when.hour, when.minute, when.second])
        try:
            status = send(CLOCK_REQUEST, CLOCK_VALUE, 0, data)
        except OSError as error:
            sys.exit(f"jimos: clock set: the unit refused {when.strftime(CLOCK_FORMAT)} ({error}): an image before "
                     f"E278, or another set still waiting")
        if status:
            sys.exit(f"jimos: clock set: refused (status {status})")
        sent = time.monotonic()
        if not as_json:
            print(f"set to    {when.strftime(CLOCK_FORMAT)}" + ("" if given else "  (this computer's local time)"))
        while True:  # its clock takes a new time on its own tick: two seconds at most (rtc.c)
            time.sleep(0.1)
            _, flags = reading()
            if not flags & 2:
                break
            if time.monotonic() - sent > 6:
                sys.exit("jimos: clock set: the unit's clock hasn't taken it after 6 s (see `jimos log`: rtc)")
        if flags & 4:
            sys.exit("jimos: clock set: the unit's clock didn't take it (see `jimos log`: rtc)")
        if not as_json:
            print(f"landed    {time.monotonic() - sent:.1f} s after it was sent")
    unit, computer, flags = at_its_tick()
    clock_report(unit, computer, bool(flags & 1), as_json=as_json, set_to=when if setting else None)
    if setting and not given and abs((unit - computer).total_seconds()) > 2:
        print("jimos: clock set: the unit is more than 2 s from the computer after the set", file=sys.stderr)
        return 1
    return 0


SIM_HOME = ROOT if IN_SDK else ROOT / "build" / "host"  # where `jimos sim` listens for a watch: SIM_HOME/sim.sock


def take_flag(args: list[str], name: str) -> tuple[bool, list[str]]:
    return name in args, [a for a in args if a != name]


def take_value(args: list[str], name: str) -> tuple[str, list[str]]:
    value = option(args, name, "")
    if name in args:
        i = args.index(name)
        args = args[:i] + args[i + 2:]
    return value, args


def video_out(out: str) -> Path:
    if not out.endswith((".mp4", ".mov", ".mkv")):
        usage(f"jimos: --record OUT.mp4: a video file, not '{out}'")
    return Path(out).resolve()


def window_flags(frameless: bool, no_sound: bool, no_screen: bool) -> list[str]:
    if no_sound and no_screen:
        usage("jimos: --no-sound and --no-screen: nothing would be left to watch")
    return (["--frameless"] if frameless else []) + (["--no-sound"] if no_sound else []) + \
        (["--no-screen"] if no_screen else [])


def sim(args: list[str]) -> int:
    """jimos sim [--watch] [--record OUT.mp4 [--frameless]] [--do "CMDS"] [jimos-sim options] (issue #107).
    Typed at a terminal, with no --do: in real time, listening for `jimos watch --target sim`. --watch: that, with a
    window attached; closing it ends the simulator. --record without --watch: the session as a video on the
    simulator's virtual clock, as fast as it runs and the same every time. Otherwise the commands from --do or stdin,
    on the virtual clock."""
    commands, rest = take_do(args)
    out, rest = take_value(rest, "--record")
    frameless, rest = take_flag(rest, "--frameless")
    watching, rest = take_flag(rest, "--watch")
    if frameless and not (out or watching):
        usage("jimos: sim: --frameless goes with --record OUT.mp4 or --watch")
    record = video_out(out) if out else None
    command = [str(SIM)] + ([] if "--modules" in rest else WATCH) + rest
    script = "\n".join(c.strip() for c in commands.split(";")) + "\n" if commands else None
    windows = tool("stage_window")
    if watching:
        build_window()
        with tempfile.TemporaryDirectory(prefix="jimos-sim-") as tmp:
            stream = Path(tmp) / "sim.jstr" if record else None
            done = windows.run_sim(command, windows.socket_path(SIM_HOME), WATCH_WINDOW,
                                   window_flags(frameless, False, False), commands, stream)
            if done or not record:
                return done
            return tool("stage_video").video(STAGE, stream, record, frameless)
    if not record and not script and sys.stdin.isatty() and "--realtime" not in rest:
        path = windows.socket_path(SIM_HOME)
        print("jimos: the simulator in real time; `jimos watch --target sim` shows it, `quit` ends it", flush=True)
        return subprocess.run(command + ["--realtime", "--listen", str(path)]).returncode
    if not record:
        return subprocess.run(command, input=script, text=True).returncode
    with tempfile.TemporaryDirectory(prefix="jimos-sim-") as tmp:
        stream = Path(tmp) / "sim.jstr"
        # a short tail, so the last press is seen
        done = subprocess.run(command + ["--stream", str(stream)],
                              input=(script + "wait 500ms\n") if script else None, text=True, cwd=os.getcwd())
        if done.returncode != 0:
            return done.returncode
        return tool("stage_video").video(STAGE, stream, record, frameless)


WATCH_USAGE = ('jimos watch [--target device|sim] [--record OUT.mp4] [--for SECONDS] [--frameless] '
               '[--no-sound] [--no-screen] [--do "CMDS"] [--keys]')


def watch(args: list[str]) -> int:
    """jimos watch: the unit (or, --target sim, a running simulator) live in a window in the stage's drawing, its
    sound played, the window's keys and clicks sent back to it; --record: kept as a video (issue #107)."""
    commands, rest = take_do(args)
    target, rest = take_value(rest, "--target")
    out, rest = take_value(rest, "--record")
    seconds, rest = take_value(rest, "--for")
    frameless, rest = take_flag(rest, "--frameless")
    no_sound, rest = take_flag(rest, "--no-sound")
    no_screen, rest = take_flag(rest, "--no-screen")
    keys, rest = take_flag(rest, "--keys")
    if rest or (target or "device") not in ("device", "sim"):
        usage(WATCH_USAGE)
    try:
        limit = float(seconds) if seconds else None
    except ValueError:
        usage(WATCH_USAGE)
    record = video_out(out) if out else None
    if keys:
        build_window()
        return subprocess.run([str(WATCH_WINDOW), "--keys"]).returncode
    if no_sound and no_screen and not record:
        usage("jimos: watch: --no-sound and --no-screen: nothing would be left (with --record, a video is)")
    flags = (["--frameless"] if frameless else []) + (["--no-sound"] if no_sound else []) + \
        (["--no-screen"] if no_screen else [])
    build_window()
    with tempfile.TemporaryDirectory(prefix="jimos-watch-") as tmp:
        stream = Path(tmp) / "watch.jstr" if record else None
        if target == "sim":
            windows = tool("stage_window")
            sock = windows.connect(windows.socket_path(SIM_HOME))
            if sock is None:
                sys.exit("jimos: watch --target sim: no simulator is running (`jimos sim` starts one; "
                         "`jimos sim --watch` starts one with a window)")
            done = windows.attach(sock, WATCH_WINDOW, flags, commands, stream, limit)
        else:
            done = tool("device_watch").watch(WATCH_WINDOW, flags, commands, limit, stream)
        if done or not record:
            return done
        # Saving: a terminal's next Ctrl-C would kill this and ffmpeg with it, so both ignore it.
        signal.signal(signal.SIGINT, signal.SIG_IGN)
        print("jimos: making the video (Ctrl-C is ignored until it's saved)", flush=True)
        return tool("stage_video").video(STAGE, stream, record, frameless, quiet_interrupts=True)


def main(argv: list[str]) -> int:
    if len(argv) < 2 or argv[1] in ("-h", "--help", "help"):
        print(__doc__)
        return 0 if len(argv) >= 2 else 2
    verb, args = argv[1], argv[2:]
    image_verbs = {"log": log, "run": run, "do": do, "record": record, "crash": crash, "backup": backup, "restore": restore, "ls": ls,
                   "pull": pull, "push": push, "rm": rm, "clock": clock}
    if verb == "check":
        return tool("check").main(args)
    if verb == "worktree":
        return tool("worktree").main(args)
    if verb == "bootstrap":
        return subprocess.run(["bash", str(ROOT / "tools" / "bootstrap-toolchain.sh"), *args]).returncode
    if verb in ("login", "logout", "whoami", "publish", "yank", "unyank"):  # the registry (jimos.biz)
        return tool("jimos_registry").main([verb, *args], ROOT if (ROOT / "core").is_dir() else None)
    if verb not in ("sim", "ui", "screenshot", "watch", "test", "device", "module", "sdk", "perf",
                    *image_verbs):
        print(f"jimos: unknown command '{verb}'\n{__doc__}")
        return 2
    if verb == "device":
        return tool("device_lock").main(["jimos device"] + args)
    if verb == "module":
        return tool("jimos_module").main(args)
    if verb == "perf":
        return tool("perf").main(args)
    if verb == "sdk":
        return tool("jimos_sdk").main(args)
    if verb in image_verbs:
        return image_verbs[verb](args)
    if verb == "watch":
        return watch(args)
    if verb == "screenshot" and "--target" in args and option(args, "--target", "sim") != "sim":
        paths = positional(args)
        if len(paths) != 1:
            usage("jimos: screenshot OUT.png --target device")
        return screenshot_target(paths[0], args)
    build()
    if verb == "sim":  # ADR 0018: watching the folder `jimos module push --target sim` puts module libraries in
        return sim(args)
    if verb == "test":
        return test(args)
    commands, rest = take_do(args)
    if verb == "ui":
        return sim_with(commands, ["ui"])
    bezel = " bezel" if "--bezel" in rest else ""
    rest = [r for r in rest if r != "--bezel"]
    if len(rest) != 1:
        usage("jimos: screenshot OUT.png [--bezel] [--do \"CMDS\"]")
    return sim_with(commands, [f"screenshot {Path(rest[0]).resolve()}{bezel}"])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
