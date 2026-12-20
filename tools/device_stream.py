#!/usr/bin/env python3
"""The unit as a source for the stage (issue #107): its screen streamed over USB (E188), the keys pressed and the
encoders turned (the log's "input" lines), as a stage stream (platform/host/stage/stream.h). `jimos watch --record
OUT.mp4 [--for SECONDS] [--do "CMDS"]` makes it a video with the unit's sound from its USB audio input (E184, recorded
by tools/macos/usb_record.swift), drawn by jimos-stage in the website's drawing of the unit.

Clocks: the frames and the log carry the unit's milliseconds since boot; the computer's clock (CLOCK_UPTIME_RAW,
mach_absolute_time) is the unit's plus the least delay any frame arrived with. The sound's first sample has the
computer's time (usb_record's last line); its first second is dropped (AVAudioEngine's start garbles it, E184).
--do sends input events meanwhile, as `jimos do` (SAFETY.md S5's developer commands).
"""
from __future__ import annotations

import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import op1_usb  # noqa: E402
import stage_video  # noqa: E402

LOG_REQUEST, INPUT_REQUEST, STREAM_REQUEST, HEADER = 3, 6, 14, 16  # tools/jimos.py's, E37, E61, E188
SKIP = 1.0  # seconds of sound dropped at the start
STAGE_STREAM_VERSION, STAGE_DOWN, STAGE_UP, STAGE_TURN = 1, 0, 1, 2  # platform/host/stage/stream.h
LINE = re.compile(r"\[\s*(\d+)\.(\d{3})\] \w+\s+input: (\S+) (down|up|turned [+-]\d+)$")


def now() -> float:
    return time.clock_gettime(time.CLOCK_UPTIME_RAW)


def run_commands(dev, commands: str, stop: threading.Event) -> None:
    for command in (c.strip() for c in commands.split(";")):
        words = command.split()
        if stop.is_set() or not words:
            continue
        verb, ops = words[0], words[1:]
        if verb in ("down", "up") and len(ops) == 1:
            dev.vendor_out(INPUT_REQUEST, 0 if verb == "down" else 1, 0, ops[0].encode())
        elif verb == "tap" and len(ops) in (1, 2):
            dev.vendor_out(INPUT_REQUEST, 0, 0, ops[0].encode())
            time.sleep(int(ops[1]) / 1000 if len(ops) == 2 else 0.08)
            dev.vendor_out(INPUT_REQUEST, 1, 0, ops[0].encode())
        elif verb == "turn" and len(ops) == 2:
            dev.vendor_out(INPUT_REQUEST, 2, int(ops[1]) & 0xFF, ops[0].encode())
        elif verb == "wait" and len(ops) == 1:
            time.sleep(int(ops[0]) / 1000)
        else:
            print(f"jimos: record: unknown command {command!r} (down, up, tap, turn, wait)", file=sys.stderr)


def stream(dev, started: float, until: float, store, pos: int, frames: list, events: list, clock: dict) -> None:
    """The screens (their JSCR payloads into `store`, listed in `frames`) and the log's input lines (`events`) until
    `until` seconds after `started`; `clock["offset"]`: the computer's time less the unit's, the least any frame arrived
    with. Filled as they come, so a Ctrl-C keeps what came."""
    partial, polled = "", 0.0
    while now() - started < until:
        data = dev.bulk_in(0x87, HEADER + 320 * 160 * 2 + 512, 300)
        arrived = now()
        if len(data) >= HEADER and data[:4] == b"JSCR":
            _, us, width, height = struct.unpack("<IIHH", data[4:HEADER])
            if len(data) == HEADER + width * height * 2:
                unit = us / 1e6
                o = clock["offset"]
                clock["offset"] = arrived - unit if o is None else min(o, arrived - unit)
                at = store.seek(0, 2)
                store.write(data[12:])  # width, height, the pixels: the stream's JSCR payload as it is
                frames.append((unit, at, len(data) - 12))
        if arrived - polled >= 0.1:
            polled = arrived
            while True:
                reply = dev.vendor_in(LOG_REQUEST, 64, pos & 0xFFFF, pos >> 16)
                pos = int.from_bytes(reply[:4], "little") + len(reply) - 4
                partial += reply[4:].decode("ascii", errors="replace")
                *lines, partial = partial.split("\n")
                for line in lines:
                    m = LINE.match(line.strip())
                    if m:
                        events.append((int(m[1]) + int(m[2]) / 1000, m[3], m[4]))
                if len(reply) <= 4:
                    break


