#!/usr/bin/env python3
"""The unit as the stage's source (issue #107): `jimos watch [--record OUT.mp4]` on the unit, until Ctrl-C, the window
closes or --for passes.

Its screen as it streams over USB (E188; 42 frames a second since E190) and the keys pressed and the encoders turned
(its log's "input" lines) go to jimos-watch (platform/host/stage/watch_main.c) as a stage stream
(platform/host/stage/stream.h), on the unit's clock; the window shows them in the website's drawing of the unit and
plays its sound from its USB audio device (E184), opened by SDL as a recording device, so the same on every computer.
What a person does in the window (a click, the wheel, the computer's keys) comes back as input events, as `jimos do`
sends them; --do sends commands meanwhile. --record: jimos-watch saves the stream with the sound in it, and
jimos-stage and ffmpeg make it a video (tools/stage_video.py). --no-screen: no window; without --record the unit isn't
asked for its screen stream, so it spends nothing on it.

Starting and stopping the stream and the input events are developer commands (SAFETY.md S5).
"""
from __future__ import annotations

import re
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import op1_usb  # noqa: E402
import stage_window  # noqa: E402

LOG_REQUEST, INPUT_REQUEST, STREAM_REQUEST, HEADER = 3, 6, 14, 16  # tools/jimos.py's, E37, E61, E188
SIZE = HEADER + 320 * 160 * 2
STAGE_STREAM_VERSION, STAGE_DOWN, STAGE_UP, STAGE_TURN = 1, 0, 1, 2  # platform/host/stage/stream.h
LINE = re.compile(r"\[\s*(\d+)\.(\d{3})\] \w+\s+input: (\S+) (down|up|turned [+-]\d+)$")
STAMP = re.compile(r"\[\s*(\d+)\.(\d{3})\]")


class UnitClock:
    """The unit's milliseconds since boot. Its log's lines carry them in full; a screen's header carries microseconds
    in 32 bits, which wrap every 71.6 minutes (2^32 us): a screen's time is put in the lap the log's clock says it is
    in, or after 71 minutes of uptime the screens were 4,295 s behind the keys."""

    def __init__(self) -> None:
        self.ms: int | None = None  # the last log line's time, and the computer's then
        self.at = 0.0

    def saw(self, ms: int) -> None:
        self.ms, self.at = ms, time.monotonic()

    def screen_ms(self, us: int) -> int:
        if self.ms is None:
            return us // 1000
        now_us = (self.ms + (time.monotonic() - self.at) * 1000) * 1000
        laps = round((now_us - us) / 2 ** 32)
        return (us + max(laps, 0) * 2 ** 32) // 1000
SOUND = "JimOS"  # the unit's USB audio device


def packet(tag: bytes, ms: int, payload: bytes) -> bytes:
    return tag + struct.pack("<II", ms & 0xFFFFFFFF, len(payload)) + payload


def send_input(dev, line: str) -> None:
    """A window's command ("down c4", "up c4", "turn enc1 -1") as the unit's input event (E61)."""
    words = line.split()
    if len(words) == 2 and words[0] in ("down", "up"):
        dev.vendor_out(INPUT_REQUEST, 0 if words[0] == "down" else 1, 0, words[1].encode())
    elif len(words) == 3 and words[0] == "turn":
        dev.vendor_out(INPUT_REQUEST, 2, int(words[2]) & 0xFF, words[1].encode())


def run_commands(dev, commands: str, stop: threading.Event) -> None:
    """--do: down, up, tap NAME [MS], turn ENC N, wait MS, as `jimos do` has them."""
    for command in (c.strip() for c in commands.split(";")):
        words = command.split()
        if stop.is_set() or not words:
            continue
        verb, ops = words[0], words[1:]
        if verb in ("down", "up") and len(ops) == 1:
            send_input(dev, command)
        elif verb == "tap" and len(ops) in (1, 2):
            send_input(dev, f"down {ops[0]}")
            time.sleep(int(ops[1]) / 1000 if len(ops) == 2 else 0.08)
            send_input(dev, f"up {ops[0]}")
        elif verb == "turn" and len(ops) == 2:
            send_input(dev, command)
        elif verb == "wait" and len(ops) == 1:
            time.sleep(int(ops[0]) / 1000)
        else:
            print(f"jimos: watch: unknown command {command!r} (down, up, tap, turn, wait)", file=sys.stderr)


def log_keys(dev, pos: int, partial: str, clock: UnitClock | None = None) -> tuple[list[bytes], int, str]:
    """The log's new input lines as JKEY packets; the log's position and an unfinished line. `clock`: told each line's
    time."""
    keys = []
    while True:
        reply = dev.vendor_in(LOG_REQUEST, 64, pos & 0xFFFF, pos >> 16)
        pos = int.from_bytes(reply[:4], "little") + len(reply) - 4
        partial += reply[4:].decode("ascii", errors="replace")
        *lines, partial = partial.split("\n")
        for line in lines:
            stamp = STAMP.search(line)
            if stamp and clock:
                clock.saw(int(stamp[1]) * 1000 + int(stamp[2]))
            m = LINE.match(line.strip())
            if m:
                ms, key, what = int(m[1]) * 1000 + int(m[2]), m[3], m[4]
                action, detents = (STAGE_TURN, int(what.split()[1])) if what.startswith("turned") else \
                    (STAGE_DOWN if what == "down" else STAGE_UP, 0)
                keys.append(packet(b"JKEY", ms, bytes([action, detents & 0xFF]) + key.encode()))
        if len(reply) <= 4:
            return keys, pos, partial


