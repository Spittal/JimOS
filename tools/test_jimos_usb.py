#!/usr/bin/env python3
"""Tests of jimos.py's verbs that reach a running image (log, screenshot, crash, do, run, ls, pull, push, rm, backup,
restore) with the transport
faked: which requests each verb sends on --target device, and that the unit's claim is checked
before anything else touches the unit (docs/parallel.md; SAFETY.md S5). No USB; run by
jimos check."""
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
screen_stream = load("screen_stream")
screen_stream.WIDTH, screen_stream.HEIGHT, screen_stream.SIZE = 2, 2, 2 * 512 + 16  # that small screen's stream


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
log_ring = {"start": LOG_START, "text": LOG_TEXT}  # the unit's log: where it starts in the ring, and its text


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
    if request == 3:                             # the log: where the reply starts, then up to 60 bytes from there
        start, text = log_ring["start"], log_ring["text"]
        at = at if start <= at <= start + len(text) else start  # overwritten, or past a new log's end: its start
        return at.to_bytes(4, "little") + text[at - start:at - start + 60]
    if request == 7:                             # the screen: its size, or pixels from an offset
        if at == 0xFFFFFFFF:
            return SCREEN[0].to_bytes(2, "little") + SCREEN[1].to_bytes(2, "little")
        return SCREEN[2][at:at + 5]              # short replies: the reader must ask again from where it is
    if request == 9:                             # the storage: its status, or the view from an offset
        return store.read(at)
    if request == 8:                             # the crash record: 256 bytes, none valid unless a test gives one
        return (crash_record or bytes(256))[at:at + 64]
    if request == 16:                            # the clock (E278)
        return fake_clock.read()
    raise AssertionError(f"request {request}")


class Usb:
    """tools/op1_usb.py's Device."""

    streams = True  # the image has the screen stream (E188); False: request 14 stalls, as an image before it

    def __init__(self, use: str | None = None) -> None:
        events.append(("usb.open", use))
        self.stream: list[bytes] = []

    def claim(self, interface: int) -> None:
        events.append(("usb.claim", interface))

    def bulk_in(self, endpoint: int, length: int, timeout_ms: int = 1000) -> bytes:
        events.append(("usb.bulk", endpoint))
        return self.stream.pop(0) if self.stream else b""

    def vendor_in(self, request: int, length: int, value: int = 0, index: int = 0) -> bytes:
        events.append(("usb.in", request, length, value, index))
        return image_in(request, value, index)

    def vendor_out(self, request: int, value: int, index: int, data: bytes) -> None:
        events.append(("usb.out", request, value, index, bytes(data)))
        if 10 <= request <= 12 and not store.out(request, value | index << 16, bytes(data)):
            raise OSError("stalled")
        if request == 16 and not fake_clock.out(value, bytes(data)):
            raise OSError("stalled")
        if request == 14:
            if not Usb.streams:
                raise OSError("stalled")
            if value == 1:  # a stopped stream's tail, a frame the unit cut, then a whole one in two reads
                w, h, px = SCREEN
                columns = [px[x * h * 2:(x + 1) * h * 2].ljust(512, b"\x55") for x in reversed(range(w))]
                frame = b"".join(columns) + b"JSCR" + (7).to_bytes(4, "little") + (1234000).to_bytes(4, "little") + \
                    w.to_bytes(2, "little") + h.to_bytes(2, "little")
                self.stream = [b"\x12\x34" * 5, columns[0] + b"JSCR\7\0\0\0", frame[:512], frame[512:]]


class Refused(Exception):
    pass


class Fakes:
    refuse_claim = False

    @staticmethod
    def guard(use: str, image: str | None = None) -> None:
        events.append(("claim", use) if image is None else ("claim", use, "image"))
        if Fakes.refuse_claim:
            sys.exit("REFUSED")

    @staticmethod
    def build(image: str, package: str) -> int:
        events.append(("mkpkg.build", image, Path(package).name))
        return 0

    @staticmethod
    def run(cmd, **kw):
        events.append(("subprocess", " ".join(Path(c).name for c in cmd[:3])))
        return types.SimpleNamespace(returncode=0, stdout="")


