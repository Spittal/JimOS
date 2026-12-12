#!/usr/bin/env python3
"""`jimos watch [--scale N] [--no-sound]`: the unit live on this Mac, until Ctrl-C or the window is closed: its
screen in a window as it streams over USB (E188; 42 frames a second since E190), its sound from its USB audio input
(E184) on the Mac's output. Nothing is recorded; `jimos record --target device` makes a video.

This reads the stream (libusb) and passes each frame as it comes to build/usb_watch (tools/macos/usb_watch.swift),
which draws it and plays the sound. Starting and stopping the stream is a developer command (SAFETY.md S5).
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import op1_usb  # noqa: E402

STREAM_REQUEST, HEADER = 14, 16  # E188
SIZE = HEADER + 320 * 160 * 2


def viewer() -> Path:
    out = ROOT / "build" / "usb_watch"
    source = ROOT / "tools" / "macos" / "usb_watch.swift"
    if not out.exists() or out.stat().st_mtime < source.stat().st_mtime:
        out.parent.mkdir(exist_ok=True)
        subprocess.run(["xcrun", "swiftc", "-O", str(source), "-o", str(out)], check=True)
    return out


def watch(scale: int = 4, sound: bool = True) -> int:
    if sys.platform != "darwin":
        sys.exit("jimos: watch runs on macOS (its window and sound are Core Audio and AppKit)")
    command = [str(viewer()), "JimOS", "--scale", str(scale)] + ([] if sound else ["--no-sound"])
    dev = op1_usb.Device("jimos watch")
    window = subprocess.Popen(command, stdin=subprocess.PIPE)
    frames = 0
    try:
        dev.claim(0)
        dev.vendor_out(STREAM_REQUEST, 1, 0, b"")
        print("jimos: watching; Ctrl-C or close the window to stop", flush=True)
        while window.poll() is None:
            data = dev.bulk_in(0x87, SIZE + 512, 300)  # a still screen sends nothing: time out and look again
            if len(data) >= HEADER and data[:4] == b"JSCR":
                width, height = int.from_bytes(data[12:14], "little"), int.from_bytes(data[14:16], "little")
                if len(data) == HEADER + width * height * 2:
                    window.stdin.write(data)
                    window.stdin.flush()
                    frames += 1
    except (KeyboardInterrupt, BrokenPipeError):
        pass
    finally:
        try:
            dev.vendor_out(STREAM_REQUEST, 0, 0, b"")
        finally:
            dev.close()
            try:
                window.stdin.close()
            except BrokenPipeError:
                pass
            try:
                window.wait(timeout=5)
            except subprocess.TimeoutExpired:
                window.kill()
    if frames == 0:
        sys.exit("jimos: watch: no frame came from the unit (an image before E188?)")
    print(f"jimos: watched {frames} frames")
    return 0
