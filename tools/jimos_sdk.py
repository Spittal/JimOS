#!/usr/bin/env python3
"""jimos sdk: the module SDK (ADR 0020, 2a; docs/modules.md), so a module is built in its own folder, anywhere, with
no JimOS source tree.

usage:
  jimos sdk export [DIR]   the SDK into DIR (default build/sdk), from this tree's builds (made first if needed)
  jimos sdk path           where the default one is, exported first if it is missing or older than its sources
  jimos sdk package        the SDK as a download, for this computer's system and processor, into build/sdk-package/:
                           jimos-sdk-VERSION-SYSTEM-CPU.tar.gz and its .sha256, built from the `sdk` preset (no
                           debug information, macOS 13 on), refused if any file holds a path of this computer's; and
                           jimos-sdk-VERSION-toolchain-source.tar, the source of the compiler it carries (the GPL's
                           and the LGPL's terms: published beside it). Then unpacked outside the tree and checked
                           as `check` does, by the oldest python3 this computer has
  jimos sdk check          the default one current; then one exported afresh into a temporary folder outside the tree,
                           and with it alone `jimos module new` for every type an author writes, each built for the
                           unit and its file read back (jimos check; tests/test_module_scaffold.py does the
                           simulator's half, a ctest a type); and one of this tree's modules (modules/metronome)
                           copied out beside it, built and tested there with the SDK alone: its C tests (the module
                           host among them) and its session against its goldens, among the test modules
  jimos sdk check --all    the measure of "a module copied out of this repository builds and passes its tests with
                           the SDK alone" (issue #57): EVERY folder of modules/ copied out beside a
                           freshly exported SDK, built and tested there with it alone (its C tests, then its sessions among the test
                           modules); a table of which pass, and why each of the others doesn't. About half a minute; not in jimos check. 1 if any fails

What DIR holds:
  toolchain/                the Blackfin compiler, assembler and linker a module's build uses (GCC, binutils: their
                            licences and source in toolchain/SOURCES), from tools/bootstrap-toolchain.sh's build
  bin/jimos                 the SDK's command: module new|build|test|push|info, the simulator, the unit and the
                            registry (tools/jimos_sdk_command.py, tools/jimos_module_sdk.py, tools/jimos_registry.py)
  include/jim/...           the published headers: the contract (module.h) and the libraries a module may call
                            (jim/dsp/*.h, jim/gfx.h, jim/path.h, jim/iso.h, jim/spline.h, jim/ui.h, jim/anim.h and
                            the jim/input.h it needs); no core header
  lib/exports.def           the core's export table: what a module file may import (core/os/exports.def)
  lib/exports.list          the same, reviewed and grouped by header with what each gives (core/os/exports.list)
  lib/stacks.json           each export's deepest stack in this JimOS's image, the stack each callback may take
                            (jim/modfile.h's JIM_MODFILE_STACKS), and the calls through the pointers a config gives
                            (a service's requests, the log's write...): mkjmod's stack check without the image's call
                            graph
  host/lib/                 the libraries built for this computer, for a module's tests: the DSP, drawing, the UI
                            kit; the test support's runner and scenarios; and the module host with the core it hosts
                            (libjim_module_host, libjim_module_place, libjim_os, libjim_hal_none: linked by `jimos module test`, never
                            named by a test)
  host/sim/                 the simulator (jimos-sim), the bundled set (seed.bin) and every module of this JimOS as a
                            simulator's module file (jmod/ID.jmod): a module's sessions run here, and the module
                            host installs another module from jmod/ (jim_host_install). And the test modules
                            (tests/modules: jmod/test/test.*.jmod, the sets seed-tests*.bin): what a module's
                            session runs among. They are the simulator's files only: never bundled, never for a unit
  test/support/             the test support a module's tests include as "support/...": test.h (CHECK, RUN, the golden
                            hash) and its runner, module_checks.h, expression.h, transport_quiet.h, input_service.h,
                            note_runner.h,
                            signal.h (the generated test signal), module_host.h (the core around a module), and
                            moved.c (the moved-state check `jimos module build` runs)
  test/include/             the engine runner and its scenarios ("jim/runtime/runner.h", "jim/scenarios.h")
  tools/                    mkjmod.py, check_stack.py, check_modules.py, jimos_module_sdk.py, jimos_sdk_command.py,
                            jimos_registry.py
  sdk.json                  JimOS's version, commit and ABI, the toolchain's folder (toolchain), the C compiler
                            for tests (cc), and in an SDK exported from a checkout, the folder its `jimos sim`
                            watches
  README                    the commands, in short

The SDK belongs to the JimOS it was exported from (ABI 1 until 1.0.0: every module is rebuilt with the OS).
"""
from __future__ import annotations