MODULES = {
    "op1_usb": types.SimpleNamespace(Device=Usb),
    "screen_stream": screen_stream,
    "device_lock": types.SimpleNamespace(guard=Fakes.guard),
    "mkpkg": types.SimpleNamespace(build=Fakes.build, check=lambda path: (b"blob", IMAGE), Refused=Refused),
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


def misused(argv: list[str]) -> tuple[object, str, list[tuple]]:
    """Runs `jimos ARGV` expecting bad usage (issue #108): its status, what it said on stderr, and the events."""
    err = io.StringIO()
    with contextlib.redirect_stderr(err):
        status, _, ev = call(argv)
    return status, err.getvalue().strip(), ev


n = len(LOG_TEXT)
next_at = LOG_START + n

# log: request 3, 64 bytes, the position split over value and index.
status, out, ev = call(["log", "--once"])
check(status == 0 and "[   1.234] info  os: hello" in out and "bytes overwritten" in out, "log prints the ring's text")
check(ev == [("usb.open", "jimos log"), ("usb.in", 3, 64, 0, 0), ("usb.in", 3, 64, next_at & 0xFFFF, next_at >> 16)],
      f"log, the unit: {ev}")
status, out, ev = call(["log", "--target", "device", "--once", "--json"])
check(status == 0 and '"module": "os"' in out, "log --json")
status, said, ev = misused(["log", "--target", "sim"])
check(status == 2 and said == "jimos: log --target device (in the simulator the log is jimos-sim's stderr)" and not ev,
      f"log, no such target: {status!r}")

# screenshot (issue #129): one whole frame from the screen stream (request 14 on, endpoint 0x87, request 14 off), past
# what was left of an earlier stream; an image without the stream: request 7, the size at 0xFFFFFFFF, then the pixels
# from each offset reached.
PIXELS = bytes.fromhex("00 ff0000 0000ff 00 00ff00 ffffff")
with tempfile.TemporaryDirectory() as d:
    png = os.path.join(d, "s.png")
    status, out, ev = call(["screenshot", png, "--target", "device"])
    check(status == 0 and "2x2" in out, "screenshot, the unit")
    check(ev == [("usb.open", "jimos screenshot"), ("usb.claim", 0), ("usb.out", 14, 1, 0, b"")]
          + [("usb.bulk", 0x87)] * 4 + [("usb.out", 14, 0, 0, b"")], f"screenshot, the unit's stream: {ev}")
    first = Path(png).read_bytes()
    check(first[:8] == b"\x89PNG\r\n\x1a\n" and zlib.decompress(first[41:-12]) == PIXELS, "the PNG's pixels")
    Usb.streams = False
    reads = [(0xFFFF, 0xFFFF), (0, 0), (5, 0)]
    with contextlib.redirect_stderr(io.StringIO()):
        status, out, ev = call(["screenshot", png, "--target", "device"])
    Usb.streams = True
    check(status == 0 and "2x2" in out, "screenshot, an image without the stream")
    check(ev == [("usb.open", "jimos screenshot"), ("usb.claim", 0), ("usb.out", 14, 1, 0, b"")]
          + [("usb.in", 7, 64, v, i) for v, i in reads],
          f"screenshot, an image without the stream: {ev}")
    check(Path(png).read_bytes() == first, "the same PNG either way")
status, said, ev = misused(["screenshot", "x.png", "--target", "bogus"])
check(status == 2 and said == "jimos: screenshot --target device" and not ev, f"screenshot, no such target: {status!r}")

# crash: request 8, 64 bytes at a time up to 256.
crash_record = None
offsets = [0, 64, 128, 192]
status, out, ev = call(["crash"])
check(status == 0 and "no crash recorded" in out, "crash, no record")
check(ev == [("usb.open", "jimos crash")] + [("usb.in", 8, 64, at, 0) for at in offsets], f"crash, the unit: {ev}")
status, out, ev = call(["crash", "--json"])  # issue #108
check(status == 0 and out.strip() == '{"recorded": false}', f"crash --json, no record: {out!r}")
words = [0x4A435231, 1] + list(range(2, 16)) + [0xFF801000] + [0] * 7 + [0xFFA00010, 12345, 0, 0, 1, 0, 0] + \
        [0xFFA00020] * 32
words[23] = 0x2A  # SEQSTAT: EXCAUSE 0x2A
words.append(~sum(words) & 0xFFFFFFFF)
crash_record = b"".join(w.to_bytes(4, "little") for w in words)
status, out, ev = call(["crash", "--json", "--elf", "nowhere.elf"])
import json as _json
got = _json.loads(out[out.index("{"):]) if status == 0 and "{" in out else {}
check(got.get("recorded") is True and got.get("kind") == 1 and got.get("pc") == "FFA00010" and got.get("uptime_s") == 12.345
      and len(got.get("stack", [])) == 32 and got.get("seqstat") == "0000002A", f"crash --json, a record: {out!r}")
crash_record = None
status, said, ev = misused(["crash", "--target", "sim"])
check(status == 2 and said == "jimos: crash --target device" and not ev, f"crash, no such target: {status!r}")

# do: request 6; value 0 down, 1 up, 2 turn; index the detents; data the name.
sent = [(6, 0, 0, b"c4"), (6, 2, 0xFD, b"enc1"), (6, 1, 0, b"c4"), (6, 0, 0, b"e4"), (6, 1, 0, b"e4")]
commands = "down c4; turn enc1 -3; wait 5; up c4; tap e4"
status, out, ev = call(["do", commands])
check(status == 0 and ev == [("usb.open", "jimos do")] + [("usb.out",) + s for s in sent], f"do, the unit: {ev}")
status, said, ev = misused(["do", "down c4", "--target", "sim"])
check(status == 2 and said == "jimos: do --target device" and not ev, f"do, no such target: {status!r}")
status, said, ev = misused(["do", "jump c4"])
check(ev == [("usb.open", "jimos do")] and status == 2 and "unknown command" in said, "do, an unknown command")

# run: the claim before the build and the checks; then the image in 56-byte chunks (request 4) and the start
# (request 5, value 0x7E57, the length and CRC-32).
chunks = [(4, 0, 0, IMAGE[:56]), (4, 56, 0, IMAGE[56:112]), (4, 112, 0, IMAGE[112:]),
          (5, 0x7E57, 0, (120).to_bytes(4, "little") + zlib.crc32(IMAGE).to_bytes(4, "little"))]
checked = [("subprocess", "cmake --build --preset"), ("subprocess", f"{Path(sys.executable).name} -I check_safety.py"),
           ("mkpkg.build", "x.ldr", "RAMRUN.OP1")]
status, out, ev = call(["run", "x.ldr"])
check(status == 0 and "sent 120 bytes" in out and "jimos log --target device" in out, "run, the unit")
check(ev == [("claim", "jimos run")] + checked + [("usb.open", "jimos run")] + [("usb.out",) + c for c in chunks]
      + [("subprocess", "git rev-parse --short"), ("subprocess", "git status --porcelain"),
         ("claim", "jimos run", "image")], f"run, the unit: {ev}")
Fakes.refuse_claim = True
status, out, ev = call(["run", "x.ldr"])
check(status == "REFUSED" and ev == [("claim", "jimos run")], f"run, the unit held by another: nothing built or sent: {ev}")
Fakes.refuse_claim = False
status, said, ev = misused(["run", "x.ldr", "--target", "sim"])
check(status == 2 and said == "jimos: run --target device" and not any(e[0] in ("claim", "usb.open") for e in ev),
      f"run, no such target: {status!r}")

# ls, pull, push, rm, backup, restore: the files over requests 9-12 (ADR 0011).
status, out, ev = call(["ls"])
check(status == 0 and out.split("\n")[:3] == ["OP1_vdk.ldr  14", "samples/", "sounds/"], f"ls: {out!r}")
check(ev[:3] == [("usb.open", "jimos ls"), ("usb.out", 10, 0, 0, b""), ("usb.out", 11, 1, 0, b"")], f"ls, the unit: {ev}")
status, out, ev = call(["ls", "--json"])  # issue #108
import json as _json
listed = _json.loads(out) if status == 0 else []
check(listed[:2] == [{"name": "OP1_vdk.ldr", "size": 14, "dir": False}, {"name": "samples", "size": None, "dir": True}],
      f"ls --json: {out!r}")
for argv in (["pull"], ["push", "x"], ["rm"], ["backup"], ["restore"]):  # issue #108: bad usage is 2
    status, said, ev = misused(argv)
    check(status == 2 and said.startswith(f"jimos: {argv[0]} ") and not ev, f"{argv}: bad usage, 2: {status!r} {said!r}")
status, out, ev = call(["ls", "sounds/synth"])
check(status == 0 and out == "a.jsnd  4\n", f"ls, a folder: {out!r}")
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
    status, out, ev = call(["restore", tar])
    check(status == 0 and "2 files restored" in out and store.files["sounds/synth/a.jsnd"] == b"aaaa" and
          store.files["samples/s.wav"] == bytes(range(100)) * 3, f"restore: {status!r} {out}")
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

# record (issue #106): the setup pulled (requests 9-11), the log up to now skipped, then each key and turn line that
# comes as a session; the turns' signs and the waits between them in the unit's milliseconds; never over a file.
INPUT_LINES = [b"[   2.000] debug input: shift down\n", b"[   2.040] debug input: enc1 turned +3\n",
               b"[   2.040] debug input: shift up\n[   2.100] debug input: tap fine\n",
               b"[   2.100] info  os: something else\n[   2.350] debug input: enc4 turned -12\n[   2.5",
               b"00] debug input: c4 down\n[   2.500] debug input: c4 up\n"]
SESSION = ["store put bug.setup live/setup", "wait 1s                                     # the setup restored",
           "down shift", "wait 40ms", "turn enc1 3", "up shift", "wait 310ms", "turn enc4 -12", "wait 150ms",
           "down c4", "up c4", "wait 1s"]
real_monotonic = jimos.time.monotonic


def recording(lines: list[bytes], restart_at: int | None = None) -> None:
    """The unit's log growing by a piece each time `jimos record` sleeps; a restart (a new, short log) at a piece."""
    pieces, clock = list(lines), [0.0]

    def sleep(seconds: float) -> None:
        clock[0] += seconds
        if pieces and restart_at is not None and len(lines) - len(pieces) == restart_at:
            log_ring.update(start=0, text=b"[   0.001] info  os: hello again\n")
            pieces.clear()
        elif pieces:
            log_ring["text"] += pieces.pop(0)
    jimos.time.sleep, jimos.time.monotonic = sleep, lambda: clock[0]


store.files["live/setup"] = b"JLIV\x01setup"
with tempfile.TemporaryDirectory() as d:
    out = os.path.join(d, "bug.jss")
    recording(INPUT_LINES)
    status, said, ev = call(["record", out, "--for", "1"])
    body = Path(out).read_text() if os.path.exists(out) else ""
    commands = [line for line in body.splitlines() if line and not line.startswith("#")]
    check(status == 0 and commands == SESSION, f"record: the session: {status!r} {commands}")
    check(body.startswith("# Recorded on the unit") and "6 key events and turns over 0.5 s" in body,
          f"record: its header: {body[:200]!r}")
    check(Path(d, "bug.setup").read_bytes() == b"JLIV\x01setup", "record: the setup beside it")
    check(ev[0] == ("usb.open", "jimos record") and not [e for e in ev if e[0] == "usb.out" and e[1] not in (10, 11)],
          f"record sends nothing but the storage's read: {[e for e in ev if e[0] == 'usb.out']}")
    status, said, ev = call(["record", out, "--for", "1"])
    check("exists" in str(status) and not ev, f"record over a file: refused before the unit: {status!r}")
    # The unit restarts: what came before is kept, and said. No setup: the defaults, nothing put in the store.
    log_ring.update(start=LOG_START, text=LOG_TEXT)
    del store.files["live/setup"]
    out = os.path.join(d, "crash.jss")
    recording(INPUT_LINES, restart_at=2)
    status, said, ev = call(["record", out])
    body = Path(out).read_text() if os.path.exists(out) else ""
    commands = [line for line in body.splitlines() if line and not line.startswith("#")]
    check(status == 0 and commands == ["down shift", "wait 40ms", "turn enc1 3", "wait 1s"] and
          "The unit restarted" in body and not os.path.exists(os.path.join(d, "crash.setup")),
          f"record, the unit restarting: {status!r} {commands}")
    for argv in (["record"], ["record", "x.txt"], ["record", out, "--target", "sim"], ["record", out, "--for", "x"]):
        status, said, ev = misused(argv)
        check(status == 2 and said.startswith("jimos: record ") and not ev, f"{argv}: bad usage, 2: {status!r} {said!r}")
jimos.time.sleep, jimos.time.monotonic = (lambda s: None), real_monotonic
log_ring.update(start=LOG_START, text=LOG_TEXT)

# clock (E278): request 16. Reading sends nothing to the unit; `set` sends one request, value 0x7E57, the seven bytes
# of the time, and only when asked; then waits for it to land and reads it back.
import datetime  # noqa: E402

status, out, ev = call(["clock"])
check(status == 0 and "unit      2029-06-13 09:21:2" in out and "computer  " in out and "the unit is " in out,
      f"clock shows the unit's time, the computer's and the difference: {out!r}")
check(ev[0] == ("usb.open", "jimos clock") and all(e[:2] == ("usb.in", 16) for e in ev[1:]) and len(ev) > 2,
      f"clock only reads: {ev}")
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
status, out, ev = call(["clock", "set", "2026-12-09", "17:30:05"])
outs = [e for e in ev if e[0] == "usb.out"]
check(status == 0 and outs == [("usb.out", 16, 0x7E57, 0, bytes([0xEA, 0x07, 12, 9, 17, 30, 5]))],
      f"clock set, the date and the time as two words: {status!r} {outs}")
fake_clock = FakeClock()
before = datetime.datetime.now()
status, out, ev = call(["clock", "set"])
outs = [e for e in ev if e[0] == "usb.out"]
sent = datetime.datetime(outs[0][4][0] | outs[0][4][1] << 8, *outs[0][4][2:]) if len(outs) == 1 else before
check(len(outs) == 1 and abs((sent - before).total_seconds()) <= 2 and "this computer's local time" in out,
      f"clock set with no time: the computer's local time now: {outs} {out!r}")
for bad in (["2026-02-30 10:00:00"], ["2010-12-31 23:59:59"], ["2099-09-19 00:00:00"], ["tomorrow"],
            ["2026-12-09 24:00:00"], ["2026-12-09"]):
    status, said, ev = misused(["clock", "set"] + bad)
    check(status == 2 and "clock set" in said and not ev, f"clock set {bad}: refused before the unit: {status!r} {ev}")
status, said, ev = misused(["clock", "sets"])
check(status == 2 and "jimos: clock" in said and not ev, f"clock, a word it doesn't know: {status!r}")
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

# Linux and WSL2: why a unit isn't opened (op1_usb.linux_hint), against a fake /sys and /proc/version.
usb = load("op1_usb")
real_path, real_platform = usb.Path, usb.sys.platform
with tempfile.TemporaryDirectory() as root:
    def under_root(p: str = "", *rest) -> Path:
        return real_path(root) / str(p).lstrip("/")
    usb.Path = under_root
    usb.sys = types.SimpleNamespace(**{**vars(sys), "platform": "linux"})
    (real_path(root) / "proc").mkdir()
    (real_path(root) / "proc/version").write_text("Linux version 6.8.0-generic")
    check(usb.linux_hint() == "", "linux, no unit: nothing to add")
    unit = real_path(root) / "sys/bus/usb/devices/1-2"
    unit.mkdir(parents=True)
    (unit / "idVendor").write_text("1209\n")
    (unit / "idProduct").write_text("0001\n")
    hint = usb.linux_hint()
    check("sudo tee /etc/udev/rules.d/70-jimos.rules" in hint and 'ATTR{manufacturer}=="JimOS"' in hint,
          f"linux, the unit on the bus: the udev rule: {hint!r}")
    (unit / "idProduct").write_text("0002\n")
    (real_path(root) / "proc/version").write_text("Linux version 6.6.87.2-microsoft-standard-WSL2")
    check("usbipd attach --wsl" in usb.linux_hint(), "WSL2, no unit: usbipd")
    usb.sys = types.SimpleNamespace(**{**vars(sys), "platform": "darwin"})
    check(usb.linux_hint() == "", "macOS: nothing to add")
usb.Path, usb.sys = real_path, sys

print(f"jimos usb: {failures} failures")
sys.exit(1 if failures else 0)
