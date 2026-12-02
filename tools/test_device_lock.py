#!/usr/bin/env python3
"""Tests of the unit's claim (tools/device_lock.py), in a temporary lock directory; run by scripts/check.sh."""
from __future__ import annotations

import importlib.util
import json
import os
import sys
import tempfile
import time
from pathlib import Path

spec = importlib.util.spec_from_file_location("device_lock", Path(__file__).resolve().parent / "device_lock.py")
lock = importlib.util.module_from_spec(spec)
spec.loader.exec_module(lock)

failures = 0


def check(ok: bool, what: str) -> None:
    global failures
    if not ok:
        failures += 1
        print(f"FAIL {what}")


def be(name: str) -> None:
    os.environ["JIMOS_AGENT"] = name


def refused(fn, *args, **kw) -> bool:
    try:
        fn(*args, **kw)
    except lock.Refused:
        return True
    return False


with tempfile.TemporaryDirectory() as d:
    os.environ["JIMOS_LOCK_DIR"] = d
    check(lock.status() == "the unit is free", "free at first")
    be("platform")
    claim = lock.acquire("jimos run")
    check(claim["holder"] == "platform", "the first user takes it")
    check("platform" in lock.status() and "jimos run" in lock.status(), "status names the holder and the use")
    be("drums")
    check(refused(lock.acquire, "jimos do"), "another holder is refused")
    check(refused(lock.release), "another holder can't release it")
    be("platform")
    check(lock.acquire("jimos log")["used"] == "jimos log", "the holder renews it (two processes, one holder)")
    # A long claim on purpose is not shortened by using the unit.
    lock.acquire("device claim", 120, "a long soak", keep_longer=False)
    claim = lock.acquire("jimos do")
    check(claim["expires"] > time.time() + 100 * 60, "using the unit keeps a longer claim")
    check(claim["note"] == "a long soak", "the note stays")
    # An expired claim is free: a stopped or crashed agent frees the unit by itself.
    path = Path(d) / "device.claim"
    stale = json.loads(path.read_text())
    stale["expires"] = time.time() - 1
    path.write_text(json.dumps(stale))
    be("drums")
    check(not refused(lock.acquire, "jimos do"), "an expired claim is free")
    check(lock.status().startswith("the unit is held by drums"), "the new holder has it")
    # The owner breaks a claim with --force.
    be("owner")
    check(refused(lock.release), "release without --force is refused")
    check("drums" in lock.release(force=True), "release --force breaks it")
    check(lock.status() == "the unit is free", "free after")
    # A broken claim file counts as free, not as a crash.
    path.write_text("not json")
    check(not refused(lock.acquire, "jimos log"), "an unreadable claim is free")
    check(lock.release().startswith("released"), "the holder releases it")
    check(lock.release() == "the unit was free", "releasing a free unit")
    # What was last run stays known after the claim ends.
    be("platform")
    lock.acquire("jimos run", image="jimos-os.ldr from jimos at abc123")
    check("running jimos-os.ldr" in lock.status(), "status says what the holder runs")
    lock.release()
    check("last run on it: jimos-os.ldr" in lock.status(), "and what was last run, once free")
    # Waiting: refused at once with no wait; granted once the holder lets go.
    lock.acquire("jimos do")
    be("drums")
    check(refused(lock.wait_for, "device claim", 15, None, 0), "no wait: refused at once")
    be("platform")
    lock.release()
    be("drums")
    check(lock.wait_for("device claim", 15, "next", 1)["holder"] == "drums", "free: claimed without waiting")
    # A lock directory that can't be written: the tools go ahead, with a warning.
    os.environ["JIMOS_LOCK_DIR"] = str(Path(d) / "file-not-dir")
    (Path(d) / "file-not-dir").write_text("")
    try:
        lock.guard("jimos log")
        check(True, "unguarded")
    except SystemExit:
        check(False, "an unwritable lock directory doesn't stop the tools")

print(f"device lock: {failures} failures")
sys.exit(1 if failures else 0)