import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT = ROOT / "build" / "sdk"
HOST = ROOT / "build" / "host"
BFIN = ROOT / "build" / "bfin-sim"
TOOLCHAIN = ROOT / ".cache" / "toolchain" / "bfin"
TOOLCHAIN_SRC = ROOT / ".cache" / "toolchain" / "src"
PACKAGES = ROOT / "build" / "sdk-package"  # not build/release/: that is the unit's packages (SAFETY.md S5)
GCC_VERSION = "14.2.0"  # tools/bootstrap-toolchain.sh's
# What of the toolchain a module's build runs: the compiler (jimos module build) and its cc1, assembler and headers;
# ld, ar and objdump (mkjmod); readelf and objdump (check_stack). Nothing else is carried.
TOOLCHAIN_PARTS = ["bin/bfin-elf-gcc", "bin/bfin-elf-ld", "bin/bfin-elf-ar", "bin/bfin-elf-objdump",
                   "bin/bfin-elf-readelf", "bfin-elf/bin/as", f"libexec/gcc/bfin-elf/{GCC_VERSION}/cc1",
                   f"lib/gcc/bfin-elf/{GCC_VERSION}/include", f"lib/gcc/bfin-elf/{GCC_VERSION}/include-fixed"]
# The compiler's source, published beside a package (tools/bootstrap-toolchain.sh downloads each), and the
# licence files the package carries in toolchain/SOURCES/
TOOLCHAIN_SOURCES = ["binutils-2.43.1.tar.xz", f"gcc-{GCC_VERSION}.tar.xz", f"gcc-{GCC_VERSION}/gmp-6.2.1.tar.bz2",
                     f"gcc-{GCC_VERSION}/mpfr-4.1.0.tar.bz2", f"gcc-{GCC_VERSION}/mpc-1.2.1.tar.gz"]
LICENCES = {"binutils-COPYING3": "binutils-2.43.1/COPYING3", "gcc-COPYING3": f"gcc-{GCC_VERSION}/COPYING3",
            "gcc-COPYING.RUNTIME": f"gcc-{GCC_VERSION}/COPYING.RUNTIME",
            "gmp-COPYING.LESSERv3": f"gcc-{GCC_VERSION}/gmp-6.2.1/COPYING.LESSERv3",
            "mpfr-COPYING.LESSER": f"gcc-{GCC_VERSION}/mpfr-4.1.0/COPYING.LESSER",
            "mpc-COPYING.LESSER": f"gcc-{GCC_VERSION}/mpc-1.2.1/COPYING.LESSER"}
HEADERS = {  # published: the contract and the libraries (tools/check_layers.py: what a module may include)
    "core/engine/include": ["jim/module.h", "jim/expression_host.h"],  # the second: for a module's tests (E283)
    "core/dsp/include": None,  # every jim/dsp/*.h
    "core/gfx/include": ["jim/gfx.h", "jim/path.h", "jim/iso.h", "jim/spline.h"],  # the last two: inline, over gfx
    "core/ui/include": ["jim/ui.h", "jim/anim.h"],  # the second: inline, no exports
    "core/hal/include": ["jim/input.h"],  # the keys and encoders jim/ui.h names; no jim/hal.h
}
HOST_LIBS = {"jim_dsp": "core/dsp", "jim_gfx": "core/gfx", "jim_ui": "core/ui", "jim_hal": "core/hal",
             # the test support's: the engine runner and its scenarios; the module host and the core it hosts
             "jim_runtime": "tests/support/runner", "jim_scenarios": "tests/support/runner",
             "jim_module_host": "tests/support/host", "jim_module_place": "tests/support/host", "jim_os": "core/os",
             "jim_hal_none": "tests/support/host"}  # the HAL with nothing behind it, for the hosted core
TOOLS = ["mkjmod.py", "mkseed.py", "check_stack.py", "check_modules.py", "jimos_module_sdk.py",
         "jimos_sdk_command.py", "jimos_registry.py",  # bin/jimos: its verbs; the registry's (login, publish...)
         # the simulator's and the unit's commands (`jimos ui|screenshot|sim|watch|log|do`, push, install
         # and remove --target device): JimOS's own, run from the SDK
         "jimos.py", "jimos_module_loader.py", "op1_usb.py", "device_lock.py", "device_watch.py",
         "stage_video.py", "stage_window.py", "screen_stream.py"]
