#!/usr/bin/env python3
"""`jimos watch`: the unit live in a window (jimos-watch, platform/host/stage/watch_main.c; issue #107), until Ctrl-C,
the window closes or --for passes: its screen as it streams over USB (E188; 42 frames a second since E190) in the
website's drawing of the unit, the keys lit as its log says they were pressed, its sound from its USB audio input
(E184) on the computer's output. What a person does in the window (a click, the wheel, the computer's keys) goes to
the unit as input events, as `jimos do`. --no-screen: the sound alone, no window; the unit isn't asked for its screen
stream, so it spends nothing on it.

Starting and stopping the stream and the input events are developer commands (SAFETY.md S5).
"""
from __future__ import annotations

import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import device_stream  # noqa: E402
import op1_usb  # noqa: E402
import stage_window  # noqa: E402

LOG_REQUEST, INPUT_REQUEST, STREAM_REQUEST, HEADER = 3, 6, 14, 16  # tools/jimos.py's, E37, E61, E188
SIZE = HEADER + 320 * 160 * 2
SOUND = "JimOS"  # the unit's USB audio device


def packet(tag: bytes, ms: int, payload: bytes) -> bytes:
    return tag + struct.pack("<II", ms & 0xFFFFFFFF, len(payload)) + payload


def listen(window: Path, flags: list[str], seconds: float | None, commands: str = "") -> int:
    """--no-screen: the unit's sound on the computer's output, no window, no screen asked of the unit; `commands`
    sent meanwhile."""
    player = stage_window.window(window, flags)
    stop = threading.Event()
    if commands:
        dev = op1_usb.Device("jimos watch")
        threading.Thread(target=device_stream.run_commands, args=(dev, commands, stop), daemon=True).start()
    print("jimos: listening (no screen); Ctrl-C to stop", flush=True)
    until = time.monotonic() + (seconds or float("inf"))
    try:
        while player.poll() is None and time.monotonic() < until:
            time.sleep(0.2)
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        try:
            player.stdin.close()  # its end: the player stops
        except BrokenPipeError:
            pass
        try:
            player.wait(timeout=5)
        except subprocess.TimeoutExpired:
            player.kill()
    return 0


def send_input(dev, line: str) -> None:
    """A window's command ("down c4", "up c4", "turn enc1 -1") as the unit's input event (E61)."""
    words = line.split()
    if len(words) == 2 and words[0] in ("down", "up"):
        dev.vendor_out(INPUT_REQUEST, 0 if words[0] == "down" else 1, 0, words[1].encode())
    elif len(words) == 3 and words[0] == "turn":
        dev.vendor_out(INPUT_REQUEST, 2, int(words[2]) & 0xFF, words[1].encode())


def watch(window: Path, flags: list[str], commands: str = "", seconds: float | None = None) -> int:
    sound = [] if "--no-sound" in flags else ["--sound-device", SOUND]
    flags = [f for f in flags if f != "--no-sound"] + sound + ["--title", "JimOS: the unit"]
    if "--no-screen" in flags:
        return listen(window, flags, seconds, commands)
    dev = op1_usb.Device("jimos watch")
    shown = stage_window.window(window, flags)
    stop = threading.Event()
    frames = 0

    def from_window() -> None:
        for line in shown.stdout:
            try:
                send_input(dev, line.decode(errors="replace"))
            except (OSError, ValueError) as e:
                print(f"jimos: watch: {e}", file=sys.stderr)
        stop.set()

    try:
        dev.claim(0)
        pos = 0
        while True:  # the log up to now: only what comes next counts
            reply = dev.vendor_in(LOG_REQUEST, 64, pos & 0xFFFF, pos >> 16)
            pos = int.from_bytes(reply[:4], "little") + len(reply) - 4
            if len(reply) <= 4:
                break
        dev.vendor_out(STREAM_REQUEST, 1, 0, b"")
        shown.stdin.write(packet(b"JSTR", 0, struct.pack("<I", device_stream.STAGE_STREAM_VERSION)))
        threading.Thread(target=from_window, daemon=True).start()
        if commands:
            threading.Thread(target=device_stream.run_commands, args=(dev, commands, stop), daemon=True).start()
        print("jimos: watching; Ctrl-C or close the window to stop", flush=True)
        started, polled, partial = time.monotonic(), 0.0, ""
        while not stop.is_set() and shown.poll() is None and (not seconds or time.monotonic() - started < seconds):
            data = dev.bulk_in(0x87, SIZE + 512, 50)  # a still screen sends nothing: time out and read the log
            if len(data) >= HEADER and data[:4] == b"JSCR":
                _, us, width, height = struct.unpack("<IIHH", data[4:HEADER])
                if len(data) == HEADER + width * height * 2:
                    shown.stdin.write(packet(b"JSCR", us // 1000, data[12:]))
                    frames += 1
            if time.monotonic() - polled >= 0.05:  # the keys pressed, from the log's input lines
                polled = time.monotonic()
                while True:
                    reply = dev.vendor_in(LOG_REQUEST, 64, pos & 0xFFFF, pos >> 16)
                    pos = int.from_bytes(reply[:4], "little") + len(reply) - 4
                    partial += reply[4:].decode("ascii", errors="replace")
                    *lines, partial = partial.split("\n")
                    for line in lines:
                        m = device_stream.LINE.match(line.strip())
                        if m:
                            ms, key, what = int(m[1]) * 1000 + int(m[2]), m[3], m[4]
                            action, detents = (device_stream.STAGE_TURN, int(what.split()[1])) \
                                if what.startswith("turned") else \
                                (device_stream.STAGE_DOWN if what == "down" else device_stream.STAGE_UP, 0)
                            shown.stdin.write(packet(b"JKEY", ms, bytes([action, detents & 0xFF]) + key.encode()))
                    if len(reply) <= 4:
                        break
            shown.stdin.flush()
    except (KeyboardInterrupt, BrokenPipeError):
        pass
    finally:
        stop.set()
        try:
            dev.vendor_out(STREAM_REQUEST, 0, 0, b"")
        finally:
            dev.close()
            try:
                shown.stdin.close()
            except BrokenPipeError:
                pass
            try:
                shown.wait(timeout=5)
            except subprocess.TimeoutExpired:
                shown.kill()
    if frames == 0:
        sys.exit("jimos: watch: no frame came from the unit (an image before E188?)")
    print(f"jimos: watched {frames} frames")
    return 0
