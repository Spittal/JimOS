#!/usr/bin/env python3
"""The unit's claim: one holder at a time uses the OP-1 over USB (docs/parallel.md).

Several agents (and the owner) work on JimOS at once, each in its own git worktree, but there is one unit and one
USB cable. A RAM run from one agent replaces another's image, and two agents' `jimos do` and `jimos log` mix their
input and logs. So every use of the unit (tools/op1_usb.py's Device: `jimos run`, `do`, `log`, `screenshot` and
`crash`, and the restart request) first checks the claim:

- nobody holds it, or the claim has expired: the caller takes it;
- the caller holds it: the claim is renewed;
- someone else holds it: refused, with who, why and until when.

A claim is a holder's name, a note, and an expiry. Using the unit renews it for DEFAULT_MINUTES, so an agent that
stops or crashes frees the unit by itself. `jimos device claim --for 60 --note "..."` holds it longer, and
`jimos device release` gives it back. `jimos device release --force` breaks someone else's claim: only the owner
does that, after checking with the holder.

The holder is $JIMOS_AGENT, or else the checkout's directory name (each worktree has its own). One holder's
processes share the claim: an agent may follow the log in one process while sending input in another.

The claim lives outside every checkout, so all worktrees see the same one: $JIMOS_LOCK_DIR, or ~/.cache/jimos.
Reads and writes of the claim file are serialised with flock. Standard library only; nothing here touches the unit.

usage:
  device_lock.py status
  device_lock.py claim [--for MINUTES] [--note TEXT] [--wait MINUTES]
  device_lock.py release [--force]
"""
from __future__ import annotations

import json
import os
import sys
import time
from pathlib import Path

DEFAULT_MINUTES = 15
ROOT = Path(__file__).resolve().parent.parent


class Refused(Exception):
    """Someone else holds the unit."""


def lock_dir() -> Path:
    return Path(os.environ.get("JIMOS_LOCK_DIR") or Path.home() / ".cache" / "jimos")


def holder() -> str:
    return os.environ.get("JIMOS_AGENT") or ROOT.name


def _lock(fd: int) -> None:
    try:
        import fcntl
        fcntl.flock(fd, fcntl.LOCK_EX)
    except ImportError:  # Windows: lock the file's first byte, retrying (msvcrt gives up after about 10 s)
        import msvcrt
        while True:
            try:
                msvcrt.locking(fd, msvcrt.LK_LOCK, 1)
                return
            except OSError:
                time.sleep(0.1)


def _unlock(fd: int) -> None:
    try:
        import fcntl
        fcntl.flock(fd, fcntl.LOCK_UN)
    except ImportError:
        import msvcrt
        os.lseek(fd, 0, os.SEEK_SET)
        msvcrt.locking(fd, msvcrt.LK_UNLCK, 1)


class _Locked:
    """The claim file, read and written under an exclusive lock (flock; on Windows, msvcrt.locking)."""

    def __enter__(self) -> "_Locked":
        d = lock_dir()
        d.mkdir(parents=True, exist_ok=True)
        self.path = d / "device.claim"
        self.fd = os.open(d / "device.lock", os.O_RDWR | os.O_CREAT, 0o644)
        _lock(self.fd)
        return self

    def __exit__(self, *exc: object) -> None:
        _unlock(self.fd)
        os.close(self.fd)

    def read(self) -> dict | None:
        try:
            claim = json.loads(self.path.read_text())
        except (OSError, ValueError):
            return None
        if not isinstance(claim, dict) or claim.get("expires", 0) <= time.time():
            return None  # none, unreadable, or expired: free
        return claim

    def write(self, claim: dict | None) -> None:
        if claim is None:
            self.path.unlink(missing_ok=True)
            return
        tmp = self.path.with_suffix(".tmp")
        tmp.write_text(json.dumps(claim, indent=1) + "\n")
        tmp.replace(self.path)


def describe(claim: dict | None) -> str:
    if claim is None:
        return "the unit is free"
    left = max(0, int(claim["expires"] - time.time()))
    note = f" ({claim['note']})" if claim.get("note") else ""
    return (f"the unit is held by {claim['holder']}{note}, for {left // 60} min {left % 60} s more"
            f" (since {time.strftime('%H:%M', time.localtime(claim['since']))}, last used by `{claim.get('used', '?')}`)"
            + (f"; running {claim['image']}" if claim.get("image") else ""))


