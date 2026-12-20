#!/usr/bin/env python3
"""The stage in a window (issue #107): jimos-watch (platform/host/stage/watch_main.c, SDL2) shows a source's stream
(platform/host/stage/stream.h) in the website's drawing of the unit, plays its sound, and writes what a person does
as commands ("down c4", "turn enc1 1") for the source to carry out.

The simulator is a source through its socket: `jimos sim` in real time listens there (jimos-sim --realtime
--listen), `jimos watch --target sim` attaches to it, and `jimos sim --watch` does both. A bridge here pumps the
socket into the window and the window's commands back; --record keeps a copy of the stream for a video.
"""
from __future__ import annotations

import hashlib
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

SDL_HINT = ("jimos watch needs SDL2: `brew install sdl2` on a Mac, `sudo apt install libsdl2-dev` on Debian or "
            "Ubuntu; then run it again")


def socket_path(home: Path) -> Path:
    """Where `jimos sim` listens: `home`/sim.sock, or, when that is too long for a socket's address (about 100
    bytes), one in the temporary folder named for `home`."""
    path = home / "sim.sock"
    if len(os.fsencode(path)) < 100:
        return path
    tag = hashlib.sha256(os.fsencode(home)).hexdigest()[:12]
    return Path(tempfile.gettempdir()) / f"jimos-sim-{tag}.sock"


def connect(path: Path, wait: float = 0.0) -> socket.socket | None:
    """The simulator's socket, waiting up to `wait` seconds for it; None if none listens."""
    until = time.monotonic() + wait
    while True:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.connect(str(path))
            return s
        except OSError:
            s.close()
            if time.monotonic() >= until:
                return None
            time.sleep(0.05)


def window(watch: Path, flags: list[str]) -> subprocess.Popen:
    if not watch.exists():
        sys.exit(SDL_HINT)
    try:
        return subprocess.Popen([str(watch), *flags], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    except OSError as e:
        sys.exit(f"jimos: {watch.name}: {e}\n{SDL_HINT}")


def attach(sock: socket.socket, watch: Path, flags: list[str], commands: str = "", record: Path | None = None,
           seconds: float | None = None) -> int:
    """The simulator on `sock` in a window (jimos-watch with `flags`) until the window is closed, the simulator ends,
    `seconds` pass or Ctrl-C. `commands` (;-separated) are sent first; `record`: the stream kept there."""
    shown = window(watch, flags)
    kept = record.open("wb") if record else None
    ended = threading.Event()

    def into_window() -> None:
        try:
            while data := sock.recv(1 << 16):
                if kept:
                    kept.write(data)
                shown.stdin.write(data)
                shown.stdin.flush()
        except (OSError, ValueError):
            pass
        finally:
            ended.set()
            try:
                shown.stdin.close()
            except OSError:
                pass

    def from_window() -> None:
        try:
            for line in shown.stdout:
                sock.sendall(line)
        except OSError:
            pass
        ended.set()

    for command in (c.strip() for c in commands.split(";")):
        if command:
            sock.sendall(command.encode() + b"\n")
    threading.Thread(target=into_window, daemon=True).start()
    threading.Thread(target=from_window, daemon=True).start()
    try:
        ended.wait(seconds)
    except KeyboardInterrupt:
        pass
    try:
        sock.shutdown(socket.SHUT_RDWR)
    except OSError:
        pass
    sock.close()
    try:
        shown.stdin.close()
    except OSError:
        pass
    try:
        shown.wait(timeout=5)
    except subprocess.TimeoutExpired:
        shown.kill()
    if kept:
        kept.close()
    return 0


def run_sim(command: list[str], path: Path, watch: Path, flags: list[str], commands: str = "",
            record: Path | None = None) -> int:
    """`jimos sim --watch`: the simulator in real time, listening at `path`, and a window attached; closing the
    window ends it. What is typed in the terminal goes to it too."""
    sim = subprocess.Popen(command + ["--realtime", "--listen", str(path)], stdin=subprocess.PIPE)
    sock = connect(path, wait=10.0)
    if sock is None:
        sim.kill()
        return sim.wait() or 1

    def typed() -> None:
        try:
            for line in sys.stdin:
                sim.stdin.write(line.encode())
                sim.stdin.flush()
        except (OSError, ValueError):
            pass

    if sys.stdin.isatty():
        threading.Thread(target=typed, daemon=True).start()
    try:
        attach(sock, watch, flags, commands, record)
    finally:
        try:
            sim.stdin.write(b"quit\n")
            sim.stdin.flush()
        except OSError:
            pass
        try:
            sim.wait(timeout=5)
        except subprocess.TimeoutExpired:
            sim.kill()
    return sim.returncode or 0
