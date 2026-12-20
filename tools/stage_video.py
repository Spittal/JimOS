#!/usr/bin/env python3
"""A stage stream (platform/host/stage/stream.h) as a video (issue #107): jimos-stage draws it, the website's drawing
of the unit around the screen, its keys lit and encoders turning (or the screen alone at 4x), 30 frames a second;
ffmpeg encodes them with the sound. `jimos sim --record` and `jimos watch --record` both end here.
"""
from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

FPS = 30


def video(stage: Path, stream: Path, out: Path, frameless: bool = False, sound: Path | None = None,
          sound_skip: float = 0.0, seconds: float | None = None, quiet_interrupts: bool = False) -> int:
    """`stream` drawn by `stage` (jimos-stage) into `out`. The sound: the stream's own (JAUD), or `sound` (a WAV, its
    first `sound_skip` seconds dropped). `seconds`: the video's length, else the stream's. `quiet_interrupts`: ffmpeg
    in its own session, so a terminal's Ctrl-C while saving doesn't kill it."""
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        sys.exit("jimos: a video needs ffmpeg")
    view = ["--frameless"] if frameless else []
    size = subprocess.run([str(stage), "--size", *view], capture_output=True, text=True, check=True).stdout.strip()
    with tempfile.TemporaryDirectory(prefix="jimos-video-") as tmp:
        if sound is None:
            sound = Path(tmp) / "sound.wav"
            if subprocess.run([str(stage), str(stream), "--wav", str(sound)]).returncode != 0:
                return 1
        draw = subprocess.Popen([str(stage), str(stream), "--video", "-", *view], stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, text=False)
        cmd = [ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", size,
               "-r", str(FPS), "-i", "-"]
        cmd += (["-ss", f"{sound_skip}"] if sound_skip else []) + ["-i", str(sound)]
        cmd += (["-t", f"{seconds}"] if seconds else ["-shortest"])
        cmd += ["-c:v", "libx264", "-preset", "veryfast", "-tune", "animation", "-pix_fmt", "yuv420p", "-crf", "16",
                "-c:a", "aac", "-b:a", "192k", str(out)]
        encode = subprocess.Popen(cmd, stdin=draw.stdout, start_new_session=quiet_interrupts)
        draw.stdout.close()  # ffmpeg's now: the stage sees a closed pipe if ffmpeg stops
        said = draw.stderr.read().decode(errors="replace")
        if draw.wait() != 0:
            encode.kill()
            sys.stderr.write(said)
            return 1
        if encode.wait() != 0:
            sys.exit("jimos: ffmpeg failed")
    print(f"jimos: {out}: {said.strip().removeprefix('jimos-stage: ')}")
    return 0
