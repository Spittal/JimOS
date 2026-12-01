#!/usr/bin/env python3
"""jimos: one command for working on JimOS (docs/plans/developer-experience.md).

Targets: the simulator (jimos-sim, the whole OS on this computer, headless), op1emu (over its USB/IP port)
and the device (over USB, libusb). Not every verb reaches every target yet.

usage:
  jimos sim [jimos-sim options]            the simulator, reading commands from stdin (or --script FILE)
  jimos ui [--do "CMDS"]                   what is on screen as JSON, after the commands
  jimos screenshot OUT.png [--bezel] [--do "CMDS"]
                                           the screen as a PNG, after the commands; --bezel dims what the
                                           unit's bezel hides (outside the safe area)
  jimos screenshot OUT.png --target device|emu [--port N]
                                           what a running jimos-os image shows (E64, vendor request 7; reads
                                           only), about 1,600 requests
  jimos test [--update-goldens] [NAME...]  the simulator sessions in tests/ui (all, or the NAMEd ones)
  jimos run IMAGE.ldr [--target device|emu] [--port N]
                                           run an image from RAM on a unit running jimos-os (E45; SAFETY.md
                                           S5): built and safety-checked first (refused if either fails),
                                           packaged and gated in op1emu (refused without a passing
                                           gate record for its exact bytes), then sent over USB and started.
                                           Nothing is installed: the next power-on runs the installed image.
  jimos log [--target device|emu] [--once | --for SECONDS] [--json] [--port N]
                                           a running JimOS image's log (jimos-os, E37): new lines as they
                                           come until Ctrl-C; --once: what is there now, then exit; --for N:
                                           follow for N seconds, then exit (for agents).
                                           Target device by default (USB); emu: op1emu's USB/IP port 3240.
                                           In the simulator the log is jimos-sim's stderr.

  jimos do "CMDS" [--target device|emu] [--port N]
                                           input events to a running jimos-os image over USB (E61; SAFETY.md
                                           S5's developer commands): down NAME, up NAME, tap NAME [MS],
                                           turn ENC N, wait MS (names as op1emu's: c4, f3#, synth, enc1)

CMDS are simulator commands separated by ';', for example "press drum; turn enc1 5; down help".
Each command builds what it needs first (cmake --build --preset host). Exit status: 0 ok, 1 a test or
expectation failed, 2 bad usage or a build failure.
"""
from __future__ import annotations

import importlib.util
import json
import os
import re
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SIM = ROOT / "build" / "host" / "platform" / "sim" / ("jimos-sim.exe" if os.name == "nt" else "jimos-sim")
SESSIONS = ROOT / "tests" / "ui"


def build() -> None:
    if not (ROOT / "build" / "host" / "CMakeCache.txt").exists():
        run_quiet(["cmake", "--preset", "host"])
    run_quiet(["cmake", "--build", "--preset", "host", "--target", "jimos-sim"])


def run_quiet(cmd: list[str]) -> None:
    done = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if done.returncode != 0:
        sys.stderr.write(done.stdout + done.stderr)
        sys.exit(f"jimos: build failed: {' '.join(cmd)}")


def sim_with(commands: str, extra: list[str]) -> int:
    script = "\n".join(c.strip() for c in commands.split(";")) + "\n" + "\n".join(extra) + "\n"
    return subprocess.run([str(SIM)], input=script, text=True, cwd=os.getcwd()).returncode


def take_do(args: list[str]) -> tuple[str, list[str]]:
    if "--do" in args:
        i = args.index("--do")
        if i + 1 >= len(args):
            sys.exit("jimos: --do needs the commands, for example --do \"press drum; turn enc1 5\"")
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
            sys.exit(f"jimos: no session {', '.join(sorted(missing))} in {SESSIONS.relative_to(ROOT)}")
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
        sys.exit(f"jimos: {name} needs a value")
    return default


def log(args: list[str]) -> int:
    target = option(args, "--target", "device")
    once, as_json = "--once" in args, "--json" in args
    until = time.monotonic() + float(option(args, "--for", "0")) if "--for" in args else None
    if target == "device":
        dev = tool("op1_usb").Device()
        read = lambda pos: dev.vendor_in(LOG_REQUEST, 64, pos & 0xFFFF, pos >> 16)  # noqa: E731
    elif target == "emu":
        usbip = tool("usbip_read")
        dev = usbip.Device(usbip.attach(int(option(args, "--port", "3240")), 30.0))
        read = lambda pos: dev.control_in(0xC0, LOG_REQUEST, pos & 0xFFFF, pos >> 16, 64)  # noqa: E731
    else:
        sys.exit("jimos: log --target device|emu (in the simulator the log is jimos-sim's stderr)")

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
            reply = read(pos)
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


def write_png(path: Path, width: int, height: int, rgb: bytes) -> None:
    """An 8-bit RGB PNG, unfiltered."""
    def chunk(kind: bytes, data: bytes) -> bytes:
        return len(data).to_bytes(4, "big") + kind + data + zlib.crc32(kind + data).to_bytes(4, "big")
    rows = b"".join(b"\0" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))
    ihdr = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes((8, 2, 0, 0, 0))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(rows, 9))
                     + chunk(b"IEND", b""))


