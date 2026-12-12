#!/usr/bin/env python3
"""The simulator sessions' sample fixtures (E139): synthetic tones in the drive's formats, made here, never recorded.

    tests/ui/data/tone.raw         2 s, 220 Hz, decaying: headerless 16-bit little-endian mono 44.1 kHz (3 pieces of
                                   64 KB: loaded over several passes)
    tests/ui/data/blip.raw         0.25 s, 880 Hz, the same format
    tests/ui/data/chord.wav        0.5 s stereo WAV: 330 Hz left, 440 Hz right, mixed down when read (AIFF is tested
                                   in tests/test_store.c, built in memory: SAFETY.md S6 keeps .aif files out of the
                                   repository)
    tests/ui/data/named.wav        0.25 s stereo WAV as a computer's editor might write one: after the audio a chunk
                                   JimOS doesn't know (an odd size, padded), then LIST/INFO with a tool's name and
                                   the title "COPIED" (tests/ui/album_wav.jss: a recording copied in, read back)
    tests/ui/data/placeholder.raw  1 byte: a placeholder the library leaves out
    tests/ui/data/long.raw         24 s of silence, 2 MB: a drum sample that loads over 33 passes, past the setup's
                                   baseline at a restore (E147; silence: a few KB in git)

Run from anywhere: python3 -I tools/gen_test_samples.py (the files are committed; rerun only to change them).
"""
import math
import pathlib
import struct

RATE = 44100
OUT = pathlib.Path(__file__).resolve().parent.parent / "tests" / "ui" / "data"


def tone(freq, seconds, level, decay):
    n = int(RATE * seconds)
    return [int(level * 32767 * math.exp(-decay * i / RATE) * math.sin(2 * math.pi * freq * i / RATE)) for i in range(n)]


def wav_stereo(left, right):
    data = b"".join(struct.pack("<hh", l, r) for l, r in zip(left, right))
    fmt = struct.pack("<HHIIHH", 1, 2, RATE, RATE * 4, 4, 16)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


def chunk(tag, body):
    return tag + struct.pack("<I", len(body)) + body + (b"\0" if len(body) & 1 else b"")


def wav_named(left, right, title):
    plain = wav_stereo(left, right)
    after = chunk(b"note", b"a chunk of another program.") + chunk(
        b"LIST", b"INFO" + chunk(b"ISFT", b"a test\0") + chunk(b"INAM", title + b"\0"))
    return plain[:4] + struct.pack("<I", len(plain) - 8 + len(after)) + plain[8:] + after


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "tone.raw").write_bytes(struct.pack("<%dh" % (2 * RATE), *tone(220, 2.0, 0.6, 1.2)))
    (OUT / "blip.raw").write_bytes(struct.pack("<%dh" % (RATE // 4), *tone(880, 0.25, 0.7, 12.0)))
    (OUT / "chord.wav").write_bytes(wav_stereo(tone(330, 0.5, 0.5, 4.0), tone(440, 0.5, 0.5, 4.0)))
    (OUT / "named.wav").write_bytes(wav_named(tone(550, 0.25, 0.5, 6.0), tone(660, 0.25, 0.5, 6.0), b"COPIED"))
    (OUT / "placeholder.raw").write_bytes(b"\0")
    (OUT / "long.raw").write_bytes(bytes(2 * 1060480))


if __name__ == "__main__":
    main()
