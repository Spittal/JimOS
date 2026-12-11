#!/usr/bin/env python3
"""Enforce the dependency rules in docs/architecture.md on #include lines.

Each module may include only the modules it is allowed to depend on, and the
portable layers (everything that can run on the device) may use only
freestanding C headers: no stdio, no malloc, no libm.

usage: check_layers.py [PATH...]   every tracked file, or only those under the PATHs (a module folder: modules/gears)
"""
from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

FREESTANDING = {"stdint.h", "stddef.h", "stdbool.h", "limits.h", "stdalign.h", "stdnoreturn.h"}
INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]', re.M)


def module_of_file(path: str) -> str | None:
    parts = path.split("/")
    if parts[0] == "core" and len(parts) > 1:
        return parts[1]                      # dsp, engine, runtime, gfx, hal, ui, os
    if parts[0] == "modules" and len(parts) > 2 and parts[2] == "tests":
        return None                          # a module's own tests (docs/modules.md): host and simulator, as tests/
    if parts[0] == "modules" and len(parts) > 1:
        return f"modules/{parts[1]}"
    if parts[0] == "scenarios":
        return "scenarios"
    return None                              # platform, tests, bench, tools: unrestricted


def module_of_include(header: str) -> str | None:
    if header.startswith("jim/dsp/"):
        return "dsp"
    if header == "jim/module.h":
        return "engine"
    if header.startswith("jim/runtime/"):
        return "runtime"
    if header in ("jim/gfx.h", "jim/path.h", "jim/iso.h", "jim/spline.h"):
        return "gfx"
    if header in ("jim/hal.h", "jim/input.h"):
        return "hal"
    if header == "jim/ui.h":
        return "ui"
    if header == "jim/os.h":
        return "os"
    if header == "jim/scenarios.h":
        return "scenarios"
    match = re.match(r"jim/engines/(\w+)\.h$", header)
    if match:
        return f"modules/{match.group(1)}"
    if header.startswith("jim/platform/"):
        return "platform"
    return None                              # module-private header ("tables.h")


def allowed(module: str) -> set[str]:
    base = {
        "dsp": {"dsp"},
        "engine": {"dsp", "engine"},
        "runtime": {"dsp", "engine", "runtime"},
        "scenarios": {"dsp", "engine", "scenarios"},
        "gfx": {"gfx"},
        "hal": {"gfx", "hal"},
        "ui": {"gfx", "hal", "ui"},
        "os": {"dsp", "engine", "runtime", "gfx", "hal", "ui", "os"},
    }
    if module.startswith("modules/"):
        # A module may draw its own screen with the UI kit (ADR 0007's draw, M4); never the platform or the core.
        return {"dsp", "engine", "gfx", "ui", module}
    return base[module]


def main() -> int:
    files = subprocess.run(
        ["git", "ls-files", "--cached", "--others", "--exclude-standard"],
        cwd=ROOT, capture_output=True, text=True, check=True,
    ).stdout.split()
    only = [str(Path(a).resolve().relative_to(ROOT)).rstrip("/") + "/" for a in sys.argv[1:]]
    if only:
        files = [f for f in files if any(f.startswith(o) for o in only)]
    problems = 0
    for path in files:
        if not path.endswith((".c", ".h")):
            continue
        module = module_of_file(path)
        if module is None:
            continue
        for kind, header in INCLUDE.findall((ROOT / path).read_text()):
            if kind == "<" and header not in FREESTANDING:
                print(f"{path}: <{header}> is not freestanding; portable code may not use it")
                problems += 1
                continue
            target = module_of_include(header)
            if target is not None and target not in allowed(module):
                print(f"{path}: {module} may not depend on {target} ({header})")
                problems += 1
    print(f"layers: {problems} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