# The SDK's test support (tests/support): what a module's test may include, each building against the SDK's headers
# and libraries alone. Not here, the core's own: reference.h (the fixed-point sweeps' 64-bit reference), nand_ram
# (the storage tests' NAND), hal_none.c (a library: libjim_hal_none), test_io_sim.c (the Blackfin simulator's output).
SUPPORT = ["test.h", "test.c", "test_io_host.c", "transport_quiet.h", "input_service.h", "expression.h",
           "module_checks.h", "note_runner.h", "module_host.h", "moved.c"]
# Exported when it is there: the effects' generated test signal (issue #57, phase 3) lands with its
# own branch; until then an SDK simply has none.
SUPPORT_WHEN_THERE = ["signal.h"]
RUNNER_HEADERS = "tests/support/runner/include"  # jim/runtime/runner.h, jim/scenarios.h
SIM = "platform/sim"  # jimos-sim, seed.bin, jmod/*.jmod
STAGE = "platform/host/stage"  # jimos-stage: the videos' drawing of the unit (issue #107)
PROOF = ROOT / "modules" / "metronome"  # `check` copies it out: its C tests use the module host, and it has a session
README = """JimOS module SDK (docs/modules.md in JimOS, "Your first module")

  bin/jimos module new hum [--kind KIND] [DIR]   a working module to start from: a synth, or KIND (drum, effect,
                                       input, master, note, modulator, clock, utility, synth-expression,
                                       drum-expression)
  bin/jimos module build DIR           DIR/build/ID-VERSION.jmod (the unit's) and .sim.jmod (the simulator's)
  bin/jimos module test DIR            its tests/test_*.c on this computer, then its sessions (tests/ui/*.jss) in the
                                       simulator against their goldens (tests/ui/golden/; --update-goldens writes them)
  bin/jimos module push DIR            into the simulator's folder; then sim --watch (a window, SDL2), ui,
                                       screenshot, sim --record (ffmpeg)
  bin/jimos module push|install DIR --target device, log, do, screenshot --target device: the unit (libusb)
  bin/jimos login, publish DIR         the module registry, jimos.biz: this computer approved, then the module

`bin/jimos --help` has every command. It needs python3 and a C compiler for the tests (`cc`: on a Mac, xcode-select --install); the Blackfin compiler is
in toolchain/.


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
    table = {"exports": {}, "services": {}, "limits": cs.module_file_stacks(),
             "isolated": cs.isolated_module_stacks()}  # E331: an isolated module's own stacks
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
    out.append(TOOLCHAIN / "bin" / "bfin-elf-gcc")  # a toolchain built again: copied again
    for base in HEADERS:
        out += list((ROOT / base).rglob("*.h"))
    out += [ROOT / "tests" / "support" / s for s in SUPPORT + SUPPORT_WHEN_THERE]
    out += list((ROOT / RUNNER_HEADERS).rglob("*.h"))
    for d in HOST_LIBS.values():
        out += list((ROOT / d).rglob("*.c"))
    out += list((ROOT / "core" / "os" / "src").glob("*.h")) + list((ROOT / SIM).glob("*.[ch]"))
    out += list((ROOT / "modules").glob("*/*.c")) + list((ROOT / "modules").glob("*/module.json"))  # host/sim/jmod
    out += list((ROOT / "tests" / "modules").glob("*"))  # host/sim/jmod/test, seed-tests*.bin
    return out


def stale(out: Path) -> bool:
    stamp = out / "sdk.json"
    if not stamp.exists():
        return True
    made = stamp.stat().st_mtime
    return any(p.exists() and p.stat().st_mtime > made for p in sources())


def export(out: Path, host_only: bool = False, host: Path = HOST, preset: str = "host", portable: bool = False) -> int:
    """`host_only`: no Blackfin part (no toolchain, no stack table: it builds for the simulator and tests, not the
    unit), and nothing built: the host build `host` must hold the libraries already (the scaffold's ctest,
    tests/test_module_scaffold.py). `preset`: the host build made and read (`sdk` for a package). `portable`: nothing
    of this checkout's named in sdk.json (a package)."""
    if host_only:
        pass
    elif not (TOOLCHAIN / "bin" / "bfin-elf-gcc").exists():
        return fail("no Blackfin toolchain (tools/bootstrap-toolchain.sh)")
    else:
        say("building what it holds (the host libraries, the simulator, the image it measures stacks against)")
        build(preset, [*HOST_LIBS, "jimos-sim", "jimos-stage", "jim_sim_seed", "jim_test_seeds"])
        build("bfin-sim", ["jimos-os-empty"])
        # the window (`jimos watch`, `sim --watch`): built where SDL2 is found, else the SDK goes without it
        subprocess.run(["cmake", "--build", "--preset", preset, "--target", "jimos-watch"], cwd=ROOT,
                       capture_output=True)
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
    for s in SUPPORT + [s for s in SUPPORT_WHEN_THERE if (ROOT / "tests/support" / s).exists()]:
        shutil.copyfile(ROOT / "tests/support" / s, out / "test/support" / s)
    shutil.copytree(ROOT / RUNNER_HEADERS, out / "test/include")
    # the simulator, the bundled set and each module's simulator file: a module's sessions, the module host's installs
    (out / "host/sim/jmod").mkdir(parents=True)
    shutil.copy2(host / SIM / "jimos-sim", out / "host/sim/jimos-sim")
    shutil.copy2(host / STAGE / "jimos-stage", out / "host/sim/jimos-stage")  # `sim --record`, `watch --record`
    if (host / STAGE / "jimos-watch").exists():  # the window: `watch`, `sim --watch` (SDL2, the formula's dependency)
        shutil.copy2(host / STAGE / "jimos-watch", out / "host/sim/jimos-watch")
    shutil.copyfile(host / SIM / "seed.bin", out / "host/sim/seed.bin")
    for jmod in sorted((host / SIM / "jmod").glob("*.jmod")):
        shutil.copyfile(jmod, out / "host/sim/jmod" / jmod.name)
    # the test modules (tests/modules) and their sets: what a module's session runs among (`boot seed tests`), never
    # bundled, never for a unit (the simulator's files only)
    (out / "host/sim/jmod/test").mkdir()
    for jmod in sorted((host / SIM / "jmod" / "test").glob("test.*.jmod")):
        shutil.copyfile(jmod, out / "host/sim/jmod/test" / jmod.name)
    for seed in sorted((host / SIM).glob("seed-tests*.bin")):
        shutil.copyfile(seed, out / "host/sim" / seed.name)
    (out / "tools").mkdir(parents=True)
    for t in TOOLS:
        shutil.copyfile(ROOT / "tools" / t, out / "tools" / t)
    (out / "bin").mkdir()
    launcher = out / "bin" / "jimos"
    # Through a link (the installer's ~/.local/bin/jimos) $0 is the link: follow it to the SDK
    launcher.write_text('#!/bin/sh\n# The JimOS SDK\'s command (tools/jimos_sdk_command.py)\n'
                        'here=$0\nwhile [ -L "$here" ]; do\n'
                        '  link=$(readlink "$here")\n'
                        '  case $link in /*) here=$link ;; *) here=$(dirname "$here")/$link ;; esac\n'
                        'done\n'
                        'exec python3 -I "$(dirname "$here")/../tools/jimos_sdk_command.py" "$@"\n')
    launcher.chmod(0o755)
    (out / "README").write_text(README)
    if not host_only:
        copy_toolchain(out / "toolchain")
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, capture_output=True, text=True)
    abi = int(next(line.split()[2].rstrip("u") for line in (ROOT / "core/engine/include/jim/module.h").read_text()
                   .splitlines() if line.startswith("#define JIM_MODULE_ABI_VERSION")))
    config = {"version": os_version(), "jimos": commit.stdout.strip() or "unknown", "abi": abi,
              "toolchain": "toolchain", "host_cc": "cc"}
    if not portable:
        config["sim_modules"] = str(host / "sim-modules")
    if host_only:
        config["host_only"] = True
    (out / "sdk.json").write_text(json.dumps(config, indent=2) + "\n")  # last: it marks the SDK whole
    n = len(tool("gen_exports").read_def())
    say(f"{out}: JimOS {config['jimos']}, ABI {abi}, {n} exports; bin/jimos builds a module anywhere")
    return 0


