#!/usr/bin/env python3
"""jimos check: the checks, in tiers. There is no CI: this command, run here, is the gate.

  jimos check            before every commit: the core's checks, always, and anything else only when what it reads
                         changed since it last passed (tools/check_changed.py).
                         Always: the safety scan, layering, the assembly rules, the generated tables, the Mac build,
                         the core's C tests and sessions (on the test modules), every manifest against its module, the
                         Blackfin build, the export table, the L1 budget, the stack.
                         When changed: a module's own tests and sessions (its folder), the scaffold's tests and the SDK
                         alone (the tools, the core, the simulator), the safety scanner's self-test and the unit's
                         claim's tests (their tools), the module author's commands, the website (web/).
  jimos check --device   also the core's Blackfin tests in GDB's simulator and the cycle benchmark, in one parallel
                         run, only those whose compiled program changed since they last passed (the simulator is
                         deterministic: the same bytes, the same result): when core/ changes, and before a release.
                         The run is the core's: its tests, its benchmarks, the test modules (tests/modules). No
                         module's own test is in it (`jimos module test DIR --device`). They never exercise the
                         drivers (platform/op1). 15 s with none to run; about 40 s after a change to core/ (every
                         program links it).
  jimos check --device --full   every one of the core's Blackfin programs again, changed or not.
  jimos check --all      everything, changed or not: every module's tests and sessions, the scaffold's, the tools'
                         self-tests, and the Blackfin run whole with every module's own tests (--device --full
                         --modules; minutes): at milestones and before a release. A change to the core that breaks one
                         module's test is found here, not at the commit (the owner, 2026-12-12).

The first check that fails stops the run, and its exit status is the command's. A Mac is kept awake for the whole run
(caffeinate): one that sleeps mid-run stops the tests' clocks and they "time out" (E305, E407).
"""
from __future__ import annotations

import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
USAGE = "usage: jimos check [--device [--full] [--modules]] [--all]"
PY = [sys.executable, "-I"]


def say(text: str) -> None:
    print(f"\n\033[1;36m==> {text}\033[0m", flush=True)


def run(*cmd: str, quiet: bool = False) -> None:
    """Run a command in the tree; stop the whole check with its status if it fails."""
    status = subprocess.run(list(cmd), cwd=ROOT, stdout=subprocess.DEVNULL if quiet else None).returncode
    if status != 0:
        print(f"\njimos check: failed ({status}): {' '.join(cmd)}", file=sys.stderr)
        sys.exit(status)


def tool(name: str, *args: str) -> None:
    run(*PY, f"tools/{name}.py", *args)


def when_changed(name: str, paths: list[str], *cmd: str) -> None:
    """A check that runs only when what it reads changed since it last passed."""
    tool("check_changed", "run", name, *paths, "--", *cmd)


def keep_awake() -> None:
    if platform.system() == "Darwin" and shutil.which("caffeinate"):
        subprocess.Popen(["caffeinate", "-i", "-w", str(os.getpid())])  # ends when this process does