def write_stream(path: Path, store, frames: list, events: list, start: float) -> None:
    """The capture as a stage stream (platform/host/stage/stream.h), on the unit's clock in ms: JSTR at `start` (the
    video's first frame), then the screens and the log's input lines in time order; anything earlier is put at the
    start, so the first frame shows the screen and keys as they were."""
    t0 = int(start * 1000)

    def packet(tag: bytes, seconds: float, payload: bytes) -> bytes:
        return tag + struct.pack("<II", max(t0, int(seconds * 1000)) & 0xFFFFFFFF, len(payload)) + payload

    items = [(unit, 0, i) for i, (unit, _, _) in enumerate(frames)] + [(e[0], 1, i) for i, e in enumerate(events)]
    with path.open("wb") as out:
        out.write(b"JSTR" + struct.pack("<III", t0 & 0xFFFFFFFF, 4, STAGE_STREAM_VERSION))
        for unit, kind, i in sorted(items):
            if kind == 0:
                _, at, size = frames[i]
                store.seek(at)
                out.write(packet(b"JSCR", unit, store.read(size)))
            else:
                _, key, what = events[i]
                action, detents = (STAGE_TURN, int(what.split()[1])) if what.startswith("turned") else \
                    (STAGE_DOWN if what == "down" else STAGE_UP, 0)
                out.write(packet(b"JKEY", unit, bytes([action, detents & 0xFF]) + key.encode("ascii")))


def record(out: Path, seconds: float | None, commands: str, stage: Path, frameless: bool = False) -> int:
    """SECONDS of the unit, or (None) until Ctrl-C, as a video (`jimos watch --record`); `frameless`: the screen
    alone at 4x."""
    if not shutil.which("ffmpeg"):
        sys.exit("jimos: a video needs ffmpeg")
    recorder = ROOT / "build" / "usb_record"
    source = ROOT / "tools" / "macos" / "usb_record.swift"
    if not recorder.exists() or recorder.stat().st_mtime < source.stat().st_mtime:
        subprocess.run(["xcrun", "swiftc", "-O", str(source), "-o", str(recorder)], check=True)
    with tempfile.TemporaryDirectory(prefix="jimos-record-") as tmp_name:
        tmp = Path(tmp_name)
        wav = tmp / "sound.wav"
        limit = seconds if seconds else 4 * 3600.0
        sound = subprocess.Popen([str(recorder), "JimOS", str(SKIP + limit + 1.0), str(wav)],
                                 stdout=subprocess.PIPE, text=True)
        store = (tmp / "screens.bin").open("w+b")  # the screens on disk: minutes of them won't fit memory
        dev = op1_usb.Device("jimos watch --record")
        frames, events = [], []  # (unit seconds, where in store, bytes); (unit seconds, key, what)
        clock = {"offset": None}
        stop = threading.Event()
        try:
            dev.claim(0)
            pos = 0
            while True:  # the log up to now: only what comes next counts
                reply = dev.vendor_in(LOG_REQUEST, 64, pos & 0xFFFF, pos >> 16)
                pos = int.from_bytes(reply[:4], "little") + len(reply) - 4
                if len(reply) <= 4:
                    break
            dev.vendor_out(STREAM_REQUEST, 1, 0, b"")
            started = now()
            if commands:
                threading.Thread(target=run_commands, args=(dev, commands, stop), daemon=True).start()
            if not seconds:
                print("jimos: recording; Ctrl-C to stop", flush=True)
            try:
                stream(dev, started, SKIP + limit + 0.5, store, pos, frames, events, clock)
            except KeyboardInterrupt:
                pass
            ended = now()
        except BaseException:
            sound.kill()  # its pipe would hold whoever reads this tool's output
            raise
        finally:
            stop.set()
            try:
                dev.vendor_out(STREAM_REQUEST, 0, 0, b"")
            finally:
                dev.close()
        if sound.poll() is None:
            sound.terminate()  # usb_record keeps what it has (SIGTERM, or the terminal's SIGINT)
        said = sound.communicate(timeout=60)[0]
        first = re.search(r"first sample at host seconds ([\d.]+)", said)
        if sound.returncode != 0 or not first or float(first[1]) < 0:
            sys.exit(f"jimos: record: the sound wasn't recorded ({said.strip()}); is the unit's audio input there?")
        seconds = min(limit, ended - float(first[1]) - SKIP)  # the sound ends with the stream
        if seconds < 1:
            sys.exit("jimos: record: stopped before a second was recorded")
        offset = clock["offset"]
        if offset is None:
            sys.exit("jimos: record: no frame came from the unit (an image before E188?)")
        t0 = float(first[1]) + SKIP  # the video's start on the computer's clock
        captured = tmp / "unit.jstr"
        write_stream(captured, store, frames, events, t0 - offset)
        # Saving: a terminal's next Ctrl-C would kill this and ffmpeg with it, so both ignore it.
        signal.signal(signal.SIGINT, signal.SIG_IGN)
        print(f"jimos: stopped; making the video of {seconds:.1f} s (Ctrl-C is ignored until it's saved)", flush=True)
        done = stage_video.video(stage, captured, out, frameless, sound=wav, sound_skip=SKIP, seconds=seconds,
                                 quiet_interrupts=True)
    if done == 0:
        print(f"jimos: from the unit {len(frames)} screens, {len(events)} key events and turns")
    return done