def os_version() -> str:
    """JIM_OS_VERSION (jim/os.h): the JimOS release an SDK belongs to."""
    return next(line.split('"')[1] for line in (ROOT / "core/os/include/jim/os.h").read_text().splitlines()
                if line.startswith("#define JIM_OS_VERSION"))


def copy_toolchain(to: Path) -> None:
    """TOOLCHAIN_PARTS of the bootstrapped toolchain, and its licences and where its source is (toolchain/SOURCES)."""
    for part in TOOLCHAIN_PARTS:
        src, dst = TOOLCHAIN / part, to / part
        dst.parent.mkdir(parents=True, exist_ok=True)
        if src.is_dir():
            shutil.copytree(src, dst)
        else:
            shutil.copy2(src, dst)
    (to / "SOURCES").mkdir()
    for name, rel in LICENCES.items():
        shutil.copyfile(TOOLCHAIN_SRC / rel, to / "SOURCES" / name)
    (to / "SOURCES" / "README").write_text(
        f"The Blackfin toolchain in this folder: GNU binutils 2.43.1 and GCC {GCC_VERSION} (the C compiler), with\n"
        "GMP 6.2.1, MPFR 4.1.0 and MPC 1.2.1 linked into the compiler. Their licences are beside this file.\n\n"
        "Their complete source is jimos-sdk-VERSION-toolchain-source.tar, published beside this SDK's package:\n"
        "the upstream releases, unchanged, and the script that builds this toolchain from them\n"
        "(bootstrap-toolchain.sh, JimOS's tools/).\n")


