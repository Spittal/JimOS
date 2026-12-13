#!/usr/bin/env python3
"""A check run only when what it reads changed since it last passed (scripts/check.sh).

The commit check runs the core's checks every time. A check of something else (one module's tests, the scaffold's,
a tool's own self-test) says what it reads, and is skipped while those files are the bytes it last passed on: the way
tools/check_device.py skips a Blackfin test whose program didn't change. The record is build/checked/NAME, one hash a
check; no record, or `scripts/check.sh --all`, and it runs.

What this gives up, on purpose (the owner, 2026-12-12): a change to the core that breaks one module's test or session
is found at the next `scripts/check.sh --all`, not at the commit. The core's own tests, on the test modules, are what
must catch a core change; a module's tests are its author's.

usage: check_changed.py run NAME PATH... -- COMMAND...   run COMMAND unless every PATH is as when NAME last passed
       check_changed.py modules                          the module folders changed since their tests last passed,
                                                         one a line (what each was is kept for `passed`)
       check_changed.py passed                           record the folders `modules` listed as passed
       check_changed.py forget                           drop every record: everything runs next time
Exit status: run: COMMAND's, 0 when skipped.
"""
from __future__ import annotations

import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RECORDS = ROOT / "build" / "checked"
PENDING = RECORDS / "modules.pending"
SKIPPED = {"__pycache__", ".DS_Store"}


def digest(paths: list[str]) -> str:
    """One hash of every file under the paths: each one's name and bytes. A path that isn't there counts as that."""
    h = hashlib.sha256()
    for given in sorted(paths):
        top = ROOT / given
        files = [top] if top.is_file() else sorted(p for p in top.rglob("*") if p.is_file()) if top.is_dir() else []
        if not files:
            h.update(f"{given}: absent\n".encode())
        for f in files:
            if SKIPPED.intersection(f.parts):
                continue
            h.update(f"{f.relative_to(ROOT)}\n".encode())
            h.update(hashlib.sha256(f.read_bytes()).digest())
    return h.hexdigest()


def record(name: str) -> Path:
    return RECORDS / name


def same(name: str, now: str) -> bool:
    r = record(name)
    return r.exists() and r.read_text().strip() == now


def passed(name: str, now: str) -> None:
    RECORDS.mkdir(parents=True, exist_ok=True)
    record(name).write_text(now + "\n")


def run(args: list[str]) -> int:
    if "--" not in args or args.index("--") < 2:
        print(__doc__, file=sys.stderr)
        return 2
    cut = args.index("--")
    name, paths, command = args[0], args[1:cut], args[cut + 1:]
    before = digest(paths)
    if same(name, before):
        print(f"{name}: what it reads is unchanged since it last passed: skipped (scripts/check.sh --all runs it)")
        return 0
    record(name).unlink(missing_ok=True)
    status = subprocess.run(command, cwd=ROOT).returncode
    if status == 0 and digest(paths) == before:
        passed(name, before)
    return status


def modules() -> int:
    now = {m.parent.name: digest([f"modules/{m.parent.name}"]) for m in sorted((ROOT / "modules").glob("*/module.json"))}
    changed = {d: h for d, h in now.items() if not same(f"module-{d}", h)}
    RECORDS.mkdir(parents=True, exist_ok=True)
    PENDING.write_text(json.dumps(changed))
    for d in changed:
        print(d)
    return 0


def modules_passed() -> int:
    if PENDING.exists():
        for d, h in json.loads(PENDING.read_text()).items():
            if digest([f"modules/{d}"]) == h:
                passed(f"module-{d}", h)
        PENDING.unlink()
    return 0


def main() -> int:
    if len(sys.argv) >= 2 and sys.argv[1] == "run":
        return run(sys.argv[2:])
    if sys.argv[1:] == ["modules"]:
        return modules()
    if sys.argv[1:] == ["passed"]:
        return modules_passed()
    if sys.argv[1:] == ["forget"]:
        shutil.rmtree(RECORDS, ignore_errors=True)
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main())
