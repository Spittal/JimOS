#!/usr/bin/env python3
"""The simulator sessions' sample fixtures (E139): synthetic tones in the drive's formats, made here, never recorded.
Each is written beside every session that uses it: a module's in its folder (modules/<name>/tests/ui/data/), the
core's in tests/ui/data/.

    tone.raw         2 s, 220 Hz, decaying: headerless 16-bit little-endian mono 44.1 kHz (3 pieces of 64 KB: loaded
                     over several passes)
    blip.raw         0.25 s, 880 Hz, the same format
    chord.wav        0.5 s stereo WAV: 330 Hz left, 440 Hz right, mixed down when read (AIFF is tested in
                     tests/test_store.c, built in memory: SAFETY.md S6 keeps .aif files out of the repository)
    named.wav        0.25 s stereo WAV as a computer's editor might write one: after the audio a chunk JimOS doesn't
                     know (an odd size, padded), then LIST/INFO with a tool's name and the title "COPIED"
                     (modules/recorder/tests/ui/album_wav.jss: a recording copied in, read back)
    overlong.wav     0.25 s stereo WAV whose header says twice the audio the file holds (a copy cut short, a
                     writer that never came back to the header): read back by what is there
                     (modules/recorder/tests/ui/album_wav_sizes.jss, as the next two)
    trailing.wav     0.25 s stereo WAV with bytes after the audio that are no chunks and that its header doesn't
                     count: read back by its header
    stub.wav         20 bytes: the start of a WAV's header and nothing more, no recording
    placeholder.raw  1 byte: a placeholder the library leaves out
    long.raw         24 s of silence, 2 MB: a sample that loads over 33 passes, past the setup's baseline at a
                     restore (E147, tests/ui/restore_quiet.jss; silence: a few KB in git)

Run from anywhere: python3 -I tools/gen_test_samples.py (the files are committed; rerun only to change them).
"""
import math
import pathlib
import struct

RATE = 44100
ROOT = pathlib.Path(__file__).resolve().parent.parent
# Which sessions' folders hold each file: "" is the core's (tests/ui), a name a module's (modules/<name>/tests/ui).
USED = {
    "tone.raw": ["library", "sampler"],
    "blip.raw": ["library"],
    "chord.wav": ["", "belt", "library", "recorder"],
    "named.wav": ["recorder"],
    "overlong.wav": ["recorder"],
    "trailing.wav": ["recorder"],
    "stub.wav": ["recorder"],
    "placeholder.raw": ["", "library"],
    "long.raw": [""],
}


def write(name, data):
    for owner in USED[name]:
        folder = (ROOT / "modules" / owner if owner else ROOT) / "tests" / "ui" / "data"
        folder.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)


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


def wav_overlong(left, right):
    plain = wav_stereo(left, right)
    data = len(plain) - 44
    return plain[:4] + struct.pack("<I", 36 + 2 * data) + plain[8:40] + struct.pack("<I", 2 * data) + plain[44:]


def main():
    write("tone.raw", struct.pack("<%dh" % (2 * RATE), *tone(220, 2.0, 0.6, 1.2)))
    write("blip.raw", struct.pack("<%dh" % (RATE // 4), *tone(880, 0.25, 0.7, 12.0)))
    write("chord.wav", wav_stereo(tone(330, 0.5, 0.5, 4.0), tone(440, 0.5, 0.5, 4.0)))
    write("named.wav", wav_named(tone(550, 0.25, 0.5, 6.0), tone(660, 0.25, 0.5, 6.0), b"COPIED"))
    short = (tone(550, 0.25, 0.5, 2.0), tone(660, 0.25, 0.5, 2.0))
    write("overlong.wav", wav_overlong(*short))
    write("trailing.wav", wav_stereo(*short) + b"\xff" * 37 + b"left here by another program")
    write("stub.wav", wav_stereo(*short)[:20])
    write("placeholder.raw", b"\0")
    write("long.raw", bytes(2 * 1060480))


if __name__ == "__main__":
    main()