def ensure(out: Path = DEFAULT) -> Path:
    """The default SDK, exported now if it's missing or older than what it is made from."""
    if stale(out):
        status = export(out)
        if status:
            raise SystemExit(status)
    return out


def check() -> int:
    """The SDK alone builds every type's scaffold for the unit: exported afresh into a temporary folder outside the
    tree, then, with nothing but that folder's bin/jimos (and the toolchain its sdk.json names), `new` and
    `build` for each type, and `info` on the file `build` wrote: mkjmod's own checks of it (only the exports, no
    hardware, the stack), then its kind and its capabilities read back from its header. The types side by side. (Each
    type's own tests and its session in the simulator: tests/test_module_scaffold.py, a ctest a type.)"""
    import tempfile
    ensure()
    with tempfile.TemporaryDirectory(prefix="jimos-sdk-check-") as tmp:
        work = Path(tmp).resolve()
        if ROOT in work.parents:
            return fail(f"the temporary folder {work} is inside the tree: the check must run outside it")
        status = export(work / "sdk")
        return status or prove(work / "sdk", work)


def prove(sdk: Path, work: Path, env: dict | None = None) -> int:
    """`check`'s half after the SDK is in place: with nothing but `sdk`'s bin/jimos (in `env`: a package is
    proved with a stock computer's PATH), every type's scaffold built and read back, and PROOF copied out, built and
    tested, side by side, in the folder `work`."""
    from concurrent.futures import ThreadPoolExecutor
    scaffolds = tool("jimos_module_sdk").SCAFFOLDS
    # Not signed in to the registry: the scaffolds' ids are com.example's, whoever runs this (jimos module new)
    env = {**(env if env is not None else os.environ), "JIMOS_CONFIG_HOME": str(work / ".jimos-config")}
    env.pop("JIMOS_REGISTRY_TOKEN", None)

    def one(kind: str) -> str | None:
        folder = work / kind
        name = "a_" + kind.replace("-", "_")[:10]
        capabilities = ", ".join(scaffolds[kind]["capabilities"])
        jmod = folder / "build" / f"com.example.{name.replace('_', '-')}-0.1.0.jmod"
        for step in (["new", name, "--kind", kind, str(folder)], ["build", str(folder)], ["info", str(jmod)]):
            done = subprocess.run([str(sdk / "bin" / "jimos"), "module", *step], capture_output=True, text=True,
                                  cwd=work, env=env)
            text = done.stdout + done.stderr
            if done.returncode or (step[0] == "build" and "the unit's" not in text):
                return f"jimos module {step[0]} ({kind}) failed:\n{text}"
        said = dict(line.split(None, 1) for line in done.stdout.splitlines() if len(line.split(None, 1)) == 2)
        if (said.get("kind"), said.get("capabilities"), said.get("crc_ok"), said.get("privileged")) != \
                (kind, capabilities, "True", "False"):
            return f"jimos module info ({kind}): not the file its manifest describes:\n{done.stdout}"
        return None

    def copied_out() -> str | None:
        """The plan's done-when (issue #57): a module copied out of this repository builds and passes
        its tests with the SDK alone. PROOF's folder, copied beside the exported SDK; `build` (the manifest, the
        moved-state check, both module files), then `test` (its C tests, the module host's among them, and its
        sessions against its goldens)."""
        folder = work / PROOF.name
        shutil.copytree(PROOF, folder, ignore=shutil.ignore_patterns("build", "*.actual.png"))
        for step in (["build", str(folder)], ["test", str(folder)]):
            done = subprocess.run([str(sdk / "bin" / "jimos"), "module", *step], capture_output=True, text=True,
                                  cwd=work, env=env)
            text = done.stdout + done.stderr
            if done.returncode:
                return f"jimos module {step[0]} of {PROOF.name}, copied out, failed:\n{text}"
        ran = [line for line in text.splitlines() if line.endswith(": passed")]
        tests = len(list((PROOF / "tests").glob("test_*.c"))) + len(list((PROOF / "tests" / "ui").glob("*.jss")))
        if len(ran) != tests or not any(".jss" in line for line in ran):
            return f"jimos module test of {PROOF.name}, copied out: {len(ran)} of its {tests} tests and sessions ran:\n{text}"
        return None

    def drove() -> str | None:
        """A package's simulator, driven by its own commands: the synth scaffold pushed into the SDK's folder, heard
        (`ui`: its line in the log), drawn (`screenshot`), removed. Only in a package: an SDK exported from a
        checkout watches the checkout's folder, which other work uses."""
        folder = work / "driven"
        command = str(sdk / "bin" / "jimos")
        steps = [(["module", "new", "driven", str(folder)], "a synth called driven"),
                 (["module", "push", str(folder)], "com.example.driven"),
                 (["ui", "--do", "instrument synth driven; down c4; wait 300ms; up c4"], "hello from driven"),
                 (["screenshot", str(work / "driven.png"), "--do", "instrument synth driven; press synth"], ""),
                 (["module", "remove", "com.example.driven"], "out of")]
        for step, wanted in steps:
            done = subprocess.run([command, *step], capture_output=True, text=True, cwd=work, env=env)
            text = done.stdout + done.stderr
            if done.returncode or wanted not in text:
                return f"jimos {' '.join(step[:2])}, driving the simulator, failed:\n{text[-3000:]}"
        if not (work / "driven.png").exists():
            return "jimos screenshot wrote no PNG"
        return None

    portable = "sim_modules" not in json.loads((sdk / "sdk.json").read_text())
    with ThreadPoolExecutor() as pool:
        proof = pool.submit(copied_out)
        driving = pool.submit(drove) if portable else None
        problems = [p for p in pool.map(one, scaffolds) if p]
        proved = proof.result()
        if driving and driving.result():
            problems.append(driving.result())
    if problems:
        sys.stderr.write("\n".join(problems) + "\n")
        return fail(f"{len(problems)} of the scaffold's {len(scaffolds)} types failed with the SDK alone")
    if proved:
        sys.stderr.write(proved + "\n")
        return fail(f"modules/{PROOF.name} doesn't build and pass its tests with the SDK alone")
    say(f"the scaffold of each type ({', '.join(scaffolds)}) built for the unit and read back with the exported SDK "
        "alone, outside the tree")
    say(f"modules/{PROOF.name}, copied out beside it, built and passed its tests and its sessions with the SDK alone")
    if portable:
        say("its simulator driven by its own commands: a module pushed, heard (ui), drawn (screenshot), removed")
    return 0