def main(args: list[str]) -> int:
    device = everything = False
    device_args: list[str] = []
    for arg in args:
        if arg == "--device":
            device = True
        elif arg in ("--full", "--modules"):
            device_args.append(arg)
        elif arg == "--all":
            everything = device = True
            device_args = ["--full", "--modules"]
        elif arg in ("-h", "--help"):
            print(__doc__)
            return 0
        else:
            print(USAGE, file=sys.stderr)
            return 2
    keep_awake()
    jobs = str(os.cpu_count() or 4)
    py = PY[0]
    if everything:
        tool("check_changed", "forget")

    say("safety rules (SAFETY.md)")
    when_changed("safety-self-test", ["tools/check_safety.py"], py, "-I", "tools/check_safety.py", "--self-test")
    tool("check_safety")

    say("module layering (docs/architecture.md)")
    tool("check_layers")

    say("hand-written assembly's rules (issue #118)")
    when_changed("asm-self-test", ["tools/check_asm.py", "tests/asm"], py, "-I", "tools/check_asm.py", "--self-test")
    tool("check_asm")

    say("the unit's claim (docs/parallel.md)")
    when_changed("device-lock", ["tools/test_device_lock.py", "tools/device_lock.py", "tools/jimos.py"],
                 py, "-I", "tools/test_device_lock.py")
    when_changed("jimos-usb", ["tools/test_jimos_usb.py", "tools/op1_usb.py", "tools/device_lock.py",
                               "tools/jimos.py"], py, "-I", "tools/test_jimos_usb.py")

    say("the registry's commands (jimos login, publish...)")
    when_changed("registry-cli", ["tools/test_jimos_registry.py", "tools/jimos_registry.py"],
                 py, "-I", "tools/test_jimos_registry.py")

    say("generated tables are current")
    tool("gen_tables", "--check")
    tool("gen_logo", "--check")

    say("host build")
    run("cmake", "--preset", "host", quiet=True)
    run("cmake", "--build", "--preset", "host")

    say("the core's tests and sessions (on the test modules)")
    run("ctest", "--preset", "host", "-j", jobs, "-LE", "^(module:.*|scaffold)$")

    say("each changed module's own tests and sessions (its folder; --all: every module's)")
    changed = subprocess.run([*PY, "tools/check_changed.py", "modules"], cwd=ROOT, stdout=subprocess.PIPE,
                             text=True, check=True).stdout.split()
    if changed:
        print("changed since their tests last passed:", " ".join(changed))
        run("ctest", "--preset", "host", "-j", jobs, "-L", f"^module:({'|'.join(changed)})$")
        tool("check_changed", "passed")
    else:
        print("no module's folder changed since its tests last passed: none run")

    say("the scaffold: jimos module new for every type, built, tested, used in the simulator")
    when_changed("scaffold", ["tools", "tests/test_module_scaffold.py", "tests/support", "tests/modules", "cmake",
                              "core", "platform/sim", "platform/host", "CMakeLists.txt"],
                 "ctest", "--preset", "host", "-j", jobs, "-L", "^scaffold$")

    say("module manifests against their descriptors (ADR 0016, docs/modules.md)")
    tool("check_modules", "--self-test")
    tool("test_module_declares")
    tool("check_modules", "build/host/tools/module_info/jimos-module-info")
    tool("check_module_docs")

    say("the website (web/, ADR 0022): its generated assets, types and tests, when it or what it reads changed")
    if shutil.which("npm"):
        if not (ROOT / "web" / "node_modules").is_dir():
            run("npm", "--prefix", "web", "ci", "--silent")
        when_changed("web", ["web/src", "web/scripts", "web/migrations", "web/package.json", "web/package-lock.json",
                             "web/astro.config.mjs", "web/cloudflare.config.ts", "web/tsconfig.json", "core/gfx",
                             "core/ui", "tools/gen_logo.py", "web/registry",
                             # the drawing of the unit: its names (input.c) and the stage's table it writes
                             "core/hal/src/input.c", "platform/host/stage/unit_shapes.c",
                             # the registry's checks are made from these (web/scripts/gen-registry.mjs) and held to
                             # the loader's check and mkjmod's (web/src/registry/registry.test.mjs)
                             "core/os/exports.def", "core/os/include/jim/modfile.h", "core/os/src/modfile.c",
                             "core/engine/include/jim/module.h", "core/os/include/jim/os.h", "tools/mkjmod.py",
                             "tools/check_modules.py"],
                     "npm", "--prefix", "web", "run", "check")
    else:
        print("no npm (Node 26, web/.node-version): the website's checks skipped")

    say("Blackfin build")
    if os.access(ROOT / ".cache/toolchain/bfin/bin/bfin-elf-gcc", os.X_OK):
        run("cmake", "--preset", "bfin-sim", quiet=True)
        run("cmake", "--build", "--preset", "bfin-sim")
        say("the core's export table for module files (ADR 0018)")
        tool("gen_exports", "--check")
        say("a module file's code check: bad objects refused by mkjmod and by the loader (E250, ADR 0019)")
        run(*PY, "tools/test_modcheck.py", quiet=True)
        say("the module SDK: a scaffold built outside the tree (ADR 0020, docs/modules.md)")
        when_changed("sdk-alone", ["tools", "tests/support", "tests/modules", "cmake", "core", "platform/sim",
                                   "platform/host", "CMakeLists.txt", "modules/metronome"],
                     py, "-I", "tools/jimos_sdk.py", "check")
        say("the module author's commands, run for real (E322; about 5 s, skipped when nothing they read changed)")
        tool("test_module_commands", *([] if device else ["--if-changed"]))
        say("L1 budget (docs/memory.md)")
        tool("check_l1", "build/bfin-sim/platform/op1/jimos-os.elf")
        say("The stack's worst case (issue #34)")
        tool("check_stack", "build/bfin-sim")
    else:
        print("no Blackfin toolchain (jimos bootstrap): skipped")

    if device:
        # The tests and the benchmark in one parallel run (long tests sharded, tests/CMakeLists.txt), skipping each
        # whose program, simulator and command are the bytes that last passed (tools/check_device.py); --full: all.
        say(f"Blackfin tests and cycle benchmark (simulator, {jobs} at a time)")
        tool("check_device", "build/bfin-sim", jobs, *device_args)

    say("all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
