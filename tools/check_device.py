#!/usr/bin/env python3
"""The Blackfin tests and the cycle benchmark (scripts/check.sh --device), skipping what can't have changed.

The simulator is deterministic: a test whose program (its ELF), the simulator and the command are the same bytes as
when it last passed gives the same result, so it isn't run again (the owner, 2026-12-04: test what changed; the whole
suite at milestones). The run is the core's: its tests, its benchmarks and the test modules they use. A module's
own test (ctest's label `module:<dir>`) is part of it only if its folder asks (`DEVICE_CHECK` in its jim_module_test,
the label `device-check`: cmake/jim_module.cmake); `jimos module test DIR --device` runs any module's, asked or not,
and `--modules` here runs every module's with the core's (a milestone's run; they leave the record at the next run
without it).
A change to shared code (core/dsp, a header, a flag, the toolchain) changes every program that
compiled it, so those run. `--full` runs everything and refreshes the record. The benchmark's lines are kept with the
record, so its table is always whole.

usage: tools/check_device.py BUILD_DIR JOBS [--full] [--modules]
"""
import hashlib
import json
import os
import re
import subprocess
import sys


def sha(path, cache={}):
    if path not in cache:
        h = hashlib.sha256()
        with open(path, "rb") as f:
            for block in iter(lambda: f.read(1 << 20), b""):
                h.update(block)
        cache[path] = h.hexdigest()
    return cache[path]


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    build, jobs, full = sys.argv[1], sys.argv[2], "--full" in sys.argv[3:]
    every_module = "--modules" in sys.argv[3:]
    record_path = os.path.join(build, "check-device-record.json")
    log_path = os.path.join(build, "check-device.log")
    listing = json.loads(subprocess.run(["ctest", "--test-dir", build, "--show-only=json-v1"], check=True,
                                        capture_output=True, text=True).stdout)
    record = {}
    if not full and os.path.exists(record_path):
        with open(record_path) as f:
            record = json.load(f)
    tests = []  # (name, key, is_bench)
    modules_own = 0
    for t in listing["tests"]:
        command = t.get("command") or []
        labels = []
        for p in t.get("properties", []):
            if p.get("name") == "LABELS":
                labels = p.get("value") or []
        parts = [" ".join(command)]
        for c in command:
            if os.path.isfile(c):
                parts.append(sha(c))
        key = hashlib.sha256("\n".join(parts).encode()).hexdigest()
        if any(l.startswith("module:") for l in labels) and "device-check" not in labels and not every_module:
            modules_own += 1  # a module's own, and its folder didn't ask: `jimos module test DIR --device`
            continue
        tests.append((t["name"], key, "bench" in labels))
    # a test or benchmark that no longer exists leaves the record, so its lines aren't printed (or read by
    # `jimos perf sim`) until the next --full
    gone = sorted(set(record) - {n for n, _, _ in tests})
    for name in gone:
        del record[name]
    run = [n for n, k, _ in tests if record.get(n, {}).get("key") != k]
    print(f"{len(run)} of {len(tests)} to run" + ("" if full else
          f" ({len(tests) - len(run)} unchanged since they passed: skipped; --full runs all)")
          + ("" if every_module else f"; {modules_own} more are modules' own, not asked for here (jimos module test "
                                      "DIR --device; --modules: all of them)"), flush=True)
    if run:
        pattern = "^(" + "|".join(re.escape(n) for n in run) + ")$"
        with open(log_path, "w") as log:
            p = subprocess.Popen(["ctest", "--test-dir", build, "-j", jobs, "--verbose", "-R", pattern],
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            for line in p.stdout:
                log.write(line)
                if re.match(r"^ *\d+/\d+ Test +#", line) or "tests passed" in line:
                    print(line, end="", flush=True)
            ok = p.wait() == 0
        if not ok:
            print("the failures' output:", flush=True)
            subprocess.run(["ctest", "--test-dir", build, "--rerun-failed", "--output-on-failure"])
            return 1
        number = {}  # a test's number in this run's log -> its name
        lines = {}
        with open(log_path) as log:
            text = log.read()
        for m in re.finditer(r"^ *\d+/\d+ Test +#(\d+): (\S+)", text, re.M):
            number[m.group(1)] = m.group(2)
        for m in re.finditer(r"^(\d+): (.*)$", text, re.M):
            name = number.get(m.group(1))
            if name:
                lines.setdefault(name, []).append(m.group(2))
        for name, key, bench in tests:
            if name in run:
                record[name] = {"key": key, "lines": lines.get(name, []) if bench else []}
    if run or gone:
        with open(record_path, "w") as f:
            json.dump(record, f, indent=1, sort_keys=True)
    print("\n\033[1;36m==> cycle benchmark\033[0m")
    for name, key, bench in tests:  # the order ctest lists them in: today's
        if bench:
            for line in record.get(name, {}).get("lines", []):
                if " | " in line:  # the benchmark's own lines, not ctest's notes
                    print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