def machine() -> str:
    """SYSTEM-CPU, a package's name's end: macos-arm64, linux-x64..."""
    system = {"Darwin": "macos"}.get(platform.system(), platform.system().lower())
    cpu = {"x86_64": "x64", "AMD64": "x64", "aarch64": "arm64"}.get(platform.machine(), platform.machine())
    return f"{system}-{cpu}"


def leaks(folder: Path) -> list[str]:
    """Each file of `folder` holding a path of this computer's: the checkout's or the home folder's."""
    marks = {str(ROOT).encode(), str(ROOT.resolve()).encode(), str(Path.home()).encode()}
    return [str(f.relative_to(folder)) for f in sorted(folder.rglob("*"))
            if f.is_file() and any(m in f.read_bytes() for m in marks)]


def too_new(folder: Path) -> list[str]:
    """On a Mac, each program of `folder` that needs a macOS newer than 13, or a library outside the system's (one of
    Homebrew's, say): it would not run on another Mac. The window's SDL2 is allowed (the formula depends on it)."""
    if platform.system() != "Darwin":
        return []
    out = []
    for f in sorted(folder.rglob("*")):
        if not f.is_file() or f.suffix in (".a", ".o", ".h", ".py", ".jmod", ".bin", ".json") or \
                not os.access(f, os.X_OK) or f.read_bytes()[:4] not in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe"):
            continue
        loads = subprocess.run(["otool", "-l", str(f)], capture_output=True, text=True).stdout.split()
        minos = [loads[i + 1] for i, w in enumerate(loads) if w == "minos"]
        if any(tuple(int(x) for x in v.split(".")) > (13, 0) for v in minos):
            out.append(f"{f.relative_to(folder)}: macOS {minos[0]} on")
        libs = subprocess.run(["otool", "-L", str(f)], capture_output=True, text=True).stdout.splitlines()[1:]
        for lib in libs:
            path = lib.split()[0]
            if f.name == "jimos-watch" and Path(path).name.startswith("libSDL2"):
                continue  # the window's SDL2: the formula's dependency, and named by `jimos watch` when it is missing
            if not path.startswith(("/usr/lib/", "/System/")):
                out.append(f"{f.relative_to(folder)}: links {path}")
    return out


