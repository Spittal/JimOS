#!/usr/bin/env python3
"""jimos sdk: the module SDK (ADR 0020, 2a; docs/modules.md), so a module is built in its own folder, anywhere, with
no JimOS source tree.

usage:
  jimos sdk export [DIR]   the SDK into DIR (default build/sdk), from this tree's builds (made first if needed)
  jimos sdk path           where the default one is, exported first if it is missing or older than its sources
  jimos sdk check          the default one current, then `jimos-module new` synth and effect in a temporary folder
                           built for the unit with it (scripts/check.sh; tests/test_module_scaffold.py does the
                           simulator's half)

What DIR holds:
  bin/jimos-module          the SDK's command: new, build, test, push, info (tools/jimos_module_sdk.py)
  include/jim/...           the published headers: the contract (module.h) and the libraries a module may call
                            (jim/dsp/*.h, jim/gfx.h, jim/path.h, jim/ui.h and the jim/input.h it needs); no core header
  lib/exports.def           the core's export table: what a module file may import (core/os/exports.def)
  lib/exports.list          the same, reviewed and grouped by header with what each gives (core/os/exports.list)
  lib/stacks.json           each export's deepest stack in this JimOS's image, the stack each callback may take
                            (jim/modfile.h's JIM_MODFILE_STACKS), and the calls through the pointers a config gives
                            (post, the log's write...): mkjmod's stack check without the image's call graph
  host/lib/                 the libraries built for this computer (DSP, drawing, the UI kit), for a module's tests
  test/support/             the test support (test.h: CHECK, RUN, the golden hash; its runner)
  tools/                    mkjmod.py, check_stack.py, check_modules.py, jimos_module_sdk.py
  sdk.json                  JimOS's commit and ABI, the Blackfin toolchain's location, this computer's C compiler,
                            the folder a running `jimos sim` watches
  README                    the commands, in short

The SDK belongs to the JimOS it was exported from (ABI 1 until 1.0.0: every module is rebuilt with the OS).
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT = ROOT / "build" / "sdk"
HOST = ROOT / "build" / "host"
BFIN = ROOT / "build" / "bfin-sim"
TOOLCHAIN = ROOT / ".cache" / "toolchain" / "bfin"
HEADERS = {  # published: the contract and the libraries (tools/check_layers.py: what a module may include)
    "core/engine/include": ["jim/module.h", "jim/play_style_host.h"],  # the second: for a module's tests (E283)
    "core/dsp/include": None,  # every jim/dsp/*.h
    "core/gfx/include": ["jim/gfx.h", "jim/path.h"],
    "core/ui/include": ["jim/ui.h"],
    "core/hal/include": ["jim/input.h"],  # the keys and encoders jim/ui.h names; no jim/hal.h
}
HOST_LIBS = {"jim_dsp": "core/dsp", "jim_gfx": "core/gfx", "jim_ui": "core/ui", "jim_hal": "core/hal"}
TOOLS = ["mkjmod.py", "check_stack.py", "check_modules.py", "jimos_module_sdk.py"]
SUPPORT = ["test.h", "test.c", "test_io_host.c", "transport_quiet.h"]
README = """JimOS module SDK (docs/modules.md in JimOS, "Your first module")

  bin/jimos-module new hum [--kind synth|effect|master-secondary] [DIR]   a working module to start from
  bin/jimos-module build DIR      DIR/build/ID-VERSION.jmod (the unit's) and .sim.jmod (the simulator's)
  bin/jimos-module test DIR       its tests/test_*.c on this computer
  bin/jimos-module push DIR       into the folder a running `jimos sim` watches: it loads at once

From a JimOS checkout, `jimos module build|test|push|install DIR` use this SDK for a folder outside the tree, and push
or install to the unit (--target device).

