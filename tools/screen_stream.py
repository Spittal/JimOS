#!/usr/bin/env python3
"""The unit's screen, streamed over USB (the USB plan's step 6, E188).

A running jimos-os image sends a whole frame on bulk endpoint 7 each time the screen changes, while the computer asks
for it (vendor request 14, value 1). Each frame: "JSCR", its number, its time on the unit (microseconds), width and
height, then the pixels column by column (RGB565), as the screenshot request sends them.

    python3 -I tools/screen_stream.py SECONDS [--png LAST.png] [--frames DIR]

Prints the frames a second; --png keeps the last frame, --frames every frame as DIR/NNNNNN.rgb565 with
DIR/frames.txt (number and time of each). Needs libusb-1.0, as tools/op1_usb.py.
"""
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import op1_usb  # noqa: E402

STREAM_REQUEST, HEADER = 14, 16


def rgb_of(width: int, height: int, pixels: bytes) -> bytes:
    rgb = bytearray(width * height * 3)
    for x in range(width):
        for y in range(height):
            at = (x * height + y) * 2
            v = pixels[at] | pixels[at + 1] << 8
            r, g, b = v >> 11, (v >> 5) & 0x3F, v & 0x1F
            o = (y * width + x) * 3
            rgb[o:o + 3] = bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    return bytes(rgb)


def main(argv: list[str]) -> int:
    args = argv[1:]
    if not args or args[0].startswith("-"):
        print(__doc__.strip())
        return 2
    seconds = float(args[0])
    png = Path(args[args.index("--png") + 1]) if "--png" in args else None
    frames_dir = Path(args[args.index("--frames") + 1]) if "--frames" in args else None
    if frames_dir:
        frames_dir.mkdir(parents=True, exist_ok=True)
    dev = op1_usb.Device("screen stream")
    index = []
    last = None
    count = bad = 0
    try:
        dev.claim(0)
        dev.vendor_out(STREAM_REQUEST, 1, 0, b"")
        started = time.monotonic()
        while time.monotonic() - started < seconds:
            data = dev.bulk_in(0x87, HEADER + 320 * 160 * 2 + 512, 1000)
            if not data:
                continue
            if len(data) < HEADER or data[:4] != b"JSCR":
                bad += 1
                continue
            number, us, width, height = struct.unpack("<IIHH", data[4:HEADER])
            if len(data) != HEADER + width * height * 2:
                bad += 1
                continue
            count += 1
            last = (width, height, data[HEADER:])
            if frames_dir:
                (frames_dir / f"{count:06d}.rgb565").write_bytes(data[HEADER:])
                index.append(f"{count} {number} {us} {width} {height}")
        elapsed = time.monotonic() - started
    finally:
        try:
            dev.vendor_out(STREAM_REQUEST, 0, 0, b"")
        finally:
            dev.close()
    if frames_dir:
        (frames_dir / "frames.txt").write_text("\n".join(index) + "\n")
    print(f"screen stream: {count} frames in {elapsed:.1f} s ({count / elapsed:.1f} a second), {bad} malformed")
    if png and last:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import jimos  # noqa: E402
        jimos.write_png(png, last[0], last[1], rgb_of(*last))
        print(f"last frame: {png}")
    return 0 if count and not bad else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
