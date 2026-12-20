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


def log_keys(dev, pos: int, partial: str) -> tuple[list[bytes], int, str]:
    """The log's new input lines as JKEY packets; the log's position and an unfinished line."""
    keys = []
    while True:
        reply = dev.vendor_in(LOG_REQUEST, 64, pos & 0xFFFF, pos >> 16)
        pos = int.from_bytes(reply[:4], "little") + len(reply) - 4
        partial += reply[4:].decode("ascii", errors="replace")
        *lines, partial = partial.split("\n")
        for line in lines:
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
    frames = keys = 0

    def from_window() -> None:
        for line in shown.stdout:
            try:
                send_input(dev, line.decode(errors="replace"))
            except (OSError, ValueError) as e:
                print(f"jimos: watch: {e}", file=sys.stderr)
        stop.set()

    try:
        dev.claim(0)
        _, pos, partial = log_keys(dev, 0, "")  # the log up to now: only what comes next counts
        partial = ""
        dev.vendor_out(STREAM_REQUEST, 1, 0, b"")
        threading.Thread(target=from_window, daemon=True).start()
        if commands:
            threading.Thread(target=run_commands, args=(dev, commands, stop), daemon=True).start()
        print("jimos: " + ("recording" if save else "watching") + "; Ctrl-C" +
              ("" if "--no-screen" in flags else " or close the window") + " to stop", flush=True)
        started, polled, began = time.monotonic(), 0.0, False
        while not stop.is_set() and shown.poll() is None and (not seconds or time.monotonic() - started < seconds):
            data = dev.bulk_in(0x87, SIZE + 512, 50)  # a still screen sends nothing: time out and read the log
            if len(data) >= HEADER and data[:4] == b"JSCR":
                _, us, width, height = struct.unpack("<IIHH", data[4:HEADER])
                if len(data) == HEADER + width * height * 2:
                    if not began:  # the stream starts at the unit's time of its first screen
                        shown.stdin.write(packet(b"JSTR", us // 1000, struct.pack("<I", STAGE_STREAM_VERSION)))
                        began = True
                    shown.stdin.write(packet(b"JSCR", us // 1000, data[12:]))
                    frames += 1
            if time.monotonic() - polled >= 0.05:  # the keys pressed, from the log's input lines
                polled = time.monotonic()
                got, pos, partial = log_keys(dev, pos, partial)
                if began:
                    for k in got:
                        shown.stdin.write(k)
                    keys += len(got)
            shown.stdin.flush()
    except (KeyboardInterrupt, BrokenPipeError):
        pass
    finally:
        stop.set()
        try:
            dev.vendor_out(STREAM_REQUEST, 0, 0, b"")
        finally:
            dev.close()
            end(shown)
    if frames == 0:
        sys.exit("jimos: watch: no frame came from the unit (an image before E188?)")
    print(f"jimos: from the unit {frames} screens, {keys} key events and turns")
    return 0