include/ is everything a module may include; lib/exports.list is what it may call, grouped by header.
"""


def say(text: str) -> None:
    print(f"jimos sdk: {text}", flush=True)


def fail(text: str) -> int:
    print(f"jimos sdk: {text}", file=sys.stderr)
    return 2


def build(preset: str, targets: list[str]) -> None:
    build_dir = ROOT / "build" / preset
    if not (build_dir / "CMakeCache.txt").exists():
        subprocess.run(["cmake", "--preset", preset], cwd=ROOT, check=True, capture_output=True)
    done = subprocess.run(["cmake", "--build", "--preset", preset, "--target", *targets], cwd=ROOT,
                          capture_output=True, text=True)
    if done.returncode:
        sys.stderr.write(done.stdout[-3000:] + done.stderr[-2000:])
        raise SystemExit(fail(f"the {preset} build failed"))


def tool(name: str):
    import importlib.util
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def stack_table() -> dict:
    """Each export's deepest stack in the image without modules (jimos-os-empty, as mkjmod measures against), and the
    deepest of each call through a pointer the core gives a module (stack_calls.json's "services", by name): what
    tools/mkjmod.py's stack_depth counts for a call into the core, made once here for the SDK."""
    cs = tool("check_stack")
    elf = BFIN / "platform" / "op1" / "jimos-os-empty.elf"
    g = cs.Graph()
    for o in cs.ninja_objects(str(BFIN), os.path.relpath(elf, BFIN)):
        ci = o[:-4] + ".ci"
        if os.path.exists(ci):
            g.read(ci)
    listed = json.loads((ROOT / "tools" / "stack_calls.json").read_text())
    image = cs.Image([str(elf)])
    walk = cs.Walk(g, cs.descriptors(g, cs.module_fields()), listed.get("calls", {}), listed.get("assembly", {}),
                   image, listed.get("recursion", {}))
    walk.unreached = {cs.title_for(k, g) for k in listed.get("unreached", {})}
    exports = tool("gen_exports").read_def()
    table = {"exports": {}, "services": {}, "limits": cs.module_file_stacks()}
    for name in exports:
        if name in image.first or name in g.frames:  # a function (a table is read, never called)
            table["exports"][name] = walk.deepest(name)[0]
    for name, targets in listed.get("services", {}).items():  # the pointers a module's config gives it, by name
        table["services"][name] = max(walk.deepest(cs.title_for(t, g))[0] for t in targets)
    if walk.problems:
        raise SystemExit(fail("the exports' stacks can't be counted: " + "; ".join(dict.fromkeys(walk.problems))))
    return table


def sources() -> list[Path]:
    """What the SDK is made from: if any is newer than its sdk.json, it is made again."""
    out = [ROOT / "tools" / t for t in TOOLS + ["jimos_sdk.py", "gen_exports.py", "stack_calls.json"]]
    out += [ROOT / "core" / "os" / "exports.def", ROOT / "core" / "os" / "exports.list"]
    for base in HEADERS:
        out += list((ROOT / base).rglob("*.h"))
    out += [ROOT / "tests" / "support" / s for s in SUPPORT]
    for d in HOST_LIBS.values():
        out += list((ROOT / d / "src").rglob("*.c"))
    return out


def stale(out: Path) -> bool:
    stamp = out / "sdk.json"
    if not stamp.exists():
        return True
    made = stamp.stat().st_mtime
    return any(p.exists() and p.stat().st_mtime > made for p in sources())


def export(out: Path, host_only: bool = False, host: Path = HOST) -> int:
    """`host_only`: no Blackfin part (no stack table: it builds for the simulator and tests, not the unit), and nothing
    built: the host build `host` must hold the libraries already (the scaffold's ctest, tests/test_module_scaffold.py)."""
    if host_only:
        pass
    elif not (TOOLCHAIN / "bin" / "bfin-elf-gcc").exists():
        return fail("no Blackfin toolchain (scripts/bootstrap-toolchain.sh)")
    else:
        say("building what it holds (the host libraries, the simulator, the image it measures stacks against)")
        build("host", [*HOST_LIBS, "jimos-sim"])
        build("bfin-sim", ["jimos-os-empty"])
    if out.exists():
        shutil.rmtree(out)
    for base, names in HEADERS.items():
        src = ROOT / base
        for rel in names if names is not None else [str(p.relative_to(src)) for p in sorted((src / "jim/dsp").glob("*.h"))]:
            to = out / "include" / rel
            to.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src / rel, to)
    (out / "lib").mkdir(parents=True)
    shutil.copyfile(ROOT / "core/os/exports.def", out / "lib/exports.def")
    shutil.copyfile(ROOT / "core/os/exports.list", out / "lib/exports.list")
    if not host_only:
        (out / "lib/stacks.json").write_text(json.dumps(stack_table(), indent=1) + "\n")
    (out / "host/lib").mkdir(parents=True)
    for lib, d in HOST_LIBS.items():
        shutil.copyfile(host / d / f"lib{lib}.a", out / "host/lib" / f"lib{lib}.a")
    (out / "test/support").mkdir(parents=True)
    for s in SUPPORT:
        shutil.copyfile(ROOT / "tests/support" / s, out / "test/support" / s)
    (out / "tools").mkdir()
    for t in TOOLS:
        shutil.copyfile(ROOT / "tools" / t, out / "tools" / t)
    (out / "bin").mkdir()
    launcher = out / "bin" / "jimos-module"
    launcher.write_text('#!/bin/sh\n# The JimOS module SDK\'s command (tools/jimos_module_sdk.py)\n'
                        'exec python3 -I "$(dirname "$0")/../tools/jimos_module_sdk.py" "$@"\n')
    launcher.chmod(0o755)
    (out / "README").write_text(README)
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, capture_output=True, text=True)
    abi = int(next(line.split()[2].rstrip("u") for line in (ROOT / "core/engine/include/jim/module.h").read_text()
                   .splitlines() if line.startswith("#define JIM_MODULE_ABI_VERSION")))
    config = {"jimos": commit.stdout.strip() or "unknown", "abi": abi, "toolchain": str(TOOLCHAIN.resolve()),
              "host_cc": "cc", "sim_modules": str(host / "sim-modules"), "sim": str(host / "platform/sim/jimos-sim")}
    if host_only:
        config["host_only"] = True
    (out / "sdk.json").write_text(json.dumps(config, indent=2) + "\n")  # last: it marks the SDK whole
    n = len(tool("gen_exports").read_def())
    say(f"{out}: JimOS {config['jimos']}, ABI {abi}, {n} exports; bin/jimos-module builds a module anywhere")
    return 0


