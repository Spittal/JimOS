#!/usr/bin/env python3
"""`jimos record OUT.mp4 --target device --for SECONDS [--do "CMDS"]`: a video of the unit as it plays (the USB
plan's step 7): its screen streamed over USB (E188), its sound from its USB audio input (E184, recorded by
tools/macos/usb_record.swift), the keys pressed (the log's "input" lines), in the simulator's drawing of the unit.

Clocks: the frames and the log carry the unit's milliseconds since boot; the computer's clock (CLOCK_UPTIME_RAW,
mach_absolute_time) is the unit's plus the least delay any frame arrived with. The sound's first sample has the
computer's time (usb_record's last line); its first second is dropped (AVAudioEngine's start garbles it, E184).
--do sends input events meanwhile, as `jimos do` (SAFETY.md S5's developer commands).
"""
import re
import shutil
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

W, H, FPS = 960, 600, 30  # platform/sim/main.c's record frames
SKIP = 1.0                # seconds of sound dropped at the start
LOG_REQUEST, INPUT_REQUEST, STREAM_REQUEST, HEADER = 3, 6, 14, 16  # tools/jimos.py's, E37, E61, E188
LINE = re.compile(r"\[\s*(\d+)\.(\d{3})\] \w+\s+input: (\S+) (down|up)$")

KEYS = ["help", "tempo", "synth", "drum", "tape", "mixer", "t1", "t2", "t3", "t4", "lift", "drop", "split",
        "s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "seq", "rec", "play", "stop", "left", "right", "shift",
        "mic", "usb"]
ENCODERS = ["enc1", "enc2", "enc3", "enc4"]
NOTES = ["f3", "f3#", "g3", "g3#", "a3", "a3#", "b3", "c4", "c4#", "d4", "d4#", "e4",
         "f4", "f4#", "g4", "g4#", "a4", "a4#", "b4", "c5", "c5#", "d5", "d5#", "e5"]


def now() -> float:
    return time.clock_gettime(time.CLOCK_UPTIME_RAW)


def boxes() -> dict[str, tuple[int, int, int, int]]:
    """Each key's rectangle in the drawing (x0, y0, x1, y1), as platform/sim/main.c's record_frame() lays them."""
    out = {}
    for i, k in enumerate(KEYS):
        out[k] = (40 + i * 68, 400, 40 + i * 68 + 64, 436) if i < 13 else \
            (40 + (i - 13) * 51, 444, 40 + (i - 13) * 51 + 48, 480)
    for e, k in enumerate(ENCODERS):
        cx, cy = 745 + 55 * e, 120
        out[k] = (cx - 26, cy - 26, cx + 27, cy + 27)
    for n, k in enumerate(NOTES):
        out[k] = (40 + n * 36, 492, 40 + n * 36 + 34, 572)
    return out


def drawings(sim: Path, tmp: Path) -> tuple[bytes, bytes]:
    """The unit's drawing with no key held and with every key held, from the simulator (its labels and colours)."""
    frames = tmp / "keys.rgb"
    script = [f"record {frames}", "wait 300ms"] + [f"down {k}" for k in KEYS + ENCODERS + NOTES] + \
        ["wait 100ms", "record stop"]
    subprocess.run([str(sim)], input="\n".join(script) + "\n", text=True, check=True, capture_output=True)
    data = frames.read_bytes()
    size = W * H * 3
    unlit = 6 * size  # 200 ms in: the simulator shows the encoders lit for 150 ms from its start
    return data[unlit:unlit + size], data[len(data) - size:]


def channels(pixels: bytes, width: int, height: int) -> tuple[bytes, bytes, bytes]:
    """RGB565 little-endian, column by column, as three 8-bit planes in the same order (bitwise, no per-pixel loop)."""
    low, high = pixels[0::2], pixels[1::2]
    r5 = bytes(v >> 3 for v in range(256))
    g_hi = bytes((v & 7) << 3 for v in range(256))
    g_lo = bytes(v >> 5 for v in range(256))
    b5 = bytes(v & 31 for v in range(256))
    n = len(low)
    g6 = (int.from_bytes(high.translate(g_hi), "big") | int.from_bytes(low.translate(g_lo), "big")).to_bytes(n, "big")
    to8_5 = bytes(((v << 3) | (v >> 2)) & 255 for v in range(256))
    to8_6 = bytes(((v << 2) | (v >> 4)) & 255 for v in range(256))
    return (high.translate(r5).translate(to8_5), g6.translate(to8_6), low.translate(b5).translate(to8_5))