def acquire(use: str, minutes: float = DEFAULT_MINUTES, note: str | None = None, keep_longer: bool = True,
            image: str | None = None) -> dict:
    """Takes or renews the claim for this holder, or raises Refused. `use` names what is being done."""
    me, now = holder(), time.time()
    with _Locked() as c:
        claim = c.read()
        if claim is not None and claim["holder"] != me:
            raise Refused(describe(claim))
        if claim is None:
            claim = {"holder": me, "since": now, "note": note or "", "expires": 0}
        expires = now + minutes * 60
        # Using the unit never shortens a longer claim the holder made on purpose.
        claim["expires"] = max(claim["expires"], expires) if keep_longer else expires
        claim["used"] = use
        claim["checkout"] = str(ROOT)
        if note is not None:
            claim["note"] = note
        if image is not None:
            claim["image"] = image
        c.write(claim)
        _remember_image(claim)
        return claim


def _remember_image(claim: dict) -> None:
    """What was last run on the unit, kept after the claim ends: the next holder sees what it is running."""
    if claim.get("image"):
        try:
            (lock_dir() / "device.image").write_text(f"{claim['image']} (by {claim['holder']})\n")
        except OSError:
            pass


def last_image() -> str | None:
    try:
        return (lock_dir() / "device.image").read_text().strip()
    except OSError:
        return None


def release(force: bool = False) -> str:
    me = holder()
    with _Locked() as c:
        claim = c.read()
        if claim is None:
            return "the unit was free"
        if claim["holder"] != me and not force:
            raise Refused(describe(claim) + "; only its holder releases it (--force: the owner, after asking them)")
        c.write(None)
        return f"released ({claim['holder']}'s claim)"


def status() -> str:
    with _Locked() as c:
        claim = c.read()
    if claim is None:
        image = last_image()
        return describe(None) + (f"; last run on it: {image}" if image else "")
    return describe(claim)


def wait_for(use: str, minutes: float, note: str | None, wait_s: float) -> dict:
    """Claims the unit, waiting up to wait_s seconds for another holder to release it or for their claim to end."""
    end = time.monotonic() + wait_s
    said = False
    while True:
        try:
            return acquire(use, minutes, note, keep_longer=False)
        except Refused as why:
            if time.monotonic() >= end:
                raise
            if not said:
                print(f"device: waiting: {why}", file=sys.stderr, flush=True)
                said = True
            time.sleep(5)


def guard(use: str, image: str | None = None) -> None:
    """For tools that reach the unit: take or renew the claim, or exit with who holds it. A developer working alone
    never notices: the first use claims the unit and every use renews it. If the claim can't be kept (the lock
    directory isn't writable), the tools still work, with a warning: the claim protects agents from each other, it
    isn't a safety rule."""
    try:
        acquire(use, image=image)
    except OSError as error:
        print(f"jimos: warning: the unit's claim couldn't be kept ({error}); going ahead unguarded", file=sys.stderr)
    except Refused as why:
        sys.exit(f"jimos: REFUSED, {why}.\n"
                 f"  You are {holder()} (set JIMOS_AGENT to name yourself). Work in the simulator, or wait;\n"
                 f"  `jimos device status` shows the claim. See docs/parallel.md.")


def main(argv: list[str]) -> int:
    args = argv[1:]
    verb = args[0] if args else "status"

    def option(name: str, default: str | None) -> str | None:
        if name in args:
            i = args.index(name)
            if i + 1 >= len(args):
                print(f"device: {name} needs a value", file=sys.stderr)
                sys.exit(2)
            return args[i + 1]
        return default

    try:
        if verb == "status" and "--json" in args:  # issue #108: the claim as it is kept, and the image last run
            with _Locked() as c:
                claim = c.read()
            left = max(0, int(claim["expires"] - time.time())) if claim else 0
            print(json.dumps({"free": claim is None, "holder": claim["holder"] if claim else None,
                              "you": holder(), "seconds_left": left, "claim": claim, "last_image": last_image()},
                             indent=2))
        elif verb == "status":
            print(status())
        elif verb == "claim":
            minutes = float(option("--for", str(DEFAULT_MINUTES)))
            if not 0 < minutes <= 480:
                print("device: --for 1 to 480 minutes", file=sys.stderr)
                sys.exit(2)
            wait = float(option("--wait", "0"))
            claim = wait_for("device claim", minutes, option("--note", None), wait * 60)
            print(f"claimed by {claim['holder']}: " + describe(claim).split(", ", 1)[1].split(" (since")[0])
        elif verb == "release":
            print(release("--force" in args))
        else:
            print(__doc__)
            return 2
    except Refused as why:
        print(f"device: REFUSED, {why}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