def end(shown: subprocess.Popen) -> None:
    try:
        shown.stdin.close()  # its end: the window closes, its file is saved
    except OSError:
        pass
    try:
        shown.wait(timeout=10)
    except subprocess.TimeoutExpired:
        shown.kill()


def listen(window: Path, flags: list[str], seconds: float | None, commands: str = "") -> int:
    """--no-screen without --record: the unit's sound on the computer's output, no window, no screen asked of the
    unit; `commands` sent meanwhile."""
    player = stage_window.window(window, flags)
    stop = threading.Event()
    if commands:
        dev = op1_usb.Device("jimos watch")
        threading.Thread(target=run_commands, args=(dev, commands, stop), daemon=True).start()
    print("jimos: listening (no screen); Ctrl-C to stop", flush=True)
    until = time.monotonic() + (seconds or float("inf"))
    try:
        while player.poll() is None and time.monotonic() < until:
            time.sleep(0.2)
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        end(player)
    return 0


def watch(window: Path, flags: list[str], commands: str = "", seconds: float | None = None,
          save: Path | None = None) -> int:
    """The unit in jimos-watch with `flags` (--frameless, --no-sound, --no-screen); `save`: the stream kept there,
    with the sound, for a video."""
    flags = flags + ["--sound-device", SOUND, "--title", "JimOS: the unit"] + (["--save", str(save)] if save else [])
    if "--no-screen" in flags and not save:
        return listen(window, flags, seconds, commands)
    dev = op1_usb.Device("jimos watch")
    shown = stage_window.window(window, flags)
    stop = threading.Event()
    writing = threading.Lock()  # the screens' thread and the log's both write to the window
    count = {"frames": 0, "keys": 0, "lost": 0}
    began = threading.Event()  # the stream starts at the unit's time of its first screen
    clock = UnitClock()

    def send(data: bytes) -> None:
        with writing:
            shown.stdin.write(data)
            shown.stdin.flush()

    def from_window() -> None:
        for line in shown.stdout:
            try:
                send_input(dev, line.decode(errors="replace"))
            except (OSError, ValueError) as e:
                print(f"jimos: watch: {e}", file=sys.stderr)
        stop.set()

    def screens() -> None:
        """The screens as they come, on their own thread so nothing waits behind them. A frame is sent once and only
        when the screen changed: one cut by a read's timeout is put back together, not dropped (a dropped one left the
        old screen up until the next change)."""
        pending = b""
        try:
            while not stop.is_set():
                pending += dev.bulk_in(0x87, SIZE + 512, 200)
                if len(pending) < HEADER:
                    continue
                if pending[:4] != b"JSCR":
                    pending = b""  # not a frame's start: wait for the next
                    count["lost"] += 1
                    continue
                _, us, width, height = struct.unpack("<IIHH", pending[4:HEADER])
                size = HEADER + width * height * 2
                if len(pending) < size:
                    continue
                frame, pending = pending[:size], pending[size:]
                ms = clock.screen_ms(us)
                if not began.is_set():
                    send(packet(b"JSTR", ms, struct.pack("<I", STAGE_STREAM_VERSION)))
                    began.set()
                send(packet(b"JSCR", ms, frame[12:]))
                count["frames"] += 1
        except (OSError, ValueError):
            pass
        stop.set()

    try:
        dev.claim(0)
        _, pos, partial = log_keys(dev, 0, "", clock)  # the log up to now: only what comes next counts
        partial = ""
        dev.vendor_out(STREAM_REQUEST, 1, 0, b"")
        threading.Thread(target=from_window, daemon=True).start()
        threading.Thread(target=screens, daemon=True).start()
        if commands:
            threading.Thread(target=run_commands, args=(dev, commands, stop), daemon=True).start()
        print("jimos: " + ("recording" if save else "watching") + "; Ctrl-C" +
              ("" if "--no-screen" in flags else " or close the window") + " to stop", flush=True)
        started = time.monotonic()
        while not stop.is_set() and shown.poll() is None and (not seconds or time.monotonic() - started < seconds):
            time.sleep(0.01)  # the keys pressed, from the log's input lines, 100 times a second
            got, pos, partial = log_keys(dev, pos, partial, clock)
            if got and began.is_set():
                send(b"".join(got))
                count["keys"] += len(got)
    except (KeyboardInterrupt, BrokenPipeError):
        pass
    finally:
        stop.set()
        try:
            dev.vendor_out(STREAM_REQUEST, 0, 0, b"")
        finally:
            time.sleep(0.25)  # the screens' thread out of its last read
            dev.close()
            end(shown)
    frames, keys = count["frames"], count["keys"]
    if frames == 0:
        sys.exit("jimos: watch: no frame came from the unit (an image before E188?)")
    lost = f" ({count['lost']} pieces of a frame lost)" if count["lost"] else ""
    print(f"jimos: from the unit {frames} screens, {keys} key events and turns{lost}")
    return 0
