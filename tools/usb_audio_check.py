#!/usr/bin/env python3
"""The USB audio stream's frame count, checked (the USB plan's step 2, E184).

jimos-os-usbtest numbers every frame it streams to the computer: left the low 16 bits, right the high. Record it
(16-bit stereo, 44.1 kHz) and this says how many frames came, and every place one was lost or repeated.

    python3 -I tools/usb_audio_check.py recording.wav [--from SECONDS]

--from skips the recording's start: AVAudioEngine's first 0.7 s or so came out of order on the Mac (E184), with
Core Audio's own timeline unbroken.
"""
import array
import sys
import wave


def main(argv: list[str]) -> int:
    skip = 0.0
    if len(argv) == 4 and argv[2] == "--from":
        skip = float(argv[3])
        argv = argv[:2]
    if len(argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    with wave.open(argv[1], "rb") as w:
        if w.getnchannels() != 2 or w.getsampwidth() != 2:
            print("expected 16-bit stereo", file=sys.stderr)
            return 2
        rate, n = w.getframerate(), w.getnframes()
        data = array.array("H", w.readframes(n))
    first = min(n, int(skip * rate))
    counts = [data[2 * i] | data[2 * i + 1] << 16 for i in range(first, n)]
    n = len(counts)
    lost = repeated = jumps = 0
    shown = 0
    for i in range(1, n):
        step = (counts[i] - counts[i - 1]) & 0xFFFFFFFF
        if step == 1:
            continue
        jumps += 1
        if step == 0 or step > 0x80000000:
            repeated += 1 if step == 0 else (0x100000000 - step) + 1
        else:
            lost += step - 1
        if shown < 12:
            shown += 1
            print(f"  at {(first + i) / rate:8.3f} s: {counts[i - 1]} then {counts[i]}")
    span = (counts[-1] - counts[0]) & 0xFFFFFFFF if n else 0
    print(f"{n} frames ({n / rate:.3f} s at {rate} Hz), counts {counts[0] if n else 0}..{counts[-1] if n else 0} "
          f"(a span of {span + 1 if n else 0}); breaks {jumps}: frames lost {lost}, repeated {repeated}")
    return 0 if jumps == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
