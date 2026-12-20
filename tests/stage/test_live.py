#!/usr/bin/env python3
"""The simulator in real time (issue #107): jimos-sim --realtime --listen SOCKET, as `jimos sim` runs it for a watch,
on the test modules.

A watch that attaches gets the stream's start, the screen as it is and the keys held, then everything as it happens,
the sound at the wall's pace; its lines are commands, a `wait` holding only its own; a bad one is said and skipped. A
watch that leaves changes nothing; the next one starts in step (a key the first held is still held). A second
simulator at the same socket is refused; `quit` ends it and takes the socket away.

usage: test_live.py JIMOS-SIM
"""
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path


class Watch:
    def __init__(self, path: Path) -> None:
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect(str(path))
        self.sock.settimeout(0.05)
        self.data = b""

    def send(self, lines: str) -> None:
        self.sock.sendall(lines.encode())

    def packets(self, seconds: float) -> list:
        """What came in `seconds`: (tag, time, payload), whole packets only."""
        until = time.monotonic() + seconds
        while time.monotonic() < until:
            try:
                self.data += self.sock.recv(1 << 16)
            except socket.timeout:
                pass
        got, at = [], 0
        while at + 12 <= len(self.data):
            size = struct.unpack("<I", self.data[at + 8:at + 12])[0]
            if at + 12 + size > len(self.data):
                break
            got.append((self.data[at:at + 4].decode(), struct.unpack("<I", self.data[at + 4:at + 8])[0],
                        self.data[at + 12:at + 12 + size]))
            at += 12 + size
        self.data = self.data[at:]
        return got

    def close(self) -> None:
        self.sock.close()


def keys(got: list) -> list:
    return [(p[0], p[2:].decode()) for tag, _, p in got if tag == "JKEY"]


def main() -> int:
    sim = sys.argv[1]
    failures = []
    with tempfile.TemporaryDirectory(prefix="jl-", dir="/tmp" if Path("/tmp").is_dir() else None) as tmp:
        path = Path(tmp) / "sim.sock"
        run = subprocess.Popen([sim, "--seed", "tests", "--realtime", "--listen", str(path)], stdin=subprocess.PIPE,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        try:
            for _ in range(200):
                if path.exists():
                    break
                time.sleep(0.02)
            first = Watch(path)
            got = first.packets(0.3)
            if [t for t, _, _ in got[:2]] != ["JSTR", "JSCR"]:
                failures.append(f"a watch began with {[t for t, _, _ in got[:2]]}, not JSTR, JSCR")
            first.send("press synth\nfrobnicate\ndown c4\nwait 300ms\nturn enc1 1\n")
            got = first.packets(0.15)
            if keys(got) != [(0, "synth"), (1, "synth"), (0, "c4")]:
                failures.append(f"the first watch's keys {keys(got)}: the bad line should be skipped, the wait "
                                "should hold the turn")
            got = first.packets(0.6)
            if keys(got) != [(2, "enc1")]:
                failures.append(f"after the wait {keys(got)}, not enc1 turned")
            sound = [(t, len(p) // 4) for tag, t, p in got if tag == "JAUD"]
            frames = sum(n for _, n in sound)
            if not 0.6 * 44100 * 0.4 < frames < 0.6 * 44100 * 1.6:
                failures.append(f"{frames} frames of sound in 0.6 s: not the wall's pace")
            first.close()
            second = Watch(path)
            got = second.packets(0.3)
            if [t for t, _, _ in got[:2]] != ["JSTR", "JSCR"] or (0, "c4") not in keys(got):
                failures.append(f"the second watch began with {[t for t, _, _ in got[:3]]}, keys {keys(got)}: "
                                "not in step (c4 is held)")
            second.send("up c4\n")
            if keys(second.packets(0.2)) != [(1, "c4")]:
                failures.append("the second watch's up c4 didn't come back")
            again = subprocess.run([sim, "--seed", "tests", "--realtime", "--listen", str(path)], input="quit\n",
                                   capture_output=True, text=True, timeout=30)
            if again.returncode == 0 or "already running" not in again.stderr:
                failures.append(f"a second simulator at the same socket: exit {again.returncode}, "
                                f"{again.stderr.strip()!r}")
            second.close()
            out, _ = run.communicate("quit\n", timeout=10)
            if run.returncode != 0:
                failures.append(f"quit: exit {run.returncode}\n{out[-2000:]}")
            if path.exists():
                failures.append("the socket is still there after quit")
            if "frobnicate" not in out:
                failures.append("the bad line wasn't said")
        finally:
            if run.poll() is None:
                run.kill()
    for f in failures:
        print(f"test_live: {f}")
    print("test_live: " + ("failed" if failures else "passed"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