def ensure(out: Path = DEFAULT) -> Path:
    """The default SDK, exported now if it's missing or older than what it is made from."""
    if stale(out):
        status = export(out)
        if status:
            raise SystemExit(status)
    return out


def check() -> int:
    import tempfile
    sdk = ensure()
    tool_cmd = [sys.executable, "-I", str(sdk / "tools" / "jimos_module_sdk.py")]
    with tempfile.TemporaryDirectory(prefix="jimos-sdk-check-") as tmp:
        for kind in ("synth", "effect", "master-secondary"):
            folder = Path(tmp) / kind
            name = "a_" + kind.split("-")[-1]
            for step in (["new", name, "--kind", kind, str(folder)], ["build", str(folder)]):
                done = subprocess.run(tool_cmd + step, capture_output=True, text=True)
                if done.returncode:
                    sys.stderr.write(done.stdout + done.stderr)
                    return fail(f"jimos-module {step[0]} ({kind}) failed")
            print(next(line for line in done.stdout.splitlines() if "the unit's" in line))
    say("the scaffold's synth, effect and master secondary built for the unit outside the tree")
    return 0


def main(args: list[str]) -> int:
    if not args or args[0] in ("-h", "--help", "help"):
        print(__doc__)
        return 0 if args else 2
    if args[0] == "export" and len(args) <= 2:
        return export(Path(args[1]).resolve() if len(args) == 2 else DEFAULT)
    if args[0] == "check" and len(args) == 1:
        return check()
    if args[0] == "path" and len(args) == 1:
        print(ensure())
        return 0
    return fail(f"usage: jimos sdk export [DIR] | path\n{__doc__}")


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
