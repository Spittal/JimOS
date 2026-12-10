#!/usr/bin/env python3
"""Tests of jimos.py's verbs that reach a running image (log, screenshot, crash, do, run, ls, pull, push, rm, backup,
restore) with the transports
faked: which requests each verb sends on --target device and --target emu, and that the unit's claim is checked
before anything else touches the unit (docs/parallel.md; SAFETY.md S5). No USB, no emulator; run by
scripts/check.sh."""
from __future__ import annotations

import contextlib
import importlib.util
import io
import os
import sys
import tarfile
import tempfile
import types
import zlib
from pathlib import Path

TOOLS = Path(__file__).resolve().parent


def load(name: str):
    spec = importlib.util.spec_from_file_location(name, TOOLS / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


jimos = load("jimos")
failures = 0
events: list[tuple] = []
IMAGE = bytes(range(120))                       # three chunks: 56, 56, 8
LOG_TEXT = b"[   1.234] info  os: hello\n"
LOG_START = 0x12345                             # the ring's start: past 16 bits, so value and index both matter
SCREEN = (2, 2, bytes.fromhex("00f8e007 1f00ffff"))  # 2x2 RGB565, column by column: red, green, blue, white


# The files over USB (ADR 0011, store_usb.h): a fake storage that answers as store_usb.c does.
class FakeStore:
    def __init__(self) -> None:
        self.files = {"OP1_vdk.ldr": b"te-boot's copy", "samples/s.wav": bytes(range(100)) * 3,
                      "sounds/synth/a.jsnd": b"aaaa"}
        self.path, self.view, self.result, self.write, self.busy_once = "", b"", 0, None, False

    def dirs(self, d: str) -> list[tuple[str, int, bool]]:
        pre = d + "/" if d else ""
        seen = {}
        for p, b in self.files.items():
            if p.startswith(pre):
                head, _, rest = p[len(pre):].partition("/")
                seen[head] = (head, 0, True) if rest else (head, len(b), False)
        return [seen[k] for k in sorted(seen)]

    def status(self) -> bytes:
        flags = 1 | (4 if self.write else 0)
        words = (self.result & 0xFFFFFFFF, len(self.view), self.write[2] if self.write else 0, flags, 500 << 20,
                 100 << 20, 0, 4 << 20)
        return b"".join(w.to_bytes(4, "little") for w in words)

    def read(self, at: int) -> bytes:
        return self.status() if at == 0xFFFFFFFF else self.view[at:at + 64]

    def out(self, request: int, at: int, data: bytes) -> bool:
        if request == 10:
            self.path = (self.path if at else "") + data.decode()
            return True
        if request == 11:
            self.result = self.command(at, data)
            return self.result == 0
        if request == 12:
            path, size, taken, crc = self.write
            if at != taken:
                return False
            if self.busy_once and taken >= 56:  # its queue full once: takes half, refuses
                self.busy_once = False
                self.write = (path, size, taken + 10, zlib.crc32(data[:10], crc))
                self.buffer += data[:10]
                self.result = -3
                return False
            self.write = (path, size, taken + len(data), zlib.crc32(data, crc))
            self.buffer += data
            return True
        raise AssertionError(f"request {request}")

    def command(self, what: int, data: bytes) -> int:
        if what == 1:
            self.view = b"".join(bytes((d,)) + s.to_bytes(4, "little") + bytes((len(n),)) + n.encode()
                                 for n, s, d in self.dirs(self.path))
            return 0
        if what == 2:
            if self.path not in self.files:
                return -1
            self.view = self.files[self.path]
            return 0
        if what == 3:
            if self.path in ("OP1_vdk.ldr", "samsung.dat"):
                return -1
            self.write, self.buffer = (self.path, int.from_bytes(data[:4], "little"), 0, 0), b""
            self.want = int.from_bytes(data[4:8], "little")
            return 0
        if what == 4:
            path, size, taken, crc = self.write
            self.write = None
            if taken != size or crc != self.want:
                return -1
            self.files[path] = self.buffer
            return 0
        if what == 5:
            return 0 if self.files.pop(self.path, None) is not None else -1
        if what == 6:
            self.write = None
            return 0
        return -1


store = FakeStore()


# The clock over USB (E278, os_main.c's request 16): a fake that answers as the image does. Its second changes at
# every third read; a set lands two reads after it was sent.
class FakeClock:
    def __init__(self) -> None:
        import datetime
        self.now = datetime.datetime(2029, 6, 13, 9, 21, 22)
        self.reads, self.landing, self.to, self.set, self.fails = 0, 0, None, True, False

    def read(self) -> bytes:
        import datetime
        self.reads += 1
        if self.reads % 3 == 0:
            self.now += datetime.timedelta(seconds=1)
        if self.landing:
            self.landing -= 1
            if not self.landing and not self.fails:
                self.now, self.set = self.to, True
        t = self.now
        flags = (1 if self.set else 0) | (2 if self.landing else 0) | (4 if self.fails and not self.landing else 0)
        return bytes([t.year & 0xFF, t.year >> 8, t.month, t.day, t.hour, t.minute, t.second, flags])

    def out(self, value: int, data: bytes) -> bool:
        import datetime
        if value != 0x7E57 or len(data) != 7 or self.landing:
            return False
        try:
            to = datetime.datetime(data[0] | data[1] << 8, *data[2:])
        except ValueError:
            return False
        if not 2011 <= to.year <= 2099:
            return False
        self.to, self.landing = to, 3
        return True


fake_clock = FakeClock()


def check(ok: bool, what: str) -> None:
    global failures
    if not ok:
        failures += 1
        print(f"FAIL {what}")


def image_in(request: int, value: int, index: int) -> bytes:
    """What a jimos-os image answers to a vendor request from device to host."""
    at = value | index << 16
    if request == 3:                             # the log: its ring's position, then text
        text = LOG_TEXT if at < LOG_START + len(LOG_TEXT) else b""
        return (LOG_START if text else at).to_bytes(4, "little") + text
    if request == 7:                             # the screen: its size, or pixels from an offset
        if at == 0xFFFFFFFF:
            return SCREEN[0].to_bytes(2, "little") + SCREEN[1].to_bytes(2, "little")
        return SCREEN[2][at:at + 5]              # short replies: the reader must ask again from where it is
    if request == 9:                             # the storage: its status, or the view from an offset
        return store.read(at)
    if request == 8:                             # the crash record: 256 bytes, none valid here
        return bytes(256)[at:at + 64]
    if request == 16:                            # the clock (E278)
        return fake_clock.read()
    raise AssertionError(f"request {request}")


class Usb:
    """tools/op1_usb.py's Device."""

    def __init__(self, use: str | None = None) -> None:
        events.append(("usb.open", use))

    def vendor_in(self, request: int, length: int, value: int = 0, index: int = 0) -> bytes:
        events.append(("usb.in", request, length, value, index))
        return image_in(request, value, index)

    def vendor_out(self, request: int, value: int, index: int, data: bytes) -> None:
        events.append(("usb.out", request, value, index, bytes(data)))
        if 10 <= request <= 12 and not store.out(request, value | index << 16, bytes(data)):
            raise OSError("stalled")
        if request == 16 and not fake_clock.out(value, bytes(data)):
            raise OSError("stalled")


class Emu:
    """tools/usbip_read.py's Device."""
    status = 0

    def __init__(self, sock) -> None:
        check(sock == "socket", "the emulator's device gets attach()'s socket")

    def control_in(self, request_type: int, request: int, value: int, index: int, length: int) -> bytes:
        events.append(("emu.in", request_type, request, value, index, length))
        return image_in(request, value, index)

    def control_out(self, request: int, value: int, index: int, data: bytes) -> int:
        events.append(("emu.out", request, value, index, bytes(data)))
        if 10 <= request <= 12 and not store.out(request, value | index << 16, bytes(data)):
            return -32
        if request == 16 and not fake_clock.out(value, bytes(data)):
            return -32
        return Emu.status


class Refused(Exception):
    pass


class Fakes:
    refuse_claim = False
    gated = True

    @staticmethod
    def guard(use: str, image: str | None = None) -> None:
        events.append(("claim", use) if image is None else ("claim", use, "image"))
        if Fakes.refuse_claim:
            sys.exit("REFUSED")

    @staticmethod
    def attach(port: int, wait: float) -> str:
        events.append(("emu.attach", port, wait))
        return "socket"

    @staticmethod
    def build(image: str, package: str) -> int:
        events.append(("mkpkg.build", image, Path(package).name))
        return 0

    @staticmethod
    def gate_record(blob: bytes, image: bytes) -> dict:
        events.append(("mkpkg.gate_record",))
        if not Fakes.gated:
            raise Refused("no record")
        return {}

    @staticmethod
    def run(cmd, **kw):
        events.append(("subprocess", " ".join(Path(c).name for c in cmd[:3])))
        return types.SimpleNamespace(returncode=0, stdout="")


MODULES = {
    "op1_usb": types.SimpleNamespace(Device=Usb),
    "usbip_read": types.SimpleNamespace(Device=Emu, attach=Fakes.attach),
    "device_lock": types.SimpleNamespace(guard=Fakes.guard),
    "mkpkg": types.SimpleNamespace(build=Fakes.build, check=lambda path: (b"blob", IMAGE), Refused=Refused,
                                   gate_record=Fakes.gate_record),
}
jimos.tool = MODULES.__getitem__
jimos.subprocess = types.SimpleNamespace(run=Fakes.run, PIPE=-1, STDOUT=-2, DEVNULL=-3)
jimos.time.sleep = lambda s: None


def call(argv: list[str]) -> tuple[object, str, list[tuple]]:
    """Runs `jimos ARGV`: its exit status (or what it exited with), what it printed, and the events."""
    events.clear()
    out = io.StringIO()
    try:
        with contextlib.redirect_stdout(out):
            status = jimos.main(["jimos"] + argv)
    except SystemExit as e:
        status = e.code
    except OSError as e:
        status = e
    return status, out.getvalue(), list(events)


n = len(LOG_TEXT)
next_at = LOG_START + n

# log: request 3, 64 bytes, the position split over value and index.
status, out, ev = call(["log", "--once"])
check(status == 0 and "[   1.234] info  os: hello" in out and "bytes overwritten" in out, "log prints the ring's text")
check(ev == [("usb.open", "jimos log"), ("usb.in", 3, 64, 0, 0), ("usb.in", 3, 64, next_at & 0xFFFF, next_at >> 16)],
      f"log, the unit: {ev}")
status, out, ev = call(["log", "--target", "emu", "--once", "--json", "--port", "3999"])
check(status == 0 and '"module": "os"' in out, "log --json")
check(ev == [("emu.attach", 3999, 30.0), ("emu.in", 0xC0, 3, 0, 0, 64),
             ("emu.in", 0xC0, 3, next_at & 0xFFFF, next_at >> 16, 64)], f"log, op1emu: {ev}")
status, out, ev = call(["log", "--target", "sim"])
check(status == "jimos: log --target device|emu (in the simulator the log is jimos-sim's stderr)" and not ev,
      f"log, no such target: {status!r}")

# screenshot: request 7, the size at 0xFFFFFFFF, then the pixels from each offset reached.
with tempfile.TemporaryDirectory() as d:
    png = os.path.join(d, "s.png")
    reads = [(0xFFFF, 0xFFFF), (0, 0), (5, 0)]
    status, out, ev = call(["screenshot", png, "--target", "device"])
    check(status == 0 and "2x2" in out, "screenshot, the unit")
    check(ev == [("usb.open", "jimos screenshot")] + [("usb.in", 7, 64, v, i) for v, i in reads],
          f"screenshot, the unit: {ev}")
    first = Path(png).read_bytes()
    check(first[:8] == b"\x89PNG\r\n\x1a\n" and zlib.decompress(first[41:-12])
          == bytes.fromhex("00 ff0000 0000ff 00 00ff00 ffffff"), "the PNG's pixels")
    status, out, ev = call(["screenshot", "--target", "emu", png])
    check(status == 0 and ev == [("emu.attach", 3240, 30.0)] + [("emu.in", 0xC0, 7, v, i, 64) for v, i in reads],
          f"screenshot, op1emu: {ev}")
    check(Path(png).read_bytes() == first, "the same PNG from either target")
status, out, ev = call(["screenshot", "x.png", "--target", "bogus"])
check(status == "jimos: screenshot --target device|emu" and not ev, f"screenshot, no such target: {status!r}")

# crash: request 8, 64 bytes at a time up to 256.
offsets = [0, 64, 128, 192]
status, out, ev = call(["crash"])
check(status == 0 and "no crash recorded" in out, "crash, no record")
check(ev == [("usb.open", "jimos crash")] + [("usb.in", 8, 64, at, 0) for at in offsets], f"crash, the unit: {ev}")
status, out, ev = call(["crash", "--target", "emu", "--port", "3241"])
check(status == 0 and ev == [("emu.attach", 3241, 30.0)] + [("emu.in", 0xC0, 8, at, 0, 64) for at in offsets],
      f"crash, op1emu: {ev}")
status, out, ev = call(["crash", "--target", "sim"])
check(status == "jimos: crash --target device|emu" and not ev, f"crash, no such target: {status!r}")

# do: request 6; value 0 down, 1 up, 2 turn; index the detents; data the name.
sent = [(6, 0, 0, b"c4"), (6, 2, 0xFD, b"enc1"), (6, 1, 0, b"c4"), (6, 0, 0, b"e4"), (6, 1, 0, b"e4")]
commands = "down c4; turn enc1 -3; wait 5; up c4; tap e4"
status, out, ev = call(["do", commands])
check(status == 0 and ev == [("usb.open", "jimos do")] + [("usb.out",) + s for s in sent], f"do, the unit: {ev}")
status, out, ev = call(["do", commands, "--target", "emu"])
check(status == 0 and ev == [("emu.attach", 3240, 30.0)] + [("emu.out",) + s for s in sent], f"do, op1emu: {ev}")
Emu.status = -32
status, out, ev = call(["do", "down c4", "--target", "emu"])
check(status == 0, "do, op1emu: a request's status is not looked at (as it has been)")
Emu.status = 0
status, out, ev = call(["do", "down c4", "--target", "sim"])
check(status == "jimos: do --target device|emu" and not ev, f"do, no such target: {status!r}")
status, out, ev = call(["do", "jump c4"])
check(ev == [("usb.open", "jimos do")] and "unknown command" in str(status), "do, an unknown command")

# run: the claim before the build and the gate; then the image in 56-byte chunks (request 4) and the start
# (request 5, value 0x7E57, the length and CRC-32).
chunks = [(4, 0, 0, IMAGE[:56]), (4, 56, 0, IMAGE[56:112]), (4, 112, 0, IMAGE[112:]),
          (5, 0x7E57, 0, (120).to_bytes(4, "little") + zlib.crc32(IMAGE).to_bytes(4, "little"))]
checked = [("subprocess", "cmake --build --preset"), ("subprocess", f"{Path(sys.executable).name} -I check_safety.py"),
           ("mkpkg.build", "x.ldr", "RAMRUN.OP1"), ("mkpkg.gate_record",)]
status, out, ev = call(["run", "x.ldr"])
check(status == 0 and "sent 120 bytes" in out and "jimos log --target device" in out, "run, the unit")
check(ev == [("claim", "jimos run")] + checked + [("usb.open", "jimos run")] + [("usb.out",) + c for c in chunks]
      + [("subprocess", "git rev-parse --short"), ("subprocess", "git status --porcelain"),
         ("claim", "jimos run", "image")], f"run, the unit: {ev}")
status, out, ev = call(["run", "--target", "emu", "x.ldr"])
check(status == 0 and ev == checked + [("emu.attach", 3240, 30.0)] + [("emu.out",) + c for c in chunks],
      f"run, op1emu: {ev}")
Emu.status = -32
status, out, ev = call(["run", "x.ldr", "--target", "emu"])
check(isinstance(status, OSError) and str(status) == "request 4: status -32" and ev[-1] == ("emu.out",) + chunks[0],
      f"run, op1emu: a refused chunk stops it: {status!r}")
Emu.status = 0
Fakes.refuse_claim = True
status, out, ev = call(["run", "x.ldr"])
check(status == "REFUSED" and ev == [("claim", "jimos run")], f"run, the unit held by another: nothing built or sent: {ev}")
Fakes.refuse_claim = False
Fakes.gated = False
status, out, ev = call(["run", "x.ldr"])
check("REFUSED, the gate did not pass" in str(status) and not any(e[0].startswith("usb") for e in ev),
      f"run, no gate record after the gate: nothing sent: {ev}")
check(("subprocess", "emu-gate.sh RAMRUN.OP1") in ev, "run, no gate record: the gate is run")
Fakes.gated = True
status, out, ev = call(["run", "x.ldr", "--target", "sim"])
check(status == "jimos: run --target device|emu" and not any(e[0] in ("claim", "usb.open", "emu.attach") for e in ev),
      f"run, no such target: {status!r}")

# ls, pull, push, rm, backup, restore: the files over requests 9-12 (ADR 0011).
status, out, ev = call(["ls"])
check(status == 0 and out.split("\n")[:3] == ["OP1_vdk.ldr  14", "samples/", "sounds/"], f"ls: {out!r}")
check(ev[:3] == [("usb.open", "jimos ls"), ("usb.out", 10, 0, 0, b""), ("usb.out", 11, 1, 0, b"")], f"ls, the unit: {ev}")
status, out, ev = call(["ls", "sounds/synth", "--target", "emu"])
check(status == 0 and out == "a.jsnd  4\n", f"ls, op1emu: {out!r}")
with tempfile.TemporaryDirectory() as d:
    got = os.path.join(d, "s.wav")
    status, out, ev = call(["pull", "samples/s.wav", got])
    check(status == 0 and Path(got).read_bytes() == bytes(range(100)) * 3, f"pull: {status!r}")
    check([e[1] for e in ev if e[0] == "usb.in"].count(9) == 1 + 5, f"pull: the status, then 300 bytes: {ev}")
    status, out, ev = call(["pull", "samples/s.wav", got])
    check("exists" in str(status) and not ev, f"pull over a file: refused before the unit: {status!r}")
    status, out, ev = call(["pull", "nothing", os.path.join(d, "n")])
    check("no such file" in str(status), f"pull, no such file: {status!r}")
    body = bytes(range(256)) * 2
    Path(got).write_bytes(body)
    store.busy_once = True
    status, out, ev = call(["push", got, "presets/b.jsnd"])
    check(status == 0 and store.files.get("presets/b.jsnd") == body, f"push, its queue full once: {status!r} {out}")
    data = [e for e in ev if e[0] == "usb.out" and e[1] == 12]
    check(data[0][2] == 0 and data[2][2] == 66 and len(data) == 1 + (512 - 66 + 55) // 56 + 1,
          f"push resends from what it took: {[e[2] for e in data]}")
    status, out, ev = call(["push", got, "OP1_vdk.ldr"])
    check("refused" in str(status) and store.files["OP1_vdk.ldr"] == b"te-boot's copy", f"push TE-BOOT's: {status!r}")
    status, out, ev = call(["rm", "presets/b.jsnd"])
    check(status == 0 and "presets/b.jsnd" not in store.files, f"rm: {status!r}")
    status, out, ev = call(["rm", "presets/b.jsnd"])
    check("refused" in str(status), f"rm, none: {status!r}")
    # backup: every file but /OP1_vdk.ldr into a tar; never over a file. restore: each file pushed back.
    tar = os.path.join(d, "b.tar")
    status, out, ev = call(["backup", tar])
    check(status == 0 and "2 files" in out, f"backup: {status!r} {out}")
    files = dict(jimos.backup_files(Path(tar)))
    check(files == {"samples/s.wav": bytes(range(100)) * 3, "sounds/synth/a.jsnd": b"aaaa"}, f"backup's files: {files}")
    status, out, ev = call(["backup", tar])
    check("exists" in str(status) and not ev, f"backup over an existing file: refused before the unit: {status!r}")
    del store.files["sounds/synth/a.jsnd"]
    store.files["samples/s.wav"] = b"changed"
    status, out, ev = call(["restore", tar, "--target", "emu"])
    check(status == 0 and "2 files restored" in out and store.files["sounds/synth/a.jsnd"] == b"aaaa" and
          store.files["samples/s.wav"] == bytes(range(100)) * 3, f"restore, op1emu: {status!r} {out}")
    with tarfile.open(tar, "a") as t:
        info = tarfile.TarInfo("OP1_vdk.ldr")
        info.size = 1
        t.addfile(info, io.BytesIO(b"x"))
    status, out, ev = call(["restore", tar])
    check(status == 0 and "TE-BOOT's, left as it is" in out and store.files["OP1_vdk.ldr"] == b"te-boot's copy",
          f"restore leaves TE-BOOT's files: {out}")
    Path(tar).write_bytes(b"not a tar")
    status, out, ev = call(["restore", tar])
    check("restore" in str(status) and not ev, f"restore, a damaged backup: refused before the unit: {status!r}")

# clock (E278): request 16. Reading sends nothing to the unit; `set` sends one request, value 0x7E57, the seven bytes
# of the time, and only when asked; then waits for it to land and reads it back.
import datetime  # noqa: E402

status, out, ev = call(["clock"])
check(status == 0 and "unit      2029-06-13 09:21:2" in out and "computer  " in out and "the unit is " in out,
      f"clock shows the unit's time, the computer's and the difference: {out!r}")
check(ev[0] == ("usb.open", "jimos clock") and all(e[:2] == ("usb.in", 16) for e in ev[1:]) and len(ev) > 2,
      f"clock only reads: {ev}")
status, out, ev = call(["clock", "--target", "emu"])
check(status == 0 and all(e[0] in ("emu.attach", "emu.in") for e in ev), f"clock, op1emu: only reads: {ev}")
fake_clock = FakeClock()
fake_clock.set = False
status, out, ev = call(["clock"])
check(status == 0 and "never set" in out, f"clock says a clock that was never set: {out!r}")
fake_clock = FakeClock()
status, out, ev = call(["clock", "set", "2026-12-09 17:30:05"])
outs = [e for e in ev if e[0] == "usb.out"]
check(status == 0 and outs == [("usb.out", 16, 0x7E57, 0, bytes([0xEA, 0x07, 12, 9, 17, 30, 5]))],
      f"clock set sends the time once: {status!r} {outs}")
check("set to    2026-12-09 17:30:05" in out and "landed" in out and "unit      2026-12-09 17:30:0" in out,
      f"clock set reads it back: {out!r}")
check(ev.index(outs[0]) == 1 and ev[0] == ("usb.open", "jimos clock"), f"clock set: nothing before the set: {ev[:3]}")
fake_clock = FakeClock()
status, out, ev = call(["clock", "set", "2026-12-09", "17:30:05", "--target", "emu"])
outs = [e for e in ev if e[0] == "emu.out"]
check(status == 0 and outs == [("emu.out", 16, 0x7E57, 0, bytes([0xEA, 0x07, 12, 9, 17, 30, 5]))],
      f"clock set, op1emu, the date and the time as two words: {status!r} {outs}")
fake_clock = FakeClock()
before = datetime.datetime.now()
status, out, ev = call(["clock", "set"])
outs = [e for e in ev if e[0] == "usb.out"]
sent = datetime.datetime(outs[0][4][0] | outs[0][4][1] << 8, *outs[0][4][2:]) if len(outs) == 1 else before
check(len(outs) == 1 and abs((sent - before).total_seconds()) <= 2 and "this computer's local time" in out,
      f"clock set with no time: the computer's local time now: {outs} {out!r}")
for bad in (["2026-02-30 10:00:00"], ["2010-12-31 23:59:59"], ["2099-09-19 00:00:00"], ["tomorrow"],
            ["2026-12-09 24:00:00"], ["2026-12-09"]):
    status, out, ev = call(["clock", "set"] + bad)
    check("clock set" in str(status) and not ev, f"clock set {bad}: refused before the unit: {status!r} {ev}")
status, out, ev = call(["clock", "sets"])
check("jimos: clock" in str(status) and not ev, f"clock, a word it doesn't know: {status!r}")
fake_clock = FakeClock()
fake_clock.landing = 99  # an earlier set still waiting: the unit stalls the request
status, out, ev = call(["clock", "set", "2026-12-09 17:30:05"])
check("the unit refused" in str(status), f"clock set, refused by the unit: {status!r}")
fake_clock = FakeClock()
fake_clock.fails = True
status, out, ev = call(["clock", "set", "2026-12-09 17:30:05"])
check("didn't take it" in str(status), f"clock set, a set that didn't land: {status!r}")
Fakes.refuse_claim = False

# The real op1_usb.Device: the claim is checked before libusb is even loaded.
usb = load("op1_usb")
loaded = []


def fake_load():
    loaded.append(True)
    raise RuntimeError("stop here: no USB in a test")


usb.load = fake_load
with tempfile.TemporaryDirectory() as d:
    os.environ["JIMOS_LOCK_DIR"] = d
    os.environ["JIMOS_AGENT"] = "drums"
    load("device_lock").acquire("jimos do")
    os.environ["JIMOS_AGENT"] = "platform"
    try:
        with contextlib.redirect_stderr(io.StringIO()):
            usb.Device("jimos log")
        check(False, "Device() while another holds the unit")
    except SystemExit as e:
        check("REFUSED" in str(e.code) and "drums" in str(e.code) and not loaded,
              "another holder: refused before libusb is loaded")
    os.environ["JIMOS_AGENT"] = "drums"
    try:
        usb.Device("jimos log")
    except RuntimeError:
        pass
    check(loaded == [True], "the holder: the claim, then libusb")
    check("last used by `jimos log`" in load("device_lock").status(), "the claim records the use")
    try:
        usb.Device()
    except RuntimeError:
        pass
    check("last used by `test_jimos_usb.py`" in load("device_lock").status(), "with no use given: the command line")

# jimos module push: the unit's answer whole, however long (E266). The fake answers as os_main.c's module_reply does:
# two bytes of state, then the text from the character asked, 64 bytes at most.
loader = load("jimos_module_loader")
for reason in ("org.jimos.drive refused: its code: RTI at +0x388",
               "org.jimos.drive refused: a jump, call or loop to outside its code or into an instruction at +0x388",
               "x" * 62, "y" * 124, "z" * 63, ""):
    asked: list[int] = []

    def module_read(request: int, at: int, reason: str = reason) -> bytes:
        asked.append(at)
        return bytes((0, 7)) + reason.encode()[at:at + 62]

    got = loader.reply_text(module_read, module_read(15, 0))
    check(got == reason, f"module push, the answer whole: {got!r}")
    check(asked == list(range(0, len(reason) + 1, 62)), f"module push, a read every 62 characters: {asked}")
old_image = bytes((0, 7)) + b"o" * 61  # before E266 a reply held 61 characters and no offset: never asked again
check(loader.reply_text(lambda request, at: check(False, "an older image asked twice") or b"", old_image) == "o" * 61,
      "module push, an older image's answer")

print(f"jimos usb: {failures} failures")
sys.exit(1 if failures else 0)