def compose(base: bytes, lit: bytes, frame, held: set, box: dict) -> bytes:
    canvas = bytearray(base)
    for k in held:
        if k in box:
            x0, y0, x1, y1 = box[k]
            for y in range(y0, y1):
                a, b = (y * W + x0) * 3, (y * W + x1) * 3
                canvas[a:b] = lit[a:b]
    if frame:
        width, height, (r, g, b) = frame
        for y in range(min(height, 160)):
            row = bytearray(min(width, 320) * 6)
            for plane, at in ((r, 0), (g, 1), (b, 2)):
                line = plane[y::height][:320]
                row[at::6] = line
                row[at + 3::6] = line
            for dy in (0, 1):
                a = ((50 + 2 * y + dy) * W + 50) * 3
                canvas[a:a + len(row)] = row
    return bytes(canvas)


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
    """The screens (into `store`, listed in `frames`) and the log's input lines (`events`) until `until` seconds after
    `started`; `clock["offset"]`: the computer's time less the unit's, the least any frame arrived with. Filled as
    they come, so a Ctrl-C keeps what came."""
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
                store.write(b"".join(channels(data[HEADER:], width, height)))
                frames.append((unit, (width, height, at)))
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
                        events.append((int(m[1]) + int(m[2]) / 1000, m[3], m[4] == "down"))
                if len(reply) <= 4:
                    break


def record(out: Path, seconds: float | None, commands: str, sim: Path) -> int:
    """SECONDS of the unit, or (None) until Ctrl-C."""
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        sys.exit("jimos: record needs ffmpeg")
    recorder = ROOT / "build" / "usb_record"
    source = ROOT / "tools" / "macos" / "usb_record.swift"
    if not recorder.exists() or recorder.stat().st_mtime < source.stat().st_mtime:
        subprocess.run(["xcrun", "swiftc", "-O", str(source), "-o", str(recorder)], check=True)
    with tempfile.TemporaryDirectory(prefix="jimos-record-") as tmp_name:
        tmp = Path(tmp_name)
        base, lit = drawings(sim, tmp)
        box = boxes()
        wav = tmp / "sound.wav"
        limit = seconds if seconds else 4 * 3600.0
        sound = subprocess.Popen([str(recorder), "JimOS", str(SKIP + limit + 1.0), str(wav)],
                                 stdout=subprocess.PIPE, text=True)
        store = (tmp / "screens.bin").open("w+b")  # the screens as planes, on disk: minutes of them won't fit memory
        dev = op1_usb.Device("jimos record")
        frames, events = [], []  # (unit seconds, (width, height, where in store)) and (unit seconds, key, down)
        clock = {"offset": None}
        stop = threading.Event()
        worker = None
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
                worker = threading.Thread(target=run_commands, args=(dev, commands, stop), daemon=True)
                worker.start()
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
        count = int(seconds * FPS)
        video = subprocess.Popen([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt",
                                  "rgb24", "-s", f"{W}x{H}", "-r", str(FPS), "-i", "-", "-ss", f"{SKIP}", "-i",
                                  str(wav), "-t", f"{seconds}", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf",
                                  "18", "-c:a", "aac", "-b:a", "192k", str(out)], stdin=subprocess.PIPE)
        fi = ei = 0
        frame, held, last_key, last = None, set(), None, None
        for i in range(count):
            t = t0 + i / FPS
            while fi < len(frames) and frames[fi][0] + offset <= t:
                width, height, at = frames[fi][1]
                store.seek(at)
                plane = store.read(width * height * 3)
                n = width * height
                frame = (width, height, (plane[:n], plane[n:2 * n], plane[2 * n:]))
                fi += 1
            while ei < len(events) and events[ei][0] + offset <= t:
                _, key, down = events[ei]
                (held.add if down else held.discard)(key)
                ei += 1
            key = (id(frame), frozenset(held))
            if key != last_key:
                last, last_key = compose(base, lit, frame, held, box), key
            video.stdin.write(last)
        video.stdin.close()
        if video.wait() != 0:
            sys.exit("jimos: ffmpeg failed")
    print(f"jimos: {out}: {count} frames, {seconds:.1f} s; from the unit {len(frames)} screens, "
          f"{len(events)} key events")
    return 0
