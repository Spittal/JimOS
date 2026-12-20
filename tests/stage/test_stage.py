#!/usr/bin/env python3
"""The stage (issue #107): the simulator's stream (jimos-sim --stream, platform/host/stage/stream.h) and jimos-stage's
picture of it, on the test modules.

The stream: JSTR first; each screen 320 x 160, column by column; every control as it was pressed, released and
turned, by its jim/input.h name; the sound, every frame of it, 44.1 a millisecond. The picture: a frame with C4 held and
enc1 just turned, against a golden hash of it (held.sha256; JIMOS_UPDATE_GOLDENS=1 writes it, and the picture beside
it as held.actual.png, git-ignored: look at it before you commit the hash). On a mismatch the picture is written there
too.

usage: test_stage.py JIMOS-SIM JIMOS-STAGE
"""
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
GOLDEN = HERE / "held.sha256"
ACTUAL = HERE / "held.actual.png"
SCRIPT = "press synth\nwait 200ms\ndown c4\nturn enc1 2\nwait 100ms\n"  # ends at 350 ms
END_MS = 350


def packets(data: bytes):
    at = 0
    while at < len(data):
        tag, t, size = data[at:at + 4].decode(), *struct.unpack("<II", data[at + 4:at + 12])
        yield tag, t, data[at + 12:at + 12 + size]
        at += 12 + size
    assert at == len(data), "a packet runs past the stream's end"


def main() -> int:
    sim, stage = sys.argv[1], sys.argv[2]
    failures = []
    with tempfile.TemporaryDirectory(prefix="jimos-stage-test-") as tmp:
        stream = Path(tmp) / "s.jstr"
        done = subprocess.run([sim, "--seed", "tests", "--stream", str(stream)], input=SCRIPT, text=True,
                              capture_output=True)
        if done.returncode != 0:
            print(done.stderr)
            return 1
        got = list(packets(stream.read_bytes()))
        if got[0][0] != "JSTR" or got[0][2] != struct.pack("<I", 1) or got[0][1] != 0:
            failures.append(f"the first packet is {got[0][0]} at {got[0][1]}, not JSTR version 1 at 0")
        times = [t for _, t, _ in got]
        if times != sorted(times):
            failures.append("the packets' times go backwards")
        screens = [p for tag, _, p in got if tag == "JSCR"]
        if not screens or any(len(p) != 4 + 320 * 160 * 2 or p[:4] != struct.pack("<HH", 320, 160) for p in screens):
            failures.append(f"{len(screens)} screens, not every one 320 x 160")
        keys = [(p[0], struct.unpack("b", p[1:2])[0], p[2:].decode()) for tag, _, p in got if tag == "JKEY"]
        want = [(0, 0, "synth"), (1, 0, "synth"), (0, 0, "c4"), (2, 2, "enc1")]
        if keys != want:
            failures.append(f"the controls {keys}, not {want}")
        sound = sum(len(p) // 4 for tag, _, p in got if tag == "JAUD")
        if sound != END_MS * 441 // 10:
            failures.append(f"{sound} frames of sound, not {END_MS * 441 // 10}")

        size = subprocess.run([stage, "--size"], capture_output=True, text=True, check=True).stdout.split("x")
        if any(int(v) % 2 for v in size):
            failures.append(f"the stage is {'x'.join(size).strip()}: not even, as a video's 4:2:0 colour needs")
        picture = Path(tmp) / "held.png"
        subprocess.run([stage, str(stream), "--png", str(picture)], check=True)
        digest = hashlib.sha256(picture.read_bytes()).hexdigest()
        if os.environ.get("JIMOS_UPDATE_GOLDENS") == "1":
            GOLDEN.write_text(digest + "\n")
            ACTUAL.write_bytes(picture.read_bytes())
            print(f"wrote {GOLDEN}; the picture is {ACTUAL}")
        elif not GOLDEN.exists() or GOLDEN.read_text().strip() != digest:
            ACTUAL.write_bytes(picture.read_bytes())
            failures.append(f"the picture differs from {GOLDEN.name}: see {ACTUAL}")
    for f in failures:
        print(f"test_stage: {f}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