def package() -> int:
    """The SDK as a download (`jimos sdk package`): exported from the `sdk` preset, refused if it would not run on
    another computer, packed with its checksum and the toolchain's source beside it, then unpacked outside the tree and
    proved (`prove`) with a stock computer's PATH."""
    import tarfile
    import tempfile
    name = f"jimos-sdk-{os_version()}-{machine()}"
    with tempfile.TemporaryDirectory(prefix="jimos-sdk-package-") as tmp:
        work = Path(tmp).resolve()
        sdk = work / name
        status = export(sdk, host=ROOT / "build" / "sdk-host", preset="sdk", portable=True)
        if status:
            return status
        problems = [f"{f}: holds a path of this computer's" for f in leaks(sdk)] + too_new(sdk)
        if problems:
            sys.stderr.write("\n".join(problems) + "\n")
            return fail(f"{len(problems)} problems: {name} would not run on another computer, or would tell about this one")
        PACKAGES.mkdir(parents=True, exist_ok=True)
        archive = PACKAGES / f"{name}.tar.gz"
        with tarfile.open(archive, "w:gz") as tar:
            tar.add(sdk, arcname=name, filter=lambda i: None if "__pycache__" in i.name else _owned(i))
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        (PACKAGES / f"{archive.name}.sha256").write_text(f"{digest}  {archive.name}\n")
        source = PACKAGES / f"jimos-sdk-{os_version()}-toolchain-source.tar"
        with tarfile.open(source, "w") as tar:
            for rel in TOOLCHAIN_SOURCES:
                tar.add(TOOLCHAIN_SRC / rel, arcname=f"{source.stem}/{Path(rel).name}", filter=_owned)
            tar.add(ROOT / "tools" / "bootstrap-toolchain.sh", arcname=f"{source.stem}/bootstrap-toolchain.sh",
                    filter=_owned)
        say(f"{archive.relative_to(ROOT)}: {archive.stat().st_size >> 20} MB, sha256 {digest}")
        say(f"{source.relative_to(ROOT)}: {source.stat().st_size >> 20} MB, the toolchain's source, published beside it")
        # Proved as a downloader has it: unpacked elsewhere, with a stock computer's PATH (on a Mac: the system's
        # python3 and cc, nothing of Homebrew's), by the bin/jimos it carries
        out = work / "unpacked"
        out.mkdir()
        with tarfile.open(archive) as tar:
            tar.extractall(out, filter="data")
        # A compiler's search paths set as Homebrew's test sets them (CPATH, the macOS SDK's headers): the SDK must
        # drop them, or the Blackfin compiler takes a host's stdint.h (E425). A decoy that fails if it is ever read.
        decoy = work / "host-include"
        decoy.mkdir()
        (decoy / "stdint.h").write_text('#error "a host header from CPATH reached the compiler (E425)"\n')
        env = {"PATH": "/usr/bin:/bin:/usr/sbin:/sbin", "HOME": str(work), "TMPDIR": str(work),
               "CPATH": str(decoy), "C_INCLUDE_PATH": str(decoy)}
        python = subprocess.run(["python3", "--version"], capture_output=True, text=True, env=env).stdout.strip()
        say(f"proving the package unpacked in {out}, with {python} and PATH {env['PATH']}")
        return prove(out / name, out, env)