def screenshot_target(out: str, target: str, port: int) -> int:
    """The screen of a running jimos-os image (device or op1emu), column by column, as a PNG."""
    if target == "device":
        dev = tool("op1_usb").Device()
        read = lambda at: dev.vendor_in(SCREEN_REQUEST, 64, at & 0xFFFF, at >> 16)  # noqa: E731
    elif target == "emu":
        usbip = tool("usbip_read")
        dev = usbip.Device(usbip.attach(port, 30.0))
        read = lambda at: dev.control_in(0xC0, SCREEN_REQUEST, at & 0xFFFF, at >> 16, 64)  # noqa: E731
    else:
        sys.exit("jimos: screenshot --target device|emu")
    started = time.monotonic()
    try:
        size = read(SCREEN_SIZE)
    except OSError as e:
        sys.exit(f"jimos: screenshot: {e} (is the image jimos-os, E64 or later?)")
    if len(size) != 4:
        sys.exit(f"jimos: screenshot: odd size reply {size.hex()}")
    width, height = int.from_bytes(size[:2], "little"), int.from_bytes(size[2:], "little")
    total, data = width * height * 2, bytearray()
    while len(data) < total:
        part = read(len(data))
        if not part:
            sys.exit(f"jimos: screenshot: empty reply at {len(data)}")
        data += part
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


CHUNK_REQUEST, RUN_REQUEST, RUN_VALUE = 4, 5, 0x7E57
CHUNK = 56  # bytes a request: op1emu's EP0 FIFO holds 64 with the 8-byte setup packet (the unit takes 64)


def run(args: list[str]) -> int:
    paths = [a for a in args if not a.startswith("-") and a not in (option(args, "--target", ""), option(args, "--port", ""))]
    if len(paths) != 1:
        sys.exit("jimos: run IMAGE.ldr [--target device|emu]")
    target = option(args, "--target", "device")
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
    try:
        mkpkg.gate_record(blob, image)
        print("jimos: gate record found for these exact bytes")
    except mkpkg.Refused:
        print("jimos: no gate record for these bytes: running the emulator gate (SAFETY.md S5)...", flush=True)
        done = subprocess.run(["scripts/emu-gate.sh", str(package.relative_to(ROOT))], cwd=ROOT)
        try:
            mkpkg.gate_record(blob, image)
        except mkpkg.Refused as error:
            sys.exit(f"jimos: REFUSED, the gate did not pass ({done.returncode}): {error}")
    if target == "device":
        dev = tool("op1_usb").Device()
        send = dev.vendor_out
    elif target == "emu":
        usbip = tool("usbip_read")
        dev = usbip.Device(usbip.attach(int(option(args, "--port", "3240")), 30.0))
        def send(request, value, index, data):  # noqa: E306
            status = dev.control_out(request, value, index, data)
            if status != 0:
                raise OSError(f"request {request}: status {status}")
    else:
        sys.exit("jimos: run --target device|emu")
    started = time.monotonic()
    for offset in range(0, len(image), CHUNK):
        send(CHUNK_REQUEST, offset & 0xFFFF, offset >> 16, image[offset:offset + CHUNK])
    send(RUN_REQUEST, RUN_VALUE, 0, len(image).to_bytes(4, "little") + zlib.crc32(image).to_bytes(4, "little"))
    print(f"jimos: sent {len(image)} bytes in {time.monotonic() - started:.1f} s and started it; "
          f"`jimos log --target {target}` once it reconnects")
    return 0


INPUT_REQUEST = 6  # E61: value 0 down, 1 up, 2 turn; index the turn's detents; data the name


def do(args: list[str]) -> int:
    rest = [a for a in args if not a.startswith("--") and a not in (option(args, "--target", ""), option(args, "--port", ""))]
    if len(rest) != 1:
        sys.exit('jimos: do "down c4; wait 300; up c4; tap e4; turn enc1 5" [--target device|emu]')
    target = option(args, "--target", "device")
    if target == "device":
        send = tool("op1_usb").Device().vendor_out
    elif target == "emu":
        usbip = tool("usbip_read")
        dev = usbip.Device(usbip.attach(int(option(args, "--port", "3240")), 30.0))
        send = lambda request, value, index, data: dev.control_out(request, value, index, data)  # noqa: E731
    else:
        sys.exit("jimos: do --target device|emu")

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
            sys.exit(f"jimos: do: unknown command {command!r} (down, up, tap, turn, wait)")
    return 0


def main(argv: list[str]) -> int:
    if len(argv) < 2 or argv[1] in ("-h", "--help", "help"):
        print(__doc__)
        return 0 if len(argv) >= 2 else 2
    verb, args = argv[1], argv[2:]
    if verb not in ("sim", "ui", "screenshot", "test", "log", "run", "do"):
        print(f"jimos: unknown command '{verb}'\n{__doc__}")
        return 2
    if verb == "log":
        return log(args)
    if verb == "run":
        return run(args)
    if verb == "do":
        return do(args)
    if verb == "screenshot" and "--target" in args and option(args, "--target", "sim") != "sim":
        paths = [a for a in args if not a.startswith("-") and a not in (option(args, "--target", ""),
                                                                         option(args, "--port", ""))]
        if len(paths) != 1:
            sys.exit("jimos: screenshot OUT.png --target device|emu [--port N]")
        return screenshot_target(paths[0], option(args, "--target", "device"), int(option(args, "--port", "3240")))
    build()
    if verb == "sim":
        return subprocess.run([str(SIM)] + args).returncode
    if verb == "test":
        return test(args)
    commands, rest = take_do(args)
    if verb == "ui":
        return sim_with(commands, ["ui"])
    bezel = " bezel" if "--bezel" in rest else ""
    rest = [r for r in rest if r != "--bezel"]
    if len(rest) != 1:
        sys.exit("jimos: screenshot OUT.png [--bezel] [--do \"CMDS\"]")
    return sim_with(commands, [f"screenshot {Path(rest[0]).resolve()}{bezel}"])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