def _owned(info):
    """A packed file belongs to nobody of this computer's."""
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    return info


def check_all() -> int:
    """Every module of modules/, copied out beside an SDK exported afresh into a temporary folder outside the tree:
    `jimos module build` (the manifest, the moved-state check, both module files), then `jimos module test` (its
    tests/test_*.c, then its sessions against its goldens). A table: the module, passed or failed, what ran or the
    step that failed with its first telling line. The whole output of each failure goes to stderr after the table."""
    import tempfile
    import time
    from concurrent.futures import ThreadPoolExecutor
    began = time.monotonic()
    names = sorted(p.parent.name for p in (ROOT / "modules").glob("*/module.json"))

    def one(name: str) -> tuple[str, bool, str, str]:
        src = ROOT / "modules" / name
        folder = work / name
        shutil.copytree(src, folder, ignore=shutil.ignore_patterns("build", "*.actual.png"))
        text = ""
        for step in ("build", "test"):
            done = subprocess.run([str(work / "sdk" / "bin" / "jimos"), "module", step, str(folder)],
                                  capture_output=True, text=True, cwd=work)
            text = done.stdout + done.stderr
            if done.returncode:
                lines = [line.strip() for line in text.splitlines() if line.strip()]
                telling = [line for line in lines if "error" in line.lower() or "fail" in line.lower()
                           or "refused" in line.lower() or "undefined" in line.lower()]
                why = (telling or lines or ["no output"])[0]
                return name, False, f"{step}: {why[:150]}", text
        ran = [line for line in text.splitlines() if line.endswith(": passed")]
        c_tests = len(list((src / "tests").glob("test_*.c")))
        sessions = len(list((src / "tests" / "ui").glob("*.jss")))
        if len(ran) != c_tests + sessions:
            return name, False, f"test: {len(ran)} of its {c_tests + sessions} tests and sessions ran", text
        if not ran:
            return name, True, "built; it has no tests in its folder", ""
        counts = [f"{n} {what}{'s' if n != 1 else ''}" for n, what in ((c_tests, "C test"), (sessions, "session")) if n]
        return name, True, "built; " + ", ".join(counts), ""

    with tempfile.TemporaryDirectory(prefix="jimos-sdk-check-all-") as tmp:
        work = Path(tmp).resolve()
        if ROOT in work.parents:
            return fail(f"the temporary folder {work} is inside the tree: the check must run outside it")
        status = export(work / "sdk")
        if status:
            return status
        with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
            results = list(pool.map(one, names))
    width = max(len(n) for n in names)
    for name, ok, said, _ in results:
        print(f"  {name:<{width}}  {'pass' if ok else 'FAIL'}  {said}")
    failed = [r for r in results if not r[1]]
    untested = [r[0] for r in results if r[1] and "no tests" in r[2]]
    for name, _, said, text in failed:
        sys.stderr.write(f"\n---- {name}, copied out: {said}\n{text[-3000:]}\n")
    say(f"{len(results) - len(failed)} of {len(results)} modules, copied out, built and passed their tests with the "
        f"SDK alone ({time.monotonic() - began:.0f} s)"
        + (f"; with no test in its folder: {', '.join(untested)}" if untested else ""))
    return 1 if failed else 0


def main(args: list[str]) -> int:
    if not args or any(a in ("-h", "--help", "help") for a in args):
        print(__doc__)
        return 0 if args else 2
    if args == ["check", "--all"]:
        return check_all()
    if any(a.startswith("-") for a in args[1:]):  # `export --help` once made an SDK in a folder called --help
        return fail(f"no option {next(a for a in args[1:] if a.startswith('-'))}: export [DIR] | path | package | "
                    "check [--all]")
    if args[0] == "export" and len(args) <= 2:
        return export(Path(args[1]).resolve() if len(args) == 2 else DEFAULT)
    if args[0] == "check" and len(args) == 1:
        return check()
    if args[0] == "package" and len(args) == 1:
        return package()
    if args[0] == "path" and len(args) == 1:
        print(ensure())
        return 0
    return fail(f"usage: jimos sdk export [DIR] | path | package | check [--all]\n{__doc__}")


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
